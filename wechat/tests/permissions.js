const assert=require('node:assert/strict')
let definition
global.Page=p=>{definition=p}
require('../miniprogram/pages/monitor/index')

function setup(granted,system='authorized') {
  const calls=[]
  const page={...definition,data:{...definition.data},setData(p){Object.assign(this.data,p)}}
  const authSetting=granted===undefined ? {} : {'scope.bluetooth':granted}
  global.wx={
    requirePrivacyAuthorize(o){calls.push('privacy');o.success({})},
    getSetting(o){calls.push('check');o.success({authSetting})},
    authorize(o){calls.push(o.scope);o.success({})},
    getAppAuthorizeSetting(){return {bluetoothAuthorized:system}},
    openBluetoothAdapter(o){calls.push('open');o.success({})},
    startBluetoothDevicesDiscovery(o){calls.push('search');o.success({})},
    stopBluetoothDevicesDiscovery(){},closeBluetoothAdapter(){},notifyBLECharacteristicValueChange(){}
  }
  for (const event of ['BluetoothDeviceFound','BLEConnectionStateChange','BluetoothAdapterStateChange','BLECharacteristicValueChange']) {
    wx['on'+event]=()=>assert(calls.includes('open'))
    wx['off'+event]=()=>{}
  }
  return {page,calls,authSetting}
}

{
  const {page,calls}=setup()
  page.example()
  page.stop()
  assert.deepEqual(calls,[])
  let grant
  wx.authorize=o=>{calls.push(o.scope);grant=o.success}
  page.scan()
  page.scan()
  assert.equal(page.data.stage,'authorizing')
  assert.deepEqual(calls,['privacy','check','scope.bluetooth'])
  grant({})
  assert.deepEqual(calls.slice(3),['open','search'])
  page.onUnload()
}
{
  const {page,calls,authSetting}=setup(false)
  page.scan()
  assert.deepEqual(calls,['privacy','check'])
  assert.equal(page.data.permission,'mini')
  wx.openSetting=o=>{authSetting['scope.bluetooth']=true;o.success({authSetting})}
  page.settings()
  assert.deepEqual(calls.slice(2),['privacy','check','open','search'])
  assert.equal(page.data.permission,'')
  page.onUnload()
}
{
  const {page,calls}=setup(true,'denied')
  page.scan()
  assert.equal(page.data.permission,'system')
  wx.openAppAuthorizeSetting=o=>{calls.push('system');o.success({})}
  page.settings()
  assert.deepEqual(calls,['privacy','check','system'])
  assert.equal(page.data.permission,'')
  page.onUnload()
}
for (const [method,errno,permission,match] of [
  ['requirePrivacyAuthorize',103,'',/隐私保护指引/],
  ['authorize',103,'mini',/小程序设置/],
  ['authorize',104,'',/未完成蓝牙授权/],
  ['authorize',102,'',/无权调用/],
  ['openBluetoothAdapter',112,'',/未声明蓝牙/],
  ['openBluetoothAdapter',3,'system',/手机系统设置/]
]) {
  const {page,calls}=setup()
  wx[method]=o=>o.fail({errno})
  page.scan()
  assert.equal(page.data.permission,permission)
  assert.match(page.data.message,match)
  assert(page.data.message.includes(method+' '+errno))
  assert(!calls.includes('search'))
  page.onUnload()
}
{
  const {page,calls}=setup()
  let grant
  wx.authorize=o=>{grant=o.success}
  page.scan()
  page.stop()
  grant({})
  assert.equal(page.data.stage,'home')
  assert(!calls.includes('open'))
  page.onUnload()
}
{
  const {page,calls}=setup(true)
  delete wx.requirePrivacyAuthorize
  page.scan()
  assert.deepEqual(calls,['check','open','search'])
  page.onUnload()
}
console.log('PASS WeChat privacy, first Bluetooth request, denial, settings, diagnostics and cancellation')
