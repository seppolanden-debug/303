// SPDX-License-Identifier: GPL-3.0-only
// The installer's port search (install/fm1ota.js) against Windows-like port lists: a mock Web MIDI where the
// device answers the handshake only on its own output, as the FM-1 does. node install-test.mjs
import { readFileSync } from "node:fs";
const src = readFileSync(new URL("./install/fm1ota.js", import.meta.url), "utf8");
const { Updater, pack7, FM1_PORT, HS_FULL } = await import("data:text/javascript," + encodeURIComponent(src));
let fails = 0;
const check = (ok, what) => { console.log((ok ? "ok   " : "FAIL ") + what); if (!ok) fails++; };
function identity(text) {                         // the answer: 00 59 11, 3 bytes, the text, zero-padded to 34
  const d = new Array(34).fill(0); d[1] = 0x59; d[2] = 0x11;
  for (let i = 0; i < text.length; i++) d[6 + i] = text.charCodeAt(i);
  return [0xF0, ...pack7(d), 0xF7];
}
function port(name, extra = {}) { return { name, state: "connected", async open() {}, ...extra }; }
function access(inNames, outNames, devIn, devOut, devText, devFull = null) {   // devFull: its answer to HS_FULL
  const inputs = new Map(), outputs = new Map();
  const ins = inNames.map((n) => port(n));
  const sent = [];
  for (const i of ins) inputs.set(i.name + Math.random(), i);
  for (const n of outNames) {
    const o = port(n, { send(bytes) {
      sent.push(n);
      if (n === devOut && bytes[0] === 0xF0) {
        const target = ins.find((i) => i.name === devIn);
        const text = devFull && Array.from(bytes).join() === HS_FULL.join() ? devFull : devText;
        setTimeout(() => target.onmidimessage && target.onmidimessage({ data: Uint8Array.from(identity(text)) }), 5);
      }
    } });
    outputs.set(n + Math.random(), o);
  }
  return { a: { inputs, outputs }, sent };
}
const RUN = (id) => !/^ota-/i.test(id.model), OTA = (id) => /^ota-/i.test(id.model);
{   // Windows, the plain case: the same name both ways, the GS synth there too
  const { a } = access(["ACID-1 FM-1"], ["Microsoft GS Wavetable Synth", "ACID-1 FM-1"], "ACID-1 FM-1", "ACID-1 FM-1", "FM-1_901");
  const d = await new Updater(a).find(RUN);
  check(d && d.id.model === "FM-1", "the same name both ways, the GS synth listed: found");
}
{   // Windows naming the output MIDIOUT2 (...): the old search gave up here (two outputs, no exact match)
  const { a } = access(["ACID-1 FM-1"], ["Microsoft GS Wavetable Synth", "MIDIOUT2 (ACID-1 FM-1)"], "ACID-1 FM-1", "MIDIOUT2 (ACID-1 FM-1)", "FM-1_901");
  const d = await new Updater(a).find(RUN);
  check(d && d.id.text === "FM-1_901", "the output named MIDIOUT2 (ACID-1 FM-1): found");
}
{   // ACID-1's own number: three digits to the plain query (M-UPGRADE's limit), the whole of it to the full one
  const { a } = access(["ACID-1 FM-1"], ["ACID-1 FM-1"], "ACID-1 FM-1", "ACID-1 FM-1", "FM-1_139", "FM-1_1394000200");
  const d = await new Updater(a).find(RUN);
  check(d && d.id.text === "FM-1_1394000200" && d.id.version === 1394000200, "ACID-1 0.2's whole number read: FM-1_1394000200");
}
{   // the loader under a generic name: only the deep search finds it, and the named one never does
  const { a } = access(["USB Audio Device", "Other synth"], ["Microsoft GS Wavetable Synth", "USB Audio Device", "Other synth"], "USB Audio Device", "USB Audio Device", "ota-FM-1_901");
  const up = new Updater(a);
  check(!(await up.find(OTA)), "the loader named generically: not found by name alone");
  const d = await up.find(OTA, true);
  check(d && d.id.model === "ota-FM-1", "  found by the deep search (its handshake)");
}
{   // nothing there: the message lists what the browser sees
  const { a } = access([], ["Microsoft GS Wavetable Synth"], "", "", "");
  const up = new Updater(a);
  check(up.seen() === " (MIDI: none)", "no MIDI inputs: the message says (MIDI: none)");
  const { a: b } = access(["Launchkey"], ["Launchkey"], "", "", "");
  check(new Updater(b).seen() === " (MIDI: Launchkey)", "other gear only: the message lists it");
}
{   // other gear is never probed unless deep
  const { a, sent } = access(["Launchkey", "ACID-1 FM-1"], ["Launchkey", "ACID-1 FM-1"], "ACID-1 FM-1", "ACID-1 FM-1", "FM-1_901");
  await new Updater(a).find(RUN);
  check(!sent.includes("Launchkey"), "a plain search never sends to other gear");
}
check(FM1_PORT.test("ACID-1 FM-1") && FM1_PORT.test("Felucca Update") && !FM1_PORT.test("Launchkey"), "the port names probed first");
console.log(fails ? `${fails} failed` : "all passed");
process.exit(fails ? 1 : 0);
