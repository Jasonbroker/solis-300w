'use strict';

// Keep shared links deterministic without storing a language preference.
(() => {
  const url = new URL(location.href);
  const preferred = url.searchParams.get('lang');
  const english = preferred === 'en' || (preferred !== 'zh' && !/^zh\b/i.test(navigator.language));
  if (english) {
    document.documentElement.lang = 'en';
    document.querySelectorAll('[data-en]').forEach(el => { el.textContent = el.dataset.en; });
    const attributes = {aria:'aria-label', url:'href', label:'data-title', alt:'alt', src:'src'};
    for (const [key, attr] of Object.entries(attributes)) {
      document.querySelectorAll('[data-' + key + ']').forEach(el => el.setAttribute(attr, el.dataset[key]));
    }
    document.querySelectorAll('[data-portal]').forEach(el => {
      const destination = new URL(el.href);
      destination.searchParams.set('lang', 'en');
      el.href = destination.href;
    });
    document.querySelector('meta[name="description"]').content =
      'Trace power through the PD300W Super Charger. Try the Solis dashboard, explore the AI desk prototype and find hardware and firmware guides.';
  }

  const toggle = document.getElementById('language');
  const next = english ? 'zh' : 'en';
  toggle.lang = toggle.hreflang = next;
  toggle.textContent = english ? '中文' : 'EN';
  toggle.setAttribute('aria-label', english ? '中文 · 切换到中文' : 'EN · Switch to English');
  function updateLink() {
    const target = new URL(location.href);
    target.searchParams.set('lang', next);
    toggle.href = target.href;
  }
  updateLink();
  window.addEventListener('hashchange', updateLink);
  toggle.hidden = false;
})();
