// Offline WCC / WCSC smoke test. Run with miniprogram-compiler 0.2.3 installed.
const assert=require('node:assert/strict')
const path=require('node:path')
const compiler=require('miniprogram-compiler')
const root=path.resolve(__dirname,'../miniprogram')
global.window={}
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
page.stop()
assert.match(read(),/搜索设备/)
page.example()
page.data.reading.pack=null
page.data.stage='live'
assert.match(read(),/未收到保护板数据/)
assert.doesNotMatch(read(),/38110|电芯 04|演示数据/)
page.setData({reading:null,stage:'choose',devices:[{name:'Solis-ABCD',id:'x',rssi:-59}]})
assert.match(read(),/Solis-ABCD/)
assert.match(read(),/-59 dBm/)
console.log('PASS WXML and WXSS compilation, permissions, empty, demo, no battery and discovery views')
