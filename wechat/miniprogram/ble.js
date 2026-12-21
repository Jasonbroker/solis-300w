const {SERVICE,STREAM,assembler} = require('./protocol')
const upper = s => (s || '').toUpperCase()
const messages = {
  10001:'请打开手机蓝牙后重试',10003:'连接失败，请靠近设备并确认共享已开启',
  10004:'未找到 Solis 服务，请检查小板固件',10005:'小板缺少监测通道，请检查固件',
  10006:'连接已断开，请重新搜索',10009:'当前手机不支持低功耗蓝牙',
  10012:'连接超时，请重新搜索',10013:'设备已失效，请重新搜索'
}
function reason(e) {
  if (/auth deny|authorize|permission|privacy|denied/i.test(e.errMsg||'') || e.errCode===10008 && e.errno===103)
    return '请在微信小程序设置和手机系统中允许蓝牙访问'
  return messages[e.errCode] || '蓝牙不可用，请检查权限和设备状态后重试'
}

// One page owns one session. Ignore callbacks left over from a previous connection.
class Monitor {
  constructor(api, emit) {
    this.api = api
    this.emit = emit
    this.epoch = 0
    this.found = result => {
      if (!this.scanning) return
      for (const d of result.devices || []) {
        const name = d.localName || d.name || ''
        if (!d.deviceId || (!/^Solis-[0-9A-F]{4}$/i.test(name) &&
            !(d.advertisServiceUUIDs||[]).some(id=>upper(id)===SERVICE))) continue
        this.peers.set(d.deviceId,{id:d.deviceId,name:name||'Solis PD300',
          rssi:d.RSSI<0 && d.RSSI>=-127?d.RSSI:null})
      }
      const devices = Array.from(this.peers.values()).sort((a,b)=>(b.rssi||-150)-(a.rssi||-150))
      this.emit({devices})
    }
    this.changed = e => {
      if (!e.connected && this.id && e.deviceId===this.id) this.end('设备已断开，请重新搜索')
    }
    this.adapter = e => {
      if (!e.available && (this.scanning || this.id)) this.end(messages[10001])
    }
    this.value = e => {
      if (!this.id || e.deviceId!==this.id || upper(e.serviceId)!==SERVICE ||
          upper(e.characteristicId)!==STREAM) return
      const snapshot = this.push(e.value)
      if (!snapshot) return
      this.emit({stage:'live',snapshot,message:''})
      this.timeout(3600,'数据已过期，请检查 PD300 共享状态')
    }
    api.onBluetoothDeviceFound(this.found)
    api.onBLEConnectionStateChange(this.changed)
    api.onBluetoothAdapterStateChange(this.adapter)
    api.onBLECharacteristicValueChange(this.value)
  }
  timeout(ms,message) {
    clearTimeout(this.timer)
    this.timer=setTimeout(()=>this.end(message),ms)
  }
  call(method,options,done) {
    const epoch=this.epoch
    this.api[method](Object.assign({},options,{
      success:result=>{
        if (epoch===this.epoch) done(result)
        else if(method==='createBLEConnection' && options.deviceId!==this.id)
          this.api.closeBLEConnection({deviceId:options.deviceId})
        else if(method==='startBluetoothDevicesDiscovery' && !this.scanning)
          this.api.stopBluetoothDevicesDiscovery({})
      },
      fail:e=>{ if (epoch===this.epoch) this.end(reason(e)) }
    }))
  }
  stopScan() {
    if (this.scanning) this.api.stopBluetoothDevicesDiscovery({})
    this.scanning=false
    clearTimeout(this.scanTimer)
  }
  scan() {
    this.reset()
    this.peers=new Map()
    this.emit({stage:'search',message:'正在搜索附近的 PD300',devices:[],snapshot:null})
    this.timeout(20000,'蓝牙搜索超时，请重试')
    this.call('openBluetoothAdapter',{mode:'central'},()=>{
      this.scanning=true
      this.call('startBluetoothDevicesDiscovery',{services:[SERVICE],allowDuplicatesKey:true,interval:600},()=>{
        clearTimeout(this.timer)
        this.scanTimer=setTimeout(()=>{
          this.stopScan()
          if (!this.peers.size) this.end('没有发现设备，请检查手机查看是否已开启')
          else this.emit({stage:'choose',message:'请选择一台设备'})
        },12000)
      })
    })
  }
  connect(id) {
    if (this.id || !this.peers || !this.peers.has(id)) return
    this.stopScan()
    ++this.epoch
    this.id=id
    this.push=assembler()
    this.emit({stage:'connecting',name:this.peers.get(id).name,message:'正在连接',devices:[],snapshot:null})
    this.timeout(18000,'设备未响应，请检查共享状态后重试')
    const deviceId=id
    this.call('createBLEConnection',{deviceId,timeout:10000},()=>{
      this.call('getBLEDeviceServices',{deviceId},res=>{
        const service=res.services.find(s=>upper(s.uuid)===SERVICE)
        if (!service) return this.end(messages[10004])
        const serviceId=service.uuid
        this.call('getBLEDeviceCharacteristics',{deviceId,serviceId},r=>{
          const attr=r.characteristics.find(c=>upper(c.uuid)===STREAM && c.properties.notify)
          if (!attr) return this.end(messages[10005])
          this.emit({message:'等待第一组数据'})
          this.call('notifyBLECharacteristicValueChange',
            {deviceId,serviceId,characteristicId:attr.uuid,state:true},()=>{})
        })
      })
    })
  }
  reset() {
    ++this.epoch
    this.stopScan()
    clearTimeout(this.timer)
    const id=this.id
    this.id=null
    this.peers=null
    if (id) this.api.closeBLEConnection({deviceId:id})
  }
  end(message='') {
    this.reset()
    this.emit({stage:'home',snapshot:null,devices:[],message,name:''})
  }
  destroy() {
    this.reset()
    const api=this.api
    api.offBluetoothDeviceFound(this.found)
    api.offBLEConnectionStateChange(this.changed)
    api.offBluetoothAdapterStateChange(this.adapter)
    api.offBLECharacteristicValueChange(this.value)
    api.closeBluetoothAdapter({})
  }
}
module.exports = Monitor
