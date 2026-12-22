const assert=require('node:assert/strict')
const fs=require('node:fs')
const {SERVICE,STREAM,assembler}=require('../miniprogram/protocol')
const {display,demo}=require('../miniprogram/view')
const Monitor=require('../miniprogram/ble')
const bytes=fs.readFileSync(process.argv[2])
assert.equal(bytes.length,300)
const frames=Array.from({length:15},(_,i)=>new Uint8Array(bytes.subarray(20*i,20*i+20)).buffer)
const parse=assembler()
const feed=(i,fn=parse)=>frames.slice(i,i+5).map(p=>fn(p)).pop()
const first=feed(0)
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
