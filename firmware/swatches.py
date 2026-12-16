"""Make a standalone palette picker from the LVGL simulator's homepage frames."""
import base64
import json
from pathlib import Path
from math import dist
from statistics import mean
from fit565 import ROLES as roles, targets, expand, truncate, rounded, nearest, adjusted, oklab, linear

ROOT=Path(__file__).resolve().parent
designs=targets()

def luminance(color):
    return sum(w*linear(v) for w,v in zip((.2126,.7152,.0722),bytes.fromhex(color[1:])))

def palette(key,mode):
    # Use the actual RGB565 framebuffer expansion, including panel compensation.
    values=(ROOT/'preview'/f'{key}-{mode}.rgb565').read_text().splitlines()
    colors=dict(zip(roles,('#'+v for v in values),strict=True))
    def check(bg,fg,minimum):
        a,b=sorted((luminance(colors[bg]),luminance(colors[fg])))
        assert (b+.05)/(a+.05)>=minimum,(key,mode,bg,fg)
    blue,green=(4,3) if mode=='corrected' else (0,0)
    for role,rgb in designs.get(key.upper(),{}).items():
        predicted=expand(nearest(adjusted(rgb,blue,green)))
        assert colors[role]=='#'+bytes(predicted).hex(),(key,mode,role)

    check('PAPER','PANEL',1.12 if key=='clay' else 1.15)
    for fg in ('INK','SUB','GREEN','AMBER','ACCENT'):
        check('PANEL',fg,4.5)
    for fg in ('SUB','GREEN','DANGER'):
        check('INSET',fg,4.5)
    check('ACTION','WHITE',4.5)
    for bg in ('WATER','GOLD','RED'):
        check(bg,'INK',3.0)
    return colors

def swatch(key, name, description):
    def image(page):
        return base64.b64encode((ROOT/'preview'/f'{key}-{page}.png').read_bytes()).decode()
    return dict(key=key,name=name,description=description,
                images=[image(k) for k in (('original','home','warm','ivory','balance_color') if key=='clay' else ('neutral','corrected','balance_color','home'))],
                colors=[palette(key,k) for k in ('neutral','corrected')])

