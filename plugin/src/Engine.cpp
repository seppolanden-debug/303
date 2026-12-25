// SPDX-License-Identifier: GPL-3.0-only
#include "Engine.h"
#include <algorithm>

namespace acid {

namespace {

const std::vector<const char*> kWaves  = { "Saw", "Square", "Super saw" };
const std::vector<const char*> kOffOn  = { "Off", "On" };
const std::vector<const char*> kPedals = { "Off", "RAT" };
const std::vector<const char*> kMods   = { "Off", "Phaser", "Flanger", "Vowel" };
const std::vector<const char*> kPumps  = { "Off", "1/4", "1/8", "1/2" };
const std::vector<const char*> kTimes  = { "Off", "1/16", "1/8T", "1/8", "3/16", "1/4", "3/8", "1/2" };
const std::vector<const char*> kHalls  = { "Off", "Room", "Hall" };

const char* const kFxId[NFX] = {
    "gain", "tilt", "drive", "filter", "blend", "level",
    "bits", "rate", "djf", "djq", "mrate", "mdepth",
    "comp", "pumpamt", "attack", "release", "mix", "out",
    "dsend", "dfb", "dlow", "dhigh", "wow", "dlevel",
    "hsend", "hdecay", "hlow", "hhigh", "pre", "hlevel" };
const char* const kFxName[NFX] = {
    "Mixer gain", "EQ tilt", "Drive", "Drive filter", "Drive blend", "Drive level",
    "Bits", "Rate", "DJ filter", "DJ resonance", "Mod speed", "Mod depth",
    "Compressor", "Pump amount", "Attack", "Release", "Comp mix", "Output",
    "Delay send", "Feedback", "Delay low cut", "Delay high cut", "Wow", "Delay level",
    "Reverb send", "Reverb decay", "Reverb low cut", "Reverb high cut", "Pre-delay", "Reverb level" };

std::vector<ParamDef> makeDefs()
{
    v303_params_t v; v303_default_params(&v);
    std::vector<ParamDef> d;
    auto knob = [&](const char* id, const char* name, float def) { d.push_back({ id, name, 0.f, 1.f, def, false, {} }); };
    auto pick = [&](const char* id, const char* name, const std::vector<const char*>& c, int def) {
        d.push_back({ id, name, 0.f, (float)c.size() - 1.f, (float)def, true, c }); };
    knob("cutoff", "Cutoff", v.cutoff);
    knob("reso", "Resonance", v.resonance);
    knob("envmod", "Env mod", v.envmod);
    knob("decay", "Decay", v.decay);
    knob("accent", "Accent", v.accent);
    d.push_back({ "tune", "Tune", -12.f, 12.f, 0.f, false, {} });
    pick("wave", "Wave", kWaves, 0);
    knob("character", "Character", 0.f);
    for (int i = 0; i < NFX; i++) knob(kFxId[i], kFxName[i], fx_default_k(i));
    pick("pedal", "Drive pedal", kPedals, 0);
    pick("modfx", "Mod effect", kMods, 0);
    pick("pump", "Pump beat", kPumps, 0);
    pick("dtime", "Delay time", kTimes, 0);
    pick("hsize", "Reverb size", kHalls, 0);
    pick("bypass", "Effects bypass", kOffOn, 0);
    pick("mute", "Mute", kOffOn, 0);
    d.push_back({ "gate", "Mute gate", 0.f, (float)NGATE - 1.f, 0.f, true,
                  std::vector<const char*>(acid1_gate_name, acid1_gate_name + NGATE) });
    pick("dthrow", "Delay throw", kOffOn, 0);
    pick("hthrow", "Reverb throw", kOffOn, 0);
    pick("seq", "Pattern playback", kOffOn, 1);
    d.push_back({ "pattern", "Pattern", 1.f, (float)NPAT, 1.f, true, {} });
    d.push_back({ "transpose", "Transpose", -12.f, 12.f, 0.f, true, {} });
    knob("vary", "Vary each loop", 0.f);
    return d;
}

// the browser version's two sample lines
const uint8_t kDemoPitch[2][16] = { { 33,33,45,33,36,33,31,33,33,45,33,40,38,36,33,31 },
                                    { 36,36,48,36,43,36,46,36,41,36,48,43,39,36,34,36 } };
const uint8_t kDemoNote[2][16]  = { { 1,1,1,1,0,1,1,1,1,1,1,0,1,1,1,1 }, { 1,1,1,1,1,1,1,1,1,0,1,1,1,1,1,1 } };
const uint8_t kDemoAcc[2][16]   = { { 1,0,0,1,0,0,1,1,0,1,0,0,1,0,0,1 }, { 1,0,1,0,0,0,1,0,1,0,0,1,0,0,1,0 } };
const uint8_t kDemoSlide[2][16] = { { 0,0,0,0,0,1,0,0,0,0,0,0,1,0,0,0 }, { 0,0,0,0,0,0,1,0,0,0,0,0,0,1,0,0 } };

void stripCallback(void* state, fxp_t* p, float* buf, int n) { fx_process(static_cast<fx_t*>(state), p, buf, n); }

int floorMod(int64_t v, int m) { int64_t r = v % m; return (int)(r < 0 ? r + m : r); }

constexpr double kBoundary = 0.02;          // of a step: this close past a boundary still counts as on it
constexpr float kOutputGain = 0.25f;        // the browser's level at its default volume: the loudest accent near -2 dB

} // namespace

const std::vector<ParamDef>& paramDefs()
{
    static const std::vector<ParamDef> defs = makeDefs();
    return defs;
}

Engine::Engine() : a(new acid1_t()), fx(new fx_t())
{
    for (const auto& d : paramDefs()) params.push_back(d.def);
    prepare(48000.0);
    // a first run starts with the two sample lines in patterns 1 and 2
    for (int p = 0; p < 2; p++)
        for (int s = 0; s < SEQ_STEPS; s++) {
            a->pat[p].step[s].pitch = kDemoPitch[p][s];
            a->pat[p].step[s].flags = (uint8_t)((kDemoNote[p][s] ? ST_NOTE : 0) | (kDemoAcc[p][s] ? ST_ACC : 0)
                                              | (kDemoSlide[p][s] ? ST_SLIDE : 0));
        }
}

void Engine::prepare(double sampleRate)
{
    const bool keep = prepared;
    PatternSet saved{};
    int cur = 0, sc = GEN_MINOR;
    if (keep) { saved = patterns(); cur = a->cur; sc = a->gen_scale; }

    sr = sampleRate;
    const int os = sampleRate <= 50000.0 ? 4 : sampleRate <= 100000.0 ? 2 : 1;
    const v303_quality_t q = { os, 1, 1, 1, 8, 1 };     // the browser's settings
    acid1_init(a.get(), (float)sampleRate, &q);
    fx_init(fx.get(), (float)sampleRate);
    a->strip = stripCallback;
    a->strip_state = fx.get();
    a->no_preview = 1;
    if (keep) { setPatterns(saved); a->cur = cur; a->step = a->pat[cur].step; a->gen_scale = sc; }
    locked = false; hostWasPlaying = false;
    prepared = true;
    for (int i = 0; i < kNumParams; i++)
        if (i != pPattern) applyParam(i, params[(size_t)i], true);   // (the pattern: kept above, with its chain)
}

void Engine::setParam(int index, float value, bool immediately)
{
    if (index < 0 || index >= kNumParams) return;
    const auto& d = paramDefs()[(size_t)index];
    value = std::min(d.max, std::max(d.min, value));
    if (d.stepped) value = std::round(value);
    params[(size_t)index] = value;
    applyParam(index, value, immediately);
}

void Engine::applyParam(int index, float v, bool immediately)
{
    auto knob = [&](int role, float x) {
        if (immediately) acid1_set_knob(a.get(), role, x);
        else a->kv[role] = x;
    };
    const int iv = (int)std::lround(v);
    if (index >= pFx0 && index < pFx0 + NFX) {
        a->fx.k[index - pFx0] = v;
        if (immediately) fx->ks[index - pFx0] = v;              // no glide in from zero after loading
        return;
    }
    switch (index) {
    case pCutoff:     knob(KN_CUTOFF, v); break;
    case pReso:       knob(KN_RESO, v); break;
    case pEnvMod:     knob(KN_ENVMOD, v); break;
    case pDecay:      knob(KN_DECAY, v); break;
    case pAccent:     knob(KN_ACCENT, v); break;
    case pTune:       knob(KN_TUNING, (v + 12.f) / 24.f); break;
    case pWave:       a->p.square = iv == 1; a->p.super = iv == 2 ? 3 : 0; break;
    case pCharacter:  a->character = v; break;
    case pPedal:      a->fx.pedal = iv; break;
    case pMod:        a->fx.sel[FXS_MOD] = iv; break;
    case pPump:       a->fx.sel[FXS_PUMP] = iv; break;
    case pDelayTime:  a->fx.sel[FXS_DTIME] = iv; break;
    case pHallSize:   a->fx.sel[FXS_RSIZE] = iv; break;
    case pBypass:     a->fx.bypass = iv; break;
    case pGate:       a->gate = iv; break;
    case pMute:
        // the core's own mute: silent at once, back on the next step
        if (iv && !a->mute_btn) acid1_button(a.get(), BTN_MUTE, 1, ms);
        else if (!iv && a->mute_btn) acid1_button(a.get(), BTN_MUTE, 0, ms);
        break;
    case pThrowDelay: a->throw_cc = iv; a->fx.throw_on = iv; break;
    case pThrowHall:  a->rthrow_cc = iv; a->fx.rthrow_on = iv; break;
    case pSeq:        break;                            // read in process()
    case pPattern: {
        const int p = iv - 1;
        if (p == a->cur && a->next < 0) break;
        // one that arrives just after a loop has begun (automation on the downbeat) switches at once
        a->mchan = 0;
        acid1_midi_msg(a.get(), 0xC0, (uint8_t)p, 0, ms);
        break;
    }
    case pTranspose:  a->transpose = iv; break;
    case pVary:       a->vary = v; if (v <= 0.005f) a->var_on = 0; break;
    default: break;
    }
}

void Engine::stopSequencer()
{
    if (a->running) {
        a->running = 0;
        v303_gate_off(&a->voice);
    }
    a->gate_off_at = -1;
    a->tick_at = INT64_MAX;
    a->ext = 0;
    locked = false;
}

void Engine::startLocked(const HostInfo& host)
{
    if (!a->running) {
        a->running = 1;
        a->fresh = 1;
        a->nsteps = 0;
        a->pos = -1;
    }
    a->ext = 1;                              // the steps come from here, not from the core's own clock
    a->tick_at = INT64_MAX;
    a->next_step_at = INT64_MAX;
    locked = true;
    const double step = host.ppq * 4.0;
    nextStep = (int64_t)std::ceil(step - kBoundary);
}

void Engine::fireStep(int64_t k)
{
    int local;
    if (a->chain_n >= 2) {                   // a chain: where the song is, so a loop plays the same every time
        int total = 0;
        for (int i = 0; i < a->chain_n; i++) total += a->pat[a->chain[i]].len;
        int m = floorMod(k, total), i = 0;
        while (m >= a->pat[a->chain[i]].len) { m -= a->pat[a->chain[i]].len; i++; }
        a->chain_i = i; a->cur = a->chain[i]; local = m; a->next = -1;
    } else {
        local = floorMod(k, a->pat[a->cur].len);
        if (a->next >= 0 && local == 0) { a->cur = a->next; a->next = -1; local = floorMod(k, a->pat[a->cur].len); }
    }
    a->step = a->pat[a->cur].step;
    a->pos = local - 1;
    a->nsteps = floorMod(k, 1 << 20);        // the pump and the mute's gates sit on the song's beats
    a->next_step_at = a->t;                  // the core plays the step at the start of the next render
    lastFired = k;
}

void Engine::render(float* out, int n)
{
    while (n > 0) {
        const int chunk = std::min(n, 256);
        acid1_render(a.get(), out, chunk);
        for (int i = 0; i < chunk; i++) out[i] *= kOutputGain;
        out += chunk; n -= chunk;
    }
}

void Engine::midiEvent(const Midi& m)
{
    const int type = m.status & 0xF0;
    if (type != 0x80 && type != 0x90 && type != 0xB0 && type != 0xE0) return;
    a->mchan = m.status & 15;                // every channel plays
    acid1_midi_msg(a.get(), m.status, m.d1, m.d2, ms);
}

void Engine::process(float* out, int numSamples, const HostInfo& host, const Midi* midi, int numMidi)
{
    if (numSamples <= 0) return;
    msFraction += numSamples * 1000.0 / sr;
    const uint32_t whole = (uint32_t)msFraction;
    ms += whole; msFraction -= whole;

    const double bpm = std::min(300.0, std::max(40.0, host.bpm));
    const bool seqOn = params[pSeq] > 0.5f;
    const bool follow = seqOn && host.playing && host.hasPosition;

    if (hostWasPlaying && !host.playing) audition = false;      // Stop in the host stops everything
    if (host.playing) audition = false;
    hostWasPlaying = host.playing;

    if (follow) {
        const double step = host.ppq * 4.0;
        const bool jumped = !locked || std::fabs(host.ppq - expectedPpq) > 0.02;
        if (jumped) {
            // a loop wrapping round onto a step carries on (a slide into step 1 survives); a seek starts clean
            const bool seamless = locked && step - std::floor(step + kBoundary) < kBoundary;
            if (!seamless) {
                if (locked) { v303_gate_off(&a->voice); a->gate_off_at = -1; }
                a->fresh = 1;
            }
            startLocked(host);
        }
        acid1_set_tempo(a.get(), (float)bpm);
        a->step_len = (float)(sr * 15.0 / bpm);                 // (the true tempo, also past the core's limits)
        expectedPpq = host.ppq + numSamples / sr * host.bpm / 60.0;
    } else {
        if (locked) stopSequencer();
        acid1_set_tempo(a.get(), (float)bpm);
        const bool want = seqOn && audition && !host.playing;
        if (want != (a->running != 0)) {
            if (want) { a->ext = 0; acid1_button(a.get(), B_PLAY, 1, ms); acid1_button(a.get(), B_PLAY, 0, ms); }
            else stopSequencer();
        }
    }

    // the block, cut where something happens: a step of the host's grid, a MIDI event
    const double samplesPerStep = sr * 15.0 / host.bpm;
    const double startStep = host.ppq * 4.0;
    int done = 0, m = 0;
    while (done < numSamples) {
        int stepAt = numSamples;
        if (locked) {
            const double at = ((double)nextStep - startStep) * samplesPerStep;
            if (at < numSamples - 0.5) stepAt = std::max(done, (int)std::lround(std::max(0.0, at)));
        }
        int midiAt = numSamples;
        if (m < numMidi) midiAt = std::max(done, std::min(midi[m].offset, numSamples - 1));
        const int until = std::min(stepAt, midiAt);
        if (until > done) { render(out + done, until - done); done = until; }
        if (done >= numSamples) break;
        if (midiAt <= done && m < numMidi) { midiEvent(midi[m++]); continue; }
        if (locked && stepAt <= done) {
            fireStep(nextStep++);
            render(out + done, 1); done += 1;                   // lets the core play it before the next one
        }
    }
    while (m < numMidi) midiEvent(midi[m++]);

    uint8_t scrap[64];
    acid1_midi_out(a.get(), scrap, sizeof scrap);              // the core's clock out is not used
}

// ------------------------------------------------------------------ patterns ---
PatternSet Engine::patterns() const
{
    PatternSet s{};
    std::memcpy(s.pat, a->pat, sizeof s.pat);
    std::memcpy(s.chain, a->chain, sizeof s.chain);
    s.chainLength = a->chain_n;
    return s;
}

void Engine::setPatterns(const PatternSet& s)
{
    for (int p = 0; p < NPAT; p++) {
        a->pat[p] = s.pat[p];
        a->pat[p].len = (uint8_t)std::min<int>(SEQ_STEPS, std::max<int>(1, a->pat[p].len));
        for (int i = 0; i < SEQ_STEPS; i++) {
            a->pat[p].step[i].flags &= (ST_NOTE | ST_ACC | ST_SLIDE);
            a->pat[p].step[i].pitch = (uint8_t)std::min<int>(96, std::max<int>(12, a->pat[p].step[i].pitch));
        }
    }
    setChain(s.chain, s.chainLength);
    a->var_on = 0;
}

// changes to the same thing within a second (a drag) make one undo step
void Engine::remember(int editKey)
{
    const int64_t now = a->t;
    const bool same = editKey >= 0 && editKey == lastEditKey && now - lastEditAt < (int64_t)sr;
    lastEditKey = editKey; lastEditAt = now;
    if (same && !history.empty()) return;
    history.push_back(patterns());
    if (history.size() > 64) history.erase(history.begin());
}

bool Engine::undo()
{
    if (history.empty()) return false;
    setPatterns(history.back());
    history.pop_back();
    lastEditKey = -1;
    return true;
}

void Engine::setStep(int p, int i, int flags, int pitch)
{
    if (p < 0 || p >= NPAT || i < 0 || i >= SEQ_STEPS) return;
    remember(p * 100 + i);
    a->pat[p].step[i].flags = (uint8_t)(flags & (ST_NOTE | ST_ACC | ST_SLIDE));
    a->pat[p].step[i].pitch = (uint8_t)std::min(96, std::max(12, pitch));
    if (p == a->cur) a->var_on = 0;
}

void Engine::setLength(int p, int length)
{
    if (p < 0 || p >= NPAT) return;
    remember(10000 + p);
    a->pat[p].len = (uint8_t)std::min<int>(SEQ_STEPS, std::max(1, length));
}

void Engine::setChain(const uint8_t* patterns_, int count)
{
    count = std::min(count, 16);
    for (int i = 0; i < count; i++) a->chain[i] = (uint8_t)(patterns_[i] % NPAT);
    a->chain_n = count >= 2 ? count : 0;
    a->chain_i = 0;
    if (a->chain_n && !a->running) { a->cur = a->chain[0]; a->step = a->pat[a->cur].step; a->next = -1; }
}

void Engine::copyPattern(int to)
{
    if (to < 0 || to >= NPAT || to == a->cur) return;
    remember(-1);
    a->pat[to] = a->pat[a->cur];
}

void Engine::selectPattern(int p)
{
    acid1_select(a.get(), p);
}

// the core's own pattern tools: SEQ held and a black key
void Engine::pressTool(int blackKey)
{
    static const int key[11] = { 1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25 };
    remember(-1);
    a->rnd ^= (uint32_t)(a->t * 2654435761u) + ms;
    acid1_button(a.get(), BTN_PAT, 1, ms);
    acid1_key(a.get(), key[blackKey], 1, ms);
    acid1_key(a.get(), key[blackKey], 0, ms);
    acid1_button(a.get(), BTN_PAT, 0, ms);
}

void Engine::toolNewLine() { pressTool(BK_NEW); }
void Engine::toolVary()    { pressTool(BK_VARY); }
void Engine::toolClear()   { pressTool(BK_CLEAR); }
void Engine::toolRotate(int dir) { pressTool(dir > 0 ? BK_ROTL : BK_ROTR); }

void Engine::snapshot(Snapshot& s) const
{
    s.running = a->running != 0;
    s.hostLocked = locked;
    s.hostPlaying = hostWasPlaying;
    s.audition = audition;
    s.pos = a->running ? a->pos : -1;
    s.cur = a->cur;
    s.next = a->next;
    s.bpm = a->bpm;
    s.chainLength = a->chain_n;
    std::memcpy(s.chain, a->chain, sizeof s.chain);
    s.pattern = a->pat[a->cur];
    s.hasNotes = 0;
    for (int p = 0; p < NPAT; p++)
        for (int i = 0; i < a->pat[p].len; i++)
            if (a->pat[p].step[i].flags & ST_NOTE) { s.hasNotes |= (uint16_t)(1u << p); break; }
    s.gateCut = a->muted && !acid1_gate_open(a->gate, acid1_gate_pos(a.get()));
    s.compDb = a->fx.m_comp;
    s.pumpDb = a->fx.m_pump;
    s.fbl = a->voice.fbl;
    s.cutHz = a->voice.cut_hz;
    s.noteHz = a->voice.f_cur;
    s.accented = a->running && a->pos >= 0 && (a->step[a->pos].flags & (ST_NOTE | ST_ACC)) == (ST_NOTE | ST_ACC);
    std::memcpy(s.scope, a->scope, sizeof s.scope);
    s.scopeWrite = a->scope_w;
    s.sampleRate = a->sr;
}

} // namespace acid
