// Keep existing links to the simulator and manual working at the old root URL.
if (document.querySelector('.product')) {
  const hash = location.hash;
  if (new URLSearchParams(location.search).has('view') ||
      (hash && !document.getElementById(hash.slice(1)))) {
    location.replace('manual.html' + location.search + hash);
  }
}

const inEnglish = document.documentElement.lang === "en";
const styles = document.querySelectorAll('.styles button');
const screens = document.querySelectorAll('.demo .display img');
styles.forEach((button, index) => {
  button.addEventListener('click', () => {
    styles.forEach((item, i) => {
      item.setAttribute('aria-pressed', String(i === index));
      screens[i].hidden = i !== index;
    });
  });
});

for (const button of document.querySelectorAll('[data-copy]')) {
  const value = document.getElementById(button.dataset.copy);
  let timer;
  button.hidden = false;
  button.addEventListener('click', async () => {
    clearTimeout(timer);
    try {
      await navigator.clipboard.writeText(value.textContent);
      button.textContent = inEnglish ? 'Copied' : '已复制';
    } catch {
      const range = document.createRange();
      range.selectNodeContents(value);
      const selection = window.getSelection();
      selection.removeAllRanges();
      selection.addRange(range);
      button.textContent = inEnglish ? 'Copy manually' : '请手动复制';
    }
    timer = setTimeout(() => { button.textContent = inEnglish ? 'Copy' : '复制'; }, 2400);
  });
}

// Links still open the full image when the browser has no dialog support.
if (typeof HTMLDialogElement !== 'undefined') {
  const viewer = document.createElement('dialog');
  viewer.className = 'viewer';
  viewer.setAttribute('aria-label', inEnglish ? 'Photo viewer' : '图片预览');
  viewer.innerHTML = '<img alt=""><button type="button" aria-label="关闭图片">×</button>';
  if (inEnglish) viewer.querySelector('button').setAttribute('aria-label', 'Close photo');
  document.body.append(viewer);
  viewer.addEventListener('click', () => viewer.close());
  for (const link of document.querySelectorAll('.photo')) {
    link.addEventListener('click', event => {
      if (event.metaKey || event.ctrlKey || event.shiftKey || event.altKey) return;
      event.preventDefault();
      viewer.querySelector('img').src = link.querySelector('picture img')?.currentSrc || link.href;
      viewer.querySelector('img').alt = link.querySelector('img').alt;
      viewer.showModal();
    });
  }
}

const chooser = document.querySelector('.phone-switch');
if (chooser) {
  const choices = chooser.querySelectorAll('button');
  for (const choice of choices) {
    choice.addEventListener('click', () => {
      for (const button of choices) {
        const active = choice === button;
        button.setAttribute('aria-pressed', String(active));
        document.getElementById(button.getAttribute('aria-controls')).classList.toggle('selected', active);
      }
    });
  }
  chooser.hidden = false;
}

// Only follow the system's photo selection until the visitor picks a shot.
const gallery = document.querySelector('.gallery');
if (gallery) {
  const shots = [...gallery.querySelectorAll('.photo')];
  const controls = gallery.querySelector('.controls');
  const scheme = matchMedia('(prefers-color-scheme: dark)');
  let current;
  function showShot(index) {
    current = (index + shots.length) % shots.length;
    shots.forEach((shot, i) => { shot.hidden = current !== i; });
    controls.querySelector('b').textContent = '0' + (current + 1) + ' / 0' + shots.length;
    controls.querySelector('span').textContent = shots[current].dataset.title;
  }
  const syncShot = () => showShot(scheme.matches ? 1 : 0);
  syncShot();
  gallery.classList.add('ready');
  controls.hidden = false;
  scheme.addEventListener('change', syncShot);
  function advance(step) {
    scheme.removeEventListener('change', syncShot);
    showShot(current + step);
  }
  controls.querySelectorAll('button').forEach((button, i) => {
    button.addEventListener('click', () => advance(i ? 1 : -1));
  });
  gallery.addEventListener('keydown', event => {
    if (event.key !== 'ArrowLeft' && event.key !== 'ArrowRight') return;
    event.preventDefault();
    advance(event.key === 'ArrowRight' ? 1 : -1);
    if (event.target.matches('.photo')) shots[current].focus({preventScroll:true});
  });
  let start;
  gallery.addEventListener('touchstart', event => {
    start = event.touches.length === 1 ? event.touches[0] : null;
  }, { passive:true });
  gallery.addEventListener('touchend', event => {
    if (!start || event.touches.length) return;
    const end = event.changedTouches[0];
    const dx = end.clientX - start.clientX;
    if (Math.abs(dx) > Math.max(42, Math.abs(end.clientY - start.clientY) * 1.6)) {
      advance(dx < 0 ? 1 : -1);
    }
    start = null;
  });
}
