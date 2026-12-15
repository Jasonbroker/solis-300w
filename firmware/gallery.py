from pathlib import Path
import json,base64
root=Path(__file__).resolve().parent
pages=dict(line.split() for line in """home 首页·78%
idle 首页·四路空闲
mixed 首页·两路工作
active 首页·四路工作
full 首页·100%
half 首页·50%
yellow 首页·30%
red 首页·20%
empty 首页·0%
offline 首页·离线
equal 首页·同压
partial 首页·部分读数
balance 首页·均衡
battery 电芯与实时波形
port1 CH1·协议
port2 CH2·协议
dc CH3·输入
output CH3·输出
temperature CH4·温度
chart 电压记录
settings 设置
themes 选择配色
photo RGB565·色卡
balance_color 屏幕校色
neutral 无补偿·空闲
corrected 默认补偿·空闲
power 电源设置
light 背光与指示灯
advanced 高级设置
upgrade 升级确认
bq BQ·电池管理
unlock BQ·解锁
bq2 BQ·过欠压
bq1 BQ·过流
bq3 BQ·过温
bq7 BQ·短路
bq6 BQ·校准
bq8 BQ·均衡
bq0 BQ·电池参数
bq4 BQ·其他设置
bq5 BQ·高级设置""".splitlines())
themes={
 'day':('月白','#f1f2eb'),'clay':('日光','#cb633c'),'apricot':('杏粉','#efb79d'),'wheat':('麦芽','#efcc88'),
 'graphite':('深灰','#424243'),'walnut':('深棕','#72533c'),'carbon':('炭橙','#f19a68'),'dune':('砂岩','#9c896e')
}
images={m+'-'+k:base64.b64encode((root/'preview'/f'{m}-{k}.png').read_bytes()).decode() for m in themes for k in pages}
images['clay-whites']=base64.b64encode((root/'preview/clay-whites.png').read_bytes()).decode()
html='''<!doctype html><html lang="zh"><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>Solis 3 · 充电界面</title>
<style>
body{margin:0;font:14px var(--font-sans,system-ui);color:var(--foreground,inherit)}main{max-width:480px;margin:auto}nav,footer{display:flex;gap:6px;align-items:center;flex-wrap:wrap}
footer button{flex:1}footer.links{margin-top:7px}button,select{font:inherit;border:1px solid var(--border,#c4ccc6);border-radius:8px;color:inherit;background:var(--secondary,transparent);height:35px;padding:0 10px;cursor:pointer}
select{flex:1;min-width:110px}option{color:initial}button[aria-pressed=true]{color:inherit;background:var(--secondary,#a8a09522);border-color:currentColor;font-weight:600}
nav{display:grid;grid-template-columns:repeat(4,1fr)}nav select{grid-column:1/-1}nav button{justify-content:center;padding:0 7px;display:flex;align-items:center;gap:5px}
nav button::before{content:"";background:var(--swatch);width:11px;height:11px;box-shadow:0 0 0 1px #8888;border-radius:50%}
@media(max-width:465px){select{flex-basis:100%}nav button{flex:1;justify-content:center}footer{justify-content:center}footer button{padding:0 5px}}
figure{margin:10px 0;position:relative}img{width:100%;display:block;aspect-ratio:3/2;border-radius:6px}small{display:block;line-height:1.6;opacity:.8;margin:8px 0 0}
.hot{position:absolute;padding:0;background:transparent;border-color:transparent}.hot:hover,.hot:focus-visible{outline:2px solid var(--success,#116442);outline-offset:-3px}
</style>
<main><nav><select id="menu" aria-label="选择页面"></select></nav>
<figure><img id="screenImg" width="480" style="height:auto" alt="Solis 3"></figure>
<footer id="loads"><button data-id="idle">全空闲</button><button data-id="mixed">两路工作</button><button data-id="home">三路工作</button><button data-id="active">四路工作</button></footer>
<footer class="links"><button data-id="home">首页</button><button data-id="battery">电芯</button><button data-id="dc">直流</button><button data-id="chart">曲线</button><button data-id="settings">设置</button><button data-id="bq">BQ</button></footer>
<small>480 × 320 · RGB565 模拟输出。日光使用原生微彩，其他主题默认减蓝 4、减绿 3。校色页仅供查看。</small></main>
<script>
const data=IMAGES, names=NAMES, $=s=>document.querySelector(s), picker=$('#menu'), view=$('figure');
const themes=PALETTES,modes=Object.keys(themes);
for(const [key,[name,color]] of Object.entries(themes)){
 const b=document.createElement('button');b.id=key;b.textContent=name;
 b.style.setProperty('--swatch',color);$('nav').append(b);
}
let mode='clay',page='home';
for(const [id,name] of Object.entries(names))picker.add(new Option(name,id));
function hit(x,y,w,h,id){
 let b=document.createElement('button'); b.className='hot'; b.title=id==='whites'?'卡片白色':names[id]||$('#'+id).textContent; b.setAttribute('aria-label',b.title);
 Object.assign(b.style,{left:x/4.8+'%',top:y/3.2+'%',width:w/4.8+'%',height:h/3.2+'%'});
 b.onclick=()=>modes.includes(id)?show('settings',id):show(id);view.append(b);
}
function show(id,m=mode){
 if(id==='whites' && m!=='clay')id='balance_color';
 page=id; mode=m;picker.value=id==='whites'?'balance_color':id;const img=$('#screenImg');img.src='data:image/png;base64,'+data[m+'-'+id];img.alt=id==='whites'?'卡片白色':names[id];
 for(const b of document.querySelectorAll('button[data-id],nav button'))b.setAttribute('aria-pressed',String(b.id===mode||b.dataset.id===page));
 view.querySelectorAll('button').forEach(b=>b.remove());
 const dashboard=['neutral','corrected','home','idle','mixed','active','full','half','yellow','red','empty','offline','equal','partial','balance'].includes(id);
 $('#loads').style.display=dashboard?'flex':'none';
 $('.links button[data-id="home"]').style.display=dashboard?'none':'block';
 if(dashboard){
 hit(8,6,194,201,'battery');hit(208,6,264,139,'chart');hit(208,151,208,56,'temperature');hit(422,151,50,56,'settings');
 const edges=[8,124,240,356,472];
 ['port1','port2','dc','temperature'].forEach((key,i)=>hit(edges[i],213,edges[i+1]-edges[i],101,key));return;
 }
 if(id==='settings')hit(380,2,92,40,'themes');
 if(id==='themes'){
  hit(0,0,56,44,'settings');hit(60,3,84,41,'photo');hit(376,3,96,41,'balance_color');
  modes.forEach((mode,i)=>hit(8+i%4*118,51+Math.floor(i/4)*132,110,124,mode));return;
 }
 if(id==='photo'){hit(0,0,46,44,'themes');return;}
 if(id==='balance_color'){
  hit(0,0,56,44,'themes');if(m==='clay'){hit(376,3,96,41,'whites');return;}hit(10,265,226,46,'neutral');hit(244,265,226,46,'themes');return;
 }
 if(id==='whites'){hit(0,0,56,44,'balance_color');return;}
 if(id==='chart'){hit(398,150,81,36,'home');return}
 if(id==='unlock'){hit(398,0,82,55,'bq');return}
 if(id==='upgrade'){hit(240,154,240,134,'advanced');return}
 let back=id.startsWith('bq')&&id!=='bq'?'bq':['bq','power','light','advanced'].includes(id)?'settings':'home';
 hit(0,0,65,46,back);
 if(['light','power','advanced'].includes(id))hit(240,275,240,45,back);
 if(id==='dc'||id==='output')hit(244,52,226,50,id==='dc'?'output':'dc');
 if(id==='settings')['power','bq','light','advanced'].forEach((key,i)=>hit(10+i%2*234,54+Math.floor(i/2)*131,226,121,key));
 if(id==='advanced')hit(8,50,282,72,'upgrade');
 if(id==='bq'){hit(391,0,89,36,'unlock');[2,1,3,7,6,8,0,4,5].forEach((n,i)=>hit(6+i%3*158,38+Math.floor(i/3)*86,152,80,'bq'+n))}
}
picker.onchange=()=>show(picker.value);for(const b of document.querySelectorAll('footer button'))b.onclick=()=>show(b.dataset.id);
for(const m of modes)$('#'+m).onclick=()=>show(page,m);show('home');
</script></html>'''
(root/'preview.html').write_text(html.replace('PALETTES',json.dumps(themes,ensure_ascii=False)).replace('IMAGES',json.dumps(images)).replace('NAMES',json.dumps(pages,ensure_ascii=False)))