cards=[
    swatch('day','月白','象牙白 · 松绿'),
    swatch('clay','日光','米黄 · 陶土橙'),
    swatch('apricot','杏粉','杏仁白 · 柿子橙'),
    swatch('wheat','麦芽','奶油黄 · 焦糖'),
    swatch('graphite','深灰','石墨灰 · 香槟金'),
    swatch('walnut','深棕','胡桃木 · 蜂蜜金'),
    swatch('carbon','炭橙','炭灰 · 余烬橙'),
    swatch('dune','砂岩','暖灰 · 浅沙金')
]
html='''<!doctype html><html lang="zh-CN"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Solis 3 · 首页配色</title>
<style>
*{box-sizing:border-box}
body{margin:0;color:var(--foreground,inherit);font:14px/1.4 var(--font-sans,system-ui)}
main{max-width:480px;margin:auto}
header,h2{display:flex;align-items:center;justify-content:space-between;gap:8px}
header{margin:0 0 9px}strong{font-size:18px;letter-spacing:.04em;margin-right:12px}
small{font-size:12px;opacity:.75}
img{display:block;width:100%;height:auto;aspect-ratio:3/2;border-radius:9px}
h2{font-size:13px;font-weight:600;margin:14px 0 7px}
.grid{display:grid;grid-template-columns:repeat(4,minmax(0,1fr));gap:9px}
button{cursor:pointer;font:inherit;text-align:left;border:0;padding:0;position:relative;
border-radius:9px;overflow:hidden;box-shadow:inset 0 0 0 1px #8884}
button[aria-pressed=true]{outline:2px solid var(--selected);outline-offset:2px}
button:focus-visible{outline:2px dashed var(--selected);outline-offset:2px}
button[aria-pressed=true] b::after{content:'✓';float:right;font-size:14px}
button b{display:block;padding:8px 10px;font-size:14px;font-weight:550}
.strip{display:flex;height:24px;margin:0 5px 5px;border-radius:5px;overflow:hidden}
.strip i{flex:1}.strip i:first-child{flex:1.45}
nav{display:grid;grid-template-columns:repeat(auto-fit,minmax(56px,1fr));gap:6px;margin:10px 0}
nav button{background:transparent;color:inherit;padding:7px 0;text-align:center;font-size:13px}
nav button[aria-pressed=true]{outline:none;background:#bf714e29;box-shadow:inset 0 0 0 1px #ba7958;font-weight:600}
p{font-size:12px;line-height:1.6;margin:0;opacity:.8}

@media(max-width:400px){.grid{gap:7px}button b{padding:6px 7px;font-size:13px}.strip{height:18px}strong{font-size:16px;margin-right:7px}}
</style>
<main>
<header><div aria-live="polite"><strong></strong><span id="notes"></span></div><small>480 × 320 · RGB565</small></header>
<img width="480" height="320" alt="Solis 3 首页模拟数据">
<nav><button>无补偿</button><button>默认补偿</button><button>校色页</button><button>充电中</button><button hidden></button></nav>
<p aria-live="polite"></p>
<small>配色已针对模块的 RGB565 屏幕调校，电脑预览可能有色差，请以实机为准。</small>
<h2>日间<small>点击色卡切换主题</small></h2><div class="grid"></div>
<h2>夜间</h2><div class="grid"></div>
</main>
<script>
const cards=CARDS,buttons=[],q=s=>document.querySelector(s);
let current=1,mode=1;
const hints=[
 '同一组空闲数据，减蓝和减绿均为 0。可切换到默认补偿对照。',
 '减蓝 4、减绿 3。这里显示发送给屏幕的像素，电脑上看会偏暖。',
 '校色页示意。实机上调节两行数值，观察灰阶和数字，点保存后应用到日光以外的七款主题。',
 '充电数据为模拟值。已开启默认补偿，实际颜色取决于屏幕和背光。'
];
const tabs=[...document.querySelectorAll('nav button')];
tabs.forEach((b,j)=>b.onclick=()=>{mode=j;select(current)});
function select(i){
 current=i;
 const card=cards[i];
 const native=card.key==='clay';
 const labels=native?['原色','微彩','暖米','柔白','校色页']:['无补偿','默认补偿','校色页','充电中'];
  if(mode>=labels.length)mode=1;
 tabs.forEach((b,j)=>{b.hidden=j>=labels.length;b.textContent=labels[j]||''});
 q('strong').textContent=card.name;
 q('#notes').textContent=card.description;
 q('img').src='data:image/png;base64,'+card.images[mode];
 q('img').alt=card.name+' · '+tabs[mode].textContent;
 q('p').textContent=native?'日光使用原生 RGB565，点选校色页中的样卡即可保存。':hints[mode];
 tabs.forEach((b,j)=>b.setAttribute('aria-pressed',String(mode===j)));
 buttons.forEach((b,j)=>{
  const c=cards[j].colors[mode?1:0];
  b.style.background=c.PANEL;
  b.style.color=c.INK;
  b.style.setProperty('--selected',c.ACCENT);
  b.innerHTML='<b>'+cards[j].name+'</b><span class="strip">'+[c.PAPER,c.INSET,c.ACCENT,c.WATER,c.INK].map(col=>'<i style="background:'+col+'"></i>').join('')+'</span>';
  b.setAttribute('aria-pressed',String(i===j));
 });
}
cards.forEach(({name,description},i)=>{
 const b=document.createElement('button');
 b.title=name+' · '+description;
 b.onclick=()=>select(i);
 document.querySelectorAll('.grid')[i<4?0:1].append(b);
 buttons.push(b);
});
select(1);
</script></html>'''
(ROOT/'preview/swatches.html').write_text(html.replace('CARDS',json.dumps(cards,ensure_ascii=False)))

# Compare identical, uncompensated design targets. Each role has equal weight.
measurements=[]
errors=[[],[],[]]
for theme,values in designs.items():
    theme_rows={}
    for role,rgb in values.items():
        samples=[]
        for series,method in zip(errors,(truncate,rounded,nearest)):
            word=method(rgb)
            rendered=expand(word)
            difference=100*dist(oklab(rgb),oklab(rendered))
            series.append(difference)
            samples.append([bytes(rendered).hex(),f'{word:04X}',round(difference,3)])
        assert errors[2][-1]<=min(errors[0][-1],errors[1][-1])
        theme_rows[role]=[bytes(rgb).hex(),samples]
    measurements.append(theme_rows)
stats=[(mean(series),max(series)) for series in errors]
for name,series,summary in zip(('truncate','rounded','fit'),errors,stats):
    print(name,'mean, max',summary,'improved',sum(a>b for a,b in zip(series,errors[-1])))
cards=[c for c in cards if c['key']!='clay']
assert list(designs)==[c['key'].upper() for c in cards]
data=dict(stats=stats,rows=measurements,names=[c['name'] for c in cards])
report=(ROOT/'color-report.html').read_text().replace('REPORT_DATA',json.dumps(data,ensure_ascii=False))
(ROOT/'preview/fit565.html').write_text(report)
