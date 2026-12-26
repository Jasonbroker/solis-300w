const defaults=[100,100,0,0,90,90]
const fields=[
  ['输入功率','W',1,1,100],['输出功率','W',1,1,100],
  ['输入 IBUS','A',20,4,100],['输出 IBUS','A',20,4,140],
  ['充电 IBAT','A',10,1,90],['放电 IBAT','A',10,1,90]
]
const switches=['UFCS','SCP-L','SCP-H','PPS','PD','小电流模式']
function format(i,v){
  const scale=fields[i][2]
  return (v/scale).toFixed(scale===1?0:scale===10?1:2)
}
function form(values){
  return {limits:fields.map((f,i)=>({name:f[0],unit:f[1],value:format(i,values[i])})),
    autoBus:!values[2],toggles:switches.map((name,i)=>({name,on:!!(values[6]&(1<<i))}))}
}
function parse(limits,auto){
  return limits.map(({value},i)=>{
    if(auto && (i===2 || i===3))return 0
    const [name,unit,scale,min,max]=fields[i]
    const n=Number(value)*scale
    if(!/^\d+(\.\d{1,2})?$/.test(value) || n<min || n>max || Math.abs(n-Math.round(n))>1e-6)
      throw Error(name+' 范围 '+format(i,min)+'–'+format(i,max)+' '+unit+'，步进 '+format(i,1)+' '+unit)
    return Math.round(n)
  })
}
function changes(old,next){
  const lines=[]
  next.slice(0,6).forEach((v,i)=>{
    const label=n=>n?format(i,n)+' '+fields[i][1]:'自动'
    if(v!==old[i])lines.push(fields[i][0]+'　'+label(old[i])+' → '+label(v))
  })
  switches.forEach((name,i)=>{
    if((old[6]^next[6])&(1<<i))lines.push(name+'　'+(next[6]&(1<<i)?'关闭 → 开启':'开启 → 关闭'))
  })
  return lines.join('\n')
}
const methods={
  portTap(e){
    const port=Number(e.currentTarget.dataset.index)
    if(port>2 || this.data.upgrading || this.data.sending)return
    this.setData({tab:'settings'})
    this.readPort(port)
    if(wx.pageScrollTo)wx.pageScrollTo({scrollTop:0,duration:0})
  },
  refreshPort(){this.readPort(this.data.port)},
  async readPort(port){
    if(this.data.sending || this.data.upgrading)return
    this.setData({port,sending:true,controlNote:'正在读取 USB'+(port+1)+'…',limits:null,code:'',dirty:false,canEdit:false})
    if(this.data.stage==='demo'){
      if(!this.examples)this.examples=[[45,65,0,0,90,90,31],[65,100,60,80,60,90,25],[...defaults,0]]
      this.showPort({values:this.examples[port],bound:true},'仅演示，不写入设备')
      return
    }
    const ble=this.ble,client=ble && ble.control
    if(!client || !ble.supportsControl){
      this.setData({sending:false,controlNote:'请升级主板至 Beta 8 +100，并使用 CH582F v14 或 ESP32-C3 v16 及以上版本。旧版仍可实时监测。'})
      return
    }
    try{
      const state=await client.read(port)
      if(client===ble.control)this.showPort(state,'')
    }catch(e){if(client===ble.control)this.controlError(e)}
  },
  showPort(state,note){
    this.saved=state.values
    const demo=this.data.stage==='demo'
    const editable=demo || (state.bound && !!this.ble.control.seed())
    this.setData({...form(state.values),bound:state.bound,canEdit:editable,dirty:false,code:'',sending:false,
      controlNote:note || (!state.bound?'绑定后可修改端口参数':editable?'':'已绑定其他手机，请在机身「高级 → 手机控制」解除绑定')})
  },
  controlError(e){
    this.setData({limits:null,sending:false,dirty:false,code:'',controlNote:e.message || '请重新读取端口'})
  },
  async pairPhone(){
    if(this.data.sending || this.data.bound || !this.ble || !this.ble.control)return
    const client=this.ble.control
    this.setData({sending:true,controlNote:'正在请求绑定…'})
    try{
      await client.pair(this.data.port,code=>this.setData({code,controlNote:'30 秒内在机身「设置 → 高级 → 手机控制 → 管理绑定」核对配对码并确认'}))
      if(client!==this.ble.control)return
      this.setData({sending:false})
      this.refreshPort()
    }catch(e){if(client===this.ble.control)this.controlError(e)}
  },
  editField(e){
    const i=Number(e.currentTarget.dataset.i)
    const limits=this.data.limits.slice()
    limits[i]={...limits[i],value:String(e.detail.value)}
    this.setData({limits,dirty:true,controlNote:''})
  },
  preset(e){this.editField({...e,detail:{value:e.currentTarget.dataset.w}})},
  setAuto(){
    const limits=this.data.limits.slice()
    if(this.data.autoBus && !Number(limits[2].value)){
      limits[2]={...limits[2],value:'5.00'}
      limits[3]={...limits[3],value:'7.00'}
    }
    this.setData({limits,autoBus:!this.data.autoBus,dirty:true,controlNote:''})
  },
  resetLimits(){this.confirmPort([...defaults,this.saved[6]])},
  saveLimits(){
    try{this.confirmPort([...parse(this.data.limits,this.data.autoBus),this.saved[6]])}
    catch(e){wx.showModal({title:'检查参数',content:e.message,showCancel:false})}
  },
  togglePort(e){
    if(this.data.dirty)return wx.showToast({title:'请先保存或重读限额',icon:'none'})
    const i=Number(e.currentTarget.dataset.i)
    const values=this.saved.slice()
    values[6]^=1<<i
    if(i===4 && !(values[6]&16))values[6]&=~8
    if(i===3 && !(values[6]&16))return wx.showToast({title:'请先开启 PD',icon:'none'})
    this.confirmPort(values)
  },
  confirmPort(values){
    const {port,sending,canEdit,stage}=this.data
    if(sending || !canEdit)return
    const old=this.saved
    const summary=changes(old,values)
    if(!summary){this.setData({dirty:false});return wx.showToast({title:'参数没有变化',icon:'none'})}
    const client=this.ble && this.ble.control
    wx.showModal({title:'USB'+(port+1)+(stage==='demo'?' 模拟设置':' 确认写入？'),
      content:summary+'\n更改可能中断当前充放电。',confirmText:stage==='demo'?'模拟':'写入',
      success:async r=>{
        if(!r.confirm || this.saved!==old || this.data.port!==port || this.data.stage!==stage || this.data.sending)return
        if(stage==='demo'){
          this.examples[port]=values
          this.showPort({values,bound:true},'演示已更新，未写入设备')
          return
        }
        if(!client || client!==this.ble.control)return
        this.setData({sending:true,controlNote:'正在核对并写入…'})
        try{
          const state=await client.write(port,old,values)
          if(client===this.ble.control){
            this.showPort(state,'已写入，机身回读一致')
            wx.showToast({title:'回读一致'})
          }
        }catch(e){if(client===this.ble.control)this.controlError(e)}
      }})
  }
}
module.exports={methods,parse,form,changes}
