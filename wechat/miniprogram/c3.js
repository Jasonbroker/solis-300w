const {UUID,release,status,transfer} = require('./ota')
const OtaClient=require('./ota-client')
class C3 extends OtaClient {
  async upgrade(version,progress) {
    await this.negotiate()
    const image = new Uint8Array(this.api.base64ToArrayBuffer(require('./c3-image')))
    await transfer(this,version,image,progress)
  }
}
C3.status=status
C3.UUID=UUID
C3.release=release
module.exports=C3
