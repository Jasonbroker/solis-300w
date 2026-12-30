'use strict';

// The download and release links work even when the API is unavailable.
async function showStableVersion() {
  try {
    const response = await fetch('https://api.github.com/repos/tokenpartyhub/solis-300w/releases/latest', {cache: 'no-cache'});
    if (!response.ok) return;
    const release = await response.json();
    if (release.draft || release.prerelease || !/^v\d+\.\d+\.\d+$/.test(release.tag_name)) return;
    if (!release.assets.some(file => file.name === 'APP.BIN' && file.state === 'uploaded')) return;
    document.getElementById('release-version').textContent = 'Solis ' + release.tag_name + ' 正式版';
  } catch {
    // Keep the version-independent label if offline or rate limited.
  }
}
showStableVersion();

const screenImage = document.querySelector('#screen img');
const themes = document.querySelector('#themes');
for (const [label, key, swatch] of [
  ['月白', 'day', '#e7dfd0'], ['日光', '', '#cb633c'],
  ['杏粉', 'apricot', '#efb79d'], ['麦芽', 'wheat', '#efcc88'],
  ['深灰', 'graphite', '#424243'], ['深棕', 'walnut', '#72533c'],
  ['炭橙', 'carbon', '#ed8b3b'], ['砂岩', 'dune', '#9c896e']
]) {
  const button = document.createElement('button');
  button.textContent = label;
  button.style.setProperty('--swatch', swatch);
  button.setAttribute('aria-pressed', String(!key));
  button.addEventListener('click', () => {
    screenImage.src = key ? 'screens/home-' + key + '.png' : 'home.png';
    screenImage.alt = label + '主题的充电监控首页';
    themes.querySelector('[aria-pressed=true]').setAttribute('aria-pressed', 'false');
    button.setAttribute('aria-pressed', 'true');
  });
  themes.append(button);
}

const nav = document.querySelector('nav');
for (const title of document.querySelectorAll('article h2, article h3')) {
  title.id = title.textContent.trim();
}
const headings = [...document.querySelectorAll('article h2')];
const links = headings.map(heading => {
  const link = document.createElement('a');
  link.textContent = heading.textContent;
  link.href = '#' + heading.id;
  nav.insertBefore(link, nav.lastElementChild);
  return link;
});

let selected;
function markChapter() {
  const offset = parseFloat(getComputedStyle(headings[0]).scrollMarginTop) + 4;
  const bottom = window.scrollY + innerHeight >= document.documentElement.scrollHeight - 3;
  const current = bottom ? links.length - 1 :
    headings.reduce((i, el, n) => el.getBoundingClientRect().top <= offset ? n : i, -1);
  if (current === selected) return;
  links[selected]?.removeAttribute('aria-current');
  selected = current;
  const link = links[current];
  if (!link) return;
  link.setAttribute('aria-current', 'location');
  if (nav.scrollWidth > nav.clientWidth)
    nav.scrollLeft = link.offsetLeft - (nav.clientWidth - link.offsetWidth) / 2;
}
addEventListener('scroll', markChapter, {passive:true});
addEventListener('resize', markChapter);
addEventListener('load', markChapter);
markChapter();

const dialog = document.querySelector('dialog');
const picture = dialog.querySelector('img');
for (const img of document.querySelectorAll('article img, .module img')) {
  const open = () => {
    picture.src = img.src;
    picture.alt = img.alt;
    dialog.querySelector('span').textContent = img.alt;
    dialog.showModal();
  };
  img.tabIndex = 0;
  img.setAttribute('role', 'button');
  img.setAttribute('aria-label', '放大查看 · ' + img.alt);
  img.addEventListener('click', open);
  img.addEventListener('keydown', e => {
    if (e.key === 'Enter' || e.key === ' ') {
      e.preventDefault();
      open();
    }
  });
}
dialog.addEventListener('click', e => {
  if (e.target === dialog || e.target === picture) dialog.close();
});

for (const button of document.querySelectorAll('[data-copy]')) {
  const value = document.getElementById(button.dataset.copy);
  let timer;
  button.hidden = false;
  button.addEventListener('click', async () => {
    clearTimeout(timer);
    try {
      await navigator.clipboard.writeText(value.textContent);
      button.textContent = '已复制';
    } catch {
      const range = document.createRange();
      range.selectNodeContents(value);
      const selection = window.getSelection();
      selection.removeAllRanges();
      selection.addRange(range);
      button.textContent = '请手动复制';
    }
    timer = setTimeout(() => { button.textContent = '复制'; }, 2400);
  });
}
