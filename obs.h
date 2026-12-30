// Page animée pour OBS (source « Navigateur ») : Glass la copie dans obs/glass-obs.html et écrit la chanson à côté, dans state.js (voir updateObs).
#pragma once
static const char kObsPage[] = R"OBS(<!doctype html><meta charset="utf-8"><title>Glass for OBS</title>
<style>
:root { --acc: #1ed760; --ink: #fff; --ink2: #fff }
* { box-sizing: border-box; margin: 0 }
html, body { height: 100%; background: transparent; overflow: hidden }
body { font-family: "Segoe UI Variable Display", "Segoe UI", Inter, -apple-system, "Hiragino Sans", "Yu Gothic UI", sans-serif; color: #fff;
  display: flex; flex-direction: column; justify-content: flex-end; gap: 2.4vw; padding: 3vw; transition: opacity .4s }
body.off { opacity: 0; transition: opacity .6s 1.5s }  /* entre deux chansons, rien ne clignote */
#card { position: relative; display: flex; align-items: center; gap: 2vw; width: fit-content; min-width: 44vw; max-width: 100%; padding: 1.6vw 3vw 1.6vw 1.6vw;
  border-radius: 2.6vw; overflow: hidden; background: rgba(14, 14, 20, .78); box-shadow: inset 0 0 0 .12vw rgba(255, 255, 255, .12) }
