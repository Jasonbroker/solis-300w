const {UUID,release,status,transfer} = require('./ota')

// readBLECharacteristicValue completes via the same event as telemetry.
// Allow only one outstanding operation and reject all waiters on disconnect.
class C3 {
  constructor(api,ids,fast) {
    this.api=api
    this.ids=ids
    this.fast=fast
  }
  close() {
    this.closed=true
    if (this.cancel) this.cancel()
  }
  operation(start) {
    if (this.closed || this.cancel) return Promise.reject(Error('蓝牙已断开或忙碌'))
    return new Promise((resolve,reject)=>{
      let done=false
      const finish=(err,value)=>{
        if (done) return
        done=true
        clearTimeout(timer)
        this.cancel=this.response=null
        if (err) reject(err)
        else resolve(value)
      }
      const timer=setTimeout(()=>finish(Error('蓝牙响应超时，请重新连接')),6000)
      this.cancel=()=>finish(Error('蓝牙已断开'))
      try { start(value=>finish(null,value),()=>finish(Error('蓝牙通信失败，请重新连接'))) }
      catch (e) { finish(e) }
    })
  }
  read() {
    return this.operation((resolve,fail)=>{
      this.response=resolve
      this.api.readBLECharacteristicValue(Object.assign({},this.ids,{fail}))
    }).then(status)
  }
  async write(value,fast) {
    const burst=fast && this.fast
    await this.operation((success,fail)=>this.api.writeBLECharacteristicValue(
      Object.assign({},this.ids,{value,writeType:burst?'writeNoResponse':'write',success,fail})))
    if (burst) await new Promise(resolve=>setTimeout(resolve,8))
  }
  async upgrade(version,progress) {
    this.limit=20
    const deviceId=this.ids.deviceId
    if (this.api.getBLEMTU) {
      const writeType=this.fast?'writeNoResponse':'write'
      const mtu=await this.operation(resolve=>this.api.getBLEMTU({
        deviceId,writeType,success:r=>resolve(r.mtu),fail:()=>resolve(23)
      }))
      if (Number.isInteger(mtu) && mtu>=23) this.limit=Math.min(244,mtu-3)
    }
    const image = new Uint8Array(this.api.base64ToArrayBuffer(require('./c3-image')))
    await transfer(this,version,image,progress)
  }
}
C3.UUID=UUID
C3.release=release
module.exports=C3
