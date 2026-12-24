// The updater has no PD300/BMS write path. It only talks to the C3 attribute.
const UUID = '50153043-CDF7-4591-A245-F83A32F89212'
const release = require('./c3-release')
const reasons = ['','签名或型号不符','版本过旧','固件大小不符','写入失败','文件长度不符',
  '固件校验失败','无法切换分区','升级窗口已关闭，请重新开启手机查看','传输超时']
function status(buffer) {
  const d = new DataView(buffer)
  if (d.byteLength!==16 || d.getUint8(0)!==67 || d.getUint8(1)!==51 || d.getUint8(2)!==1)
    throw Error('未识别到 Solis C3 升级服务')
  if (d.getUint8(3)===3) throw Error(reasons[d.getUint8(4)] || '模块拒绝升级')
  return {state:d.getUint8(3),armed:!!d.getUint8(5),slot:d.getUint8(6),
    version:d.getUint32(8,true),offset:d.getUint32(12,true)}
}
function packet(offset,data) {
  const p = new Uint8Array(4+(data?data.length:0))
  new DataView(p.buffer).setUint32(0,offset,true)
  if (data) p.set(data,4)
  return p.buffer
}
async function transfer(io, current, image, progress) {
  if (image.length!==release.size || new DataView(image.buffer,image.byteOffset).getUint32(8,true)!==release.version)
    throw Error('升级包不完整，请更新小程序')
  const info = await io.read()
  if (info.version!==current || info.version>=release.version) throw Error('请重新核对模块版本')
  if (info.state===4) throw Error('模块正在启动自检，请稍后重试')
  if (!info.armed) throw Error(reasons[8])
  if (info.state!==0) throw Error('模块忙，请重新连接')
  const payload = Math.min(244,Math.max(20,io.limit || 20))-4
  let offset=0, stalls=0
  while (offset<image.length) {
    // Stop at the signed header first, before sending the large body.
    const end = Math.min(image.length, offset===0?112:offset+payload*12)
    for (let pos=offset;pos<end;pos+=payload)
      await io.write(packet(pos,image.subarray(pos,Math.min(pos+payload,end))),true)
    const got = await io.read()
    if (got.state!==1 || got.version!==current || got.offset<offset || got.offset>end)
      throw Error('模块状态变化，请重新连接')
    stalls=got.offset===offset?stalls+1:0
    if (stalls>4) throw Error('蓝牙传输停滞，请靠近设备后重试')
    offset=got.offset
    progress(Math.floor(99*offset/image.length))
  }
  await io.write(packet(0xfffffffe),false)
  const final = await io.read()
  if (final.state!==2 || final.offset!==image.length) throw Error('未确认切换分区，请重新连接核对版本')
  progress(100)
}
module.exports = {UUID,release,status,packet,transfer}
