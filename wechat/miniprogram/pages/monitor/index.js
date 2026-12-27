const Monitor = require('../../ble')
const {display,demo} = require('../../view')
Page({
  ...require("../../settings-page").methods,
  data: {release:null,moduleName:"CH582",hasOta:false,portNames:['USB1','USB2','USB3'],watts:[18,30,45,65,100],port:0,sending:false,tab:'monitor',upgrading:false,stage:'home',permission:'',name:'',message:'',devices:[],reading:null,
    ticks:Array.from({length:50},(_,i)=>i)},
  onShow() {
    if (this.data.stage==='home' && !this.data.permission) this.start(true)
  },
  scan() { this.start(false) },
  start(automatic) {
    if (this.data.stage==='authorizing' || this.data.upgrading) return
    if (!wx.getSetting || !wx.authorize || !wx.openBluetoothAdapter || !wx.notifyBLECharacteristicValueChange) {
      if (!automatic) this.setData({message:'请在支持低功耗蓝牙的手机微信中打开'})
      return
    }
    if (!this.ble) this.ble=new Monitor(wx, patch=>{
      if (typeof patch.upgrading==='boolean' && patch.upgrading!==this.data.upgrading && wx.setKeepScreenOn)
        wx.setKeepScreenOn({keepScreenOn:patch.upgrading,fail:()=>{}})
      if (patch.snapshot !== undefined) {
        if (!patch.snapshot) Object.assign(patch,{tab:'monitor',limits:null,sending:false,code:''})
        patch.reading=patch.snapshot ? display(patch.snapshot) : null
        delete patch.snapshot
      }
      this.setData(patch)
    })
    if (automatic) this.ble.resume()
    else this.ble.scan()
  },
  connect(e) { this.ble.connect(e.currentTarget.dataset.id) },
  selectTab(e) {
    const tab=e.currentTarget.dataset.tab
    if (!this.data.reading || this.data.sending || (tab==='settings' && this.data.upgrading) || !['monitor','device','settings'].includes(tab) || this.data.tab===tab) return
    this.setData({tab})
    if(tab==='settings')this.refreshPort()
    if (wx.pageScrollTo) wx.pageScrollTo({scrollTop:0,duration:0})
  },
  upgrade() {
    if (this.data.tab!=='device' || this.data.stage!=='live' || !this.data.otaReady || this.data.upgrading || !this.ble) return
    const client=this.ble.ota
    const version=this.data.reading.rx
    wx.showModal({
      title:'更新至 '+this.data.moduleName+' v'+this.data.release.version+'？',
      content:this.data.name+(this.data.otaSlot?' 将写入备用 '+(this.data.otaSlot==='A'?'B':'A')+' 区并试启动。':' 将重启蓝牙模块。')+
        '电芯数据会短暂中断。请保持供电和手机查看开启，小程序留在前台并靠近设备。',
      confirmText:'开始升级',
      success:r=>{
        if (r.confirm && client && client===this.ble.ota && this.data.otaReady) this.ble.upgrade(version)
      }
    })
  },
  stop() {
    if (this.data.upgrading) return
    if (this.ble) this.ble.end()
    else this.setData({tab:'monitor',stage:'home',name:'',reading:null})
  },
  example() {
    if (this.ble) this.ble.reset()
    this.setData({tab:'monitor',stage:'demo',permission:'',name:'Solis-4F29',reading:demo(),message:'',devices:[]})
  },
  settings() {
    if (this.data.permission==='system') {
      const fail=()=>this.setData({message:'请打开手机设置，允许微信使用蓝牙或附近设备，再返回搜索。',permission:''})
      if (!wx.openAppAuthorizeSetting) return fail()
      wx.openAppAuthorizeSetting({success:()=>this.setData({permission:'',message:'更改系统权限后请重新搜索。'}),fail})
      return
    }
    wx.openSetting({
      success:({authSetting})=>{
        if (authSetting && authSetting['scope.bluetooth']) this.scan()
        else if (!authSetting || authSetting['scope.bluetooth']===undefined)
          this.setData({permission:'',message:'点击搜索设备，按提示允许蓝牙访问。'})
      },
      fail:()=>this.setData({message:'请点右上角「…」进入小程序设置，允许蓝牙访问。'})
    })
  },
  onHide() {
    if (this.data.stage!=='demo' && this.data.stage!=='home') this.ble.end(this.data.upgrading?'升级连接中断，请重新连接核对版本':'')
  },
  onUnload() { if (this.ble) this.ble.destroy() }
})
