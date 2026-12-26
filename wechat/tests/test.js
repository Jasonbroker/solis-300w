const assert=require('node:assert/strict')
const fs=require('node:fs')
const {SERVICE,STREAM,CLOCK,localTime,crc,assembler}=require('../miniprogram/protocol')
const {display,demo}=require('../miniprogram/view')
const Monitor=require('../miniprogram/ble')
const bytes=fs.readFileSync(process.argv[2])
assert.equal(bytes.length,800)
const frames=Array.from({length:40},(_,i)=>new Uint8Array(bytes.subarray(20*i,20*i+20)).buffer)
const parse=assembler()
const feed=(i,fn=parse)=>frames.slice(i,i+5).map(p=>fn(p)).pop()
const first=feed(0)
const stamp=new Uint8Array(localTime(255,new Date(2028,1,29,23,59,59)))
assert.deepEqual(Array.from(stamp.slice(0,10)),[83,84,1,255,28,2,29,23,59,59])
assert.equal(crc(stamp,10),stamp[10]*256+stamp[11])
assert.equal(localTime(0,new Date(NaN)),null)
for (const [ma,expected] of [[40,'空闲'],[50,'空闲'],[51,'活动'],[100,'活动'],[300,'活动'],[301,'输出']]) {
  const card=display({...first,internal:true,ports:first.ports.map((p,i)=>i===3?
    {...p,dir:ma>300?0:2,ma}:p)}).ports[3]
  assert.equal(card.amps,(ma/1000).toFixed(2))
  assert.equal(card.state,expected)
}
assert.equal(first.pack.number,38065)
assert.equal(first.pack.soc,97)
assert.equal(first.pack.mv,15814)
assert.deepEqual(first.pack.cells,[3950,3949,3966,3949])
assert.equal(first.pack.left,9621)
assert.equal(first.pack.full,10000)
assert.equal(first.fw,75)
assert.equal(first.rx,4)
const live=display(first)
assert.equal(live.input,'65.5')
assert.equal(live.output,'42.7')
assert.equal(live.pack.span,17)
assert.equal(live.pack.lian.chem,'三元锂')
assert.equal(live.pack.lian.balance,'关闭')
assert.equal(live.pack.lian.mos,'30.9')
assert.equal(live.pack.lian.t2,'30.6')
assert.equal(live.pack.lian.chargePath,'开启')
const legacy=display({...first,pack:{...first.pack,status:undefined}})
assert.equal(legacy.pack.lian.charge,'—')
assert.equal(legacy.pack.lian.balance,'—')
const flowing=display({...first,pack:{...first.pack,status:0xae,ma:-1250}})
assert.equal(flowing.pack.lian.charge,'关闭')
assert.equal(flowing.pack.lian.chargePath,'开启')
assert.equal(flowing.pack.lian.balance,'待核实')
assert.equal(flowing.pack.lian.watts,'19.77')
assert.equal(live.ports[2].protocol,'')
assert.equal(live.ports[0].protocol,'PD FIX')
assert.equal(feed(0),null)
const missing=display(feed(5))
assert.equal(missing.pack,null)
assert.equal(missing.mppt,'开启')
assert.equal(missing.input,'—')
assert.equal(missing.ports[0].state,'失联')
const bq=feed(10)
assert.equal(bq.pack.brand,'BQ40Z80')
assert.equal(bq.pack.ma,-3780)
for (const [index,expected] of [[15,'均衡中'],[20,'关闭'],[25,'均衡中']]) {
  const p=display(feed(index)).pack.lian
  assert.equal(p.balance,expected)
  assert.deepEqual([p.charge,p.discharge,p.chargePath,p.dischargePath],Array(4).fill('开启'))
}
assert.equal(display({...first,pack:{...first.pack,status:0xaf}}).pack.lian.balance,'待核实')
assert.equal(display({...first,pack:{...first.pack,status:0xbf,balancing:true}}).pack.lian.balance,'待核实')
const ant=display(feed(30)).pack
assert.equal(ant.name,'蚂蚁 12345')
assert.equal(ant.lian,undefined)
assert.deepEqual([ant.volts,ant.amps,ant.span,ant.left,ant.full,ant.cells.length],['20.16','-1.20',8,7200,10000,6])
assert.deepEqual(ant.ant,{activity:'放电中',watts:'24.19',soh:'97%',charge:'关闭',discharge:'开启',
  balance:'自动',mos:'27 °C',balancer:'26 °C'})
