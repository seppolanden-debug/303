// SPDX-License-Identifier: GPL-3.0-only
// The browser version's sounds (web/index.html, script "presets"), each played over the demo pattern through the
// browser engine: its loudness (ITU-R BS.1770, gated), its peak, and the Output knob that puts it at the plain
// 303's loudness. node tools/preset_levels.mjs [--wav dir] (run sh web/build.sh first)
import fs from 'fs';
import vm from 'vm';
const root = new URL('..', import.meta.url).pathname;
export function loadPage() {
  const g = { WebAssembly, console };
  vm.createContext(g);
  vm.runInContext(fs.readFileSync(root + 'web/acid1-engine.js', 'utf8'), g);
  const html = fs.readFileSync(root + 'web/index.html', 'utf8');
  vm.runInContext(html.match(/<script id="presets">([\s\S]*?)<\/script>/)[1], g);
  return g;
}
const PN = [33,33,33,45,36,36,40,33,33,45,43,36,40,36,33,33], N = [1,1,1,1,0,1,1,1,1,1,1,0,1,1,1,1];
const A = [1,0,0,1,0,0,1,1,0,1,0,0,1,0,0,1], S = [0,0,0,0,0,1,0,0,0,0,0,0,1,0,0,0];
export const presetMsgs = q => [...q.k.map((v, i) => ({ t: 'knob', r: [1, 3, 4, 5, 6][i], v })), { t: 'sq', v: q.sq },
  ...q.fk.map((v, i) => ({ t: 'fxk', i, v })), ...q.fsel.map((v, i) => ({ t: 'fxs', i, v }))];
/* the demo at 138, the sound set, then bars of it: the first `skip` bars dropped (the echoes and the hall filling) */
export async function play(g, q, { sr = 48000, os = 4, bars = 4, skip = 2, out } = {}) {
  let T = 0;
  const e = new g.AcidEngine(Buffer.from(g.ACID1_WASM_B64, 'base64'), sr, os, () => T);
  await e.ready;
  e.handle({ t: 'bpm', v: 138 });
  for (let s = 0; s < 16; s++) e.handle({ t: 'step', i: s, f: N[s] | (A[s] << 1) | (S[s] << 2), p: PN[s] });
  for (const m of presetMsgs(q)) e.handle(m);
  if (out !== undefined) e.handle({ t: 'fxk', i: 17, v: out });
  e.handle({ t: 'btn', l: 10, d: 1 }); T = 10; e.handle({ t: 'btn', l: 10, d: 0 });
  const bar = Math.round(sr * 4 * 60 / 138), all = new Float32Array(bar * (bars + skip));
  for (let i = 0; i < all.length; i += 128) e.render(all.subarray(i, Math.min(i + 128, all.length)));
  return { e, x: all.subarray(bar * skip) };
}
/* BS.1770-4 for one channel at 48 kHz: K-weighting, 400 ms blocks every 100 ms, gated at -70 LUFS and 10 LU below */
export function lufs(x) {
  const bq = (x, b, a) => { const y = new Float64Array(x.length); let x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    for (let i = 0; i < x.length; i++) { const v = b[0] * x[i] + b[1] * x1 + b[2] * x2 - a[1] * y1 - a[2] * y2; x2 = x1; x1 = x[i]; y2 = y1; y1 = v; y[i] = v; } return y; };
  const k = bq(bq(x, [1.53512485958697, -2.69169618940638, 1.19839281085285], [1, -1.69065929318241, 0.73248077421585]),
               [1, -2, 1], [1, -1.99004745483398, 0.99007225036621]);
  const ms = [], B = 19200, H = 4800;
  for (let s = 0; s + B <= k.length; s += H) { let a = 0; for (let i = s; i < s + B; i++) a += k[i] * k[i]; ms.push(a / B); }
  const L = m => -0.691 + 10 * Math.log10(m), mean = a => a.reduce((s, v) => s + v, 0) / a.length;
  const g1 = ms.filter(m => L(m) > -70), rel = L(mean(g1)) - 10;
  return L(mean(g1.filter(m => L(m) > rel)));
}
export const LIM = 3.4, MAXLIM = 1.5;
export const limiting = (p0, o) => Math.max(0, 20 * Math.log10(p0 * 10 ** ((24 * o) / 20) / LIM));   /* dB over the ceiling at Output o, from the peak at Output 0 */
export const peak = x => x.reduce((p, v) => Math.max(p, Math.abs(v)), 0);

if (import.meta.url === `file://${process.argv[1]}`) {
  const g = loadPage(), P = g.ACID1_PRESETS, wav = process.argv.indexOf('--wav') > 0 ? process.argv[process.argv.indexOf('--wav') + 1] : null;
  const ref = lufs((await play(g, P[0])).x);
  console.log(`reference (${P[0].n}): ${ref.toFixed(2)} LUFS`);
  for (const q of P) {
    let o = q.fk[17], r, l;
    for (let it = 0; it < 4; it++) {          /* Output is dB = 24 k - 12 before the limiter: a few steps settle it */
      r = await play(g, q, { out: o }); l = lufs(r.x);
      if (Math.abs(l - ref) < 0.05) break;
      o = Math.min(1, Math.max(0, o + (ref - l) / 24));
    }
    /* the peak the limiter (3.4) meets: the same sound 12 dB down, where nothing reaches it, scaled back up;
     * more than 1.5 dB over it and the sound comes down until it is 1.5 */
    const p0 = peak((await play(g, q, { out: 0 })).x), limAt = o => limiting(p0, o);
    if (limAt(o) > MAXLIM) { o = Math.max(0, (20 * Math.log10(LIM / p0) + MAXLIM) / 24); r = await play(g, q, { out: o }); l = lufs(r.x); }
    const lim = limAt(o);
    console.log(`${q.n.padEnd(10)} was ${q.fk[17].toFixed(3)} -> out ${o.toFixed(3)} (${(24 * o - 12).toFixed(1)} dB)  ${l.toFixed(2)} LUFS  peak ${peak(r.x).toFixed(2)}  limiter ${lim.toFixed(1)} dB`);
    if (wav) {
      const x = r.x, b = Buffer.alloc(44 + x.length * 2);
      b.write('RIFF', 0); b.writeUInt32LE(36 + x.length * 2, 4); b.write('WAVEfmt ', 8); b.writeUInt32LE(16, 16); b.writeUInt16LE(1, 20); b.writeUInt16LE(1, 22);
      b.writeUInt32LE(48000, 24); b.writeUInt32LE(96000, 28); b.writeUInt16LE(2, 32); b.writeUInt16LE(16, 34); b.write('data', 36); b.writeUInt32LE(x.length * 2, 40);
      for (let i = 0; i < x.length; i++) { const u = 2 * 0.255 * 0.49 * x[i], a = Math.abs(u), c = Math.sign(u) * (a < .8 ? a : .8 + .2 * Math.tanh((a - .8) / .2)); b.writeInt16LE(Math.round(c * 32767), 44 + 2 * i); }
      fs.mkdirSync(wav, { recursive: true }); fs.writeFileSync(`${wav}/${String(P.indexOf(q) + 1).padStart(2, '0')}-${q.n.toLowerCase()}.wav`, b);
    }
  }
}
