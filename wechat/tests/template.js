// Offline WCC / WCSC smoke test. Run with miniprogram-compiler 0.2.3 installed.
const assert=require('node:assert/strict')
const path=require('node:path')
const compiler=require('miniprogram-compiler')
const root=path.resolve(__dirname,'../miniprogram')
global.window={}
global.wx={}
const switchTo=tab=>page.selectTab({currentTarget:{dataset:{tab}}})
const render=new Function('global',compiler.wxmlToJs(root))({})('pages/monitor/index.wxml')
const styles=compiler.wxssToJs(root)
assert(styles.includes('hero') && styles.includes('ports'))
const config=require('../miniprogram/app.json')
assert.deepEqual(config.pages,['pages/monitor/index'])
let page
global.Page=p=>{page=p}
require('../miniprogram/pages/monitor/index')
page.setData=patch=>Object.assign(page.data,patch)

function words(node) {
  return typeof node==='object' ? node.children.map(words).join(' ') : String(node)
}
function read() {return words(render(page.data)).replace(/\s+/g,' ')}
assert.match(read(),/搜索设备/)
assert.match(read(),/设置 → 高级/)
assert.doesNotMatch(read(),/38110|15 分钟|保护板 → 蓝牙连接/)
page.setData({stage:'authorizing'})
assert.match(read(),/取消/)
page.setData({stage:'home',permission:'mini'})
assert.match(read(),/去小程序设置/)
assert.match(read(),/重新搜索/)
page.setData({permission:'system'})
assert.match(read(),/去手机系统设置/)
assert.doesNotMatch(read(),/去小程序设置/)
page.example()
assert.match(read(),/演示数据/)
assert.match(read(),/锂安 38110/)
assert.match(read(),/电芯 04/)
assert.match(read(),/55.0/)
assert.match(read(),/11 mV/)
assert.match(read(),/实时监测/)
switchTo('device')
assert.match(read(),/设备信息/)
assert.match(read(),/CH582 v5/)
assert.doesNotMatch(read(),/升级蓝牙固件|端口状态/)
switchTo('monitor')
assert.match(read(),/电芯 04/)
page.stop()
assert.match(read(),/搜索设备/)
page.example()
page.data.reading=require('../miniprogram/view').display({ports:[],pack:{
  brand:'蚂蚁',number:12345,cells:[3356,3362,3360,3364,3358,3360],mv:20160,ma:-1200,
  soc:72,temp:2981,left:7200,full:10000,ant:{charge:0,discharge:1,balance:4,mos:27,balancer:26,soh:97}
}})
assert.match(read(),/蚂蚁 12345/)
assert.match(read(),/电芯 06/)
assert.match(read(),/均衡温度 26 °C/)
assert.match(read(),/健康度 97%/)
assert.doesNotMatch(read(),/锂安|T2|充电开关/)
page.data.reading.pack=null
page.data.stage='live'
assert.match(read(),/未收到保护板数据/)
assert.doesNotMatch(read(),/38110|电芯 04|演示数据/)
assert.doesNotMatch(read(),/升级蓝牙固件/)
page.setData({c3:true,checked:true,otaReady:true})
assert.doesNotMatch(read(),/蓝牙固件|设备信息/)
switchTo('device')
assert.doesNotMatch(read(),/端口状态/)
assert.match(read(),/设备信息/)
assert.match(read(),/升级蓝牙固件/)
assert.match(read(),/ESP32-C3/)
page.setData({upgrading:true,progress:45})
assert.match(read(),/45%/)
assert.doesNotMatch(read(),/升级蓝牙固件|断开连接/)
switchTo('monitor')
assert.match(read(),/端口状态/)
assert.doesNotMatch(read(),/正在传输固件|断开连接/)
switchTo('device')
assert.match(read(),/正在传输固件/)
page.data.reading.rx=page.data.release.version
page.setData({upgrading:false,otaReady:false})
assert.match(read(),/已是最新版本/)
page.stop()
assert.equal(page.data.tab,'monitor')
page.setData({reading:null,stage:'choose',devices:[{name:'Solis-ABCD',id:'x',rssi:-59}]})
assert.match(read(),/Solis-ABCD/)
assert.match(read(),/-59 dBm/)
console.log('PASS WXML and WXSS compilation, permissions, monitor/device tabs, OTA and discovery views')

const theme=require(path.join(root,config.themeLocation))
assert.equal(config.darkmode,true)
for (const mode of ['light','dark']) {
  const value=key=>theme[mode][config.window[key].slice(1)]
  assert.equal(value('navigationBarTextStyle'),mode==='dark'?'white':'black')
  assert.equal(value('navigationBarBackgroundColor'),value('backgroundColor'))
  assert.match(value('backgroundColor'),/^#[\da-f]{6}$/i)
}
assert.match(styles,/prefers-color-scheme\s*:\s*dark/)
console.log('PASS dark mode window configuration and WXSS media query')
