// SPDX-License-Identifier: GPL-3.0-only
// Checks the browser engine (acid1-engine.js, built by build.sh) without a browser: it must load,
// play the demo pattern at a sane level, follow the keys and knobs, and render the same audio twice.
import fs from 'fs';
import vm from 'vm';
const dir = new URL('.', import.meta.url).pathname;
const g = { WebAssembly, console };
let T = 0;                                       // the engine's clock, set by the test
vm.createContext(g);
vm.runInContext(fs.readFileSync(dir + 'acid1-engine.js', 'utf8'), g);
const bytes = Buffer.from(g.ACID1_WASM_B64, 'base64');
const PN = [33,33,33,45,36,36,40,33,33,45,43,36,40,36,33,33], N = [1,1,1,1,0,1,1,1,1,1,1,0,1,1,1,1];
const A = [1,0,0,1,0,0,1,1,0,1,0,0,1,0,0,1], S = [0,0,0,0,0,1,0,0,0,0,0,0,1,0,0,0];
let fails = 0;
const check = (ok, what) => { console.log((ok ? 'ok   ' : 'FAIL ') + what); if (!ok) fails++; };
async function demo(sr, os) {
  const e = new g.AcidEngine(bytes, sr, os, () => T);
  await e.ready;
  for (let s = 0; s < 16; s++) e.handle({ t: 'step', i: s, f: N[s] | (A[s] << 1) | (S[s] << 2), p: PN[s] });
  T = 0; e.handle({ t: 'btn', l: 10, d: 1 }); T = 10; e.handle({ t: 'btn', l: 10, d: 0 });
  const out = new Float32Array(sr * 4);
  e.render(out);
  return { e, out };
}
const { e, out } = await demo(48000, 4);
let pk = 0, ss = 0;
for (const v of out) { pk = Math.max(pk, Math.abs(v)); ss += v * v; }
const rms = Math.sqrt(ss / out.length);
check(out.every(Number.isFinite), 'every sample is finite');
check(rms > 0.2 && rms < 0.6, `demo level: rms ${rms.toFixed(3)}, peak ${pk.toFixed(3)} (the page scales by 0.25)`);
check(pk < 4, 'peak under 4 before the page volume');
const st = e.status();
check(st.run === 1 && st.pos >= 0 && st.leds.length === 41, `running, step ${st.pos + 1}, 41 lights`);
check(st.f.join() === N.map((n, i) => n | (A[i] << 1) | (S[i] << 2)).join(), 'the pattern reads back');
T = 5000; e.handle({ t: 'enc', r: 3, c: 10 });
check(Math.abs(e.status().k[3] - (0.477 + 10 / 128)) < 1e-4, 'ten slow clicks of cutoff move it 10/128');
T = 6000; e.handle({ t: 'key', k: 0, d: 1 }); T = 6010; e.handle({ t: 'enc', r: 2, c: 2 }); T = 6100; e.handle({ t: 'key', k: 0, d: 0 });
check(e.status().p[0] === 35 && e.status().f[0] === 3, 'hold step 1 and turn tuning: two semitones up, flags kept');
const scr = e.screen();
check(scr && scr.length === 57600 && scr.some(v => v !== 0), 'the screen draws');
T = 6150; e.screen(); T = 6155; check(e.screen() === null, 'and draws nothing new when nothing changed (playing, the live face moves every 27 ms: within one frame)');
T = 6200; e.handle({ t: 'enc', r: 3, c: -1 }); check(e.screen() !== null, 'a cutoff turn: the big readout');
T = 7599; e.screen(); T = 7600; check(e.screen() === null, 'still up 1.4 s later (within one of the face\'s frames)');
T = 7800; check(e.screen() !== null, 'back to the meters after 1.5 s');
// patterns and the MIDI clock, through the page's messages
{
  T = 20000; e.handle({ t: 'btn', l: 10, d: 1 }); T = 20010; e.handle({ t: 'btn', l: 10, d: 0 });   // stop
  e.handle({ t: 'pstep', pi: 5, i: 0, f: 3, p: 40 }); e.handle({ t: 'plen', pi: 5, len: 9 }); e.handle({ t: 'sel', pi: 5 });
  const s = e.status(true);
  check(s.cur === 5 && s.len === 9 && s.f[0] === 3 && s.p[0] === 40 && s.pats.length === 16 && s.pats[5].len === 9, 'patterns: write one, pick it, read every pattern back');
  for (const b of [0xFA, 0xF8]) { T += 5; e.handle({ t: 'midi', b }); }
  const o = new Float32Array(480); e.render(o);
  check(e.status().ext === 1 && e.status().run === 1, 'MIDI START and a tick: it follows the clock');
  T += 2000; e.status();
  check(e.status().ext === 0, 'no ticks for 2 s: back on its own clock');
  e.handle({ t: 'btn', l: 10, d: 1 }); e.handle({ t: 'btn', l: 10, d: 0 }); e.handle({ t: 'btn', l: 10, d: 1 }); e.handle({ t: 'btn', l: 10, d: 0 });
  e.render(new Float32Array(48000)); const mo = e.midiOut() || [];
  check(mo[0] === 0xFA && mo.filter(b => b === 0xF8).length > 40, 'on its own clock: START, then 24 ticks a beat out');
}
const WK = [0, 2, 4, 6, 7];                   // white keys 1-5 (acid1.c's WHITE_KEY)
const tapBtn = (e, l) => { e.handle({ t: 'btn', l, d: 1 }); e.handle({ t: 'btn', l, d: 0 }); };
const fxPage = (e, w) => {                    // FX (0) held, white key w + 1: that effect page
  e.handle({ t: 'btn', l: 0, d: 1 }); e.handle({ t: 'key', k: WK[w], d: 1 }); e.handle({ t: 'key', k: WK[w], d: 0 }); e.handle({ t: 'btn', l: 0, d: 0 });
};
{ // the channel strip: FX (0) opens the drive page first; Select picks the RAT; the knobs there move the strip's
  const { e } = await demo(48000, 2);
  T = 7000; tapBtn(e, 0);
  e.handle({ t: 'enc', r: 0, c: 1 }); T = 7100; e.handle({ t: 'enc', r: 3, c: 8 });
  let s = e.status();
  check(s.page === 1 && s.fsel[0] === 1 && s.fk[2] > 0.5 && Math.abs(s.k[3] - 0.477) < 1e-6, 'FX: the drive page, the RAT on, Drive moved, Cutoff untouched');
  e.handle({ t: 'fxk', i: 0, v: 0.8 });
  const o = new Float32Array(48000 * 2); e.render(o);
  let p2 = 0; for (const v of o) p2 = Math.max(p2, Math.abs(v));
  check(o.every(Number.isFinite) && p2 > 0.3 && p2 <= 3.41, `RAT into a hot BX channel: finite, peak ${p2.toFixed(2)} (limiter at 3.4)`);
  const sc = e.screen();
  check(sc && sc.some(v => v !== 0), 'the strip page draws');
  T = 8000; tapBtn(e, 6);
  check(e.status().page === 0, 'Home (6): back to the 303');
  // FX again opens the page used last; FX on a page moves on: digital, then (FX + key 5) master
  T = 9000; tapBtn(e, 0); tapBtn(e, 0);
  e.handle({ t: 'enc', r: 0, c: 1 }); e.handle({ t: 'fxk', i: 6, v: 0.7 }); e.handle({ t: 'fxk', i: 8, v: 0.2 });
  s = e.status();
  check(s.page === 2 && s.fsel[1] === 1 && s.fk.length === 30 && s.fsel.length === 5, 'FX twice: the drive page again, then digital, the phaser on; 30 effect knobs, 5 choices');
  T = 9100; fxPage(e, 4);
  e.handle({ t: 'enc', r: 0, c: 1 }); e.handle({ t: 'fxk', i: 12, v: 0.8 }); e.handle({ t: 'fxk', i: 13, v: 0.8 });
  s = e.status();
  check(s.page === 3 && s.fsel[2] === 1, 'FX held, white key 5: the master page, the pump on every beat');
  const o2 = new Float32Array(48000 * 2); e.render(o2);
  let p3 = 0; for (const v of o2) p3 = Math.max(p3, Math.abs(v));
  check(o2.every(Number.isFinite) && p3 > 0.1 && p3 <= 3.41, `everything on at once: finite, peak ${p3.toFixed(2)}`);
  // the settings page: GLO (5) tapped; knob 1 (r 3) is Character
  T = 9500; e.handle({ t: 'btn', l: 5, d: 1 }); T = 9550; e.handle({ t: 'btn', l: 5, d: 0 });
  e.handle({ t: 'enc', r: 3, c: 20 });
  s = e.status();
  check(s.page === 4 && s.character > 0 && Math.abs(s.k[3] - 0.477) < 1e-6, `Settings: its page, Character ${s.character.toFixed(2)}, cutoff untouched`);
}
{ // the delay: FX + key 3 opens its page; Select picks a time; Wave held throws, Mute (4) held with it cuts the 303
  const { e } = await demo(48000, 4);
  T = 7000; fxPage(e, 2);
  for (let i = 0; i < 4; i++) e.handle({ t: 'enc', r: 0, c: 1 });   // a click a choice
  let s = e.status();
  check(s.page === 5 && s.fsel[3] === 4, `FX + key 3: the delay page, its time 3/16 (${s.fsel[3]})`);
  const o = new Float32Array(48000 * 2); e.render(o);
  let pk = 0; for (const v of o) pk = Math.max(pk, Math.abs(v));
  check(o.every(Number.isFinite) && pk <= 3.41, `the delay on: finite, peak ${pk.toFixed(2)}`);
  T = 8000; e.handle({ t: 'btn', l: 3, d: 1 }); e.handle({ t: 'btn', l: 4, d: 1 }); s = e.status();
  check(s.page === 5 && s.sq === 0 && s.mute === 1, 'Wave and Mute held on the delay page: a throw and the mute, the wave untouched');
  T = 8300; e.handle({ t: 'btn', l: 3, d: 0 }); e.handle({ t: 'btn', l: 4, d: 0 });
  T = 9000; tapBtn(e, 6);
  check(e.status().page === 0, 'Home: back to the 303');
}
{ // the mute's gate: Mute held, Select turned; the 303 comes and goes on the grid, the hall fills the gaps
  const { e } = await demo(48000, 4);
  T = 7000; e.handle({ t: 'btn', l: 4, d: 1 });
  for (let i = 0; i < 2; i++) e.handle({ t: 'enc', r: 0, c: 1 });   // the trance pattern, then 1/16
  let s = e.status();
  check(s.mute === 1 && s.gate === 8 && s.page === 0, `Mute held, Select twice: the 1/16 gate (${s.gate}), on the 303's page`);
  const o = new Float32Array(48000); e.render(o);
  let pk = 0; for (const v of o) pk = Math.max(pk, Math.abs(v));
  check(o.every(Number.isFinite) && pk > 0.05, `gated: still sounding in its open parts (peak ${pk.toFixed(2)})`);
  T = 7500; e.handle({ t: 'btn', l: 4, d: 0 });
  e.render(new Float32Array(9600));
  s = e.status();
  check(s.mute === 0, 'Mute let go: the gate ends on the next step');
  T = 7600; e.handle({ t: 'btn', l: 4, d: 1 }); s = e.status();
  check(s.gate === 8, '  pressed again: the same gate');
  T = 7700; e.handle({ t: 'btn', l: 4, d: 0 });
}
{ // the hall: FX on the delay page moves on to it; Select picks the size; it rings on after the pattern stops
  const { e } = await demo(48000, 4);
  T = 7000; fxPage(e, 2); T = 7100; tapBtn(e, 0);
  e.handle({ t: 'enc', r: 0, c: 1 }); e.handle({ t: 'enc', r: 0, c: 1 });   // off, room, hall
  T = 7400; e.handle({ t: 'enc', r: 2, c: 10 });                            // Tuning: a longer decay
  let s = e.status();
  check(s.page === 6 && s.fsel[4] === 2 && s.fsel[3] === 0 && s.fk[25] > 0.5, `FX on the delay page: the hall page, a hall (${s.fsel[4]}), decay up, the delay still off`);
  const o = new Float32Array(48000 * 2); e.render(o);
  let pk = 0; for (const v of o) pk = Math.max(pk, Math.abs(v));
  check(o.every(Number.isFinite) && pk <= 3.41, `the hall on: finite, peak ${pk.toFixed(2)}`);
  const sc = e.screen();
  check(sc && sc.some(v => v !== 0), 'the hall page draws');
  T = 8000; e.handle({ t: 'btn', l: 10, d: 1 }); e.handle({ t: 'btn', l: 10, d: 0 });   // stop
  const t1 = new Float32Array(4800); e.render(new Float32Array(4800)); e.render(t1);  // 0.1 to 0.2 s after
  let tail = 0; for (const v of t1) tail = Math.max(tail, Math.abs(v));
  check(tail > 0.005, `stopped: the hall rings on (peak ${tail.toFixed(3)} 0.1 s later)`);
  T = 8200; e.handle({ t: 'btn', l: 3, d: 1 }); s = e.status(); T = 8500; e.handle({ t: 'btn', l: 3, d: 0 });
  check(s.page === 6 && s.sq === 0, 'Wave held on the hall page: its throw, the wave untouched');
  T = 9000; tapBtn(e, 0);
  check(e.status().page === 3, 'FX on the hall page: the master page next');
}
{ // Bypass (ARP, 8): the effects out, the 303 dry (24 samples late behind the 4x part); Effects held + black keys:
  // the first resets this page, the second undoes, the sixth resets every effect (black keys 1, 3 and 13)
  const { e } = await demo(48000, 4), ref = (await demo(48000, 4)).e;
  const fk0 = ref.status().fk, held = (e, k) => { e.handle({ t: 'btn', l: 0, d: 1 }); e.handle({ t: 'key', k, d: 1 }); e.handle({ t: 'key', k, d: 0 }); e.handle({ t: 'btn', l: 0, d: 0 }); };
  T = 7000; fxPage(e, 0); e.handle({ t: 'enc', r: 0, c: 1 }); e.handle({ t: 'fxk', i: 2, v: 1 }); e.handle({ t: 'fxk', i: 0, v: 0.6 });
  const wet = new Float32Array(48000), dry = new Float32Array(48000);
  e.render(wet); ref.render(dry);
  T = 7100; tapBtn(e, 8);
  let s = e.status();
  check(s.leds[27 + 8] === 3 && s.page === 1, 'Bypass (8): its light on, the page unchanged');
  const byp = new Float32Array(48000), dry2 = new Float32Array(48000);
  e.render(byp); ref.render(dry2);
  const d = [...dry.subarray(48000 - 24), ...dry2];          // the reference, 24 samples late
  let off = 0, dw = 0;
  for (let i = 24000; i < 48000; i++) { off = Math.max(off, Math.abs(byp[i] - d[i])); dw = Math.max(dw, Math.abs(wet[i] - dry[i])); }
  check(off < 0.01 && dw > 0.5, `bypassed: the 303 as it is with no effects, 24 samples late (differs by ${off.toExponential(1)}; the RAT on, by ${dw.toFixed(2)})`);
  T = 7200; held(e, 1); s = e.status();
  check(s.fsel[0] === 0 && Math.abs(s.fk[2] - fk0[2]) < 1e-6 && Math.abs(s.fk[0] - fk0[0]) < 1e-6, 'Effects held, black key 1: the drive page back to its start, the pedal off');
  T = 7300; held(e, 3); s = e.status();
  check(s.fsel[0] === 1 && Math.abs(s.fk[2] - 1) < 1e-6, '  black key 2: undone, the RAT back');
  T = 7400; held(e, 13); s = e.status();
  check(s.fk.every((v, i) => Math.abs(v - fk0[i]) < 1e-6) && s.fsel.every(v => v === 0) && s.leds[27 + 8] === 3,
        '  black key 6: every effect back to its start, still bypassed');
  T = 7500; tapBtn(e, 8);
  check(e.status().leds[27 + 8] !== 3, 'Bypass again: the effects back in, its light out');
}
{ // the page's sounds (index.html, script "presets", levelled by tools/preset_levels.mjs): each one reads back, plays
  // finite and under the limiter's ceiling at the plain 303's loudness, and needs at most 1.5 dB of limiting to do it
  const L = await import('../tools/preset_levels.mjs'), pg = L.loadPage(), P = pg.ACID1_PRESETS;
  const fk0 = (await demo(48000, 4)).e.status().fk;
  check(pg.ACID1_FX.DEF.every((v, i) => Math.abs(v - fk0[i]) < 1e-6) && pg.ACID1_FX.DEF.length === fk0.length, 'the page\'s effect starts are the core\'s (fx_defaults)');
  check(P.length >= 10 && new Set(P.map(q => q.n)).size === P.length && P.every(q => q.d.length > 20), `${P.length} sounds, each named once and described`);
  const ref = L.lufs((await L.play(pg, P[0])).x);
  for (const q of P) {
    const { e: pe, x } = await L.play(pg, q), s = pe.status(), l = L.lufs(x), pk = L.peak(x);
    const lim = L.limiting(L.peak((await L.play(pg, q, { out: 0 })).x), q.fk[17]);
    const back = q.k.every((v, i) => Math.abs(v - s.k[[1, 3, 4, 5, 6][i]]) < 1e-6) && s.sq === q.sq && q.fk.every((v, i) => Math.abs(v - s.fk[i]) < 1e-6) && q.fsel.every((v, i) => v === s.fsel[i]);
    check(back && x.every(Number.isFinite) && pk <= 3.41 && Math.abs(l - ref) < 1 && lim <= 1.55,
          `  ${q.n.padEnd(9)} ${(l - ref >= 0 ? '+' : '') + (l - ref).toFixed(2)} LU, peak ${pk.toFixed(2)}, limiting ${lim.toFixed(1)} dB`);
  }
  const { e: be } = await demo(48000, 4);
  tapBtn(be, 8); const on = be.status().byp; be.handle({ t: 'byp', v: 0 });
  check(on === 1 && be.status().byp === 0 && be.status().leds[27 + 8] !== 3, 'a sound takes Bypass off (the page sends byp 0)');
}
{ // the browser's secret wave: hold Wave and turn Knob speed (SELECT): saw, square, the supersaw (3 saws); a press
  // from it goes back to the saw; it plays finite, near the saw's loudness
  const L = await import('../tools/preset_levels.mjs');
  const { e: se } = await demo(48000, 4);
  se.handle({ t: 'btn', l: 3, d: 1, ms: 0 }); se.handle({ t: 'enc', r: 0, c: 1, ms: 1 }); se.handle({ t: 'enc', r: 0, c: 1, ms: 2 });
  const held = se.status(); se.handle({ t: 'btn', l: 3, d: 0, ms: 3 });
  const after = se.status();
  se.handle({ t: 'btn', l: 3, d: 1, ms: 400 }); se.handle({ t: 'btn', l: 3, d: 0, ms: 500 });
  const back = se.status();
  check(held.sup === 3 && held.sq === 0 && after.sup === 3 && back.sup === 0 && back.sq === 0 && (held.leds[27 + 3] & 0x80),
        'secret wave: Wave held + two clicks of Knob speed = the supersaw (Wave\'s light blinks); a press, the saw again');
  const pg = L.loadPage(), q = pg.ACID1_PRESETS[0];
  const saw = L.lufs((await L.play(pg, q)).x);
  for (const n of [3, 7]) for (const os of [2, 1]) {
    let T = 0;
    const g = pg, en = new g.AcidEngine(Buffer.from(g.ACID1_WASM_B64, 'base64'), 48000, os, () => T); await en.ready;
    en.handle({ t: 'bpm', v: 138 });
    const PN = [33,33,33,45,36,36,40,33,33,45,43,36,40,36,33,33];
    for (let s2 = 0; s2 < 16; s2++) en.handle({ t: 'step', i: s2, f: 1 | ([1,0,0,1,0,0,1,1,0,1,0,0,1,0,0,1][s2] << 1) | ((s2 === 5 || s2 === 12) << 2), p: PN[s2] });
    for (const m of L.presetMsgs(q)) en.handle(m);
    en.handle({ t: 'sup', v: n }); en.handle({ t: 'btn', l: 10, d: 1 }); en.handle({ t: 'btn', l: 10, d: 0 });
    const x = new Float32Array(48000 * 5); for (let i = 0; i < x.length; i += 128) en.render(x.subarray(i, i + 128));
    const l = L.lufs(x.subarray(48000 * 2));
    check(x.every(Number.isFinite) && Math.abs(l - saw) < 1 && en.status().sup === n, `  ${n} saws at ${os}x: ${(l - saw >= 0 ? '+' : '') + (l - saw).toFixed(1)} LU against the saw at 4x`);
  }
}
{ // the browser's formant filter (the mod slot's fourth choice): each vowel, held still, plays finite, under the
  // ceiling and at the 303's loudness; the vowel moves its peaks (I's second resonance high, U's low); Talk moves it with the notes
  const L = await import('../tools/preset_levels.mjs'), pg = L.loadPage(), q0 = pg.ACID1_PRESETS[0];
  const ref = L.lufs((await L.play(pg, q0)).x);
  const band = (x, lo, hi) => { let e = 0; const N = 4096; for (let s0 = 0; s0 + N <= x.length; s0 += N) for (let k = Math.ceil(lo * N / 48000); k < hi * N / 48000; k++) {
    let re = 0, im = 0; for (let i = 0; i < N; i += 2) { const a = 2 * Math.PI * k * i / N; re += x[s0 + i] * Math.cos(a); im -= x[s0 + i] * Math.sin(a); } e += re * re + im * im; } return 10 * Math.log10(e + 1e-20); };
  const hi = {};
  for (const [v, dep] of [['U', 0], ['O', .25], ['A', .5], ['E', .75], ['I', 1]]) {
    const fk = q0.fk.slice(); fk[10] = 0; fk[11] = dep;
    const { x } = await L.play(pg, { ...q0, fk, fsel: [0, 3, 0, 0, 0] }), l = L.lufs(x), pk = L.peak(x);
    if (v === 'U' || v === 'I') hi[v] = band(x.subarray(0, 4096 * 6), 1900, 2700) - band(x.subarray(0, 4096 * 6), 700, 1000);
    check(x.every(Number.isFinite) && Math.abs(l - ref) < 0.5 && pk <= 3.41, `formant, vowel ${v} held: ${(l - ref >= 0 ? '+' : '') + (l - ref).toFixed(2)} LU, peak ${pk.toFixed(2)}`);
  }
  check(hi.I - hi.U > 10, `  the vowel moves the peaks: 1.9-2.7 kHz against 0.7-1 kHz is ${(hi.I - hi.U).toFixed(1)} dB higher for I than for U`);
  // Talk (Mod speed): the notes open the mouth to the vowel and it closes toward U between them, so a plain note sits
  // nearer U than when held still, and an accent opens wider than a plain note
  const AC = [1,0,0,1,0,0,1,1,0,1,0,0,1,0,0,1], step = Math.round(48000 * 60 / 138 / 4), m = a => a.reduce((p, v) => p + v, 0) / a.length;
  const talk = {};
  for (const t of [0, 1]) {
    const fk = q0.fk.slice(); fk[10] = t; fk[11] = .5;
    const { x } = await L.play(pg, { ...q0, fk, fsel: [0, 3, 0, 0, 0] }), r = [];
    for (let s0 = 0; s0 < 32; s0++) { const w = x.subarray(s0 * step + 960, s0 * step + 960 + 4096); r.push(band(w, 600, 1200) - band(w, 220, 380)); }
    talk[t] = { acc: m(r.filter((_, i) => AC[i % 16])), nrm: m(r.filter((_, i) => !AC[i % 16])), l: L.lufs(x) - ref, pk: L.peak(x), ok: x.every(Number.isFinite) };
  }
  check(talk[1].ok && talk[1].pk <= 3.41 && Math.abs(talk[1].l) < 1.5 && talk[0].nrm - talk[1].nrm > 3 && talk[1].acc - talk[1].nrm > 2,
        `  talk (vowel A, Talk full): plain notes ${(talk[0].nrm - talk[1].nrm).toFixed(1)} dB nearer U than held still, accents ${(talk[1].acc - talk[1].nrm).toFixed(1)} dB more open; ${(talk[1].l >= 0 ? '+' : '') + talk[1].l.toFixed(2)} LU, peak ${talk[1].pk.toFixed(2)}`);
  // the screen: turning Mod depth on the digital page, the big readout shows each vowel's letter (the big font once
  // lacked U, O and I and drew nothing for them)
  let T = 0;
  const en = new pg.AcidEngine(Buffer.from(pg.ACID1_WASM_B64, 'base64'), 48000, 4, () => T); await en.ready;
  en.handle({ t: 'fxs', i: 1, v: 3 });
  for (let i = 0; i < 6 && en.status().page !== 2; i++) { en.handle({ t: 'btn', l: 0, d: 1 }); T += 50; en.handle({ t: 'btn', l: 0, d: 0 }); T += 200; }
  const b = new Float32Array(128), ink = [];
  for (const dep of [0, .25, .5, .75, 1]) {
    en.handle({ t: 'enc', r: 6, c: 1 }); en.handle({ t: 'fxk', i: 11, v: dep });
    for (let k = 0; k < 4; k++) en.render(b);
    T += 30;
    const s = en.screen(), px = [];
    if (s) for (let y = 165; y < 240; y++) for (let x2 = 150; x2 < 240; x2++) px.push(s[y * 240 + x2] > 0x8410 ? 1 : 0);
    ink.push(px);
  }
  const lit = ink.map(p => p.reduce((a, v) => a + v, 0)), same = (a, c) => a.every((v, i) => v === c[i]);
  check(en.status().page === 2 && lit.every(n => n > 60) && ink.every((p, i) => ink.every((q, j) => i === j || !same(p, q))),
        `  the digital page shows each vowel's letter, U O A E I (${lit.join(' ')} lit pixels)`);
}
const again = (await demo(48000, 4)).out;
check(again.every((v, i) => v === out[i]), 'two renders of the demo are identical');
if (fails) { console.log(fails + ' failed'); process.exit(1); }
