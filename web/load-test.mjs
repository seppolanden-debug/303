// SPDX-License-Identifier: GPL-3.0-only
// The load meter's port search and parsing (install/fm1load.js) against Windows-like port lists: a mock Web MIDI
// where ACID-1 answers its readout only on its own output, as the FM-1 does. node load-test.mjs
import { readFileSync } from "node:fs";
const src = readFileSync(new URL("./install/fm1load.js", import.meta.url), "utf8");
const L = await import("data:text/javascript," + encodeURIComponent(src));
let fails = 0;
const check = (ok, what) => { console.log((ok ? "ok   " : "FAIL ") + what); if (!ok) fails++; };

const STATUS0 = "ACID-1 0.1-dev 1234567 2C\nCPU 71 PK 76 FX 16 XR 0 G 1\nPROFILE STARTS\n";
const STATUS1 = "ACID-1 0.1-dev 1234567 2C\nCPU 58 PK 63 FX 16 XR 0 G 0\n" +
                "ENV 3.7 CTL 3.3 OSC 6.1 LAD 20.4 SAT 3.9 FIR 5.2 OUT 1.8 VOICE 44.4 REST 7.9 PROF 5.0\n";
const reply = (cmd, text) => [0xF0, 0x7D, 0x41, 0x31, cmd, ...[...text].map((c) => c.charCodeAt(0) & 0x7F), 0xF7];

function port(name, extra = {}) { return { name, state: "connected", async open() {}, ...extra }; }
function access(inNames, outNames, devIn, devOut, answers) {
  const inputs = new Map(), outputs = new Map(), sent = [];
  const ins = inNames.map((n) => port(n));
  for (const i of ins) inputs.set(i.name + Math.random(), i);
  let k = 0;
  for (const n of outNames)
    outputs.set(n + Math.random(), port(n, { send(bytes) {
      sent.push(n);
      if (n !== devOut || bytes[0] !== 0xF0 || bytes[1] !== 0x7D) return;
      const target = ins.find((i) => i.name === devIn);
      const text = bytes[4] === 2 ? "FPU NS EACH\nADD 8.3 MUL 8.3 DIV 33.4\n"
                 : bytes[4] === 3 ? "CHIP 0.1-dev 1234567 STOPPED FX 4 (NS)\nCLOCK 320 MHZ\nREADS POOL KB:NS 1:9.4 128:9.6\n"
                 : answers[Math.min(k++, answers.length - 1)];
      setTimeout(() => target.onmidimessage && target.onmidimessage({ data: Uint8Array.from(reply(0x10 + bytes[4], text)) }), 5);
    } }));
  return { a: { inputs, outputs }, sent };
}

{   // the replies parse
  const s0 = L.parseStatus(STATUS0), s1 = L.parseStatus(STATUS1);
  check(s0 && s0.version === "0.1-dev 1234567" && s0.cores === 2 && s0.cpu === 71 && s0.g === 1 && s0.prof === null,
        "the first status: version, cores, load; the profile only starting");
  check(s1 && s1.prof && s1.prof.LAD === 20.4 && s1.prof.VOICE === 44.4 && Object.keys(s1.prof).length === 10,
        "a later status: the ten profile figures");
  check(L.parseReply([0xF0, 0x00, 0x32, 0x45, 0x00, 0xF7]) === null, "the installer's handshake is not a reply");
}
{   // Windows: the output named MIDIOUT2 (ACID-1 FM-1), the GS synth listed too
  const { a, sent } = access(["ACID-1 FM-1"], ["Microsoft GS Wavetable Synth", "MIDIOUT2 (ACID-1 FM-1)"], "ACID-1 FM-1",
                             "MIDIOUT2 (ACID-1 FM-1)", [STATUS0, STATUS1]);
  const d = await L.findFM1(a);
  check(d && d.status.cores === 2, "found through MIDIOUT2 (ACID-1 FM-1)");
  check(!sent.includes("Microsoft GS Wavetable Synth"), "  without sending to the GS synth");
  const r = [];
  let n = 0;
  await L.poll(d.link, (s) => r.push(s), () => n++ >= 3, 1);
  const avg = L.average(r);
  check(avg && avg.n === r.filter((s) => s.prof).length && Math.abs(avg.prof.LAD - 20.4) < 1e-9, "polling: the average of the readings with a profile");
  const f = await d.link.ask(L.ASK_FPU, 0x12, 500);
  check(f && /DIV 33.4/.test(f.text), "the FPU test answers");
  const c = await d.link.ask(L.ASK_CHIP, 0x13, 500);
  check(c && /CLOCK 320 MHZ/.test(c.text), "the chip test answers");
  const text = L.report(r[r.length - 1], avg, f.text, c.text);
  check(/Ladder|LAD 20.4/.test(text) && /about 53.0 %/.test(text) && /DIV 33.4/.test(text), "the report: averages, the load without the profiler, the FPU");
  check(/\nCLOCK 320 MHZ\nREADS POOL KB:NS 1:9.4 128:9.6$/.test(text), "  and the chip, its lines kept");
}
{   // a generic port name: only the deep search finds it
  const { a } = access(["USB Audio Device"], ["USB Audio Device"], "USB Audio Device", "USB Audio Device", [STATUS0]);
  check(!(await L.findFM1(a, false, 50)), "a generic name: not found by name");
  check(!!(await L.findFM1(a, true, 50)), "  found by the deep search");
}
{   // other gear, or no ports: nothing found, the ports listed
  const { a } = access(["Launchkey"], ["Launchkey"], "", "", [STATUS0]);
  check(!(await L.findFM1(a, true, 50)) && L.seen(a) === "Launchkey", "other gear only: not found, its name listed");
  check(L.seen({ inputs: new Map(), outputs: new Map() }) === "none", "no ports: none");
}
console.log(fails ? `${fails} failed` : "all passed");
process.exit(fails ? 1 : 0);
