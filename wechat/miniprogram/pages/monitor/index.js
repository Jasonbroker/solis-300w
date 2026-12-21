const Monitor = require('../../ble')
const {display,demo} = require('../../view')
Page({
  data: {stage:'home',name:'',message:'',devices:[],reading:null,
    ticks:Array.from({length:50},(_,i)=>i)},
  scan() {
    if (!wx.openBluetoothAdapter || !wx.notifyBLECharacteristicValueChange) {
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
    this.setData({stage:'demo',name:'Solis-4F29',reading:demo(),message:'',devices:[]})
  },
  settings() { wx.openSetting({}) },
  onHide() {
    if (this.data.stage!=='demo' && this.data.stage!=='home') this.ble.end('已停止接收，请重新搜索')
  },
  onUnload() { if (this.ble) this.ble.destroy() }
})
