const assert=require('node:assert/strict')
const fs=require('node:fs')
const path=require('node:path')
const crypto=require('node:crypto')
const {transfer,status,release}=require('../miniprogram/ota')
const C3=require('../miniprogram/c3')
const Monitor=require('../miniprogram/ble')
const image=Buffer.from(require('../miniprogram/c3-image'),'base64')
const pub=fs.readFileSync(path.join(__dirname,'../../firmware/esp32c3/main/ota_public.h'),'utf8')
const publicKey=crypto.createPublicKey({format:'der',type:'spki',key:Buffer.concat([
  Buffer.from('302a300506032b6570032100','hex'),Buffer.from(pub.match(/0x../g).map(Number))])})
assert.equal(image.length,release.size)
assert.equal(image.toString('ascii',0,8),'SC3OTA01')
assert.equal(image.readUInt32LE(8),release.version)
assert.equal(image.readUInt32LE(12),image.length-112)
assert(crypto.verify(null,image.subarray(0,48),publicKey,image.subarray(48,112)))
assert.deepEqual(crypto.createHash('sha256').update(image.subarray(112)).digest(),image.subarray(16,48))
assert.equal(image.toString('ascii',192,200),'solis_c3')
const version=release.version-1
async function replay(limit) {
  let offset=0,started=false,missed=false,complete=false,previous=0
  const io={
    limit,
    async read(){return {version,armed:true,offset,state:complete?2:started?1:0}},
    async write(buffer,fast){
      assert(buffer.byteLength<=limit)
      const p=Buffer.from(buffer),pos=p.readUInt32LE()
      if (pos===0xfffffffe){
        assert.equal(fast,false)
        assert.equal(offset,image.length)
        complete=true
        return
      }
      assert(fast)
      started=true
      if (!missed && pos>1000){missed=true;return}
      if (offset!==pos)return
      assert.deepEqual(p.subarray(4),image.subarray(pos,pos+p.length-4))
      offset+=p.length-4
    }
  }
  await transfer(io,version,image,n=>{assert(n>=previous);previous=n})
  assert(complete && missed && previous===100)
}
async function main(){
  for (const limit of [20,97,244]) await replay(limit)
  await assert.rejects(transfer({read:()=>({version,armed:false})},version,image),/窗口/)
  await assert.rejects(transfer({read:()=>({version:release.version})},version,image),/版本/)
  await assert.rejects(transfer({},version,image.subarray(1)),/不完整/)
  assert.throws(()=>status(new ArrayBuffer(16)),/未识别/)
  const ack=new Uint8Array([67,51,1,3,1,1,16,0,version,0,0,0,0,0,0,0])
  assert.throws(()=>status(ack.buffer),/签名/)
  const client=new C3({readBLECharacteristicValue(){}},{},true)
  const pending=client.read()
  client.close()
  await assert.rejects(pending,/断开/)
  await assert.rejects(client.write(new ArrayBuffer(20),true),/断开/)
  let view={}
  const m=new Monitor({},patch=>Object.assign(view,patch))
  m.id='test';m.pending={id:'test',type:C3.UUID,version:release.version}
  m.ota=new C3({},{},true)
  m.ota.read=async()=>({version,state:0,armed:true})
  await m.examine(version)
  assert.match(view.otaNote,/回退/)
  assert(view.otaReady)
  m.pending={id:'test',type:C3.UUID,version:release.version}
  m.ota.read=async()=>({version:release.version,state:0,armed:false})
  await m.examine(release.version)
  assert.match(view.otaNote,/升级成功/)
  assert(!view.otaReady)
  console.log('PASS C3 signed package, MTU, dropped writes, interruption, rollback and reconnect')
}
main().catch(e=>{console.error(e);process.exitCode=1})