const back=display(feed(35)).pack
assert.equal(back.name,'锂安 38065')
assert.ok(back.lian && !back.ant)
assert.equal(demo().pack.span,11)
for (const bad of [[0,2,1,3,4],[0,1,3,4],[0,1,7,3,4],[1,2,3,4]]) {
  const read=assembler()
  for (const i of bad) assert.equal(read(frames[i]),null)
}
const broken=assembler()
for (let i=0;i<5;i++) {
  const p=frames[i].slice(0)
  if(i===1)new Uint8Array(p)[11]^=1
  assert.equal(broken(p),null)
}
const slow=assembler()
frames.slice(0,5).forEach((p,i)=>assert.equal(slow(p,i*500),null))
console.log('PASS PD300 → CH582 → mini program, signed current, cell voltages, missing data, wrap, CRC and lost fragments')

const events={},api={},timers=new Map()
let stopped=0,closed=0,delay
for (const name of ['BluetoothDeviceFound','BLEConnectionStateChange','BluetoothAdapterStateChange','BLECharacteristicValueChange']){
  api['on'+name]=cb=>{events[name]=cb}
  api['off'+name]=cb=>{assert.equal(events[name],cb);delete events[name]}
}
Object.assign(api,{
  getSetting(o){o.success({authSetting:{'scope.bluetooth':true}})},
  openBluetoothAdapter(o){o.success({})},
  closeBluetoothAdapter(){},
  startBluetoothDevicesDiscovery(o){assert.deepEqual(o.services,[SERVICE]);o.success({})},
  stopBluetoothDevicesDiscovery(){stopped++},
  createBLEConnection(o){o.success({})},
  closeBLEConnection(){closed++},
  getBLEDeviceServices(o){o.success({services:[{uuid:SERVICE.toLowerCase()}]})},
  getBLEDeviceCharacteristics(o){o.success({characteristics:[{uuid:STREAM,properties:{notify:true}}]})},
  notifyBLECharacteristicValueChange(o){assert(o.state);o.success({})}
})
global.setTimeout=(cb,ms)=>{timers.set(ms,cb);return ms}
global.clearTimeout=id=>timers.delete(id)
let state={}
const session=new Monitor(api,p=>Object.assign(state,p))
function connect(){
  session.scan()
  events.BluetoothDeviceFound({devices:[{name:'LABMS-38110',deviceId:'X'},
    {localName:'Solis-4F29',deviceId:'A',RSSI:-40},{deviceId:'B',advertisServiceUUIDs:[SERVICE]}]})
  assert.deepEqual(state.devices.map(x=>x.id),['A','B'])
  session.connect('A')
}
function notify(id) {
  frames.slice(0,5).forEach(value=>events.BLECharacteristicValueChange({deviceId:id,serviceId:SERVICE,characteristicId:STREAM,value}))
}
connect();notify('B')
assert.equal(state.stage,'connecting')
notify('A');assert.equal(state.stage,'live');assert.deepEqual(state.snapshot,first)
timers.get(3600)()
assert(!state.snapshot && closed===1)
connect();notify('A')
events.BLEConnectionStateChange({deviceId:'A',connected:false})
assert(!state.snapshot && closed===2)
connect();events.BluetoothAdapterStateChange({available:false})
assert.equal(state.stage,'home')
api.createBLEConnection=o=>{delay=o.success}
connect();session.end();delay({})
assert.equal(state.stage,'home')
api.openBluetoothAdapter=o=>o.fail({errCode:10001})
session.scan();assert.match(state.message,/打开手机蓝牙/)
session.destroy()
assert.equal(timers.size,0);assert.equal(Object.keys(events).length,0);assert.equal(stopped,4)
console.log('PASS mocked WeChat scan, filtering, CCCD, wrong device, expiry, disconnect, cancel and cleanup')