#bg { position: absolute; inset: -30%; background: center / cover; filter: blur(3vw) saturate(1.5) brightness(.42); opacity: .9 }
#cover { position: relative; flex: none; width: 13vw; height: 13vw; border-radius: 1.6vw; background: rgba(255, 255, 255, .08) center / cover; box-shadow: 0 .5vw 1.6vw rgba(0, 0, 0, .45) }
#txt { position: relative; flex: 1; min-width: 0 }
#title, #artist { white-space: nowrap; overflow: hidden; text-overflow: ellipsis; line-height: 1.3 }
#title { font-size: 3.7vw; font-weight: 700 }
#artist { font-size: 2.5vw; opacity: .72 }
#bar { height: .5vw; margin-top: 1.3vw; border-radius: 1vw; background: rgba(255, 255, 255, .18); overflow: hidden }
#fill { height: 100%; border-radius: inherit; background: var(--acc); transform-origin: left; transform: scaleX(0) }
#lyr { text-shadow: 0 .2vw .5vw rgba(0, 0, 0, .75), 0 0 2.2vw rgba(0, 0, 0, .55) }
#line { font-size: 6vw; font-weight: 800; line-height: 1.22; color: var(--ink) }
#next { font-size: 3vw; font-weight: 600; line-height: 1.35; margin-top: .8vw; color: var(--ink2); opacity: .62 }
.m1 #lyr, .m2 #card { display: none }
.in { animation: in .45s cubic-bezier(.2, .8, .2, 1) }
@keyframes in { from { opacity: 0; transform: translateY(2vw) } }
.w { display: inline-block; white-space: pre }
.l { display: inline-block; opacity: .45; transition: opacity .16s }
.on { opacity: 1 }
/* machine à écrire */
.s1 .l { opacity: .1; transition: none } .s1 .on { opacity: 1 }
.s1 .now { box-shadow: .4vw 0 var(--acc) }
/* vague */
.s2 .l { animation: wave 1.26s ease-in-out infinite; animation-delay: calc(var(--i) * -.07s) }
@keyframes wave { 50% { transform: translateY(-.16em) } }
/* glitch : décalages dans frame() */
.s3 .split { text-shadow: .4vw 0 rgba(255, 40, 90, .65), -.4vw 0 rgba(40, 220, 255, .65), 0 .2vw .5vw rgba(0, 0, 0, .75) }
/* néon */
.s4 .on { text-shadow: 0 0 .5vw var(--acc), 0 0 1.4vw var(--acc), 0 0 3.4vw var(--acc); animation: pulse .8s ease-in-out infinite alternate }
@keyframes pulse { to { filter: brightness(1.25) drop-shadow(0 0 .8vw var(--acc)) } }
/* montée */
.s5 .l { opacity: .18; transform: translateY(.34em); transition: opacity .25s, transform .3s cubic-bezier(.2, .9, .3, 1.3) } .s5 .on { opacity: 1; transform: none }
</style>
<body class="off">
<div id="lyr"><div id="line"></div><div id="next"></div></div>
<div id="card"><div id="bg"></div><div id="cover"></div><div id="txt"><div id="title"></div><div id="artist"></div><div id="bar"><div id="fill"></div></div></div></div>
<script>
const $ = id => document.getElementById(id), url = u => u ? 'url("' + u.replace(/["\\\n]/g, encodeURIComponent) + '")' : 'none';
let s = null, song = '', cur = -2, letters = [], lit = -1, jitter = 0;
const pop = el => { el.classList.remove('in'); void el.offsetWidth; el.classList.add('in'); };
// Glass réécrit state.js à chaque changement : la page le relit, puis avance toute seule entre deux
window.glass = n => {
  if (n.title === undefined) { if (s) s.playing = false; return; }  // pause, ou Glass fermé
  const id = n.title + '\n' + n.artist + '\n' + n.image;
  if (id !== song) {
    song = id;
    $('title').textContent = n.title; $('artist').textContent = n.artist;
    $('cover').style.backgroundImage = $('bg').style.backgroundImage = url(n.image);
    pop($('card'));
  }
  s = n; cur = -2;
  const v = document.documentElement.style;
  v.setProperty('--acc', n.acc); v.setProperty('--ink', n.ink); v.setProperty('--ink2', n.ink2);
  document.body.className = 's' + n.style + ' m' + n.mode + (document.body.classList.contains('off') ? ' off' : '');
};
const write = text => {  // une lettre par élément ; mots entiers pour les écritures liées (arabe, hindi, thaï...)
  const el = $('line'), whole = /[\u0590-\u0eff]/.test(text);
  el.textContent = ''; letters = []; lit = -1;
  text.split(/(\s+)/).forEach(part => {
    if (!part) return;
    if (/^\s+$/.test(part)) { el.append(' '); return; }
    const w = document.createElement('span'); w.className = 'w';
    for (const c of whole ? [part] : part) { const l = document.createElement('span'); l.className = 'l'; l.textContent = c; l.style.setProperty('--i', letters.length); letters.push(l); w.append(l); }
    el.append(w);
  });
};
const frame = () => {
  requestAnimationFrame(frame);
  if (!s) return;
  const p = s.playing ? (Date.now() - s.start) * s.rate : s.pos, end = s.dur > 0 && p > s.dur + 4000;
  document.body.classList.toggle('off', !s.playing || end);
  if (!s.playing || end) return;
  $('fill').style.transform = 'scaleX(' + (s.dur > 0 ? Math.min(1, Math.max(0, p / s.dur)) : 0) + ')';
  if (s.mode === 1) return;
  const L = s.lines, q = p + s.off + 120;
  let i = -1;
  while (i + 1 < L.length && L[i + 1][0] <= q) i++;
  const len = i < 0 ? 1 : Math.min(8000, Math.max(1, i + 1 < L.length ? L[i + 1][0] - L[i][0] : 4000));
  if (i === L.length - 1 && i >= 0 && q - L[i][0] > 8000) i = L.length;  // paroles finies
  if (i !== cur) {
    const moved = cur !== -2;
    cur = i;
    const text = k => k >= 0 && k < L.length ? L[k][1].trim() || '♪' : '';
    write(text(i)); $('next').textContent = text(i + 1);
    if (moved) pop($('line'));
  }
  if (i < 0 || i >= L.length) return;
  const n = Math.round(Math.min(1, (q - L[i][0]) / len) * letters.length);
  if (n !== lit) { lit = n; letters.forEach((l, k) => { l.classList.toggle('on', k < n); l.classList.toggle('now', k === n - 1 && n < letters.length); }); }
  if (s.style === 3 && Date.now() - jitter > 83) {
    jitter = Date.now();
    $('line').classList.toggle('split', Math.random() > .82);
    letters.forEach(l => { l.style.transform = Math.random() > .94 ? 'translateX(' + (Math.random() - .5) * .5 + 'em)' : ''; });
  } else if (s.style !== 3) $('line').classList.remove('split');
};
const poll = () => {
  const e = document.createElement('script');
  e.src = 'state.js?' + Date.now();
  e.onload = e.onerror = () => { e.remove(); setTimeout(poll, 400); };
  document.head.append(e);
};
poll(); frame();
</script>
)OBS";
