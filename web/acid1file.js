// SPDX-License-Identifier: GPL-3.0-only
/* ACID-1's pattern file: everything a person makes (the 16 patterns, the knobs, the tempo, the effects, the settings) as
 * JSON, the same from the FM-1 (web/install/fm1proj.js, over USB) and from the browser version. encode and decode turn it
 * into the FM-1's own save and back (proj_t in firmware/src/app/acid1_proj.h, version 5). */
globalThis.ACID1_FILE = (() => {
  const SIZE = 736, MAGIC = 0x4A525031, NFX = 30, NSEL = [2, 3, 4, 8, 3];   /* the choices the FM-1 has on each page */
  const u8 = v => Math.max(0, Math.min(255, Math.round(v * 255)));
  const num = (v, lo, hi) => typeof v === 'number' && v >= lo && v <= hi;
  const arr = (a, n, ok) => Array.isArray(a) && a.length === n && a.every(ok);
  const int = (v, lo, hi) => Number.isInteger(v) && v >= lo && v <= hi;
  /* a file's text -> the project, or null when it is not one of ours or something in it is out of range */
  function parse(text) {
    let o;
    try { o = JSON.parse(text); } catch (e) { return null; }
    const unit = v => num(v, 0, 1);
    if (!o || o.acid1 !== 1 || !arr(o.k, 7, unit) || !num(o.bpm, 40, 300) || !arr(o.fk, NFX, unit)
        || !arr(o.fsel, 5, (v) => int(v, 0, 15)) || !int(o.cur, 0, 15) || !unit(o.character) || !arr(o.sets, 5, v => num(v, 0, 4))
        || !arr(o.pats, 16, q => q && arr(q.f, 16, v => int(v, 0, 7)) && arr(q.p, 16, v => int(v, 12, 96)) && int(q.len, 1, 16))
        || !Array.isArray(o.chain) || o.chain.length > 16 || !o.chain.every(v => int(v, 0, 15))) return null;
    const bit = v => v ? 1 : 0;
    return { k: o.k, bpm: o.bpm, sq: bit(o.sq), osc: bit(o.osc), nf: bit(o.nf), mchan: int(o.mchan, 0, 15) ? o.mchan : 0, cur: o.cur,
             character: o.character, sets: o.sets, gate: int(o.gate, 0, 9) ? o.gate : 0, chain: o.chain.length >= 2 ? o.chain : [],
             fk: o.fk, fsel: o.fsel, pats: o.pats.map(q => ({ f: q.f, p: q.p, len: q.len })), ...(o.sup ? { sup: 3 } : {}) };
  }
  const r5 = v => Math.round(v * 1e5) / 1e5;
  function text(p, from) {
    const o = { acid1: 1, from, saved: new Date().toISOString().slice(0, 16), bpm: r5(p.bpm), k: p.k.map(r5), sq: p.sq ? 1 : 0, osc: p.osc ? 1 : 0, nf: p.nf ? 1 : 0,
                mchan: p.mchan | 0, cur: p.cur, character: r5(p.character), sets: p.sets.map(r5), gate: p.gate | 0, chain: p.chain, fk: p.fk.map(r5), fsel: p.fsel };
    if (p.sup) o.sup = 3;
    const pats = p.pats.map(q => '  ' + JSON.stringify({ len: q.len, f: q.f, p: q.p }));   /* a pattern a line */
    return JSON.stringify(o, null, 1).replace(/\n\s*/g, ' ').replace(/ ?\}$/, '') + ', "pats": [\n' + pats.join(',\n') + '\n]}\n';
  }
  function name() {
    const d = new Date(), z = n => String(n).padStart(2, '0');
    return `ACID-1 patterns ${d.getFullYear()}-${z(d.getMonth() + 1)}-${z(d.getDate())} ${z(d.getHours())}.${z(d.getMinutes())}.json`;
  }
  function encode(p) {
    const b = new Uint8Array(SIZE), v = new DataView(b.buffer), f32 = (at, a) => a.forEach((x, i) => v.setFloat32(at + 4 * i, x, true));
    v.setUint32(0, MAGIC, true); v.setUint16(4, 5, true); v.setUint16(6, SIZE, true);
    f32(8, p.k); v.setFloat32(36, p.bpm, true);
    b.set([p.sq, p.cur, p.mchan || 0, u8(p.character), p.sets[0], u8(p.sets[1]), u8(p.sets[2]), u8(p.sets[3]), u8(p.sets[4]), 2, p.osc, p.nf], 40);
    p.pats.forEach((q, i) => { for (let s = 0; s < 16; s++) b.set([q.f[s], q.p[s]], 60 + 33 * i + 2 * s); b[60 + 33 * i + 32] = q.len; });
    const s = p.fsel.map((x, i) => x < NSEL[i] ? x : 0);                   /* (the formant is the browser's only) */
    f32(588, p.fk.slice(0, 18)); b.set([s[0], s[1], s[2]], 660);
    f32(664, p.fk.slice(18, 24)); b.set([s[3], p.chain.length], 688); b.set(p.chain, 692);
    f32(708, p.fk.slice(24)); b.set([s[4], p.gate], 732);
    return b;
  }
  function decode(b) {
    if (b.length !== SIZE) return null;
    const v = new DataView(b.buffer, b.byteOffset, SIZE), f = (at, n) => Array.from({ length: n }, (_, i) => v.getFloat32(at + 4 * i, true));
    if (v.getUint32(0, true) !== MAGIC || v.getUint16(4, true) !== 5) return null;
    const p = { k: f(8, 7), bpm: v.getFloat32(36, true), sq: b[40], cur: b[41], mchan: b[42], character: b[43] / 255,
                sets: [b[44], b[45] / 255, b[46] / 255, b[47] / 255, b[48] / 255], osc: b[50], nf: b[51],
                pats: Array.from({ length: 16 }, (_, i) => { const at = 60 + 33 * i, s = [...Array(16).keys()]; return { f: s.map(j => b[at + 2 * j]), p: s.map(j => b[at + 2 * j + 1]), len: b[at + 32] }; }),
                fk: [...f(588, 18), ...f(664, 6), ...f(708, 6)], fsel: [b[660], b[661], b[662], b[688], b[732]],
                chain: [...b.slice(692, 692 + (b[689] >= 2 && b[689] <= 16 ? b[689] : 0))], gate: b[733] };
    return parse(JSON.stringify({ acid1: 1, ...p }));
  }
  return { SIZE, parse, text, name, encode, decode };
})();
