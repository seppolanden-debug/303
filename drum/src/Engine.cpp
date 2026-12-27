// SPDX-License-Identifier: GPL-3.0-only
#include "Engine.h"
#include <algorithm>
#include <cmath>

namespace drum {

namespace {

constexpr float kPi = 3.14159265f;
constexpr int kSlice = 32;                   // the knobs, the LFOs and the filters move this often
constexpr float kHeadroom = 0.5f;            // eight drums into one pair

inline float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
inline long floorDiv(long a, long b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
inline long mod(long a, long b) { return a - floorDiv(a, b) * b; }
inline float db(float x) { return std::pow(10.0f, x / 20.0f); }
inline void flush(float& x) { if (std::fabs(x) < 1e-18f) x = 0; }

struct Biquad {
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    float tick(float x) { const float y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
    void reset() { z1 = z2 = 0; }
    void set(float B0, float B1, float B2, float A0, float A1, float A2) { b0 = B0 / A0; b1 = B1 / A0; b2 = B2 / A0; a1 = A1 / A0; a2 = A2 / A0; }
    // the usual "cookbook" shelves and peak; kind 0 low shelf, 1 peak, 2 high shelf
    void design(int kind, float hz, float gainDb, float q, float sr)
    {
        const float A = std::pow(10.0f, gainDb / 40.0f), w = 2 * kPi * std::min(hz, 0.45f * sr) / sr, c = std::cos(w), s = std::sin(w);
        if (kind == 1) {
            const float al = s / (2 * q);
            set(1 + al * A, -2 * c, 1 - al * A, 1 + al / A, -2 * c, 1 - al / A);
            return;
        }
        const float al = s / 2 * std::sqrt(2.0f), k = 2 * std::sqrt(A) * al;
        if (kind == 0) set(A * ((A + 1) - (A - 1) * c + k), 2 * A * ((A - 1) - (A + 1) * c), A * ((A + 1) - (A - 1) * c - k),
                           (A + 1) + (A - 1) * c + k, -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - k);
        else           set(A * ((A + 1) + (A - 1) * c + k), -2 * A * ((A - 1) + (A + 1) * c), A * ((A + 1) + (A - 1) * c - k),
                           (A + 1) - (A - 1) * c + k, 2 * ((A - 1) - (A + 1) * c), (A + 1) - (A - 1) * c - k);
    }
};

// where the filter stands, so many samples after a hit (the LFO's push is already in p[P_CUT])
float cutoffHz(const float* p, double since, float sr)
{
    float hz = 20.0f * std::pow(1000.0f, p[P_CUT]);
    const float amount = (p[P_FENV] - 0.5f) * 2.0f;
    if (std::fabs(amount) > 0.01f) hz *= std::exp2(amount * 6.0f * std::exp(-(float)since / (0.005f * std::pow(300.0f, p[P_FDEC]) * sr)));
    return hz * std::exp2(p[P_FKEY] * (p[P_B0] - 0.5f) * 2.0f);
}

float resonance(float knobAt) { return 0.6f * std::pow(25.0f, knobAt); }

// the three bands; false when they are all flat
bool designEq(Biquad* eq, const float* p, float sr)
{
    const float lo = (p[P_EQLO] - 0.5f) * 30.0f, mid = (p[P_EQMID] - 0.5f) * 30.0f, hi = (p[P_EQHI] - 0.5f) * 30.0f;
    eq[0].design(0, 110.0f, lo, 0.7f, sr);
    eq[1].design(1, 150.0f * std::pow(40.0f, p[P_EQFRQ]), mid, 0.9f, sr);
    eq[2].design(2, 7000.0f, hi, 0.7f, sr);
    return std::fabs(lo) > 0.1f || std::fabs(mid) > 0.1f || std::fabs(hi) > 0.1f;
}

struct Line {                                // a delay of a fixed number of samples
    std::vector<float> v;
    size_t w = 0;
    void size(size_t n) { v.assign(n ? n : 1, 0.0f); w = 0; }
    float tick(float x) { const float y = v[w]; v[w] = x; if (++w >= v.size()) w = 0; return y; }
    void clear() { std::fill(v.begin(), v.end(), 0.0f); }
};

struct Allpass {
    Line line;
    float g = 0.6f;
    float tick(float x) { const float d = line.v[line.w], y = d - g * x; line.tick(x + g * y); return y; }
};

// the drive's own loudness, taken back out, so turning it up changes the tone and not so much the level
// (measured on the bass drum, the snare and the closed hat: engine_test prints what is left)
float driveGain(int mode, float amount)
{
    static const float table[4][5] = {
        { 0.93f, 0.85f, 0.68f, 0.55f, 0.48f },       // warm
        { 1.25f, 1.18f, 1.18f, 0.90f, 1.05f },       // BX mixer
        { 1.10f, 0.36f, 0.29f, 0.26f, 0.245f },      // RAT
        { 0.94f, 0.59f, 0.50f, 0.46f, 0.43f },       // fold
    };
    if (mode <= DRV_OFF || mode >= NDRV) return 1.0f;
    const float* t = table[mode - 1];
    const float at = clamp01(amount) * 4.0f;
    const int i = std::min((int)at, 3);
    return t[i] + (t[i + 1] - t[i]) * (at - (float)i);
}

} // namespace

// ---------------------------------------------------------------- one sound after its oscillators ---
struct Engine::Chain {
    analog_t* an = nullptr;
    Line dry, subLine, auxL, auxR, wide;
    Allpass ap1, ap2;
    Svf filter;
    Biquad eq[3];
    float eqWas[4] = { -1, -1, -1, -1 };
    bool eqOn = false;
    float colourState = 0, hpState = 0;
    float hold = 0, holdCount = 0, holdFor = 1;
    Noise jitter;
    double lfo = 0;
    float random = 0;
    long since = 1 << 30;
    float gl = 0, gr = 0, gd = 0, gv = 0, gw = 0;       // the gains as they were at the end of the last slice
    int quiet = 1 << 30;
    bool was = false;
    bool snap = false;                                  // start at the gains asked for, without gliding to them

    void prepare(float sr, int sound)
    {
        analog_free(an);
        an = analog_new(sr);
        dry.size(AN_LATENCY); subLine.size(AN_LATENCY); auxL.size(AN_LATENCY); auxR.size(AN_LATENCY);
        wide.size((size_t)(0.0087f * sr) + 1);
        ap1.line.size((size_t)(0.0031f * sr) + 1); ap2.line.size((size_t)(0.0047f * sr) + 1);
        jitter.x = 0x9E3779B9u + (uint32_t)sound;
        reset();
    }
    void reset()
    {
        if (an) analog_reset(an);
        dry.clear(); subLine.clear(); auxL.clear(); auxR.clear(); wide.clear(); ap1.line.clear(); ap2.line.clear();
        filter.reset(); for (auto& b : eq) b.reset();
        colourState = hpState = hold = holdCount = 0; holdFor = 1;
    }
    ~Chain() { analog_free(an); }
};

struct Engine::Master {
    analog_t *bxL = nullptr, *bxR = nullptr, *fxL = nullptr, *fxR = nullptr, *hallL = nullptr, *hallR = nullptr;
    std::vector<float> echoL, echoR;
    size_t w = 0;
    float time = 0;                               // the echo's time now, in samples: it glides, like tape
    float lpL = 0, lpR = 0, hpL = 0, hpR = 0;
    double wow = 0;
    float compEnv = 0, compDb = 0;
    float duck = 1, pumpDb = 0;
    long sinceKick = 1 << 30;
    float out = 1, meter = 0;
    Line kickDry;

    void prepare(float sr)
    {
        release();
        bxL = analog_new(sr); bxR = analog_new(sr); fxL = analog_new(sr); fxR = analog_new(sr);
        hallL = analog_new(sr); hallR = analog_new(sr);
        analog_hall_detune(hallR, 0.93f);
        echoL.assign((size_t)(sr * 2.2f), 0.0f); echoR.assign(echoL.size(), 0.0f);
        w = 0; time = 0; lpL = lpR = hpL = hpR = 0; wow = 0; compEnv = compDb = 0; duck = 1; pumpDb = 0; sinceKick = 1 << 30;
    }
    void release()
    {
        for (analog_t** a : { &bxL, &bxR, &fxL, &fxR, &hallL, &hallR }) { analog_free(*a); *a = nullptr; }
    }
    ~Master() { release(); }
};

// ---------------------------------------------------------------- the engine ---
Engine::Engine() : knob(NPARAM, 0.0f), set(std::make_unique<PatternSet>()), master(std::make_unique<Master>())
{
    const auto& defs = paramDefs();
    for (int i = 0; i < NPARAM; i++) knob[(size_t)i] = defs[(size_t)i].def;
    for (auto& c : chains) c = std::make_unique<Chain>();
    factoryPatterns(*set);
    hits.reserve(1024); manual.reserve(64);
    prepare(48000);
}

Engine::~Engine() = default;

void Engine::prepare(double sampleRate)
{
    sr = sampleRate > 0 ? (float)sampleRate : 48000.0f;
    for (int s = 0; s < NSOUND; s++) {
        voices[(size_t)s].prepare(sr, s);
        chains[(size_t)s]->prepare(sr, s);
    }
    master->prepare(sr);
    running = false; lastEnd = blockStart = 0; hits.clear(); manual.clear();
}

void Engine::setParam(int i, float v) { if (i >= 0 && i < NPARAM && std::isfinite(v)) knob[(size_t)i] = v; }

// ---------------------------------------------------------------- for the screen ---
void Engine::silence()
{
    for (int s = 0; s < NSOUND; s++) {
        Chain& c = *chains[(size_t)s];
        voices[(size_t)s].prepare(sr, s);
        c.reset();
        c.jitter.x = 0x9E3779B9u + (uint32_t)s;
        c.lfo = 0; c.random = 0; c.since = 1 << 30; c.quiet = 1 << 30; c.was = false; c.snap = true;
        held[(size_t)s] = {};
    }
    hits.clear(); manual.clear();
    probeTone = nullptr; probeLeft = 0;
}

void Engine::watch(int sound, std::vector<float>* lfoTrace) { watched = sound; trace = lfoTrace; }
void Engine::probe(const float* tone, size_t n) { probeTone = tone; probeLeft = n; }

void Engine::toneCurve(const float* p, float sampleRate, double since, const float* hz, int n, float* out)
{
    const int ft = (int)std::lround(p[P_FTYPE]);
    float g = 0, k = 1;
    if (ft != FLT_OFF) {
        const float f0 = std::min(std::max(cutoffHz(p, since, sampleRate), 10.0f), 0.45f * sampleRate);
        g = std::tan(kPi * f0 / sampleRate);
        k = 1.0f / resonance(p[P_RES]);
    }
    Biquad eq[3];
    const bool eqOn = designEq(eq, p, sampleRate);
    for (int i = 0; i < n; i++) {
        float gain = 1;
        if (ft != FLT_OFF) {          // the state-variable filter's response, on the bent frequency scale it works on
            const float w = std::tan(kPi * std::min(hz[i], 0.49f * sampleRate) / sampleRate) / g;
            const float den = std::hypot(1.0f - w * w, k * w);
            const float num = ft == FLT_LP ? 1.0f : ft == FLT_HP ? w * w : ft == FLT_BP ? k * w : std::fabs(1.0f - w * w);
            gain = num / std::max(den, 1e-9f);
        }
        if (eqOn) {
            const float a = 2 * kPi * hz[i] / sampleRate, c1 = std::cos(a), s1 = std::sin(a), c2 = std::cos(2 * a), s2 = std::sin(2 * a);
            for (const Biquad& b : eq)
                gain *= std::hypot(b.b0 + b.b1 * c1 + b.b2 * c2, b.b1 * s1 + b.b2 * s2)
                      / std::max(std::hypot(1.0f + b.a1 * c1 + b.a2 * c2, b.a1 * s1 + b.a2 * s2), 1e-9f);
        }
        out[i] = 20.0f * std::log10(std::max(gain, 1e-5f));
    }
}

// ---------------------------------------------------------------- patterns ---
void Engine::setPatterns(const PatternSet& s)
{
    *set = s;
    for (auto& p : set->pat) {
        p.len = (uint8_t)std::min(std::max((int)p.len, 1), NSTEP);
        for (auto& l : p.rowLen) l = (uint8_t)std::min((int)l, NSTEP);
    }
    set->chainLength = (uint8_t)std::min((int)set->chainLength, NCHAIN);
    for (auto& c : set->chain) c = (uint8_t)(c % NPAT);
    undoList.clear(); undoIndex.clear();
}

void Engine::setStep(int p, int s, int i, const Step& step)
{
    if (p < 0 || p >= NPAT || s < 0 || s >= NSOUND || i < 0 || i >= NSTEP) return;
    Step v = step;
    v.on = v.on ? 1 : 0;
    v.vel = (uint8_t)std::min(std::max((int)v.vel, 1), 127);
    v.rep = (uint8_t)std::min((int)v.rep, NREP - 1);
    v.cond = (uint8_t)std::min((int)v.cond, NCOND - 1);
    v.nudge = (int8_t)std::min(std::max((int)v.nudge, -50), 50);
    set->pat[p].step[s][i] = v;
}

void Engine::setLength(int p, int len) { if (p >= 0 && p < NPAT) set->pat[p].len = (uint8_t)std::min(std::max(len, 1), NSTEP); }
void Engine::setRowLength(int p, int s, int len)
{
    if (p >= 0 && p < NPAT && s >= 0 && s < NSOUND) set->pat[p].rowLen[s] = (uint8_t)std::min(std::max(len, 0), NSTEP);
}

void Engine::selectPattern(int p)
{
    p = std::min(std::max(p, 0), NPAT - 1);
    lastPatternKnob = p + 1;
    if (! running || set->chainLength >= 2) { cur = p; queued = -1; patternStart = 0; return; }
    if (p == cur) { queued = -1; return; }
    const long len = set->pat[cur].len;
    const long m = (long)std::floor(lastEnd) + wrap;
    queued = p;
    switchAt = patternStart + (floorDiv(m - patternStart, len) + 1) * len;
}

void Engine::setChain(const uint8_t* list, int n)
{
    n = std::min(std::max(n, 0), NCHAIN);
    for (int i = 0; i < n; i++) set->chain[i] = (uint8_t)(list[i] % NPAT);
    set->chainLength = (uint8_t)n;
    queued = -1; patternStart = 0;
    if (n == 1) cur = set->chain[0];
}

void Engine::copyPattern(int to) { if (to >= 0 && to < NPAT && to != cur) { set->pat[to] = set->pat[cur]; } }

void Engine::keepForUndo()
{
    if (undoList.size() >= 32) { undoList.erase(undoList.begin()); undoIndex.erase(undoIndex.begin()); }
    undoList.push_back(std::make_unique<Pattern>(set->pat[cur]));
    undoIndex.push_back(cur);
}
void Engine::undo()
{
    if (undoList.empty()) return;
    set->pat[undoIndex.back()] = *undoList.back();
    undoList.pop_back(); undoIndex.pop_back();
}
void Engine::clearRow(int s)
{
    if (s < 0 || s >= NSOUND) return;
    keepForUndo();
    for (auto& st : set->pat[cur].step[s]) st = Step {};
}
void Engine::clearPattern()
{
    keepForUndo();
    for (auto& row : set->pat[cur].step) for (auto& st : row) st = Step {};
}
void Engine::rotateRow(int s, int by)
{
    if (s < 0 || s >= NSOUND) return;
    keepForUndo();
    Pattern& p = set->pat[cur];
    const int len = p.rowLen[s] ? p.rowLen[s] : p.len;
    Step copy[NSTEP];
    for (int i = 0; i < len; i++) copy[i] = p.step[s][i];
    for (int i = 0; i < len; i++) p.step[s][mod(i + by, len)] = copy[i];
}

// ---------------------------------------------------------------- the sequencer ---
const Pattern& Engine::patternFor(long m, long& startOfIt) const
{
    if (set->chainLength >= 2) {                       // a chain's place follows from the song's position
        long total = 0;
        for (int i = 0; i < set->chainLength; i++) total += set->pat[set->chain[i]].len;
        const long r = mod(m, total);
        long at = 0;
        for (int i = 0; i < set->chainLength; i++) {
            const long len = set->pat[set->chain[i]].len;
            if (r < at + len) { startOfIt = m - r + at; return set->pat[set->chain[i]]; }
            at += len;
        }
    }
    if (queued >= 0 && m >= switchAt) { startOfIt = switchAt; return set->pat[queued]; }
    startOfIt = patternStart;
    return set->pat[cur];
}

bool Engine::allowed(const Step& st, int sound, long m, int len) const
{
    static const int chance[7] = { 10, 25, 33, 50, 66, 75, 90 };
    const long loop = floorDiv(m, len);
    const int c = st.cond;
    if (c == 0) return true;
    if (c <= 7) {
        uint32_t h = (uint32_t)m * 2654435761u ^ (uint32_t)(sound + 1) * 2246822519u ^ (uint32_t)(cur + 1) * 3266489917u;
        h ^= h >> 15; h *= 2246822519u; h ^= h >> 13; h *= 3266489917u; h ^= h >> 16;
        return (int)(h % 100u) < chance[c - 1];
    }
    if (c <= 9) return mod(loop, 2) == c - 8;
    if (c <= 12) return mod(loop, 3) == c - 10;
    if (c <= 16) return mod(loop, 4) == c - 13;
    if (c == 17) return m - runStart < len;
    if (c == 18) return m - runStart >= len;
    const bool fill = knob[(size_t)gp(G_FILL)] >= 0.5f;
    return c == 19 ? fill : ! fill;
}

// every hit of step k (content at kc, play count m): emit(time in steps, sound, velocity, step)
template <class Emit> void Engine::stepHits(long k, long kc, long m, double flam, Emit&& emit) const
{
    static const int count[NREP] = { 1, 1, 2, 3, 4, 6, 8 };
    long start = 0;
    const Pattern& p = patternFor(m, start);
    const float swing = knob[(size_t)gp(G_SWING)];
    for (int s = 0; s < NSOUND; s++) {
        const int len = p.rowLen[s] ? p.rowLen[s] : p.len;
        const long local = (p.rowLen[s] || start == 0) ? mod(kc, len) : mod(m - start, len);
        const Step& st = p.step[s][local];
        if (! st.on || ! allowed(st, s, m, len)) continue;
        const double at = (double)k + ((kc & 1) ? swing * 0.333 : 0.0) + st.nudge / 100.0;
        if (st.rep == 1) { emit(at - flam, s, st.vel * 0.55f, st); emit(at, s, (float)st.vel, st); continue; }
        const int n = count[st.rep];
        for (int j = 0; j < n; j++) emit(at + (double)j / n, s, st.vel * (j ? 0.86f : 1.0f), st);
    }
}

void Engine::addHit(int offset, int sound, float vel, int semis, const Lock* locks)
{
    if (hits.size() >= hits.capacity()) return;
    Hit h { offset, sound, vel, semis, {} };
    if (locks) for (int i = 0; i < NLOCK; i++) h.lock[i] = locks[i];
    hits.push_back(h);
}

void Engine::sequence(int n, const HostInfo& host)
{
    const double bpm = host.bpm > 0 ? host.bpm : 128.0;
    stepsPerSample = bpm / 60.0 * 4.0 / sr;
    hostPlaying = host.playing;
    songStep = host.playing && host.hasPosition ? host.ppq * 4.0 : -1;
    const bool onSong = host.playing && knob[(size_t)gp(G_RUN)] >= 0.5f;
    const bool own = ! host.playing && audition;
    if (! onSong && ! own) {
        if (running && queued >= 0) { cur = queued; queued = -1; patternStart = 0; }
        running = false;
        auditionStep = 0;
        return;
    }
    const double here = onSong && host.hasPosition ? host.ppq * 4.0 : auditionStep;
    double from = here, catchUp = 0;
    const bool loops = onSong && host.looping && host.loopEnd > host.loopStart;
    loopLo = loops ? std::lround(host.loopStart * 4.0) : 0;
    loopHi = loops ? std::lround(host.loopEnd * 4.0) : 0;
    const long span = loopHi - loopLo;
    if (! running) {
        running = true; wrap = 0; patternStart = 0; queued = -1; catchUp = 0.5;
        runStart = (long)std::floor(here + 1e-6);
    } else if (std::fabs(here - lastEnd) < 0.05) {
        from = lastEnd;
    } else if (loops && span > 0 && std::fabs(lastEnd - (double)span - here) < 0.1) {
        from = lastEnd - (double)span;               // round the host's loop: the count of plays goes on
        wrap += span;
    } else {
        catchUp = 0.5; wrap = 0; queued = -1; patternStart = 0;
        runStart = (long)std::floor(here + 1e-6);
    }
    const double to = here + n * stepsPerSample;
    const double flam = 0.024 * stepsPerSample * sr;
    const bool inLoop = loops && span > 0 && here >= (double)loopLo - 1e-6 && here < (double)loopHi;

    for (long k = (long)std::floor(from - 2); k <= (long)std::ceil(to + 2); k++) {
        long kc = k;
        if (inLoop) { if (k >= loopHi) kc = k - span; else if (k < loopLo) kc = k + span; }
        stepHits(k, kc, k + wrap, flam, [&](double at, int s, float vel, const Step& st) {
            // on a start or a jump, a step nudged early sounds at once
            const double low = (catchUp > 0 && (double)k >= from - 1e-3) ? from - catchUp : from;
            if (at < low || at >= to) return;
            const int offset = std::min(std::max((int)std::floor((at - here) / stepsPerSample + 1e-6), 0), n - 1);
            addHit(offset, s, vel, 0, st.lock);
        });
    }
    lastEnd = to;
    blockStart = here;
    if (queued >= 0 && to + (double)wrap >= (double)switchAt) { cur = queued; queued = -1; patternStart = switchAt; }
    if (own) auditionStep += n * stepsPerSample;
}

void Engine::setAudition(bool on) { audition = on; if (! on) auditionStep = 0; }

void Engine::hit(int sound, int velocity)
{
    if (sound < 0 || sound >= NSOUND || manual.size() >= manual.capacity()) return;
    manual.push_back({ 0, sound, (float)std::min(std::max(velocity, 1), 127), 0, {} });
}

void Engine::setSample(int sound, std::shared_ptr<const Sample> s)
{
    if (sound >= 0 && sound < NSOUND) { voices[(size_t)sound].stop(); samples[(size_t)sound] = std::move(s); }
}

void Engine::start(const Hit& h)
{
    const int s = h.sound;
    for (int i = 0; i < NLOCK; i++) held[(size_t)s][(size_t)i] = h.lock[i];
    voices[(size_t)s].trigger(h.vel, h.semis);
    Chain& c = *chains[(size_t)s];
    c.since = 0;
    if (knob[(size_t)sp(s, P_LRETRIG)] >= 0.5f) { c.lfo = 0; c.random = c.jitter.next(); }
    c.quiet = 0;
    if (s == CH) voices[OH].choke();
    if (s == BD) master->sinceKick = 0;
}

std::vector<NoteEvent> Engine::render(int loops) const
{
    std::vector<NoteEvent> out;
    long total = 0;
    if (set->chainLength >= 2) for (int i = 0; i < set->chainLength; i++) total += set->pat[set->chain[i]].len;
    else total = set->pat[cur].len;
    const long steps = total * std::max(loops, 1);
    Engine& self = const_cast<Engine&>(*this);       // counted from zero, then put back
    const long wasRun = runStart, wasStart = patternStart;
    const int wasQueued = queued;
    self.runStart = 0; self.patternStart = 0; self.queued = -1;
    for (long k = 0; k < steps; k++)
        stepHits(k, k, k, 0.2, [&](double at, int s, float vel, const Step&) {
            out.push_back({ std::max(at, 0.0), s, std::min(std::max((int)std::lround(vel), 1), 127) });
        });
    self.runStart = wasRun; self.patternStart = wasStart; self.queued = wasQueued;
    return out;
}

// ---------------------------------------------------------------- the sound ---
void Engine::process(float* left, float* right, float* const* aux, int n, const HostInfo& host, const Midi* events, int count)
{
    hits.clear();
    const int wanted = (int)std::lround(knob[(size_t)gp(G_PATTERN)]);
    if (wanted != lastPatternKnob) selectPattern(wanted - 1);
    for (const auto& h : manual) hits.push_back(h);
    manual.clear();
    const bool byChannel = knob[(size_t)gp(G_MIDI)] >= 0.5f;
    for (int i = 0; i < count; i++) {
        const Midi& m = events[i];
        const int type = m.status & 0xF0;
        if (type == 0xB0 && (m.d1 == 120 || m.d1 == 123)) { for (auto& v : voices) v.choke(); continue; }
        if (type != 0x90 || m.d2 == 0) continue;
        int s = -1, semis = 0;
        if (byChannel) { if ((m.status & 0x0F) < NSOUND) { s = m.status & 0x0F; semis = std::min(std::max((int)m.d1 - 60, -36), 36); } }
        else switch (m.d1) {                          // the General MIDI drum notes
            case 35: case 36: s = BD; break;
            case 38: case 40: case 37: s = SD; break;
            case 41: case 43: case 45: case 47: case 48: case 50: s = TOM; break;
            case 39: s = CP; break;
            case 56: s = CB; break;
            case 42: case 44: s = CH; break;
            case 46: s = OH; break;
            case 49: case 51: case 52: case 55: case 57: case 59: s = CY; break;
            default: break;
        }
        if (s >= 0) addHit(std::min(std::max(m.offset, 0), std::max(n - 1, 0)), s, (float)m.d2, semis, nullptr);
    }
    sequence(n, host);
    for (size_t i = 1; i < hits.size(); i++) {               // in order of time, ties as they came (no memory asked for here)
        const Hit h = hits[i];
        size_t j = i;
        for (; j > 0 && hits[j - 1].offset > h.offset; j--) hits[j] = hits[j - 1];
        hits[j] = h;
    }

    const double bpm = host.bpm > 0 ? host.bpm : 128.0;
    size_t next = 0;
    for (int at = 0; at < n;) {
        while (next < hits.size() && hits[next].offset <= at) start(hits[next++]);
        int len = std::min(n - at, kSlice);
        if (next < hits.size()) len = std::min(len, hits[next].offset - at);
        len = std::max(len, 1);
        renderSlice(left, right, aux, at, len, bpm);
        at += len;
    }
    while (next < hits.size()) start(hits[next++]);
}

void Engine::renderSlice(float* left, float* right, float* const* aux, int offset, int n, double bpm)
{
    Master& m = *master;
    float kickL[kSlice] = {}, kickR[kSlice] = {}, restL[kSlice] = {}, restR[kSlice] = {};
    float toEcho[kSlice] = {}, toHall[kSlice] = {};

    bool solo = false;
    for (int s = 0; s < NSOUND; s++) solo = solo || knob[(size_t)sp(s, P_SOLO)] >= 0.5f;
    const bool fx = knob[(size_t)gp(G_FXON)] >= 0.5f;       // off: the drums alone, to compare
    const double songAt = running ? blockStart + offset * stepsPerSample : 0.0;

    for (int s = 0; s < NSOUND; s++) {
        Chain& c = *chains[(size_t)s];
        Voice& v = voices[(size_t)s];
        float* auxL = aux ? aux[2 * s] : nullptr;
        float* auxR = aux ? aux[2 * s + 1] : nullptr;
        if (auxL) std::fill(auxL + offset, auxL + offset + n, 0.0f);
        if (auxR) std::fill(auxR + offset, auxR + offset + n, 0.0f);
        const bool seen = s == watched;
        if (! seen && ! v.active() && c.quiet > (int)(sr * 0.4f)) {
            if (c.was) { c.reset(); c.was = false; }
            c.since = std::min(c.since + n, 1L << 30);
            continue;
        }
        c.was = true;

        float p[NPS];
        for (int i = 0; i < NPS; i++) p[i] = knob[(size_t)sp(s, i)];
        for (const Lock& l : held[(size_t)s]) if (l.p < NPS) {
            const ParamDef& d = paramDefs()[(size_t)sp(s, l.p)];
            p[l.p] = d.stepped ? std::round(d.min + (d.max - d.min) * (l.v / 127.0f)) : l.v / 127.0f;
        }

        if (! fx) {
            p[P_DRVTYPE] = DRV_OFF; p[P_BITS] = p[P_RATE] = 0; p[P_FTYPE] = FLT_OFF; p[P_WIDTH] = p[P_DSEND] = p[P_RSEND] = 0;
            p[P_EQLO] = p[P_EQMID] = p[P_EQHI] = 0.5f;
        }

        // the LFO
        float pitchMul = 1, levelMul = 1;
        const int dest = (int)std::lround(p[P_LDEST]);
        {
            static const double beats[6] = { 0, 0.25, 0.5, 1, 2, 4 };
            const int sync = std::min(std::max((int)std::lround(p[P_LSYNC]), 0), 5);
            const double hz = sync ? bpm / 60.0 / beats[sync] : 0.05 * std::pow(400.0, (double)p[P_LSPEED]);
            const double was = c.lfo;
            c.lfo += hz * n / sr;
            if (sync && running && p[P_LRETRIG] < 0.5f) c.lfo = songAt / (beats[sync] * 4.0);
            if (std::floor(c.lfo) != std::floor(was)) c.random = c.jitter.next();
            const bool moves = dest != LD_OFF && p[P_LDEPTH] > 0.001f;
            if (moves || (seen && trace != nullptr)) {
                double x = c.lfo + p[P_LPHASE];
                x -= std::floor(x);
                const float t = (float)x;
                float w;
                switch ((int)std::lround(p[P_LWAVE])) {
                    case 1: w = std::sin(2 * kPi * t); break;
                    case 2: w = 1.0f - 2.0f * t; break;
                    case 3: w = t < 0.5f ? 1.0f : -1.0f; break;
                    case 4: w = c.random; break;
                    default: w = t < 0.25f ? 4 * t : t < 0.75f ? 2 - 4 * t : 4 * t - 4; break;
                }
                const float fade = p[P_LFADE] * 2.0f * sr;
                const float d = p[P_LDEPTH] * (fade > 1 ? std::min(1.0f, (float)c.since / fade) : 1.0f);
                if (seen && trace != nullptr) trace->push_back(w * d);
                if (! moves) {}
                else if (dest == LD_PITCH) pitchMul = std::exp2(w * d * d);
                else if (dest == LD_CUTOFF) p[P_CUT] = clamp01(p[P_CUT] + w * d * 0.4f);
                else if (dest == LD_LEVEL) levelMul = 1.0f - d * (0.5f - 0.5f * w);
                else if (dest == LD_PAN) p[P_PAN] = clamp01(p[P_PAN] + w * d * 0.5f);
                else if (dest == LD_DRIVE) p[P_DRVAMT] = clamp01(p[P_DRVAMT] + w * d * 0.5f);
                else if (dest == LD_WIDTH) p[P_WIDTH] = clamp01(p[P_WIDTH] + w * d * 0.5f);
            }
        }

        float buf[kSlice], sub[kSlice], wet[kSlice];
        if (seen && probeTone != nullptr) {
            for (int i = 0; i < n; i++) { buf[i] = probeLeft ? (probeLeft--, *probeTone++) : 0.0f; sub[i] = 0; }
        } else v.render(buf, sub, n, p, pitchMul, samples[(size_t)s].get());

        // the drive: warm and fold here; the BX channel and the RAT in ACID-1's own code
        const int mode = (int)std::lround(p[P_DRVTYPE]);
        const float amt = p[P_DRVAMT];
        if (mode == DRV_WARM) {
            const float k = 1.0f + amt * amt * 9.0f + amt, norm = 0.7f / std::tanh(k * 0.7f);
            for (int i = 0; i < n; i++) wet[i] = std::tanh(k * buf[i]) * norm;
        } else if (mode == DRV_FOLD) {
            const float k = 1.0f + amt * 4.0f;
            for (int i = 0; i < n; i++) wet[i] = std::sin(buf[i] * k * 0.5f * kPi) * 0.85f;
        } else {
            for (int i = 0; i < n; i++) wet[i] = buf[i];
        }
        analog_drive(c.an, mode == DRV_BX ? AN_BX : mode == DRV_RAT ? AN_RAT : AN_DRY, amt, p[P_DRVCOL], wet, wet, n);
        if (mode != DRV_OFF) {
            const float trim = db((p[P_DRVTRIM] - 0.5f) * 36.0f) * driveGain(mode, amt);
            const bool tilt = mode == DRV_WARM || mode == DRV_FOLD;
            const float col = p[P_DRVCOL];
            const float a = 1.0f - std::exp(-2 * kPi * (col < 0.5f ? 500.0f * std::pow(40.0f, col * 2.0f) : 3000.0f) / sr);
            for (int i = 0; i < n; i++) {
                float y = wet[i] * trim;
                if (tilt) {
                    c.colourState += a * (y - c.colourState);
                    if (col < 0.495f) y = c.colourState;
                    else if (col > 0.505f) y += (y - c.colourState) * (col - 0.5f) * 3.6f;
                }
                wet[i] = y;
            }
        }
        const float mix = mode == DRV_OFF ? 1.0f : p[P_DRVMIX];
        for (int i = 0; i < n; i++) {
            const float clean = c.dry.tick(buf[i]);
            buf[i] = clean + (wet[i] - clean) * mix + c.subLine.tick(sub[i]);    // the sub goes round the drive
        }

        // crush
        auto crush = [&] {
            const float bits = p[P_BITS], rate = p[P_RATE], cm = p[P_CMIX];
            if ((bits <= 0.002f && rate <= 0.002f) || cm <= 0.002f) return;
            const float q = std::exp2(1.0f - (16.0f - 13.0f * bits));
            const float period = 1.0f + rate * rate * 47.0f * sr / 48000.0f;
            for (int i = 0; i < n; i++) {
                float y = buf[i];
                if (rate > 0.002f) {
                    c.holdCount += 1.0f;
                    if (c.holdCount >= c.holdFor) {
                        c.holdCount -= c.holdFor;
                        c.hold = y;
                        c.holdFor = std::max(1.0f, period * (1.0f + p[P_CJIT] * 0.7f * c.jitter.next()));
                    }
                    y = c.hold;
                }
                if (bits > 0.002f) y = std::floor(y / q + 0.5f) * q;
                buf[i] += (y - buf[i]) * cm;
            }
        };
        const bool crushLate = p[P_CPOS] >= 0.5f;
        if (! crushLate) crush();

        // filter
        const int ft = (int)std::lround(p[P_FTYPE]);
        if (ft != FLT_OFF) {
            c.filter.set(cutoffHz(p, (double)c.since, sr), resonance(p[P_RES]), sr);
            for (int i = 0; i < n; i++) {
                float lp, bp, hp;
                c.filter.tick(buf[i], lp, bp, hp);
                buf[i] = ft == FLT_LP ? lp : ft == FLT_HP ? hp : ft == FLT_BP ? bp : lp + hp;
            }
        }
        if (crushLate) crush();

        // EQ
        const float eqNow[4] = { p[P_EQLO], p[P_EQMID], p[P_EQFRQ], p[P_EQHI] };
        if (eqNow[0] != c.eqWas[0] || eqNow[1] != c.eqWas[1] || eqNow[2] != c.eqWas[2] || eqNow[3] != c.eqWas[3]) {
            for (int i = 0; i < 4; i++) c.eqWas[i] = eqNow[i];
            c.eqOn = designEq(c.eq, p, sr);
        }
        if (c.eqOn) for (int i = 0; i < n; i++) buf[i] = c.eq[2].tick(c.eq[1].tick(c.eq[0].tick(buf[i])));

        // level, pan, width, sends
        const bool heard = p[P_MUTE] < 0.5f && (! solo || p[P_SOLO] >= 0.5f);
        const float level = heard ? p[P_LEVEL] * p[P_LEVEL] * 1.5625f * levelMul : 0.0f;
        const float angle = p[P_PAN] * 0.5f * kPi;
        const float gl = level * std::cos(angle) * 1.41421356f, gr = level * std::sin(angle) * 1.41421356f;
        const float gv = level * p[P_DSEND], gh = level * p[P_RSEND], gw = level * p[P_WIDTH] * 0.75f;
        const float hpa = 1.0f - std::exp(-2 * kPi * 350.0f / sr);
        const bool own = p[P_OUTBUS] >= 0.5f && auxL != nullptr && auxR != nullptr;
        float loudest = 0;
        if (c.snap) { c.gl = gl; c.gr = gr; c.gd = gv; c.gv = gh; c.gw = gw; c.snap = false; }
        for (int i = 0; i < n; i++) {
            const float f = (float)(i + 1) / (float)n;
            const float x = buf[i];
            loudest = std::max(loudest, std::fabs(x));
            c.hpState += hpa * (x - c.hpState);                   // the low end stays in the middle
            const float side = c.ap2.tick(c.ap1.tick(c.wide.tick(x - c.hpState)));
            const float wide = side * (c.gw + (gw - c.gw) * f);
            const float l = x * (c.gl + (gl - c.gl) * f) + wide;  // added to one side, taken from the other:
            const float r = x * (c.gr + (gr - c.gr) * f) - wide;  // in mono it cancels, and the drum stays as it was
            const float al = c.auxL.tick(own ? l * kHeadroom : 0.0f), ar = c.auxR.tick(own ? r * kHeadroom : 0.0f);
            if (auxL && auxR) { auxL[offset + i] = al; auxR[offset + i] = ar; }
            if (! own) {
                if (s == BD) { kickL[i] += l; kickR[i] += r; } else { restL[i] += l; restR[i] += r; }
            }
            toEcho[i] += x * (c.gd + (gv - c.gd) * f);
            toHall[i] += x * (c.gv + (gh - c.gv) * f);
        }
        c.gl = gl; c.gr = gr; c.gd = gv; c.gv = gh; c.gw = gw;
        flush(c.hpState); flush(c.colourState); flush(c.filter.s1); flush(c.filter.s2);
        for (auto& b : c.eq) { flush(b.z1); flush(b.z2); }
        c.quiet = (! v.active() && loudest < 2e-5f) ? std::min(c.quiet + n, 1 << 30) : 0;
        c.since = std::min(c.since + n, 1L << 30);
    }

    auto g = [&](int i) { return knob[(size_t)gp(i)]; };

    // the echo: left and right in turn, with the tops and lows taken off each round and a little tape wow
    float wetL[kSlice] = {}, wetR[kSlice] = {};
    {
        static const float beats[8] = { 0, 0.25f, 1.0f / 3.0f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f };
        const int which = std::min(std::max((int)std::lround(g(G_DTIME)), 0), 7);
        const size_t size = m.echoL.size();
        if (which > 0 && size > 16) {
            const float want = std::min((float)(beats[which] * 60.0 / bpm * sr), (float)size - 700.0f);
            if (m.time <= 0) m.time = want;
            const float fb = g(G_DFB) * 0.92f, level = db(36.0f * g(G_DLEVEL) - 30.0f);
            const float lpa = 1.0f - std::exp(-2 * kPi * std::min(20000.0f * std::pow(0.03f, g(G_DHIGH)), 0.45f * sr) / sr);
            const float hpa = 1.0f - std::exp(-2 * kPi * (20.0f * std::pow(100.0f, g(G_DLOW))) / sr);
            const float depth = g(G_DWOW) * g(G_DWOW) * 0.004f * sr;
            for (int i = 0; i < n; i++) {
                m.time += (want - m.time) * 0.00012f;
                m.wow += 0.55 / sr;
                const float shake = depth * (1.0f + (float)std::sin(2 * kPi * m.wow)) * 0.5f;
                float at = (float)m.w - (m.time + shake);
                while (at < 0) at += (float)size;
                const size_t j = (size_t)at % size, k = (j + 1) % size;
                const float frac = at - std::floor(at);
                const float yl = m.echoL[j] + (m.echoL[k] - m.echoL[j]) * frac;
                const float yr = m.echoR[j] + (m.echoR[k] - m.echoR[j]) * frac;
                wetL[i] += yl * level; wetR[i] += yr * level;
                float a = toEcho[i] + yr * fb, b = yl * fb;
                m.lpL += lpa * (a - m.lpL); m.hpL += hpa * (m.lpL - m.hpL); a = m.lpL - m.hpL;
                m.lpR += lpa * (b - m.lpR); m.hpR += hpa * (m.lpR - m.hpR); b = m.lpR - m.hpR;
                m.echoL[m.w] = std::tanh(a); m.echoR[m.w] = std::tanh(b);
                if (++m.w >= size) m.w = 0;
            }
            flush(m.lpL); flush(m.lpR); flush(m.hpL); flush(m.hpR);
        } else if (m.time > 0) {
            std::fill(m.echoL.begin(), m.echoL.end(), 0.0f); std::fill(m.echoR.begin(), m.echoR.end(), 0.0f);
            m.time = 0;
        }
    }
    // the reverb: ACID-1's hall twice, the right one's lines a little shorter
    {
        const int size = std::min(std::max((int)std::lround(g(G_RSIZE)), 0), 2);
        analog_hall(m.hallL, size, g(G_RDECAY), g(G_RLOW), g(G_RHIGH), g(G_RPRE), g(G_RLEVEL), toHall, wetL, n);
        analog_hall(m.hallR, size, g(G_RDECAY), g(G_RLOW), g(G_RHIGH), g(G_RPRE), g(G_RLEVEL), toHall, wetR, n);
    }

    // pump: everything but the bass drum ducks, off the bass drum or off the song's beat
    const int src = std::min(std::max((int)std::lround(g(G_PUMPSRC)), 0), 4);
    const float depth = src && fx ? g(G_PUMP) : 0.0f;
    float l[kSlice], r[kSlice];
    float lowest = 1;
    const double samplesPerBeat = 60.0 / bpm * sr;
    for (int i = 0; i < n; i++) {
        float x = 1;
        if (depth > 0.001f) {
            if (src == 1) x = std::min(1.0f, (float)(m.sinceKick + i) / (float)(samplesPerBeat * 0.6));
            else if (running) {
                const double every = src == 2 ? 4.0 : src == 3 ? 2.0 : 8.0;
                const double s = songAt + i * stepsPerSample;
                x = std::min(1.0f, (float)((s - std::floor(s / every) * every) / every / 0.6));
            }
        }
        const float target = 1.0f - depth * (1.0f - x * x * (3.0f - 2.0f * x));
        m.duck += (target - m.duck) * (target < m.duck ? 0.03f : 0.2f);
        lowest = std::min(lowest, m.duck);
        l[i] = (kickL[i] + (restL[i] + wetL[i]) * m.duck) * kHeadroom;
        r[i] = (kickR[i] + (restR[i] + wetR[i]) * m.duck) * kHeadroom;
    }
    m.sinceKick = std::min(m.sinceKick + n, 1L << 30);
    m.pumpDb = 20.0f * std::log10(std::max(lowest, 0.01f));

    // the master: the BX channel on the whole mix, crush and DJ filter, compressor
    const bool bx = fx && (g(G_DRIVE) > 0.002f || std::fabs(g(G_TILT) - 0.5f) > 0.005f);
    analog_drive(m.bxL, bx ? AN_BX : AN_DRY, g(G_DRIVE), g(G_TILT), l, l, n);
    analog_drive(m.bxR, bx ? AN_BX : AN_DRY, g(G_DRIVE), g(G_TILT), r, r, n);
    if (bx) {
        const float back = driveGain(DRV_BX, g(G_DRIVE)) * 0.82f;
        for (int i = 0; i < n; i++) { l[i] *= back; r[i] *= back; }
    }
    for (int i = 0; i < n; i++) { l[i] *= 2.4f; r[i] *= 2.4f; }          // ACID-1's crusher counts its steps over +-3.5
    analog_digital(m.fxL, fx ? g(G_BITS) : 0, fx ? g(G_RATE) : 0, fx ? g(G_DJF) : 0.5f, g(G_DJRES), l, n);
    analog_digital(m.fxR, fx ? g(G_BITS) : 0, fx ? g(G_RATE) : 0, fx ? g(G_DJF) : 0.5f, g(G_DJRES), r, n);
    for (int i = 0; i < n; i++) { l[i] *= 1.0f / 2.4f; r[i] *= 1.0f / 2.4f; }

    const float comp = fx ? g(G_COMP) : 0.0f;
    float least = 0;
    if (comp > 0.002f) {
        const float threshold = -6.0f - comp * 24.0f, slope = 0.75f;
        const float att = std::exp(-1.0f / (0.0001f * std::pow(1000.0f, g(G_ATT)) * sr));
        const float rel = std::exp(-1.0f / (0.02f * std::pow(50.0f, g(G_REL)) * sr));
        const float makeup = db(-threshold * slope * 0.28f), mix = g(G_PMIX);
        for (int i = 0; i < n; i++) {
            const float in = std::max(std::fabs(l[i]), std::fabs(r[i]));       // one gain for both sides
            const float over = std::max(0.0f, 20.0f * std::log10(in + 1e-9f) - threshold);
            const float want = -over * slope;
            m.compEnv = want + (m.compEnv - want) * (want < m.compEnv ? att : rel);
            least = std::min(least, m.compEnv * mix);
            const float k = 1.0f - mix + mix * db(m.compEnv) * makeup;
            l[i] *= k; r[i] *= k;
        }
    } else m.compEnv = 0;
    m.compDb = least;

    const float want = 4.0f * g(G_OUT) * g(G_OUT);
    float loud = 0;
    for (int i = 0; i < n; i++) {
        m.out += (want - m.out) * 0.002f;
        auto limit = [](float x) {                               // clean up to -2 dB, then rounded off under 0
            const float a = std::fabs(x);
            return a <= 0.8f ? x : std::copysign(0.8f + 0.19f * std::tanh((a - 0.8f) / 0.19f), x);
        };
        float a = limit(l[i] * m.out), b = limit(r[i] * m.out);
        if (! std::isfinite(a) || ! std::isfinite(b)) { a = b = 0; prepare(sr); }
        left[offset + i] = a;
        right[offset + i] = b;
        loud = std::max(loud, std::max(std::fabs(a), std::fabs(b)));
    }
    m.meter = std::max(loud, m.meter * 0.95f);
}

void Engine::snapshot(Snapshot& s)
{
    s.hostPlaying = hostPlaying;
    s.audition = audition;
    s.running = running;
    s.step = running ? (long)std::floor(lastEnd) : hostPlaying && songStep >= 0 ? (long)std::floor(songStep) : -1;
    s.next = queued;
    s.cur = cur;
    long start = patternStart;
    const long k = (long)std::floor(lastEnd), m = k + wrap;
    const Pattern* p = &set->pat[cur];
    if (running) p = &patternFor(m, start);
    if (set->chainLength >= 2) s.cur = (int)(p - set->pat);
    for (int i = 0; i < NSOUND; i++) {
        const int len = p->rowLen[i] ? p->rowLen[i] : p->len;
        s.pos[i] = running ? (int)((p->rowLen[i] || start == 0) ? mod(k, len) : mod(m - start, len)) : -1;
        s.level[i] = voices[(size_t)i].level();
        voices[(size_t)i].fadePeak();
    }
    s.compDb = master->compDb;
    s.pumpDb = master->pumpDb;
    s.out = master->meter;
}

// ---------------------------------------------------------------- the patterns it starts with ---
void factoryPatterns(PatternSet& set)
{
    set = PatternSet {};
    auto put = [&](int p, int s, const char* row, int vel, int cond = 0) {
        for (int i = 0; row[i] != 0 && i < NSTEP; i++) {
            if (row[i] == '.') continue;
            Step& st = set.pat[p].step[s][i];
            st.on = 1; st.cond = (uint8_t)cond;
            st.vel = (uint8_t)(row[i] == 'X' ? std::min(vel + 20, 127) : row[i] == 'o' ? std::max(vel - 35, 1) : vel);
        }
    };
    // 1: warehouse techno
    put(0, BD,  "X...x...X...x...", 100);
    put(0, CP,  "....x.......x...", 96);
    put(0, CH,  "xo.oxo.oxo.oxo.o", 80);
    put(0, OH,  "..x...x...x...x.", 90);
    put(0, TOM, ".............x..", 84, 9);        // every second time round
    put(0, TOM, "...............x", 70, 4);        // half the time
    put(0, SD,  ".......o........", 90, 4);
    put(0, CY,  "x...............", 80, 13);       // the first of every four
    // 2: long boom
    put(1, BD,  "X.......x.x.....", 100);
    put(1, SD,  "....x.......x...", 92);
    put(1, CH,  "x.o.x.o.x.o.x.o.", 78);
    put(1, OH,  "..............x.", 84);
    put(1, CB,  "......x.....x...", 70, 8);
    // 3: hard punch
    put(2, BD,  "X...X...X...X...", 105);
    put(2, SD,  "....x.......x...", 100);
    put(2, CH,  "xxoxxxoxxxoxxxox", 82);
    put(2, CP,  "............x...", 90);
    put(2, CB,  "..x.......x.....", 74);
    // 4: psy tight: the hats roll, with a repeat now and then
    put(3, BD,  "X...X...X...X...", 102);
    put(3, CH,  ".ox..ox..ox..ox.", 86);
    put(3, OH,  "..x...x...x...x.", 76);
    put(3, CP,  "....x.......x...", 82);
    put(3, TOM, "...........x.x..", 78, 16);
    set.pat[3].step[CH][14].rep = 4;               // four hits in one step
    set.pat[3].step[CH][14].cond = 9;
    // 5: dub room: swung, roomy, a bell that echoes
    put(4, BD,  "x.....x...x.....", 98);
    put(4, SD,  "....x.......x...", 84);
    put(4, CH,  "..x...x...x...xo", 74);
    put(4, CB,  "...x............", 72, 8);
    put(4, TOM, "..........o.....", 90);
    put(4, CP,  ".......x........", 70, 6);
    for (int i = 0; i < 5; i++) set.pat[i].len = 16;
}

} // namespace drum
