// Drive the actual LVGL input device, including a tap shorter than one refresh.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
const bytes = readFileSync(process.argv[2] || new URL('../../docs/solis.wasm', import.meta.url));
const mod = new WebAssembly.Module(bytes);
assert.deepEqual(WebAssembly.Module.imports(mod), []);
const s = new WebAssembly.Instance(mod).exports;
s._initialize();
s.start();
let address;
function wait(ms=320) {
  for(let i=0;i<ms;i+=20) address=s.frame(20)||address;
}
function tap(x,y) {
  s.pointer(x,y,1);
  s.pointer(x,y,0);
  wait();
}
function back() {
  tap(22,22);
  assert.equal(s.home(),1);
}
function frame() {
  wait();
  return Buffer.from(new Uint8Array(s.memory.buffer,address,480*320*4));
}
for(let id=0;id<8;id++){
  assert.equal(s.theme(id),id);
  const screens=new Set();
  for(const [x,y] of [[48,54],[266,73],[250,180],[452,175],[58,260],[173,260],[300,260],[400,260]]){
    tap(x,y);
    assert.equal(s.home(),0);
    screens.add(frame().subarray(0,480*40*4).toString('base64'));
    back();
  }
  assert.equal(screens.size,7); // XT30 and thermal card share one screen.
}
s.theme(1);
for(let n=0;n<4;n++){
  s.load(n);
  wait(600);
  tap(54,52);
  back();
}
s.load(0);
tap(314,75);
const strip=()=>frame().subarray(0,480*43*4);
const header=strip();
assert.equal(s.log_view(),1);
tap(268,20);
const latest=strip();
assert.equal(s.log_view(),2);
assert(!header.equals(latest));
s.pointer(135,146,1);wait(60);
const left=strip();
s.pointer(306,155,1);wait(70);
s.pointer(306,155,0);wait();
assert(!left.equals(latest) && !left.equals(strip()));
tap(456,23);
assert(header.equals(strip()));
tap(424,19);
assert.equal(s.log_view(),3);
assert(!header.equals(strip()));
tap(150,190);
assert.equal(s.log_view(),1);
assert(header.equals(strip()));
tap(268,20);
assert(!latest.equals(strip()));
tap(456,24);
back();
tap(320,60);tap(431,21);
assert.equal(s.wheel(240,178,-60),1);
tap(312,21);tap(400,285);
assert.equal(s.recording(),1);
back();
wait(3500);
tap(330,70);tap(420,20);tap(410,290);
assert.equal(s.recording(),0);
back();
tap(445,184);
const initial=s.brightness();
s.pointer(302,64,1);
for(let x=302;x>=166;x-=8){s.pointer(x,64,1);wait(40);}
s.pointer(166,64,0);wait();
assert.notEqual(s.brightness(),initial);
tap(360,290);
const saved=s.brightness();
back();
tap(445,184);
assert.equal(s.brightness(),saved);
tap(60,120);tap(188,192);
assert.equal(s.theme(-1),4);
tap(64,157);
assert.equal(s.wheel(260,137,88),1);
back();
tap(302,243);tap(420,77);tap(135,218);
tap(420,77);tap(337,218);tap(202,269);
back();
tap(445,184);tap(60,200);tap(410,22);tap(333,274);
tap(220,82);tap(345,73);tap(414,74);tap(336,214);
assert.equal(s.event(),3);
tap(22,22);tap(414,25);tap(337,216);
assert.equal(s.event(),2);
tap(60,245);tap(270,215);tap(330,206);
assert.equal(s.event(),1);
console.log('LVGL WebAssembly demo passed');
