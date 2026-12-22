'use strict';

const frame = document.querySelector('#frame');
const image = frame.querySelector('img');
const locator = document.querySelector('#locator');
const caption = document.querySelector('#caption');
const views = document.querySelector('#views');
const buttons = [...views.querySelectorAll('button')];
const rows = [...document.querySelectorAll('#pins tbody tr')];

// Crop rectangles in the 1800 × 2040 annotated photograph, counterclockwise from the bottom edge.
const crops = [
  [0, 0, 1800, 2040, '实物顶视 · 左下白点旁为 1 脚'],
  [305, 1195, 1190, 539, '底边 1–12 · 从左向右'],
  [1130, 450, 670, 980, '右边 13–24 · 从下向上'],
  [305, 158, 1190, 536, '顶边 25–36 · 从右向左'],
  [0, 450, 670, 980, '左边 37–48 · 从上向下'],
  [325, 1165, 770, 558, '6 · PH1　底排从左数第 6 脚，绿色圆圈处']
];

function show(view, pin) {
  const [x, y, width, height, label] = crops[view];
  frame.classList.add('cropped');
  frame.classList.toggle("vertical", view === 2 || view === 4);
  frame.style.aspectRatio = width + ' / ' + height;
  image.style.width = (1800 / width * 100) + '%';
  image.style.left = (-x / width * 100) + '%';
  image.style.top = (-y / height * 100) + '%';
  buttons.forEach((button, i) => button.setAttribute('aria-pressed', String(i === view)));
  locator.hidden = !pin;
  caption.textContent = label;
  if (!pin) return;

  // First and last pad centers on each edge, in pin order.
  const [x1, y1, x2, y2] = [
    [630, 1348, 1174, 1350], [1315, 1208, 1311, 673],
    [1167, 535, 637, 531], [497, 673, 494, 1203]
  ][view - 1];
  const t = ((pin - 1) % 12) / 11;
  locator.style.left = ((x1 + (x2 - x1) * t - x) / width * 100) + '%';
  locator.style.top = ((y1 + (y2 - y1) * t - y) / height * 100) + '%';
  locator.style.width = (42 / width * 100) + '%';
  const cells = rows[pin - 1].cells;
  caption.textContent = pin + ' · ' + cells[1].textContent + '　' + cells[2].textContent;
}

function locate() {
  const match = /^#pin-(\d+)$/.exec(location.hash);
  if (!match) return;
  const pin = Number(match[1]);
  if (pin < 1 || pin > rows.length) return;
  if (pin === 6) show(5);
  else show(Math.ceil(pin / 12), pin);
  document.querySelector('#photo').scrollIntoView();
}

for (const row of rows) {
  const link = document.createElement('a');
  link.textContent = row.cells[0].textContent;
  link.href = '#pin-' + link.textContent;
  link.setAttribute('aria-label', '定位第 ' + link.textContent + ' 脚 ' + row.cells[1].textContent);
  row.cells[0].replaceChildren(link);
}
buttons.forEach((button, i) => button.addEventListener('click', () => {
  if (location.hash.startsWith('#pin-')) history.replaceState(null, '', location.pathname + location.search);
  show(i);
}));
document.addEventListener('click', event => {
  const link = event.target.closest('a[href^="#pin-"]');
  if (link && link.hash === location.hash) locate();
});
window.addEventListener('hashchange', locate);
views.hidden = false;
show(5);
locate();

const query = document.querySelector('#query');
const normalize = text => text.normalize('NFKC').toLowerCase().replace(/\s+/g, '');
function filterPins() {
  const term = normalize(query.value);
  const number = /^0*(\d+)(脚)?$/.exec(term);
  let count = 0;
  for (const row of rows) {
    row.hidden = number ? Number(row.cells[0].textContent) !== Number(number[1]) :
      !normalize(row.cells[1].textContent + ' ' + row.cells[2].textContent).includes(term);
    if (!row.hidden) count++;
  }
  document.querySelector('#count').textContent = count ? count + ' 个引脚' : '没有匹配项';
}
query.addEventListener('input', filterPins);
document.querySelector('#clear').addEventListener('click', () => {
  query.value = '';
  filterPins();
  query.focus();
});
document.querySelector('#filter').hidden = false;
filterPins();
