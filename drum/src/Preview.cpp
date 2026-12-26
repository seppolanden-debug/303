// SPDX-License-Identifier: GPL-3.0-only
#include "Preview.h"
#include <algorithm>
#include <cmath>
#include <complex>

namespace drum {

namespace {

constexpr int kRate = 48000, kBlock = 512, kVelocity = 100;
constexpr float kPi = 3.14159265f;
constexpr float kFull = 0.6f;           // the output level that reaches the top of the screen

void columns(const std::vector<float>& v, size_t end, float scale, float* lo, float* hi)
{
    for (int c = 0; c < Picture::kColumns; c++) {
        const size_t a = end * (size_t)c / Picture::kColumns, b = std::max(a + 1, end * (size_t)(c + 1) / Picture::kColumns);
        float mn = 0, mx = 0;
        for (size_t i = a; i < b && i < v.size(); i++) { mn = std::min(mn, v[i]); mx = std::max(mx, v[i]); }
        lo[c] = mn * scale;
        hi[c] = mx * scale;
    }
}

// the usual fast Fourier transform, in place; the size is a power of two
void fft(std::vector<std::complex<float>>& x)
{
    const size_t n = x.size();
    for (size_t i = 1, j = 0; i < n; i++) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(x[i], x[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const std::complex<float> step = std::polar(1.0f, -2 * kPi / (float)len);
        for (size_t i = 0; i < n; i += len) {
            std::complex<float> w = 1;
            for (size_t k = 0; k < len / 2; k++) {
                const auto a = x[i + k], b = x[i + k + len / 2] * w;
                x[i + k] = a + b;
                x[i + k + len / 2] = a - b;
                w *= step;
            }
        }
    }
}

// the power in each band of the first 1.4 s
void bands(const std::vector<float>& v, float* power)
{
    constexpr size_t n = 65536;
    std::vector<std::complex<float>> x(n);
    for (size_t i = 0; i < std::min(n, v.size()); i++) {
        const float fade = i > n - 4800 ? (float)(n - i) / 4800.0f : 1.0f;        // no click where it is cut off
        x[i] = v[i] * fade;
    }
    fft(x);
    const float half = std::sqrt(Picture::bandHz(1) / Picture::bandHz(0));
    for (int b = 0; b < Picture::kBands; b++) {
        const float hz = Picture::bandHz(b);
        const size_t a = (size_t)(hz / half * (float)n / kRate), z = std::max(a + 1, (size_t)(hz * half * (float)n / kRate));
        float sum = 0;
        for (size_t i = a; i < z && i < n / 2; i++) sum += std::norm(x[i]);
        power[b] = sum / (float)(z - a);
    }
}

} // namespace

float Picture::bandHz(int i) { return 30.0f * std::pow(600.0f, (float)i / (float)(kBands - 1)); }      // 30 Hz to 18 kHz

void Preview::compute(const float* knobs, int sound, std::shared_ptr<const Sample> sample, double bpm, Picture& out)
{
    float p[NPS];
    for (int i = 0; i < NPS; i++) p[i] = knobs[sp(sound, i)];

    // the second engine gets this sound's knobs, and a master that does nothing
    auto set = [&](int param, float v) { engine.setParam(param, v); };
    for (int s = 0; s < NSOUND; s++) for (int i = 0; i < NPS; i++) set(sp(s, i), knobs[sp(s, i)]);
    for (int s = 0; s < NSOUND; s++) {
        set(sp(s, P_SOLO), 0); set(sp(s, P_MUTE), 0); set(sp(s, P_OUTBUS), 0); set(sp(s, P_DSEND), 0); set(sp(s, P_RSEND), 0);
    }
    set(gp(G_RUN), 0); set(gp(G_PATTERN), 1); set(gp(G_PUMP), 0); set(gp(G_COMP), 0); set(gp(G_DRIVE), 0); set(gp(G_TILT), 0.5f);
    set(gp(G_BITS), 0); set(gp(G_RATE), 0); set(gp(G_DJF), 0.5f); set(gp(G_DTIME), 0); set(gp(G_RSIZE), 0); set(gp(G_OUT), 0.5f);
    set(gp(G_FXON), knobs[gp(G_FXON)]);
    const bool fx = knobs[gp(G_FXON)] >= 0.5f;
    engine.setSample(sound, sample);

    // the hit
    static const double beats[6] = { 0, 0.25, 0.5, 1, 2, 4 };
    const int sync = std::min(std::max((int)std::lround(p[P_LSYNC]), 0), 5);
    out.lfoHz = (float)(sync ? bpm / 60.0 / beats[sync] : 0.05 * std::pow(400.0, (double)p[P_LSPEED]));
    const float period = std::min(1.0f / out.lfoHz, 4.0f);              // at least one turn of the LFO is drawn, up to 4 s

    std::vector<float> left, right, trace;
    std::vector<float> l(kBlock), r(kBlock);
    const HostInfo still { false, false, false, 0, bpm, 0, 0 };
    engine.silence();
    engine.watch(sound, &trace);
    engine.hit(sound, kVelocity);
    size_t quiet = 0, last = 0;
    while (left.size() < kRate * 4 + kLatency) {
        engine.process(l.data(), r.data(), nullptr, kBlock, still, nullptr, 0);
        for (int i = 0; i < kBlock; i++) {
            const bool silent = std::fabs(l[(size_t)i]) < 0.004f && std::fabs(r[(size_t)i]) < 0.004f;
            quiet = silent ? quiet + 1 : 0;
            left.push_back(l[(size_t)i]);
            right.push_back(r[(size_t)i]);
            if (! silent) last = left.size();
        }
        if (quiet > kRate / 4 && left.size() > (size_t)(period * kRate) + kLatency) break;
    }
    left.erase(left.begin(), left.begin() + kLatency);                  // the picture starts where the drum does
    right.erase(right.begin(), right.begin() + kLatency);
    last = last > (size_t)kLatency ? last - kLatency : 0;

    const size_t hitLength = std::max(last, (size_t)(0.02 * kRate));
    const size_t end = std::min(std::max(hitLength, (size_t)(period * kRate)), left.size());
    out.hit = (float)hitLength / kRate;
    out.window = (float)end / kRate;

    std::vector<float> both(left.size());
    float top = kFull;
    for (size_t i = 0; i < left.size(); i++) {
        both[i] = 0.5f * (left[i] + right[i]);
        if (i < end) top = std::max({ top, std::fabs(left[i]), std::fabs(right[i]) });
    }
    const size_t drum = std::min(hitLength, end);
    columns(both, drum, 1.0f / top, out.lo, out.hi);
    columns(left, drum, 1.0f / top, out.llo, out.lhi);
    columns(right, drum, 1.0f / top, out.rlo, out.rhi);
    columns(both, end, 1.0f / top, out.longLo, out.longHi);
    auto traced = [&](size_t length, float* to) {
        for (int c = 0; c < Picture::kColumns; c++) {                    // one trace entry to a slice of 32 samples
            const size_t at = (length * (size_t)c / Picture::kColumns + kLatency / 2) / 32;
            to[c] = trace.empty() ? 0.0f : trace[std::min(at, trace.size() - 1)];
        }
    };
    traced(drum, out.lfo);
    traced(end, out.longLfo);

    // the drum before all of it, for the spectrum: its own oscillators or its sample
    {
        Voice voice;
        voice.prepare((float)kRate, sound);
        voice.trigger((float)kVelocity, 0);
        std::vector<float> raw;
        float a[64], sub[64];
        const float level = p[P_LEVEL] * p[P_LEVEL] * 1.5625f * 0.5f;       // as loud as it would come out bare
        while (raw.size() < 65536 && voice.active()) {
            voice.render(a, sub, 64, p, 1.0f, sample.get());
            for (int i = 0; i < 64; i++) raw.push_back((a[i] + sub[i]) * level);
        }
        float before[Picture::kBands], after[Picture::kBands];
        bands(raw, before);
        bands(both, after);
        float loudest = 1e-12f;
        for (float x : before) loudest = std::max(loudest, x);
        for (int b = 0; b < Picture::kBands; b++) {
            out.raw[b] = 10.0f * std::log10(before[b] / loudest + 1e-9f);
            out.done[b] = 10.0f * std::log10(after[b] / loudest + 1e-9f);
        }
    }

    // filter and EQ as curves
    {
        float hz[Picture::kBands], q[NPS];
        for (int b = 0; b < Picture::kBands; b++) hz[b] = Picture::bandHz(b);
        for (int i = 0; i < NPS; i++) q[i] = p[i];
        if (! fx) { q[P_FTYPE] = FLT_OFF; q[P_EQLO] = q[P_EQMID] = q[P_EQHI] = 0.5f; }
        Engine::toneCurve(q, (float)kRate, 1e9, hz, Picture::kBands, out.curve);
        const bool filtered = (int)std::lround(q[P_FTYPE]) != FLT_OFF;
        out.hasStart = filtered && std::fabs(q[P_FENV] - 0.5f) > 0.005f;
        if (out.hasStart) Engine::toneCurve(q, (float)kRate, 0, hz, Picture::kBands, out.start);
        out.hasSweep = filtered && (int)std::lround(q[P_LDEST]) == LD_CUTOFF && q[P_LDEPTH] > 0.001f;
        if (out.hasSweep) {
            const float cut = q[P_CUT], push = q[P_LDEPTH] * 0.4f;
            q[P_CUT] = std::max(cut - push, 0.0f);
            Engine::toneCurve(q, (float)kRate, 1e9, hz, Picture::kBands, out.low);
            q[P_CUT] = std::min(cut + push, 1.0f);
            Engine::toneCurve(q, (float)kRate, 1e9, hz, Picture::kBands, out.high);
        }
    }

    // the drive and the crusher on a plain tone, so their shape shows
    {
        set(sp(sound, P_FTYPE), FLT_OFF); set(sp(sound, P_EQLO), 0.5f); set(sp(sound, P_EQMID), 0.5f); set(sp(sound, P_EQHI), 0.5f);
        set(sp(sound, P_LDEST), LD_OFF); set(sp(sound, P_PAN), 0.5f); set(sp(sound, P_WIDTH), 0); set(sp(sound, P_LEVEL), 0.8f);
        constexpr float tone = 110.0f, amp = 0.8f;
        const float wave = kRate / tone;                                     // samples to one wave
        std::vector<float> in((size_t)(wave * 6)), made;
        for (size_t i = 0; i < in.size(); i++) in[i] = amp * std::sin(2 * kPi * (float)i / wave);
        engine.silence();
        engine.watch(sound, nullptr);
        engine.probe(in.data(), in.size());
        while (made.size() < in.size() + kLatency) {
            engine.process(l.data(), r.data(), nullptr, kBlock, still, nullptr, 0);
            made.insert(made.end(), l.begin(), l.end());
        }
        for (int i = 0; i < Picture::kShape; i++) {                          // the 4th and 5th waves, when it has settled
            const size_t at = (size_t)(wave * 3 + wave * 2 * (float)i / Picture::kShape);
            out.shapeIn[i] = in[at];
            out.shapeOut[i] = made[at + kLatency] * 2.0f;                    // the headroom taken back
        }
    }
    engine.probe(nullptr, 0);
    engine.watch(-1, nullptr);
}

} // namespace drum
