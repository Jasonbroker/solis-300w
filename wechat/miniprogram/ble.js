const Control=require('./control')
const C3 = require('./c3')
const CH582 = require('./ch582')
const {SERVICE,STREAM,CLOCK,localTime,assembler} = require('./protocol')
const upper = s => (s || '').toUpperCase()
const messages = {
  10001:'请打开手机蓝牙后重试',10003:'连接失败，请靠近设备并确认共享已开启',
  10004:'未找到 Solis 服务，请检查小板固件',10005:'小板缺少监测通道，请检查固件',
  10006:'连接已断开，请重新搜索',10009:'当前手机不支持低功耗蓝牙',
  10012:'连接超时，请重新搜索',10013:'设备已失效，请重新搜索'
}
const bluetooth='scope.bluetooth'
const lastDeviceKey='solis.lastMonitor.v1'
const miniDenied='小程序还不能使用蓝牙。请在小程序设置中允许「蓝牙」。'
const systemDenied='微信无法使用蓝牙。请在手机系统设置中允许微信访问蓝牙或附近设备。'
function systemBlocked(api) {
  try {
    return !!api.getAppAuthorizeSetting && api.getAppAuthorizeSetting().bluetoothAuthorized==='denied'
  } catch (_) { return false }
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
      if (this.target && this.peers.has(this.target)) return this.connect(this.target)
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
      if (!this.subscribed || !this.id || e.deviceId!==this.id || upper(e.serviceId)!==SERVICE) return
      if (this.ota && upper(e.characteristicId)===this.ota.constructor.UUID) {
        if (this.ota.response) this.ota.response(e.value)
        return
      }
      if (upper(e.characteristicId)!==STREAM) return
      const v=new Uint8Array(e.value)
      if(v[0]===83 && v[1]===67){
        if(this.control)this.control.response(v)
        return
      }
      const snapshot = this.push(e.value)
      if (!snapshot) return
      // Only a complete, valid live frame can replace the remembered PD300.
      if (!this.received) {
        this.received=true
        if (snapshot.clock && this.clock) this.syncClock(snapshot.seq)
        try {
          if (this.api.getStorageSync(lastDeviceKey)!==this.id)
            this.api.setStorageSync(lastDeviceKey,this.id)
        } catch (_) { /* Storage unavailable: keep the live connection. */ }
      }
      this.supportsControl=!!(snapshot.control && this.control)
      this.emit({stage:'live',snapshot,message:''})
      if (this.ota && !this.examined && !this.clockTimer) this.examine(snapshot.rx)
      this.timeout(3600,'数据已过期，请检查 PD300 共享状态')
    }
  }
  syncClock(seq) {
    const value=localTime(seq)
    if (!value) return
    const epoch=this.epoch
    const done=()=>{
      if (this.epoch!==epoch) return
      clearTimeout(this.clockTimer)
      this.clockTimer=null
    }
    // Serialize with OTA inspection. Optional clock failure never stops telemetry.
    this.clockTimer=setTimeout(done,1500)
    try {
      this.api.writeBLECharacteristicValue({...this.clock,value,writeType:'write',complete:done})
    } catch (_) { done() }
  }
  listen() {
    if (this.listening) return
    this.listening=true
    const api=this.api
    api.onBluetoothDeviceFound(this.found)
    api.onBLEConnectionStateChange(this.changed)
    api.onBluetoothAdapterStateChange(this.adapter)
    api.onBLECharacteristicValueChange(this.value)
  }
  timeout(ms,message) {
    clearTimeout(this.timer)
    this.timer=setTimeout(()=>this.end(message),ms)
  }
  failed(method,e={}) {
    const msg=e.errMsg||''
    const code=Number(e.errno || e.errCode)
    const detail=code ? '（'+method+' '+code+'）' : '（'+method+'）'
    if (code===112 || /not declared in the privacy/i.test(msg))
      return this.end('小程序隐私指引未声明蓝牙用途，请联系开发者。'+detail)
    if (code===102 || /jsapi has no permission/i.test(msg))
      return this.end('当前小程序无权调用此接口，请联系开发者。'+detail)
    if (method==='requirePrivacyAuthorize' || /privacy/i.test(msg))
      return this.end('请同意微信隐私保护指引后再搜索设备。'+detail)
    if (code===3 || systemBlocked(this.api) || /system permission|system.*denied/i.test(msg))
      return this.end(systemDenied+detail,'system')
    if (code===103 || /auth deny|authorize denied|permission denied/i.test(msg))
      return this.end(miniDenied+detail,'mini')
    if (method==='authorize') return this.end('未完成蓝牙授权，请重新搜索。'+detail)
    this.end((messages[e.errCode] || '蓝牙操作失败，请重试')+detail)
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
      fail:e=>{ if (epoch===this.epoch) this.failed(method,e) }
    }))
  }
  stopScan() {
    if (this.scanning) this.api.stopBluetoothDevicesDiscovery({})
    this.scanning=false
    clearTimeout(this.scanTimer)
  }
  resume() {
    let id
    try { id=this.api.getStorageSync(lastDeviceKey) } catch (_) { return }
    if (typeof id==='string' && id.trim()) this.scan(id)
  }
  scan(target='') {
    this.reset()
    this.target=target
    this.emit({stage:'authorizing',message:target?'正在检查蓝牙权限':'请允许蓝牙访问，用于查找并连接附近的 PD300。',
      permission:'',devices:[],snapshot:null})
    const check=()=>this.call('getSetting',{},({authSetting})=>{
      const granted=(authSetting||{})[bluetooth]
      if (granted===false) return this.end(miniDenied,'mini')
      if (granted===true) return this.discover()
      if (target) return this.end('请点击搜索设备，重新允许蓝牙访问')
      this.call('authorize',{scope:bluetooth},()=>this.discover())
    })
    // Use WeChat's built-in privacy dialog. Older clients check on API use.
    const authorize=()=>this.api.requirePrivacyAuthorize ? this.call('requirePrivacyAuthorize',{},check) : check()
    if (target && this.api.getPrivacySetting) {
      this.call('getPrivacySetting',{},r=>r.needAuthorization ? this.end('请点击搜索设备，确认隐私指引') : authorize())
    } else authorize()
  }
  discover() {
    if (systemBlocked(this.api)) return this.end(systemDenied,'system')
    this.peers=new Map()
    this.emit({stage:'search',message:this.target?'正在搜索上次连接的 PD300…':'正在搜索附近的 PD300'})
    this.timeout(20000,'蓝牙搜索超时，请重试')
    this.call('openBluetoothAdapter',{mode:'central'},()=>{
      this.listen()
      this.scanning=true
      this.call('startBluetoothDevicesDiscovery',{services:[SERVICE],allowDuplicatesKey:true,interval:600},()=>{
        clearTimeout(this.timer)
        this.scanTimer=setTimeout(()=>{
          this.stopScan()
          if (!this.peers.size) this.end('没有发现设备，请检查手机查看是否已开启')
          else this.emit({stage:'choose',message:this.target?'未找到上次连接的 PD300，可选择其他设备':'请选择一台设备'})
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
          const control=r.characteristics.find(c=>upper(c.uuid)===Control.UUID && c.properties.write)
          if(control)this.control=new Control(this.api,{deviceId,serviceId,characteristicId:control.uuid},
            ()=>!this.supportsControl || this.updating || this.clockTimer || this.inspecting)
          const clock=r.characteristics.find(c=>upper(c.uuid)===CLOCK && c.properties.write)
          if (clock) this.clock={deviceId,serviceId,characteristicId:clock.uuid}
          const entries=r.characteristics.filter(c=>[CH582.UUID,C3.UUID].includes(upper(c.uuid)))
          if(entries.length>1)return this.end('设备升级服务冲突，请重新连接')
          const attrOta=entries[0]
          if(attrOta && attrOta.properties.read && attrOta.properties.write){
            const Client=upper(attrOta.uuid)===C3.UUID?C3:CH582
            this.ota=new Client(this.api,{deviceId,serviceId,characteristicId:attrOta.uuid},!!attrOta.properties.writeNoResponse)
            this.emit({moduleName:Client===C3?'ESP32-C3':'CH582',hasOta:true,release:Client.release})
          }
          this.emit({message:'等待第一组数据'})
          this.subscribed=true
          this.call('notifyBLECharacteristicValueChange',
            {deviceId,serviceId,characteristicId:attr.uuid,state:true},()=>{})
        })
      })
    })
  }
  async examine(version) {
    if(this.control && this.control.pending){
      this.examined=true
      this.checkTimer=setTimeout(()=>this.examine(version),800)
      return
    }
    this.inspecting=this.examined=true
    const client=this.ota
    try {
      const info=await client.read()
      if (client!==this.ota) return
      if (info.version!==version) throw Error('版本信息不一致，请重新连接')
      if (info.state===4) {
        this.emit({otaNote:'新固件启动自检中，请保持供电'})
        this.checkTimer=setTimeout(()=>this.examine(version),2200)
        return
      }
      if (info.state!==0) throw Error('模块忙，请稍后重新连接')
      let otaNote=info.rolledBack?'上次试启动未通过，已回到原版本。':''
      client.active=info.active
      const available=version<client.constructor.release.version
      if (this.pending && this.pending.id===this.id && this.pending.type===client.constructor.UUID) {
        const ok=version===this.pending.version && (client instanceof C3 || info.active===this.pending.target)
        otaNote=ok?'升级成功，已核实新版本':available?'模块已回退，仍在运行原版本':'升级未确认，请核对运行版本及分区'
        this.pending=null
      }
      if (available && !info.armed) otaNote+=' 请在主板停止并重新开启手机查看，3 分钟内连接并开始升级。'
      this.emit({otaReady:available && info.armed,otaNote,checked:true,
        otaSlot:client instanceof CH582?'AB'[info.active]:''})
    } catch (e) {
      if (client===this.ota) this.emit({otaNote:e.message})
    } finally {if(client===this.ota)this.inspecting=false}
  }
  async upgrade(version) {
    if (!this.ota || (this.control && this.control.pending) || this.updating || !this.examined) return
    const client=this.ota
    this.updating=true
    this.emit({upgrading:true,progress:0,otaNote:''})
    try {
      let previous=-1
      await client.upgrade(version,progress=>{
        if (client===this.ota && progress!==previous) this.emit({progress})
        previous=progress
      })
      if (client!==this.ota) return
      this.pending={id:this.id,type:client.constructor.UUID,version:client.constructor.release.version,
        target:client instanceof CH582?1-client.active:undefined}
      this.end(client instanceof CH582?'模块已接收升级包。请保持供电和手机查看开启，约 30 秒后重连核对版本。':
        '模块已接收升级包。请保持供电，约 15 秒后重新连接核对版本。')
    } catch (e) {
      if (client===this.ota) this.end(e.message+'。重新连接后可核对版本。')
    }
  }
  reset() {
    this.target=''
    this.received=this.subscribed=false
    clearTimeout(this.checkTimer)
    clearTimeout(this.clockTimer)
    if(this.control)this.control.close()
    this.control=null
    this.supportsControl=this.inspecting=false
    this.clock=this.clockTimer=null
    if (this.ota) this.ota.close()
    this.ota=null
    this.examined=this.updating=false
    this.emit({moduleName:'CH582',hasOta:false,otaSlot:'',release:null,upgrading:false,otaReady:false,checked:false,progress:0,otaNote:''})
    ++this.epoch
    this.stopScan()
    clearTimeout(this.timer)
    const id=this.id
    this.id=null
    this.peers=null
    if (id) this.api.closeBLEConnection({deviceId:id})
  }
  end(message='',permission='') {
    this.reset()
    this.emit({stage:'home',snapshot:null,devices:[],message,permission,name:''})
  }
  destroy() {
    this.reset()
    if (!this.listening) return
    this.listening=false
    const api=this.api
    api.offBluetoothDeviceFound(this.found)
    api.offBLEConnectionStateChange(this.changed)
    api.offBluetoothAdapterStateChange(this.adapter)
    api.offBLECharacteristicValueChange(this.value)
    api.closeBluetoothAdapter({})
  }
}
module.exports = Monitor
