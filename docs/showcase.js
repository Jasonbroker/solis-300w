// Keep existing links to the simulator and manual working at the old root URL.
if (document.querySelector('.product')) {
  const hash = location.hash;
  if (new URLSearchParams(location.search).has('view') ||
      (hash && !['#module', '#top', '#shop', '#qq'].includes(hash))) {
    location.replace('manual.html' + location.search + hash);
  }
}

const styles = document.querySelectorAll('.styles button');
const screens = document.querySelectorAll('.display img');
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

// Links still open the full image when the browser has no dialog support.
if (typeof HTMLDialogElement !== 'undefined') {
  const viewer = document.createElement('dialog');
  viewer.className = 'viewer';
  viewer.setAttribute('aria-label', '图片预览');
  viewer.innerHTML = '<img alt=""><button type="button" aria-label="关闭图片">×</button>';
  document.body.append(viewer);
  viewer.addEventListener('click', () => viewer.close());
  for (const link of document.querySelectorAll('.photo')) {
    link.addEventListener('click', event => {
      if (event.metaKey || event.ctrlKey || event.shiftKey || event.altKey) return;
      event.preventDefault();
      viewer.querySelector('img').src = link.href;
      viewer.querySelector('img').alt = link.querySelector('img').alt;
      viewer.showModal();
    });
  }
}
