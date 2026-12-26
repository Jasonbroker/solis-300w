function temperature(raw) {
  return raw>=1800 && raw<=4200?((raw-2731)/10).toFixed(1):'—'
}
function display(data) {
  const b = data.pack
  let input = 0, output = 0, unknown = false
  const ports = data.ports.map((p,i)=>{
    const active = p.valid && (p.dir!==2 || p.ma>50)
    if (i<3 || !data.internal) {
      if (!p.valid || (active && p.dir===2)) unknown = true
      else if (p.dir===1) input += p.cw
      else if (p.dir===0) output += p.cw
    }
    const state = !p.valid?'失联':!active?'空闲':p.dir===2?'活动':p.dir===1?'输入':'输出'
    const show = p.valid && (active || i===3)
    return {name:p.name,protocol:show?p.protocol:'',state,
      tone:!active?'idle':p.dir===1?'in':p.dir===0?'out':'idle',
      volts:show?(p.mv/1000).toFixed(2):'—',amps:show?(p.ma/1000).toFixed(2):'—',
      watts:show?(p.cw/100).toFixed(1):'—'}
  })
  let pack = null
  if (b) {
    const min = Math.min(...b.cells), max = Math.max(...b.cells)
    pack = {name:b.wired?'有线 BQ40Z80':b.brand+' '+('00000'+b.number).slice(-5),soc:b.soc,volts:(b.mv/1000).toFixed(2),
      amps:(b.ma/1000).toFixed(2),temp:temperature(b.temp),
      left:b.left,full:b.full||'—',span:max-min,
      cells:b.cells.map((v,i)=>({id:'0'+(i+1),value:(v/1000).toFixed(3),
        flag:min===max?'':v===max?'最高':v===min?'最低':''}))}
    if (b.brand==='蚂蚁' && b.ant && !b.wired) {
      const a=b.ant
      const mos=v=>v===1?'开启':v===0?'关闭':'—'
      const sensor=v=>v===-128?'—':v+' °C'
      pack.ant={
        soh:a.soh<=100?a.soh+'%':'—',
        watts:(b.mv*Math.abs(b.ma)/1e6).toFixed(2),
        activity:b.ma>0?'充电中':b.ma<0?'放电中':'静置中',
        charge:mos(a.charge),discharge:mos(a.discharge),
        balance:({0:'关闭',2:'充电均衡',3:'过温',4:'自动'})[a.balance] || '—',
        mos:sensor(a.mos),balancer:sensor(a.balancer)
      }
    }
    if (b.brand==='锂安' && !b.wired) {
      const f=b.status, known=!!(f&128)
      const bit=i=>!known?'—':f&(1<<i)?'开启':'关闭'
      pack.lian = {
        chem:known?['磷酸铁锂','三元锂','钛酸锂','钠离子'][(f>>5)&3]:'—',
        watts:(b.mv*Math.abs(b.ma)/1e6).toFixed(2),
        activity:b.ma>0?'充电中':b.ma<0?'放电中':'静置中',
        charge:bit(0),discharge:bit(1),chargePath:bit(2),dischargePath:bit(3),
        balance:!known?'—':b.balancing && !(f&16)?'均衡中':!b.balancing && (f&16)?'关闭':'待核实',
        mos:temperature(b.mos),t2:temperature(b.t2)
      }
    }
  }
  return {ports,pack,input:unknown?'—':(input/100).toFixed(1),output:unknown?'—':(output/100).toFixed(1),
    fw:data.fw,rx:data.rx,dc:data.dc,mppt:data.mppt}
}
// Only selected explicitly by the user. Never used on a real link.
function demo() {
  return display({fw:76,rx:5,dc:'关闭',mppt:'关闭',internal:true,ports:[
    {name:'USB1',dir:0,valid:true,protocol:'PD FIX',mv:20040,ma:2130,cw:4269},
    {name:'USB2',dir:0,valid:true,protocol:'PD PPS',mv:9050,ma:1360,cw:1231},
    {name:'USB3',dir:2,valid:true,protocol:'',mv:0,ma:0,cw:0},
    {name:'XT30',dir:1,valid:true,protocol:'内置电池',mv:15590,ma:3780,cw:5893}
  ],pack:{brand:'锂安',number:38110,cells:[3898,3902,3891,3899],soc:84,mv:15590,
    ma:-3780,temp:3034,mos:3040,t2:3037,status:0xaf,left:8400,full:10000}})
}
module.exports = {display,demo}
