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
T = 6150; check(e.screen() === null, 'and draws nothing new when nothing changed');
T = 6200; e.handle({ t: 'enc', r: 3, c: -1 }); check(e.screen() !== null, 'a cutoff turn: the big readout');
T = 7600; check(e.screen() === null, 'still up 1.4 s later');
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
{ // the channel strip: Strip (ENV, 2) opens its page; Select picks the RAT; the knobs there move the strip's
  const { e } = await demo(48000, 2);
  T = 7000; e.handle({ t: 'btn', l: 2, d: 1 }); e.handle({ t: 'btn', l: 2, d: 0 });
  e.handle({ t: 'enc', r: 0, c: 1 }); T = 7100; e.handle({ t: 'enc', r: 3, c: 8 });
  let s = e.status();
  check(s.page === 1 && s.fsel[0] === 1 && s.fk[2] > 0.5 && Math.abs(s.k[3] - 0.477) < 1e-6, 'Strip: its page, the RAT on, Drive moved, Cutoff untouched');
  e.handle({ t: 'fxk', i: 0, v: 0.8 });
  const o = new Float32Array(48000 * 2); e.render(o);
  let p2 = 0; for (const v of o) p2 = Math.max(p2, Math.abs(v));
  check(o.every(Number.isFinite) && p2 > 0.3 && p2 <= 3.41, `RAT into a hot BX channel: finite, peak ${p2.toFixed(2)} (limiter at 3.4)`);
  const sc = e.screen();
  check(sc && sc.some(v => v !== 0), 'the strip page draws');
  T = 8000; e.handle({ t: 'btn', l: 2, d: 1 }); e.handle({ t: 'btn', l: 2, d: 0 });
  check(e.status().page === 0, 'Strip again: back to the 303');
  // the digital page (EDIT, 4) and the master page (ARP, 8)
  T = 9000; e.handle({ t: 'btn', l: 4, d: 1 }); e.handle({ t: 'btn', l: 4, d: 0 });
  e.handle({ t: 'enc', r: 0, c: 1 }); e.handle({ t: 'fxk', i: 6, v: 0.7 }); e.handle({ t: 'fxk', i: 8, v: 0.2 });
  s = e.status();
  check(s.page === 2 && s.fsel[1] === 1 && s.fk.length === 30 && s.fsel.length === 5, 'Digital: its page, the phaser on, 30 effect knobs, 5 choices');
  T = 9100; e.handle({ t: 'btn', l: 8, d: 1 }); e.handle({ t: 'btn', l: 8, d: 0 });
  e.handle({ t: 'enc', r: 0, c: 1 }); e.handle({ t: 'fxk', i: 12, v: 0.8 }); e.handle({ t: 'fxk', i: 13, v: 0.8 });
  s = e.status();
  check(s.page === 3 && s.fsel[2] === 1, 'Master: its page, the pump on every beat');
  const o2 = new Float32Array(48000 * 2); e.render(o2);
  let p3 = 0; for (const v of o2) p3 = Math.max(p3, Math.abs(v));
  check(o2.every(Number.isFinite) && p3 > 0.1 && p3 <= 3.41, `everything on at once: finite, peak ${p3.toFixed(2)}`);
  // the settings page: GLO (5) tapped; knob 1 (r 3) is Character
  T = 9500; e.handle({ t: 'btn', l: 5, d: 1 }); T = 9550; e.handle({ t: 'btn', l: 5, d: 0 });
  e.handle({ t: 'enc', r: 3, c: 20 });
  s = e.status();
  check(s.page === 4 && s.character > 0 && Math.abs(s.k[3] - 0.477) < 1e-6, `Settings: its page, Character ${s.character.toFixed(2)}, cutoff untouched`);
}
{ // the delay: Digital twice opens its page; Select picks a time; the echoes come a dotted eighth later
  const { e } = await demo(48000, 4);
  T = 7000; e.handle({ t: 'btn', l: 4, d: 1 }); e.handle({ t: 'btn', l: 4, d: 0 });
  T = 7100; e.handle({ t: 'btn', l: 4, d: 1 }); e.handle({ t: 'btn', l: 4, d: 0 });
  for (let i = 0; i < 4; i++) e.handle({ t: 'enc', r: 0, c: 1 });   // a click a choice
  let s = e.status();
  check(s.page === 5 && s.fsel[3] === 4, `Digital twice: the delay page, its time 3/16 (${s.fsel[3]})`);
  const o = new Float32Array(48000 * 2); e.render(o);
  let pk = 0; for (const v of o) pk = Math.max(pk, Math.abs(v));
  check(o.every(Number.isFinite) && pk <= 3.41, `the delay on: finite, peak ${pk.toFixed(2)}`);
  T = 8000; e.handle({ t: 'btn', l: 3, d: 1 }); s = e.status(); T = 8300; e.handle({ t: 'btn', l: 3, d: 0 });
  check(s.page === 5 && s.sq === 0, 'Wave held on the delay page: a throw, the wave untouched');
  T = 9000; e.handle({ t: 'btn', l: 6, d: 1 }); T = 9100; e.handle({ t: 'btn', l: 6, d: 0 });
  check(e.status().page === 0, 'Home tapped: back to the 303');
  T = 9200; e.handle({ t: 'btn', l: 6, d: 1 }); T = 9210; e.handle({ t: 'enc', r: 3, c: 2 }); T = 9300; e.handle({ t: 'btn', l: 8, d: 1 }); e.handle({ t: 'btn', l: 8, d: 0 }); T = 9320; e.handle({ t: 'btn', l: 6, d: 0 });
  check(e.status().page === 3, 'Home held while a knob turns: no jump back on release');
}
{ // the hall: Digital three times opens its page; Select picks the size; it rings on after the pattern stops
  const { e } = await demo(48000, 4);
  for (let i = 0; i < 3; i++) { T = 7000 + 100 * i; e.handle({ t: 'btn', l: 4, d: 1 }); e.handle({ t: 'btn', l: 4, d: 0 }); }
  e.handle({ t: 'enc', r: 0, c: 1 }); e.handle({ t: 'enc', r: 0, c: 1 });   // off, room, hall
  T = 7400; e.handle({ t: 'enc', r: 2, c: 10 });                            // Tuning: a longer decay
  let s = e.status();
  check(s.page === 6 && s.fsel[4] === 2 && s.fsel[3] === 0 && s.fk[25] > 0.5, `Digital three times: the hall page, a hall (${s.fsel[4]}), decay up, the delay still off`);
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
  T = 9000; e.handle({ t: 'btn', l: 4, d: 1 }); e.handle({ t: 'btn', l: 4, d: 0 });
  check(e.status().page === 0, 'Digital a fourth time: back to the 303');
}
const again = (await demo(48000, 4)).out;
check(again.every((v, i) => v === out[i]), 'two renders of the demo are identical');
if (fails) { console.log(fails + ' failed'); process.exit(1); }
