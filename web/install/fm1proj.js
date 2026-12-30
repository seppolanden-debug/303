// SPDX-License-Identifier: GPL-3.0-only
// The patterns over USB (firmware/src/app/acid1_proj.h): ask for the save's parts, or send them. The save's bytes are
// made and read by web/acid1file.js. Tested by web/proj-test.mjs against the firmware's own code.

const PX_PART = 240;
const PX_HEAD = [0xF0, 0x7D, 0x41, 0x31];
const PX_NAME = /fm-1|acid|felucca|composite|sinco|usb-midi/i;
export const pxFail = (code) => Object.assign(new Error(code), { code });

export function pxCrc(b) {
  let c = 0xFFFFFFFF;
  for (const x of b) { c ^= x; for (let k = 0; k < 8; k++) c = (c >>> 1) ^ (0xEDB88320 & -(c & 1)); }
  return ~c >>> 0;
}
function px7(data) {
  const out = []; let acc = 0, nb = 0;
  for (const b of data) { acc |= b << nb; nb += 8; while (nb >= 7) { out.push(acc & 0x7F); acc >>>= 7; nb -= 7; } }
  if (nb) out.push(acc & 0x7F);
  return out;
}
function px8(s) {
  const out = []; let acc = 0, nb = 0;
  for (const b of s) { acc |= b << nb; nb += 7; if (nb >= 8) { out.push(acc & 0xFF); acc >>>= 8; nb -= 8; } }
  return out;
}

// the FM-1 running ACID-1, with ask(cmd, body, ms) -> the answer's body or null; throws pxFail("pnotfound")
export async function pxFind(access) {
  const live = (m) => [...m.values()].filter((p) => p.state !== "disconnected");
  const ins = live(access.inputs), outs = live(access.outputs);
  for (const input of [...ins.filter((i) => PX_NAME.test(i.name || "")), ...ins.filter((i) => !PX_NAME.test(i.name || ""))]) {
    const nm = input.name || "", named = outs.filter((o) => o.name === nm || (nm && o.name && (o.name.includes(nm) || nm.includes(o.name))));
    for (const output of (named.length ? named : outs)) {
      try { await input.open(); await output.open(); } catch (_) { continue; }
      let got = null;
      input.onmidimessage = (ev) => {
        const b = Array.from(ev.data);
        if (got && PX_HEAD.every((x, i) => b[i] === x) && b[4] === got.cmd + 0x10) got.done(b.slice(5, -1));
      };
      const ask = (cmd, body, ms) => new Promise((done) => {
        const end = (r) => { clearTimeout(tm); got = null; done(r); }, tm = setTimeout(() => end(null), ms);
        got = { cmd, done: end };
        try { output.send([...PX_HEAD, cmd, ...body, 0xF7]); } catch (_) { end(null); }
      });
      if (await ask(1, [], 700)) return { ask, close() { input.onmidimessage = null; } };
      input.onmidimessage = null;
    }
  }
  throw pxFail("pnotfound");
}

// the save's bytes from the FM-1; "pold": this ACID-1 is from before the patterns could be read
export async function pxRead(dev) {
  const all = [];
  for (let part = 0, parts = 1; part < parts; part++) {
    let r = null;
    for (let t = 0; t < 3 && !(r && r[0] === part); t++) r = await dev.ask(4, [part], 800);
    if (!r) throw pxFail(part ? "plost" : "pold");
    parts = r[1];
    all.push(...px8(r.slice(2)));
  }
  const b = Uint8Array.from(all.slice(0, -4)), c = all.slice(-4);
  if (((c[0] | c[1] << 8 | c[2] << 16 | c[3] << 24) >>> 0) !== pxCrc(b)) throw pxFail("plost");
  return b;
}

export async function pxWrite(dev, b) {
  const c = pxCrc(b), all = [...b, c & 255, (c >>> 8) & 255, (c >>> 16) & 255, c >>> 24], parts = Math.ceil(all.length / PX_PART);
  for (let part = 0; part < parts; part++) {
    const r = await dev.ask(5, [part, parts, ...px7(all.slice(part * PX_PART, (part + 1) * PX_PART))], 1500);
    if (!r) throw pxFail("plost");
    if (r[1] === 3) throw pxFail("pplaying");
    if (r[1] !== (part + 1 < parts ? 0 : 1)) throw pxFail("prefused");
  }
}
