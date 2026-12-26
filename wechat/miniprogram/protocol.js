// All integers are big endian. Notifications always fit the default BLE MTU.
const SERVICE = '50153041-CDF7-4591-A245-F83A32F89212'
const STREAM = '50153042-CDF7-4591-A245-F83A32F89212'
const CLOCK = '50153044-CDF7-4591-A245-F83A32F89212'
function localTime(sequence,date=new Date()) {
  const y=date.getFullYear()
  if (!(y>=2026 && y<=2099)) return null
  const b=new Uint8Array([83,84,1,sequence,y-2000,date.getMonth()+1,date.getDate(),
    date.getHours(),date.getMinutes(),date.getSeconds(),0,0])
  new DataView(b.buffer).setUint16(10,crc(b,10))
  return b.buffer
}
const protocols = ['','QC2','QC3','QC3+','FCP','SCP','PD FIX','PD PPS','PE 1.1','PE 2.0','','','','SFCP','AFC','UFCS']
function crc(bytes, n) {
  let c = 0
  for (let i = 0; i < n; i++) {
    c ^= bytes[i] << 8
    for (let b = 0; b < 8; b++) c = ((c << 1) ^ (c & 0x8000 ? 0x1021 : 0)) & 65535
  }
  return c
}
function decode(bytes) {
  if (bytes.length !== 80 || bytes[0] !== 83 || bytes[1] !== 80 || bytes[2] !== 1 || !(bytes[4] & 1)) return null
  const d = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength)
  const u = i => d.getUint16(i)
  if (u(78) !== crc(bytes,78)) return null
  const flags = bytes[4]
  const ports = []
  for (let i = 0; i < 4; i++) {
    const j = 8 + 7*i
    const dir = bytes[j] >> 4
    const valid = !!(bytes[5] & (1<<i))
    if (valid && dir > 2) return null
    const protocol = i === 3 ? (flags & 2 ? '内置电池' : '外接') :
      i === 2 && flags & 16 ? 'MPPT' : i === 2 && flags & 12 ? 'DC' : protocols[bytes[j]&15]
    ports.push({name:i===3?'XT30':'USB'+(i+1),valid,dir,protocol,
      mv:u(j+1),ma:u(j+3),cw:u(j+5)})
  }
  const brand = bytes[38]
  let pack = null
  if (brand) {
    const count = bytes[42], soc = bytes[43]
    if (![1,2,3].includes(brand) || (bytes[36]===1 && brand!==1) || count < 2 || count > 6 || soc > 100) return null
    const cells = []
    for (let i = 0; i < count; i++) cells.push(u(58+2*i))
    const mv = u(44)
    if (!mv || cells.some(x => !x || x > 5500) || Math.abs(cells.reduce((a,b)=>a+b,0)-mv)>300) return null
    pack = {wired:bytes[36]===1,brand:['','BQ40Z80','蚂蚁','锂安'][brand],number:bytes[39]*65536+u(40),cells,soc,mv,
      ma:d.getInt32(46),left:d.getUint32(50),full:u(54)*10,temp:u(56)}
    if (brand===2) {
      const state=bytes[71]
      pack.ant={soh:bytes[70],charge:state&3,discharge:(state>>2)&3,balance:state>>4,
        mos:d.getInt8(72),balancer:d.getInt8(73)}
    }
    if (brand===3 && !pack.wired) {
      pack.mos=u(70)
      pack.t2=u(72)
      if (bytes[37]&128) {
        pack.status=bytes[37]
        if (flags&32) pack.balancing=true
      }
    }
  }
  return {seq:bytes[3],fw:u(6),rx:d.getUint32(74),control:!!(flags&128),clock:!!(flags&64),internal:!!(flags&2),dc:flags&4?'输出':flags&8?'输入':'关闭',
    mppt:flags&16?'开启':'关闭',ports,pack}
}
function assembler() {
  let body, seq, next = 0, start, last, at
  return (buffer, now=Date.now()) => {
    const p = new Uint8Array(buffer)
    if (p.length !== 20 || p[0] !== 83 || p[1] !== 1 || p[3] > 4) return null
    if (p[3] === 0) {
      body = new Uint8Array(80)
      seq = p[2]; start = now; next = 0
    }
    if (!body || p[2] !== seq || p[3] !== next || now-start > 1500) {
      body = null
      return null
    }
    body.set(p.subarray(4),16*next++)
    if (next !== 5) return null
    const data = decode(body)
    body = null
    if (!data || data.seq !== seq || (seq === last && now-at < 30000)) return null
    last = seq; at = now
    return data
  }
}
module.exports = {SERVICE,STREAM,CLOCK,localTime,assembler,decode,crc}
