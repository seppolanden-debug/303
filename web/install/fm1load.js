// SPDX-License-Identifier: GPL-3.0-only
// The FM-1's load over USB (firmware/src/app/acid1_main.c, "the USB readout"): ACID-1 answers
// F0 7D 41 31 cmd F7 with F0 7D 41 31 (0x10 + cmd) text F7. cmd 1: the load and the voice's profile since the last
// ask (each ask keeps the profiler on for 2.5 s); cmd 2: what the FPU's operations cost; cmd 3: the chip (its
// caches, memories and clock, timed). Used by load.html; tested by web/load-test.mjs against Windows-like port
// lists.

export const ASK_STATUS = [0xF0, 0x7D, 0x41, 0x31, 0x01, 0xF7];
export const ASK_FPU = [0xF0, 0x7D, 0x41, 0x31, 0x02, 0xF7];
export const ASK_CHIP = [0xF0, 0x7D, 0x41, 0x31, 0x03, 0xF7];
export const FM1_NAME = /fm-1|acid|felucca|ota|composite|sinco|usb-midi/i;
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

// a reply's text and its command (0x11, 0x12), or null if the message is not one
export function parseReply(bytes) {
  const b = Array.from(bytes);
  if (b.length < 6 || b[0] !== 0xF0 || b[1] !== 0x7D || b[2] !== 0x41 || b[3] !== 0x31 || b[b.length - 1] !== 0xF7)
    return null;
  return { cmd: b[4], text: String.fromCharCode(...b.slice(5, -1)) };
}

// the status text as numbers: { version, cores, cpu, pk, fx, xr, g, prof: {ENV, ..., PROF} | null }
export function parseStatus(text) {
  const lines = text.split("\n");
  const head = /^ACID-1 (.*) (\d)C$/.exec(lines[0] || "");
  const load = /^CPU (\d+) PK (\d+) FX (\d+) XR (\d+) G (\d+)$/.exec(lines[1] || "");
  if (!head || !load) return null;
  const s = { version: head[1], cores: +head[2], cpu: +load[1], pk: +load[2], fx: +load[3], xr: +load[4], g: +load[5],
              prof: null };
  const p = (lines[2] || "").split(" ");
  if (p.length >= 20 && p.length % 2 === 0) {
    s.prof = {};
    for (let i = 0; i < p.length; i += 2) s.prof[p[i]] = parseFloat(p[i + 1]);
  }
  return s;
}

// one MIDI in/out pair: send an ask, wait for its reply
export class Link {
  constructor(input, output) {
    this.input = input; this.output = output; this.q = []; this.waiter = null;
    input.onmidimessage = (ev) => {
      const r = parseReply(ev.data);
      if (!r) return;
      this.q.push(r);
      if (this.waiter) { const w = this.waiter; this.waiter = null; w(); }
    };
  }
  get lost() { return this.input.state === "disconnected" || this.output.state === "disconnected"; }
  async ask(bytes, cmd, ms) {
    this.q = this.q.filter((r) => r.cmd !== cmd);
    try { this.output.send(bytes); } catch (_) { return null; }
    const end = Date.now() + ms;
    for (;;) {
      const i = this.q.findIndex((r) => r.cmd === cmd);
      if (i >= 0) return this.q.splice(i, 1)[0];
      const left = end - Date.now();
      if (left <= 0) return null;
      let tm;
      await Promise.race([new Promise((r) => { this.waiter = r; }), new Promise((r) => { tm = setTimeout(r, left); })]);
      clearTimeout(tm);
      this.waiter = null;
    }
  }
  close() { this.input.onmidimessage = null; }
}

// the FM-1 among the MIDI ports: inputs named like it first, each against the output named like it (Windows:
// "ACID-1 FM-1" or "MIDIOUT2 (ACID-1 FM-1)"), else every output; a pair counts when ACID-1 answers. With deep,
// the other inputs too (Windows may give a port a generic name). -> { link, status } or null
export async function findFM1(access, deep = false, ms = 600) {
  const outs = [...access.outputs.values()].filter((o) => o.state !== "disconnected");
  const ins = [...access.inputs.values()].filter((i) => i.state !== "disconnected");
  const order = [...ins.filter((i) => FM1_NAME.test(i.name || "")), ...(deep ? ins.filter((i) => !FM1_NAME.test(i.name || "")) : [])];
  for (const input of order) {
    const nm = input.name || "";
    const named = outs.filter((o) => o.name === nm || (nm && o.name && (o.name.includes(nm) || nm.includes(o.name))));
    for (const output of (named.length ? named : outs)) {
      try { await input.open(); await output.open(); } catch (_) { continue; }
      const link = new Link(input, output);
      const r = await link.ask(ASK_STATUS, 0x11, ms);
      const status = r && parseStatus(r.text);
      if (status) return { link, status, name: nm };
      link.close();
    }
  }
  return null;
}

// what the browser sees, for a "not found" line
export function seen(access) {
  const names = [...access.inputs.values()].filter((p) => p.state !== "disconnected").map((p) => p.name || "?");
  return names.length ? names.join(", ") : "none";
}

// the readings with a profile, averaged: { n, cpu, pk (the worst), fx, prof: {...} } or null
export function average(readings) {
  const r = readings.filter((s) => s && s.prof);
  if (!r.length) return null;
  const m = { n: r.length, cpu: 0, pk: 0, fx: 0, prof: {} };
  for (const s of r) {
    m.cpu += s.cpu / r.length; m.fx += s.fx / r.length; m.pk = Math.max(m.pk, s.pk);
    for (const k in s.prof) m.prof[k] = (m.prof[k] || 0) + s.prof[k] / r.length;
  }
  return m;
}

// the text to paste into a chat: the build, the averages and the worst, the FPU's costs and the chip if measured
export function report(last, avg, fpu, chip) {
  const f = (v) => (Math.round(v * 10) / 10).toFixed(1);
  const out = [];
  if (last) out.push(`ACID-1 ${last.version}, ${last.cores} core${last.cores > 1 ? "s" : ""}; XR ${last.xr}, G ${last.g}`);
  if (avg) {
    out.push(`Average of ${avg.n} readings (half a second each): CPU ${f(avg.cpu)} %, worst block ${avg.pk} %, FX ${f(avg.fx)} %`);
    out.push(Object.keys(avg.prof).map((k) => `${k} ${f(avg.prof[k])}`).join(", "));
    out.push(`Without the profiler's own cost: about ${f(avg.cpu - (avg.prof.PROF || 0))} %`);
  }
  if (fpu) out.push(fpu.trim().replace(/\n/g, "; "));
  if (chip) out.push(chip.trim());
  return out.join("\n");
}

export async function poll(link, onReading, stop, every = 500) {
  while (!stop()) {
    const r = await link.ask(ASK_STATUS, 0x11, 1000);
    if (!r) { if (link.lost) return false; onReading(null); }
    else onReading(parseStatus(r.text));
    await sleep(every);
  }
  return true;
}
