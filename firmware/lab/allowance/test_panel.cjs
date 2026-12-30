// Run the exact binary embedded in the delivery, without a browser or hardware.
'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const file = process.argv[2] || path.join(__dirname, '../../build/allowance/index.html');
const html = fs.readFileSync(file, 'utf8');
const binary = html.match(/<script id="engine" type="application\/wasm">([\w+/=]+)<\/script>/);
assert(binary, 'Embedded Wasm is missing');
const moduleData = new WebAssembly.Module(Buffer.from(binary[1], 'base64'));
assert.deepEqual(WebAssembly.Module.imports(moduleData), []);
const api = new WebAssembly.Instance(moduleData).exports;
api._initialize();
api.init(0, false);
const decoder = new TextDecoder();
function string(p) {
    const memory = new Uint8Array(api.memory.buffer);
    return decoder.decode(memory.subarray(p, memory.indexOf(0, p)));
}
let keys, labels, frameCount = 0;
function draw() {
    const pixels = api.pixels();
    const rgba = new Uint8Array(api.memory.buffer, pixels, 480 * 320 * 4);
    assert.equal(rgba[3], 255);
    assert.equal(rgba.at(-1), 255);
    labels = string(api.text());
    assert.equal(api.clipped(), 0, 'Clipped LVGL label ' + string(api.clipped()));
    keys = new Map();
    for (let i = 0, p; (p = api.button(i)); i++) {
        const [id, x, y, w, h, text, option] = new Uint32Array(api.memory.buffer, p, 7);
        assert(!keys.has(id) && string(text));
        assert(x + w <= 480 && y + h <= 320 && w >= 40 && h >= 40);
        for (const b of keys.values()) {
            assert(x + w <= b.x || y + h <= b.y || x >= b.x + b.w || y >= b.y + b.h, 'Overlapping keys');
        }
        keys.set(id, {x, y, w, h, option});
    }
    frameCount++;
    return JSON.parse(string(api.snapshot()));
}
function press(id) {
    assert(keys.has(id) && api.press(id), 'Missing LVGL key ' + id + '\n' + labels);
    return draw();
}
function type(n) {
    for (const ch of String(n)) press(Number(ch));
}
function fresh() {
    api.reboot();
    const s = draw();
    assert.equal(s.state, 0);
    assert.equal(s.ms, 0);
    assert.equal(s.ma_ms + s.mw_ms, 0);
    assert.equal(keys.get(10).option, 2);
    assert.equal(keys.get(13).option, 2);
    assert(!api.press(23) && !api.interrupt(2, false));
}
function preset(port, target, voltage) {
    fresh();
    press(10 + port);
    press(target === 300 ? 13 : 14);
    assert(!api.load(60001, 1000) && !api.load(5000, 40001));
    assert(api.load(voltage, 1000));
    const start = press(22);
    assert.equal(start.port, port);
    assert.equal(start.ma_ms, 0);
    assert.equal(start.state, 1);
    assert(!api.press(22) && !api.press(10));
    api.advance(target * 18 - 1);
    assert.equal(draw().state, 1);
    assert(labels.includes((target - 0.1).toFixed(1) + ' mAh') && labels.includes('0.1 mAh'));
    api.advance(2);
    const end = draw();
    assert.equal(end.state, 2);
    assert.equal(end.ms, target * 3600);
    assert.equal(end.ma_ms, target * 3600000);
    assert.equal(end.mw_ms, target * voltage * 3600);
    assert(labels.includes((target * voltage / 1e6).toFixed(3) + ' Wh'));
    assert(labels.includes('0.0 mAh'));
    api.advance(1000);
    assert.deepEqual(draw(), end);
}
for (const language of [0, 1, 2]) for (const dark of [false, true]) {
    api.look(language, dark);
    for (const voltage of [5000, 9000]) {
        preset(0, 300, voltage);
        preset(1, 500, voltage);
    }
    fresh();
    press(12);
    press(15);
    type(0);
    assert(!api.press(21));
    type(10000);
    assert(!api.press(21));
    assert.equal(press(18).digits, 1000);
    press(17);
    type(9999);
    assert.equal(press(21).target, 9999);
    press(22);
    assert.equal(press(23).state, 4);
    assert.equal(press(24).target, 9999);
    press(15);
    press(20);
    type(999999);
    assert(!api.press(21));
    press(18);
    assert.equal(press(21).target, 99999);
    assert(api.load(5000, 500));
    press(22);
    api.advance(720000);
    const max = draw();
    assert.equal(max.state, 2);
    assert.equal(max.ms, 143998600);
    assert(labels.includes('99.999 Wh') && labels.includes('19999.8 mAh'));
    for (const reason of [1, 2, 3, 4, 5, 6, 'mppt']) {
        fresh();
        press(12);
        press(22);
        api.advance(700);
        const prior = draw();
        assert(api.interrupt(reason === 'mppt' ? 4 : reason, reason === 'mppt'));
        const after = draw();
        assert.equal(after.state, 3);
        assert.equal(after.reason, reason === 'mppt' ? 4 : reason);
        assert.equal(after.ma_ms, prior.ma_ms);
        assert.equal(after.mw_ms, prior.mw_ms);
        api.advance(900);
        assert.deepEqual(draw(), after);
    }
}
fresh();
press(22);
assert(!api.interrupt(4, true));
api.advance(2700);
assert.equal(draw().ma_ms, 540000000);
api.load(9000, 1000);
api.advance(2700);
const variable = draw();
// One boundary trapezoid averages 5 W and 9 W for 200 ms.
assert.equal(variable.mw_ms, 7560000000 - 400000);
assert.equal(variable.state, 2);
assert(labels.includes('2.099 Wh'));
fresh();
press(15);
press(20);
type(1);
press(21);
api.load(12000, 2000);
press(22);
api.advance(1);
const first = draw();
assert.equal(first.state, 2);
assert.equal(first.ms, 200);
assert.equal(first.mw_ms, 4800000); // Preserve the full final interval.
fresh();
press(22);
api.advance(5);
fresh();
console.log('Embedded LVGL OK. Zero imports,', frameCount,
            'frames, 3 languages, 2 palettes, thresholds, range checks, 7 interruptions, restart.');
