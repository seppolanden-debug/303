/* SPDX-License-Identifier: GPL-3.0-only */
/* ACID-1 in the browser: the WebAssembly core (the same C as the firmware) wrapped for the page.
 * Loaded twice: as a classic <script> by the page (AcidEngine for the fallback, ACID1_WASM_B64 for the bytes)
 * and as a module by the AudioWorklet, where it also registers the 'acid1' processor.
 * build.sh prepends the line that sets globalThis.ACID1_WASM_B64. */

class AcidEngine {
  constructor(bytes, sr, os, clock) {                 /* clock: ms; every event is stamped with it on arrival */
    this.sr = sr; this.os = os; this.x = null;
    this.clock = clock || (() => Math.round(performance.now()));
    this.ready = WebAssembly.instantiate(bytes, {}).then(r => {
      this.x = r.instance.exports;
      this.x.init(sr, os);
      return this;
    });
  }
  get ok() { return !!this.x; }
  render(out) {                                   /* fills out (any length), 128 samples at a time */
    if (!this.x) { out.fill(0); return; }
    for (let i = 0; i < out.length; i += 128) {
      const n = Math.min(128, out.length - i);
      const p = this.x.render(n);
      out.set(new Float32Array(this.x.memory.buffer, p, n), i);
    }
  }
  handle(m) {                                     /* false: not ready yet, keep the message */
    const x = this.x;
    if (!x) return false;
    const ms = this.clock() >>> 0;
    switch (m.t) {
      case 'btn': x.button(m.l, m.d, ms); break;
      case 'key': x.key(m.k, m.d, ms); break;
      case 'enc': x.encoder(m.r, m.c, ms); break;
      case 'bpm': x.set_bpm(m.v); break;
      case 'knob': x.set_knob(m.r, m.v); break;
      case 'sq': x.set_square(m.v); break;
      case 'sup': x.set_super(m.v); break;
      case 'osc': x.set_osc_reset(m.v); break;
      case 'face': x.set_face_off(m.v); break;
      case 'step': x.set_step(m.i, m.f, m.p); break;
      case 'pstep': x.set_pat_step(m.pi, m.i, m.f, m.p); break;
      case 'plen': x.set_pat_len(m.pi, m.len); break;
      case 'sel': x.select(m.pi); break;
      case 'midi': x.midi_in(m.b, ms); break;
      case 'fxk': x.set_fx_knob(m.i, m.v); break;
      case 'pedal': x.set_pedal(m.v); break;
      case 'fxs': x.set_fx_sel(m.i, m.v); break;
      case 'char': x.set_character(m.v); break;
      case 'byp': x.set_bypass(m.v); break;
      case 'gate': x.set_gate(m.v); break;
      case 'set': x.set_setting(m.i, m.v); break;
      case 'chain': m.v.forEach((p, i) => x.set_chain_at(i, p)); x.set_chain_n(m.v.length); break;
      case 'init': this.os = m.os; x.init(this.sr, m.os); break;
    }
    return true;
  }
  screen() {                                      /* the screen's pixels (RGB565) when something on it changed */
    if (!this.x.screen(this.clock() >>> 0)) return null;
    return new Uint16Array(this.x.memory.buffer, this.x.fb(), 240 * 240).slice();
  }
  midiOut() {                                     /* MIDI bytes to send (the clock out), or null */
    const n = this.x.midi_out();
    return n ? Array.from(new Uint8Array(this.x.memory.buffer, this.x.mbuf(), n)) : null;
  }
  status(full) {                                  /* full: every pattern too (for saving) */
    const x = this.x, now = this.clock() >>> 0;
    x.poll(now);
    const lp = x.leds(now);
    const leds = Array.from(new Uint8Array(x.memory.buffer, lp, 41));
    const k = [], f = [], p = [];
    for (let i = 0; i < 7; i++) k.push(x.knob(i));
    for (let i = 0; i < 16; i++) { f.push(x.step_flags(i)); p.push(x.step_pitch(i)); }
    const st = { leds, k, f, p, bpm: x.bpm(), pos: x.pos(), run: x.running(), pin: x.playin(), sq: x.square(), sup: x.super(), osc: x.osc_reset(), nf: x.face_off(),
                 mute: x.muting(), gate: x.gate(), held: x.held_step(), wp: x.write_pos(), eo: x.entry_oct(), os: this.os, sr: this.sr,
                 cur: x.cur(), next: x.next(), len: x.pat_len(x.cur()), ext: x.ext(),
                 page: x.page(), fsel: Array.from({ length: x.nfxs() }, (_, i) => x.fx_sel(i)), chain: Array.from({ length: x.chain_n() }, (_, i) => x.chain_at(i)), character: x.character(), mchan: x.mchan(), sets: [0, 1, 2, 3, 4].map(i => x.setting(i)), tr: x.transpose(), byp: x.bypass(), fk: Array.from({ length: x.nfx() }, (_, i) => x.fx_knob(i)) };
    if (full) {
      st.pats = [];
      for (let q = 0; q < 16; q++) {
        const pf = [], pp = [];
        for (let i = 0; i < 16; i++) { pf.push(x.pat_flags(q, i)); pp.push(x.pat_pitch(q, i)); }
        st.pats.push({ f: pf, p: pp, len: x.pat_len(q) });
      }
    }
    return st;
  }
}
globalThis.AcidEngine = AcidEngine;

function acidRegister() {
  class AcidProcessor extends AudioWorkletProcessor {
    constructor(o) {
      super();
      const po = o.processorOptions;
      this.e = new AcidEngine(po.wasm, sampleRate, po.os, () => Math.floor(currentTime * 1000));
      this.q = []; this.n = 0;
      this.port.onmessage = ev => { if (!this.e.handle(ev.data)) this.q.push(ev.data); };
      this.e.ready.then(() => {
        for (const m of this.q) this.e.handle(m);
        this.q = [];
        this.port.postMessage({ ready: true });
      }, err => this.port.postMessage({ error: String(err) }));
    }
    process(inputs, outputs) {
      const ch = outputs[0];
      this.e.render(ch[0]);
      for (let c = 1; c < ch.length; c++) ch[c].set(ch[0]);
      if (this.e.ok) {                            /* the clock out, as soon as it is due */
        const mo = this.e.midiOut();
        if (mo) this.port.postMessage({ mo });
      }
      if (this.e.ok && ++this.n >= 10) {          /* lights, readouts and the screen, about 30 times a second */
        this.n = 0;
        this.full = (this.full || 0) + 1;
        this.port.postMessage(this.e.status(this.full % 16 === 0));   /* every pattern, twice a second */
        const scr = this.e.screen();
        if (scr) this.port.postMessage({ scr }, [scr.buffer]);
      }
      return true;
    }
  }
  registerProcessor('acid1', AcidProcessor);
}
if (typeof registerProcessor === 'function' && typeof AudioWorkletProcessor === 'function') acidRegister();
