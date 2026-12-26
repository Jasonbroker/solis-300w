const assert=require('node:assert/strict')
const crypto=require('node:crypto')
const Control=require('../miniprogram/control')
const {form,parse,changes}=require('../miniprogram/settings-page')
const {crc}=require('../miniprogram/protocol')

async function run(){
  const storage={},parts=[]
  let code,pub,head,bad=false,changed=false,writes=0,status=0
  const seed=Uint8Array.from({length:32},(_,i)=>i)
  const api={
    getRandomValues:r=>r.success({randomValues:seed.buffer}),
    setStorageSync:(k,v)=>storage[k]=v,getStorageSync:k=>storage[k],
    writeBLECharacteristicValue(r){
      const v=new Uint8Array(r.value)
      assert.equal(r.writeType,'write')
      assert.equal(v[0],parts.length)
      parts.push(v.slice(1))
      if(parts.length<4)return r.success()
      const req=Buffer.concat(parts.splice(0))
      assert.equal(crc(req,76),0)
      const reply=Buffer.alloc(20)
      reply.set([83,67,req[1],req[2]<<6,100,100,0,0,90,90,31])
      if(req[0]===2){
        const key=req.subarray(10,42)
        assert.equal(code,('00000000'+crypto.createHash('sha512').update(key).digest().readUInt32BE()%100000000).slice(-8))
        pub=crypto.createPublicKey({key:Buffer.concat([Buffer.from('302a300506032b6570032100','hex'),key]),format:'der',type:'spki'})
      }else if(req[0]===3){
        const msg=Buffer.concat([req.slice(0,10),head])
        assert(crypto.verify(null,msg,pub,req.slice(10,74)))
        reply.set(req.subarray(3,10),4)
        if(bad)reply[4]++
        writes++
      }
      reply[3]|=status
      if(changed)reply[5]=74
      if(pub)reply[3]|=32
      reply[11]=9
      head=reply.slice(0,18)
      reply.writeUInt16BE(crc(reply,18),18)
      r.success()
      const corrupt=Uint8Array.from(reply);corrupt[4]++
      client.response(corrupt)
      assert(client.pending)
      client.response(Uint8Array.from(reply))
    }
  }
  const client=new Control(api,{deviceId:'a'},()=>false)
  const old=(await client.read(0)).values
  const next=[45,100,4,140,1,90,31]
  await assert.rejects(client.write(0,old,next),/绑定/)
  await client.pair(0,c=>code=c)
  assert.equal(new Control(api,{deviceId:'b'},()=>false).seed(),null)
  assert.deepEqual((await client.write(0,old,next)).values,next)
  changed=true
  await assert.rejects(client.write(0,old,next),/已变化/)
  assert.equal(writes,1)
  changed=false;bad=true
  await assert.rejects(client.write(0,old,next),/回读/)
  for(const [reason,text] of [[10,/分开设置/],[11,/自动管理 PPS/],[12,/断开该端口/],[13,/UFCS 档位/]]){
    status=reason
    await assert.rejects(client.read(0),text)
  }
  status=0
  assert.deepEqual(parse(form(next).limits,false),next.slice(0,6))
  assert.deepEqual(parse(form(old).limits,true),old.slice(0,6))
  assert.match(changes(old,next),/45 W/)
  for(const [i,v] of [[0,'0'],[1,'101'],[2,'0.22'],[3,'7.05'],[4,'0.01'],[5,'9.1']]){
    const {limits}=form(next)
    limits[i].value=v
    assert.throws(()=>parse(limits,false),/步进/)
  }
  api.writeBLECharacteristicValue=()=>{}
  const read=client.read(2)
  client.close()
  await assert.rejects(read,/断开/)
  console.log('PASS signed pairing and control, independent Ed25519 verification, stale edit, CRC, range and disconnect')
}
run().catch(e=>{console.error(e);process.exitCode=1})
