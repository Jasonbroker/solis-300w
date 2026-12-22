const Monitor = require('../../ble')
const {display,demo} = require('../../view')
Page({
  data: {stage:'home',permission:'',name:'',message:'',devices:[],reading:null,
    ticks:Array.from({length:50},(_,i)=>i)},
  scan() {
    if (this.data.stage==='authorizing') return
    if (!wx.getSetting || !wx.authorize || !wx.openBluetoothAdapter || !wx.notifyBLECharacteristicValueChange) {
      this.setData({message:'请在支持低功耗蓝牙的手机微信中打开'})
      return
    }
    if (!this.ble) this.ble=new Monitor(wx, patch=>{
      if (patch.snapshot !== undefined) {
        patch.reading=patch.snapshot ? display(patch.snapshot) : null
        delete patch.snapshot
      }
      this.setData(patch)
    })
    this.ble.scan()
  },
  connect(e) { this.ble.connect(e.currentTarget.dataset.id) },
  stop() {
    if (this.ble) this.ble.end()
    else this.setData({stage:'home',name:'',reading:null})
  },
  example() {
    if (this.ble) this.ble.reset()
    this.setData({stage:'demo',permission:'',name:'Solis-4F29',reading:demo(),message:'',devices:[]})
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
    if (this.data.stage!=='demo' && this.data.stage!=='home') this.ble.end('已停止接收，请重新搜索')
  },
  onUnload() { if (this.ble) this.ble.destroy() }
})
