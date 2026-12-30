// Exercise the file:// delivery with real button clicks/taps and a deterministic
// playback clock. Playwright and the browser come from the caller's environment.
'use strict';
const assert = require('node:assert/strict');
const path = require('node:path');
const {pathToFileURL} = require('node:url');
const pw = require(process.env.PLAYWRIGHT_PATH || 'playwright');
const file = process.argv[2] || path.join(__dirname, '../../build/allowance/index.html');
const browserName = process.env.BROWSER || 'chromium';
const launch = {headless:true, timeout:20000};
if (process.env.BROWSER_PATH) launch.executablePath = process.env.BROWSER_PATH;

async function exercise(browser, mobile) {
    const page = await browser.newPage({
        viewport:mobile ? {width:390,height:844} : {width:1360,height:900},
        offline:browserName!=='webkit', hasTouch:mobile, colorScheme:mobile ? 'dark' : 'light'
    });
    const errors = [], requests = [];
    page.setDefaultTimeout(5000);
    page.on('pageerror', error => errors.push(error.message));
    page.on('console', msg => { if (msg.type() === 'error') errors.push(msg.text()); });
    page.on('request', req => requests.push(req.url()));
    // WebKit's offline emulation blocks even the initial file:// navigation.
    // Block external requests throughout, then switch it offline after opening.
    await page.route(/^https?:/i, route => route.abort());
    const initial = new Date('2026-01-01T00:00:00Z');
    await page.clock.install({time:initial});
    await page.clock.pauseAt(new Date(initial.getTime() + 1000));
    await page.goto(pathToFileURL(path.resolve(file)).href);
    if (browserName==='webkit') await page.context().setOffline(true);
    const get = selector => page.locator(selector);
    const act = selector => mobile ? get(selector).tap() : get(selector).click();
    const key = id => act('#buttons button[data-cmd="' + id + '"]');
    const screen = () => get('#screen-text').textContent();
    const time = () => get('#clock').textContent();
    const set = (group, value) => act('#' + group + ' [data-value="' + value + '"]');
    assert.deepEqual(errors, []);
    assert(await get('#error').isHidden());
    assert.match(await screen(), /定量补电/);
    assert.equal(await get('#buttons button').count(), 7);
    assert.equal(await get('html').getAttribute('data-theme'), mobile ? 'dark' : 'light');
    const widths = mobile ? [320, 360, 430, 768, 390] : [841, 1024, 1360];
    for (const width of widths) {
        await page.setViewportSize({width,height:mobile?844:900});
        for (const language of ['1','2','0']) {
            await get('#language').selectOption(language);
            const issues = await page.evaluate(() => {
                const problems = [];
                const ids = [...document.querySelectorAll('[id]')].map(el=>el.id);
                if (new Set(ids).size !== ids.length) problems.push('duplicate ids');
                if (document.documentElement.scrollWidth > innerWidth) problems.push('horizontal overflow');
                const canvas = document.querySelector('canvas');
                const box = canvas.getBoundingClientRect();
                if (canvas.width!==480 || canvas.height!==320 || Math.abs(box.width/box.height-1.5)>.02) problems.push('screen ratio');
                const data = canvas.getContext('2d').getImageData(0,0,480,320).data;
                if (new Set(new Uint32Array(data.buffer)).size < 30) problems.push('blank panel');
                for (const button of document.querySelectorAll('button:not(dialog button),.statusbar output')) {
                    const rect=button.getBoundingClientRect();
                    if (rect.width<1 || button.scrollWidth>button.clientWidth+1) problems.push('overflow '+button.outerHTML.slice(0,90));
                    if (button.parentElement.id==='buttons' &&
                        (rect.left<box.left-1 || rect.right>box.right+1 || rect.top<box.top-1 || rect.bottom>box.bottom+1))
                        problems.push('offscreen LVGL key');
                }
                return problems;
            });
            assert.deepEqual(issues, [], width+' / '+language+' '+issues.join(', '));
        }
    }
    for (const [index, wh, duration] of [[0,'1.500','00:18:00'],[1,'2.500','00:30:00'],[2,'4.500','00:30:00']]) {
        await act('.sample:nth-child(' + (index+1) + ')');
        assert((await screen()).includes(wh + ' Wh'));
        assert.match(await screen(), /本口已输出\n距目标还差/);
        assert.match(await screen(), /已到量 · 请手动断开/);
        assert.match(await screen(), /仍可能供电/);
        assert.equal(await time(), duration);
    }
    await key(24);
    await key(12);
    await key(15);
    await page.keyboard.type('10000');
    assert.match(await screen(), /超出范围/);
    await page.keyboard.press('Enter');
    assert.match(await screen(), /超出范围/);
    await page.keyboard.press('Backspace');
    await page.keyboard.press('Enter');
    assert.match(await screen(), /1000 mAh/);
    await key(15);
    await key(20);
    for (const digit of [1,0,0,0]) await key(digit);
    await key(21);
    await set('voltage',5000);
    await act('#seek');
    assert.match(await screen(), /USB3  \/  1.000 Wh/);
    assert.match(await screen(), /200.0 mAh/);
    await act('#reset');
    await key(11);
    await key(22);
    await page.clock.fastForward(9000); // 60x, 9 minutes at 1 A
    await act('#pause');
    assert.equal(await time(), '00:09:00');
    assert.match(await screen(), /150.0 mAh/);
    assert.equal(await get('#interrupt [value="4"]').isDisabled(),true);
    assert.equal(await get('.sample').first().isDisabled(),true);
    await get('#language').selectOption('2');
    await act('#theme');
    const held = await screen();
    assert.match(held, /USB2  \/  300 mAh/);
    assert.match(held, /Measuring/);
    await page.clock.fastForward(10000);
    assert.equal(await screen(), held);
    await set('voltage',9000);
    await act('#seek');
    assert.match(await screen(), /2.099 Wh/);
    assert.equal(await time(),'00:18:00');
    await act('#pause');
    await key(14);
    await set('current',2000);
    await set('speed',300);
    await act('#pause');
    await page.clock.fastForward(500);
    await key(23);
    assert.match(await screen(), /Measurement cancelled/);
    const frozen=await screen();
    await page.clock.fastForward(3000);
    assert.equal(await screen(),frozen);
    await key(24);
    await key(12);
    for (const [reason, text] of [['2','Disconnected'], ['3','Direction changed'], ['5','Sample timeout'],
                                   ['6','No output detected'], ['1','Invalid sample'], ['4','Path changed'], ['mppt','Path changed']]) {
        await key(22);
        await page.clock.fastForward(100);
        await get('#interrupt').selectOption(reason);
        assert((await screen()).includes('Interrupted · '+text), 'Missed event '+reason);
        await key(24);
    }
    await key(22);
    await act('#reset');
    assert.match(await screen(), /Start measuring/);
    assert.equal(await time(),'00:00:00');
    assert.equal(await get('#buttons [data-cmd="10"]').getAttribute('aria-pressed'),'true');
    await act('.answer summary');
    assert(await get('.answer p').isVisible());
    await act('#licenses');
    assert(await get('dialog').isVisible());
    assert.match(await get('dialog pre').textContent(),/LVGL v8.3.10/);
    await act('#dismiss');
    assert(await get('dialog').isHidden());
    assert.deepEqual(errors, []);
    assert.deepEqual(requests.filter(url=>!url.startsWith('file:') && !url.startsWith('data:')), []);
    console.log(browserName, browser.version(), mobile?'touch':'desktop', widths.join('/'), 'offline interaction OK');
    await page.close();
}
(async () => {
    const browser = await pw[browserName].launch(launch);
    try {
        await exercise(browser, false);
        await exercise(browser, true);
    } finally {
        await browser.close();
    }
})().catch(error => {console.error(error);process.exitCode=1;});