// A complete frame and an advertised writable clock characteristic are both required.
{
  const calls=[]
  const clockApi={...api,openBluetoothAdapter:o=>o.success({}),createBLEConnection:o=>o.success({}),
    getBLEDeviceCharacteristics:o=>o.success({characteristics:[{uuid:STREAM,properties:{notify:true}},
      {uuid:CLOCK,properties:{write:true}}]}),
    writeBLECharacteristicValue(o){calls.push(o);o.complete({errCode:10008})}}
  const m=new Monitor(clockApi,()=>{})
  m.scan()
  events.BluetoothDeviceFound({devices:[{localName:'Solis-4F29',deviceId:'A'}]})
  m.connect('A')
  const frame=Buffer.concat(frames.slice(0,5).map(b=>Buffer.from(b).subarray(4)))
  frame[4]|=64
  frame.writeUInt16BE(crc(frame,78),78)
  const send=()=>frames.slice(0,5).forEach((v,i)=>{
    const data=new Uint8Array(v.slice(0))
    data.set(frame.subarray(i*16,i*16+16),4)
    events.BLECharacteristicValueChange({deviceId:'A',serviceId:SERVICE,characteristicId:STREAM,value:data.buffer})
  })
  send();send()
  assert.equal(calls.length,1)
  assert.equal(calls[0].characteristicId,CLOCK)
  assert.equal(new Uint8Array(calls[0].value)[3],first.seq)
  assert(m.received && m.subscribed)
  m.destroy()
  assert(!timers.size)
}

// Exercise the actual page lifecycle, not just a second call to scan().
let definition, saved, writes=0, attempts=[]
global.Page=p=>{ definition=p }
require('../miniprogram/pages/monitor/index')
function enter(){
  const page={...definition,data:{...definition.data},setData(p){Object.assign(this.data,p)}}
  page.onShow()
  return page
}
global.wx=Object.assign(api,{
  authorize(){assert.fail('unexpected authorization prompt')},
  getPrivacySetting(o){o.success({needAuthorization:false})},
  getStorageSync(k){assert.equal(k,'solis.lastMonitor.v1');return saved},
  setStorageSync(k,id){assert.equal(k,'solis.lastMonitor.v1');saved=id;writes++},
  openBluetoothAdapter(o){o.success({})},
  createBLEConnection(o){attempts.push(o.deviceId);o.success({})}
})
const found=(...ids)=>events.BluetoothDeviceFound({devices:ids.map(deviceId=>({
  deviceId,localName:'Solis-4F29',RSSI:deviceId==='A'?-75:-28
}))})
let page=enter()
assert.equal(page.data.stage,'home')
assert.deepEqual(events,{})
page.example();page.onShow();page.stop()
assert.equal(writes,0)
page.scan();found('A')
page.connect({currentTarget:{dataset:{id:'A'}}})
assert.equal(writes,0)
notify('A')
assert.equal(saved,'A')
assert.equal(page.data.stage,'live')
page.onHide()
assert.equal(page.data.reading,null)
page.onShow();page.onShow()
found('B')
assert.equal(page.data.stage,'search')
found('B','A')
assert.deepEqual(attempts,['A','A'])
assert.equal(page.data.reading,null)
notify('A')
assert.deepEqual(page.data.reading,live)
assert.equal(writes,1)
page.onUnload()
page=enter()
found('B')
timers.get(12000)()
assert.equal(page.data.stage,'choose')
assert.deepEqual(attempts,['A','A'])
page.connect({currentTarget:{dataset:{id:'B'}}})
assert.equal(saved,'A')
page.stop()
notify('B')
assert.equal(saved,'A')
page.scan();found('A','B')
assert.equal(page.data.stage,'search')
page.connect({currentTarget:{dataset:{id:'B'}}})
notify('B')
assert.equal(saved,'B')
page.onHide();page.onShow();page.stop();found('B')
assert.equal(page.data.stage,'home')
page.onUnload()
api.getPrivacySetting=o=>o.success({needAuthorization:true})
page=enter()
assert.equal(page.data.stage,'home')
assert.deepEqual(events,{})
page.onUnload()
api.getStorageSync=()=>{throw Error('unavailable')}
page=enter()
assert.equal(page.data.stage,'home')
page.onUnload()
assert.equal(timers.size,0)
console.log('PASS cold launch, foreground resume, same-name peers, timeout, manual switch, cancellation and storage failure')
