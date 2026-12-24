const area = document.querySelector('.bpx-player-video-area'), r0 = area.getBoundingClientRect();
for (const t of ['mouseenter', 'mousemove']) area.dispatchEvent(new MouseEvent(t, {bubbles: true, clientX: r0.x + 300, clientY: r0.y + 300}));
await new Promise(d => setTimeout(d, 700));
const out = {};
for (const q of ['.bpx-player-ctrl-play', '.bpx-player-ctrl-setting', '.bpx-player-ctrl-full']) {
  const g = document.querySelector(q + ' svg'), l = []; if (!g) continue;
  for (let e = g; e && e !== document.body; e = e.parentElement) { const s = getComputedStyle(e), d = getComputedStyle(document.body), t = [];
    for (const k of ['transform','willChange','opacity','filter','backdropFilter','maskImage','clipPath','mixBlendMode','isolation','contain','contentVisibility','backfaceVisibility','perspective','overflow','position','zIndex','animationName','transition','borderRadius']) if (s[k] !== d[k]) t.push(k + ':' + s[k]);
    l.push(e.tagName + '.' + (e.getAttribute('class') || '') + ' ' + t.join('; ')); }
  out[q] = {html: g.outerHTML.slice(0, 1500), chain: l};
}
return JSON.stringify(out, null, 1);
