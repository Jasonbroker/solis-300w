const {crc}=require('./protocol')
const nacl=require('./vendor/tweetnacl')
const UUID='50153045-CDF7-4591-A245-F83A32F89212'
const errors=['','已绑定其他手机，请先在机身解除绑定','设置已变化或超时，请重新读取','端口忙，请稍后重读',
  'DC 或 MPPT 正在使用 USB3，请先在机身关闭','参数超出范围或组合无效','芯片回读未通过，请重读并核对机身',
  '请求已过期，请重试','机身保存失败，请检查设置','请先退出机身的端口详情页',
  '输入和输出已分开设置，请在机身的「快充协议」分别修改','芯片自动管理 PPS，无法手动改档',
  '请先断开该端口的设备，再修改协议','请在机身的「快充协议」保留至少一个 UFCS 档位']
let sequence=Date.now()&255
class Control {
  constructor(api,address,busy){
    this.api=api
    this.address=address
    this.busy=busy
    this.storage='solis.control.v1.'+address.deviceId
  }
  seed(){
    const s=this.api.getStorageSync(this.storage)
    return Array.isArray(s) && s.length===32 && s.every(x=>Number.isInteger(x)&&x>=0&&x<=255)?new Uint8Array(s):null
  }
  async pair(port,show){
    const api=this.api
    if(!api.getRandomValues)throw Error('请更新手机微信后再绑定')
    const seed=await new Promise((resolve,reject)=>api.getRandomValues({length:32,
      success:r=>resolve(new Uint8Array(r.randomValues)),fail:()=>reject(Error('无法生成绑定密钥'))}))
    if(this.closed || seed.length!==32)throw Error('绑定已取消')
    const key=nacl.sign.keyPair.fromSeed(seed).publicKey
    api.setStorageSync(this.storage,Array.from(seed))
    if(!this.seed() || !nacl.verify(seed,this.seed()))throw Error('请检查微信本地存储')
    const code=new DataView(nacl.hash(key).buffer).getUint32(0)%100000000
    show(('00000000'+code).slice(-8))
    return this.request(2,port,key)
  }
  read(port){return this.request(1,port)}
  async write(port,old,values){
    const seed=this.seed()
    if(!seed)throw Error(errors[1])
    // Always re-read after the user's confirmation. Never sign a stale edit.
    const state=await this.read(port)
    if(!state.bound || old.some((v,i)=>v!==state.values[i]))throw Error(errors[2])
    const r=await this.request(3,port,values,{seed,header:state.header})
    if(values.some((v,i)=>v!==r.values[i]))throw Error(errors[6])
    return r
  }
  request(op,port,payload,signature){
    return new Promise((resolve,reject)=>{
      if(this.closed || this.pending || this.busy())throw Error('蓝牙忙，请稍后重读')
      const data=new Uint8Array(76)
      data.set([op,++sequence&255,port])
      if(op===2)data.set(payload,10)
      if(op===3){
        data.set(payload,3)
        const msg=new Uint8Array(28)
        msg.set(data.subarray(0,10));msg.set(signature.header,10)
        data.set(nacl.sign.detached(msg,nacl.sign.keyPair.fromSeed(signature.seed).secretKey),10)
      }
      new DataView(data.buffer).setUint16(74,crc(data,74))
      const finish=(error,value)=>{
        if(this.pending!==task)return
        clearTimeout(task.timer)
        this.pending=null
        if(error)reject(Error(error))
        else resolve(value)
      }
      const task=this.pending={id:data[1],port,finish}
      task.timer=setTimeout(()=>finish(op===2?'绑定超时，请重读绑定状态':'未收到机身回执，请重新读取'),op===2?34000:9500)
      const send=index=>{
        if(index===4 || this.pending!==task)return
        const chunk=new Uint8Array(20)
        chunk[0]=index
        chunk.set(data.subarray(index*19,index*19+19),1)
        const fail=()=>finish('发送中断，请重读后再试')
        try{
          this.api.writeBLECharacteristicValue({...this.address,writeType:'write',value:chunk.buffer,
            success:()=>send(index+1),fail})
        }catch(_){fail()}
      }
      send(0)
    })
  }
  response(v){
    const t=this.pending
    if(!t || v.length!==20 || v[0]!==83 || v[1]!==67 || t.id!==v[2] || t.port!==(v[3]>>6) ||
        crc(v,18)!==v[18]*256+v[19])return
    const status=v[3]&31
    t.finish(status?(errors[status]||'机身拒绝设置'):'',{bound:!!(v[3]&32),values:Array.from(v.slice(4,11)),header:v.slice(0,18)})
  }
  close(){this.closed=true;if(this.pending)this.pending.finish('连接已断开')}
}
Control.UUID=UUID
module.exports=Control
