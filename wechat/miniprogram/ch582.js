const OtaClient=require('./ota-client')
const {packet}=require('./ota')
const release=require('./ch582-release')
const errors=['','签名、版本或分区不匹配','擦除备用区失败','写入回读失败','镜像校验失败',
  '升级窗口已关闭，请重新开启手机查看','传输超时','固定引导与应用不匹配','分区状态异常']

function status(buffer) {
  const d=new DataView(buffer)
  if(d.byteLength!==20 || d.getUint8(0)!==83 || d.getUint8(1)!==82 || d.getUint8(2)!==1)
    throw Error('未识别到 CH582 升级服务')
  const state=d.getUint8(3),active=d.getUint8(6)
  if(state===3)throw Error(errors[d.getUint8(4)] || '模块拒绝升级')
  if(active>1 || state>5)throw Error('模块状态异常')
  if(d.getUint32(16,true)!==release.profile)throw Error('当前小程序没有匹配这块 CH582 的签名包')
  return {state,active,rolledBack:!!d.getUint8(7),version:d.getUint32(8,true),offset:d.getUint32(12,true),armed:!!d.getUint8(5)}
}
async function transfer(io,version,active,image,progress) {
  const d=new DataView(image.buffer,image.byteOffset,image.length)
  if(image.length<=160 || image.length>200448+160 || image.length%4 ||
     String.fromCharCode(...image.subarray(0,8))!=='S582RX01' ||
     d.getUint32(16,true)!==[0x3d000,0xc000][active] ||
     d.getUint32(20,true)!==image.length-160 || d.getUint32(24,true)!==release.version)
    throw Error('CH582 升级包与备用区不匹配')
  const info=await io.read()
  if(info.state!==0 || info.version!==version || info.active!==active || version>=release.version)
    throw Error('请重新核对模块版本及分区')
  if(!info.armed)throw Error(errors[5])
  const size=Math.min(Math.max(io.limit||20,20),68)-4
  // The receiver validates the signed header before erasing anything.
  // Wait for each page to be persisted. Never advance on BLE write success alone.
  async function poll(){
    for(let retry=0;retry<40;retry++){
      const r=await io.read()
      if(r.active!==active || r.version!==version)throw Error('模块状态变化，请重新连接')
      if(r.state!==5)return r
      await new Promise(resolve=>setTimeout(resolve,32))
    }
    throw Error('等待模块回读超时')
  }
  let offset=0,stalls=0
  while(offset<image.length){
    const end=offset<160?160:Math.min(image.length,offset+128-(offset-160)%128)
    for(let pos=offset;pos<end;pos+=size)
      await io.write(packet(pos,image.subarray(pos,Math.min(pos+size,end))),true)
    const next=await poll()
    if((next.state!==1 && !(next.state===0 && !offset)) || next.offset<offset || next.offset>end)
      throw Error('CH582 回读位置异常')
    stalls=next.offset===offset?stalls+1:0
    if(stalls>4)throw Error('蓝牙传输停滞，请靠近设备后重试')
    offset=next.offset
    progress(Math.floor(99*offset/image.length))
  }
  await io.write(packet(0xfffffffe),false)
  const result=await poll()
  if(result.state!==2 || result.offset!==image.length)throw Error('未确认试启动，请重新连接核对版本')
  progress(100)
}
class CH582 extends OtaClient {
  async upgrade(version,progress) {
    await this.negotiate()
    const active=this.active
    if(active!==0 && active!==1)throw Error('未核实运行分区')
    const b64=require('./ch582-images')[1-active]
    await transfer(this,version,active,new Uint8Array(this.api.base64ToArrayBuffer(b64)),progress)
  }
}
CH582.UUID='50153046-CDF7-4591-A245-F83A32F89212'
CH582.status=status
CH582.release=release
CH582.transfer=transfer
module.exports=CH582
