// Bridge the Mini Program transport to the optional Bleak hardware test.
const C3 = require('../miniprogram/c3')
const readline = require('node:readline').createInterface({input:process.stdin})
let done
readline.on('line',line=>done(line))
const call = command => new Promise(resolve=>{ done=resolve; console.log(command) })
let percent=-1
const io = new C3({
  getBLEMTU({success}) {success({mtu:Number(process.argv[2])+3})},
  base64ToArrayBuffer(s) {return Uint8Array.from(Buffer.from(s,'base64')).buffer},
  async readBLECharacteristicValue() {
    io.response(Uint8Array.from(Buffer.from(await call('read'),'hex')).buffer)
  },
  async writeBLECharacteristicValue({writeType,value,success}) {
    await call((writeType==='writeNoResponse'?'send ':'write ')+Buffer.from(value).toString('hex'))
    success()
  }
},{},true)
io.upgrade(Number(process.argv[3]),n=>{
  if(Math.floor(n/10)>percent) {percent=Math.floor(n/10);console.error('v'+C3.release.version,n+'%')}
}).then(()=>readline.close(),e=>{console.error(e);process.exit(1)})
