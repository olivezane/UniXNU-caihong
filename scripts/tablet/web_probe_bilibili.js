// The state of the player's control bar: each part with its place, whether it is visible, and what it draws.
const v = document.querySelector('video'), area = document.querySelector('.bpx-player-video-area') || document.querySelector('.bpx-player-container');
if (area) { const r = area.getBoundingClientRect();
  for (const t of ['mouseenter', 'mousemove']) area.dispatchEvent(new MouseEvent(t, {bubbles: true, clientX: r.x + r.width / 2, clientY: r.y + r.height - 60})); }
await new Promise(d => setTimeout(d, 700));
const parts = [];
for (const e of document.querySelectorAll('.bpx-player-control-wrap [class*="bpx-player-ctrl-"], .bpx-player-control-entity, .bpx-player-progress, .bpx-player-control-mask')) {
  const r = e.getBoundingClientRect(), s = getComputedStyle(e), g = e.querySelector('svg'), p = e.querySelectorAll('svg path').length;
  parts.push([String(e.className).slice(0, 60), [r.x, r.y, r.width, r.height].map(Math.round).join(','), s.display, s.visibility, s.opacity, s.filter, g ? 'svg ' + Math.round(g.getBoundingClientRect().width) + ' paths ' + p : '', (e.innerText || '').slice(0, 20)].join(' | '));
}
const res = performance.getEntriesByType('resource');
return JSON.stringify({ua: navigator.userAgent, touch: navigator.maxTouchPoints, hover: matchMedia('(hover:hover)').matches, coarse: matchMedia('(any-pointer:coarse)').matches,
  container: (document.querySelector('.bpx-player-container') || {}).outerHTML?.slice(0, 700),
  video: v && [v.currentSrc.slice(0, 60), v.videoWidth, v.videoHeight, v.readyState, v.paused, v.currentTime, v.error && v.error.message],
  errors: window.__e.slice(0, 40), empty: res.filter(r => r.responseStatus >= 400).map(r => r.responseStatus + ' ' + r.name.slice(0, 120)).slice(0, 20), parts}, null, 1);
