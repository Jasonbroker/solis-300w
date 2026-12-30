// The screen is scaled from the same 480 × 320 coordinates as the LVGL tour.
(() => {
  const scene = document.querySelector('#scene');
  const hint = document.querySelector('#hint');
  const targets = document.querySelector('#targets');
  const settings = ['meter-settings', '设置', 422, 156, 51, 64];
  const normal = [
    ['meter-live-pack', '电池与电芯', 8, 6, 194, 213],
    ['chart-timed', '充放电曲线', 208, 6, 264, 103],
    ['use-live', '实时流向', 211, 109, 80, 41],
    ['bus-ports', '端口流水', 291, 109, 80, 41],
    ['meter-set-clock', '设置时间', 371, 109, 101, 41],
    ['temperature', '温度与风扇', 207, 156, 209, 64],
    settings, ['port1', 'USB1', 8, 225, 116, 89], ['port2', 'USB2', 124, 225, 116, 89],
    ['port3', 'USB3 和 DC', 240, 225, 116, 89], ['temperature', 'XT30', 356, 225, 116, 89]
  ];
  const halted = [['meter-reason', '查看停充原因和建议', 208, 109, 264, 42], settings];
  const tour = view => 'feature/?view=' + view;
  function show(view) {
    const tripped = view === 'meter-trip';
    scene.href = hint.href = tour(view);
    hint.textContent = tripped ? '点红色提示 →' : '点屏幕体验 →';
    targets.replaceChildren();
    for (const [id, label, x, y, w, h] of tripped ? halted : normal) {
      const a = document.createElement('a');
      a.href = tour(view === 'meter-light' && id === 'use-live' ? 'use-live-light' : id);
      a.title = label;
      a.setAttribute('aria-label', '体验' + label);
      a.style.left = x / 4.8 + '%';
      a.style.top = y / 3.2 + '%';
      a.style.width = w / 4.8 + '%';
      a.style.height = h / 3.2 + '%';
      targets.appendChild(a);
    }
  }
  // showcase.js switches the corresponding image as well as aria-pressed.
  const switches = document.querySelectorAll('.styles button');
  switches.forEach(button => button.addEventListener('click', () => show(button.dataset.view)));
  show(document.querySelector('.styles [aria-pressed=true]').dataset.view);

  const search = document.querySelector('#search');
  const status = document.querySelector('#matches');
  const clear = document.querySelector('#clear');
  const normalize = s => s.normalize('NFKC').toLowerCase().replace(/\s+/g, '');
  const entries = [...document.querySelectorAll('#contents details')].map(item => ({
    item, text: normalize(item.textContent + ' ' + item.dataset.keywords)
  }));
  function filter() {
    const query = search.value.trim().split(/\s+/).map(normalize).filter(Boolean);
    let count = 0;
    for (const {item, text} of entries) {
      item.hidden = !query.every(term => text.includes(term));
      if (!item.hidden) count++;
    }
    clear.disabled = !query.length;
    status.hidden = !query.length;
    status.textContent = count ? '找到 ' + count + ' 个主题，点标题查看。' :
      '没有匹配的功能。试试「功率」「保护」或「电池」。';
  }
  function reset() {
    search.value = '';
    filter();
    search.focus();
  }
  function reveal() {
    const item = document.getElementById(location.hash.slice(1));
    if (item && item.tagName === 'DETAILS') {
      search.value = '';
      filter();
      item.open = true;
      item.scrollIntoView({block: 'start'});
    }
  }
  document.querySelector('.finder').hidden = false;
  clear.addEventListener('click', reset);
  search.addEventListener('input', filter);
  search.addEventListener('keydown', e => {
    if (e.key === 'Escape') reset();
  });
  window.addEventListener('hashchange', reveal);
  filter();
  reveal();
})();
