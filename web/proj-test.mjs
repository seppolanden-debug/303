// SPDX-License-Identifier: GPL-3.0-only
// The pattern file (acid1file.js) and the page's side of the USB protocol (install/fm1proj.js) against the firmware's own
// code, running in build/projtest behind a mock Web MIDI. node proj-test.mjs
import { readFileSync } from "node:fs";
import { spawn } from "node:child_process";
import { createInterface } from "node:readline";
const rd = (f) => readFileSync(new URL(f, import.meta.url), "utf8");
(0, eval)(rd("./acid1file.js"));
const F = globalThis.ACID1_FILE, P = await import("data:text/javascript," + encodeURIComponent(rd("./install/fm1proj.js")));
let bad = 0;
const check = (ok, w) => { console.log((ok ? "ok   " : "FAIL ") + w); if (!ok) bad++; };
const fm1 = spawn(new URL("../build/projtest", import.meta.url).pathname, ["pipe"]), lines = [], wait = [];
createInterface({ input: fm1.stdout }).on("line", (l) => { const w = wait.shift(); if (w) w(l); else lines.push(l); });
const tell = (bytes) => new Promise((r) => { wait.push(r); fm1.stdin.write(bytes.map((b) => b.toString(16).padStart(2, "0")).join("") + "\n"); });
let old = false, eat = 0;
const input = { name: "ACID-1 FM-1", state: "connected", async open() {} };
const access = { inputs: new Map([["i", input]]), outputs: new Map([["g", { name: "Microsoft GS Wavetable Synth", state: "connected", async open() {}, send() {} }],
  ["o", { name: "MIDIOUT2 (ACID-1 FM-1)", state: "connected", async open() {}, async send(b) {
    if (b[4] === 1) { setTimeout(() => input.onmidimessage({ data: [0xF0, 0x7D, 0x41, 0x31, 0x11, 65, 0xF7] }), 1); return; }
    if (old || eat-- > 0) return;
    const r = await tell(b.slice(1, -1)); if (r) input.onmidimessage({ data: r.match(/../g).map((x) => parseInt(x, 16)) });
  } }]]) };
const code = (p) => p.then(() => "none", (e) => e.code);
const dev = await P.pxFind(access), b0 = await P.pxRead(dev), p0 = F.decode(b0);
check(b0.length === F.SIZE && p0 && p0.pats.length === 16 && p0.chain.join() === "3,7,1" && p0.fsel.join() === "1,2,1,5,2" && p0.gate === 4, "the project read from the firmware's code: patterns, chain, effects, gate");
check(F.encode(p0).every((v, i) => v === b0[i]), "  written again: the same 736 bytes");
const t = F.text(p0, "FM-1"), p1 = F.parse(t);
check(p1 && Math.abs(p1.bpm - p0.bpm) < 1e-4 && JSON.stringify(p1.pats) === JSON.stringify(p0.pats) && JSON.parse(t).from === "FM-1", `  as a file and back (${t.length} characters)`);
const p2 = structuredClone(p1); p2.pats[5] = { f: [1, 3, 0, 5, ...Array(12).fill(1)], p: Array(16).fill(40), len: 7 }; p2.bpm = 131; p2.fsel[1] = 3; p2.nf = 1;
await P.pxWrite(dev, F.encode(p2)); const p3 = F.decode(await P.pxRead(dev));
check(p3.bpm === 131 && p3.pats[5].len === 7 && p3.pats[5].f.join() === p2.pats[5].f.join() && p3.nf === 1, "a changed file sent, and read back from the FM-1's side");
check(p3.fsel[1] === 0, "  the browser's formant is off there");
eat = 1; check((await P.pxRead(dev)).length === 736, "an answer lost on the way: asked again");
await tell([1]); check(await code(P.pxWrite(dev, F.encode(p0))) === "pplaying", "while it plays: stop first"); await tell([0]);
const x = F.encode(p0); x[8] = x[9] = x[10] = x[11] = 255; check(await code(P.pxWrite(dev, x)) === "prefused", "a broken knob: refused");
check(F.decode(await P.pxRead(dev)).bpm === 131, "  and nothing changed");
old = true; check(await code(P.pxRead(dev)) === "pold", "an older ACID-1: told apart");
check(await code(P.pxFind({ inputs: new Map(), outputs: new Map() })) === "pnotfound", "no FM-1: not found");
for (const [w, s] of [["not JSON", "hello"], ["another program's JSON", "{\"a\":1}"], ["a missing pattern", JSON.stringify({ ...JSON.parse(t), pats: JSON.parse(t).pats.slice(1) })], ["a knob past its end", JSON.stringify({ ...JSON.parse(t), k: [2, 0, 0, 0, 0, 0, 0] })]])
  check(F.parse(s) === null, "a file refused: " + w);
fm1.stdin.end(); console.log(bad ? bad + " failed" : "all passed"); process.exit(bad ? 1 : 0);
