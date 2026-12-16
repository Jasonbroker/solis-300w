// The firmware UI runs locally. The WebAssembly module has no host imports.
(() => {
  const el = id => document.getElementById(id);
  const canvas = el('lvgl'), ctx = canvas.getContext('2d', {alpha:false});
  const buttons = Array.from(el('themes').children);
  const scene = el('scene'), mode = el('mode'), status = el('status'), hint = el('hint');
  const fallback = hint.textContent;
  let module, api, image, running = false, pointer = null;
  let prev = 0, animation, onScreen = true, toastUntil = 0;

  function announce(message) {
    if (status.textContent !== message) status.textContent = message;
  }
  function toast(message) {
    announce(message);
    toastUntil = performance.now() + 3200;
  }
  function updateControls() {
    const home = api.home(), id = api.theme(-1);
    if (!buttons[id].matches('[aria-pressed=true]')) {
      buttons[id].disabled = false;
      buttons[id].click();
    }
    for (const b of buttons) if (b.disabled === Boolean(home)) b.disabled = !home;
    if (performance.now() < toastUntil) return;
    const log = api.log_view();
    if (log === 2) return announce('拖动读数 · 点右上角收起');
    if (log === 3) return announce('上下滚动查看明细 · 点一行定位到曲线');
    if (log === 1 && !api.recording()) return announce('横轴为记录时长 · 拖动查看读数 · 点顶部四角图标放大');
    announce(api.recording() ? '录制中 · 1 分钟约等于 1 秒' :
      home ? 'LVGL 交互演示 · 模拟数据' : '点左上角返回 · 可拖动列表');
  }
  function reset() {
    pointer = null;
    const chosen = buttons.findIndex(b => b.matches('[aria-pressed=true]'));
    api = new WebAssembly.Instance(module).exports;
    api._initialize();
    api.start();
    api.theme(chosen);
    scene.selectedIndex = 0;
    image = null;
    draw(0);
    updateControls();
  }
  function draw(dt) {
    const offset = api.frame(dt);
    if (!offset) return;
    if (!image || image.data.buffer !== api.memory.buffer) {
      image = new ImageData(new Uint8ClampedArray(api.memory.buffer, offset, 480*320*4),480,320);
    }
    ctx.putImageData(image,0,0);
    canvas.style.filter = 'brightness(' + (0.55 + api.brightness()/150) + ')';
  }
  function tick(now) {
    if (now - prev >= 16) {
      try {
        draw(Math.min(60,Math.round(now - prev)));
        prev = now;
        const event = api.event();
        if (event === 1) {
          reset();
          toast('已模拟升级重启，未连接设备');
        } else if (event === 2) toast('已模拟 BQ 复位');
        else if (event === 3) toast('已写入模拟数据，重置后清除');
        updateControls();
      } catch (err) {
        console.error(err);
        switchMode(false);
        announce('已切换到图文导航，可重新进入演示');
        api = null;
        return;
      }
    }
    animation = requestAnimationFrame(tick);
  }
  function schedule() {
    cancelAnimationFrame(animation);
    if (running && onScreen && !document.hidden) {
      prev = performance.now();
      animation = requestAnimationFrame(tick);
    }
  }
  function switchMode(enabled) {
    running = enabled;
    canvas.hidden = !enabled;
    el('screen').hidden = enabled;
    el('scenes').hidden = !enabled;
    mode.textContent = enabled ? '切到图文导航' : '进入交互演示';
    hint.textContent = enabled ?
      '点屏幕进入详情，拖动列表或滑块，点左上角返回。演示不会连接设备，录制时间加速 60 倍。BQ 解锁直接点 OK。' : fallback;
    if (!enabled) {
      for (const b of buttons) b.disabled = false;
      announce('图文导航 · 点屏幕查说明');
    } else {
      if (!api) reset();
      if (api.home()) api.theme(buttons.findIndex(b => b.matches('[aria-pressed=true]')));
      updateControls();
    }
    schedule();
  }
  function position(e) {
    const box = canvas.getBoundingClientRect();
    const scale = (d,n) => Math.max(0,Math.min(n-1,Math.floor(d*n)));
    return [scale((e.clientX-box.left)/box.width,480),scale((e.clientY-box.top)/box.height,320)];
  }
  function release() {
    if (pointer === null) return;
    api.pointer(...pointer.xy,0);
    pointer = null;
  }
  canvas.addEventListener('pointerdown', e => {
    if (pointer !== null || e.button !== 0) return;
    canvas.setPointerCapture(e.pointerId);
    pointer = {id:e.pointerId,xy:position(e)};
    api.pointer(...pointer.xy,1);
  });
  canvas.addEventListener('pointermove', e => {
    if (pointer?.id !== e.pointerId) return;
    pointer.xy = position(e);
    api.pointer(...pointer.xy,1);
  });
  for (const event of ['pointerup','pointercancel','lostpointercapture']) {
    canvas.addEventListener(event,e => { if (pointer?.id === e.pointerId) release(); });
  }
  canvas.addEventListener('wheel', e => {
    if (pointer || e.ctrlKey || !e.deltaY) return;
    const dy = e.deltaY * (e.deltaMode ? 20 : 1);
    if (api.wheel(...position(e),Math.round(Math.min(90,Math.max(-90,dy))))) e.preventDefault();
  },{passive:false});
  canvas.addEventListener('keydown', e => {
    if (e.key === 'Escape' && !pointer && !api.home()) {
      const x = api.log_view() === 2 ? 456 : 25;
      api.pointer(x,22,1);
      api.pointer(x,22,0);
    }
  });
  window.addEventListener('blur',release);
  document.addEventListener('visibilitychange',schedule);
  if ('IntersectionObserver' in window) {
    new IntersectionObserver(([entry]) => {
      onScreen = entry.isIntersecting;
      schedule();
    }).observe(canvas);
  }
  scene.addEventListener('change', () => api.load(scene.selectedIndex));
  buttons.forEach((b,i) => b.addEventListener('click',() => {
    if (running && api.home()) api.theme(i);
  }));
  el('reset').addEventListener('click',() => {
    reset();
    toast('演示已重置');
  });
  mode.addEventListener('click',() => switchMode(!running));
  async function init() {
    const res = await fetch('solis.wasm?v=log1');
    if (!res.ok) throw new Error('LVGL ' + res.status);
    module = await WebAssembly.compile(await res.arrayBuffer());
    reset();
    mode.hidden = false;
    switchMode(true);
    if (new URLSearchParams(location.search).get('view') === 'log') {
      api.pointer(320,65,1);
      api.pointer(320,65,0);
      draw(40);
      updateControls();
    }
  }
  if (ctx && 'WebAssembly' in window) init().catch(err => {
    console.warn(err);
    mode.hidden = true;
    switchMode(false);
  });
})();
