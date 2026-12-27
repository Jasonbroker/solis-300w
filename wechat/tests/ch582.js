const assert=require('node:assert/strict')
const crypto=require('node:crypto')
const CH=require('../miniprogram/ch582')
const C3=require('../miniprogram/c3')
const Monitor=require('../miniprogram/ble')
const {SERVICE,STREAM}=require('../miniprogram/protocol')
const images=require('../miniprogram/ch582-images').map(s=>Buffer.from(s,'base64'))
const version=CH.release.version-1
function report(active,armed=true){
  const v=Buffer.alloc(20)
  v.write('SR');v[2]=1;v[5]=Number(armed);v[6]=active
  v.writeUInt32LE(version,8)
  v.writeUInt32LE(CH.release.profile,16)
  return Uint8Array.from(v).buffer
}
async function test(active,limit){
  const image=images[1-active]
  assert(image.subarray(8,16).every(x=>!x))
  assert(image.subarray(32,96).equals(crypto.createHash('sha512').update(image.subarray(160)).digest()))
  let state=0,offset=0,lost=false,delay=false,progress=-1
  const io={
    limit,
    async read(){
      const result={version,active,state:delay?5:state,offset,armed:true}
      delay=false
      return result
    },
    async write(buf,fast){
      const p=Buffer.from(buf),pos=p.readUInt32LE(0)
      assert(p.length<=Math.min(limit,68))
      if(pos===0xfffffffe){
        assert.equal(offset,image.length)
        assert(!fast)
        state=2
        return
      }
      if(!lost && pos>=320){lost=true;return}
      if(pos!==offset)return
      assert(fast)
      const next=offset+p.length-4
      assert(next<=(pos<160?160:pos+128-(pos-160)%128))
      assert.deepEqual(image.subarray(offset,next),p.subarray(4))
      offset=next;state=1
      if(offset===160)delay=true
    }
  }
  await CH.transfer(io,version,active,image,n=>{assert(n>=progress);progress=n})
  assert(lost && progress===100)
  await assert.rejects(CH.transfer(io,version,active,images[active],()=>{}),/备用区/)
  for(const bad of [{armed:false},{version:version+1},{active:1-active}]){
    await assert.rejects(CH.transfer({read:async()=>({state:0,active,armed:true,version,...bad})},version,active,image),/窗口|核对/)
  }
}
async function discover(){
  const deviceId='unit'
  let view={}
  const api={
    stopBluetoothDevicesDiscovery(){},closeBLEConnection(){},
    createBLEConnection({success}){success()},
    getBLEDeviceServices({success}){success({services:[{uuid:SERVICE}]})},
    getBLEDeviceCharacteristics({success}){success({characteristics:[
      {uuid:STREAM,properties:{notify:true}},
      {uuid:CH.UUID.toLowerCase(),properties:{read:true,write:true,writeNoResponse:true}}
    ]})},
    notifyBLECharacteristicValueChange({success}){success()},
    readBLECharacteristicValue({characteristicId}){
      assert.equal(characteristicId,CH.UUID.toLowerCase())
      m.value({deviceId,serviceId:SERVICE,characteristicId:C3.UUID,value:new ArrayBuffer(16)})
      m.value({deviceId,serviceId:SERVICE,characteristicId,value:report(1)})
    }
  }
  const m=new Monitor(api,p=>Object.assign(view,p))
  m.peers=new Map([[deviceId,{name:'unit'}]])
  m.connect(deviceId)
  await m.examine(version)
  assert.equal(view.moduleName,'CH582')
  assert.equal(view.otaSlot,'B')
  assert(view.checked && view.otaReady && view.hasOta)
  m.end()
  assert(!view.hasOta && !view.otaSlot && !view.otaReady)
}
async function main(){
  for(const active of [0,1])for(const limit of [20,47,244])await test(active,limit)
  assert.throws(()=>CH.status(new ArrayBuffer(16)),/未识别/)
  const v=report(1)
  new Uint8Array(v)[16]^=1
  assert.throws(()=>CH.status(v),/不匹配|匹配/)
  new Uint8Array(v).set([3,4],3)
  assert.throws(()=>CH.status(v),/校验/)
  await discover()
  console.log('PASS CH582 discovery, profiles, both slot packages, MTU, interrupted writes and page acknowledgements')
}
main().catch(e=>{console.error(e);process.exitCode=1})
