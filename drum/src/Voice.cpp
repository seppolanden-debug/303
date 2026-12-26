// SPDX-License-Identifier: GPL-3.0-only
#include "Voice.h"
#include <algorithm>
#include <cmath>

namespace drum {

namespace {

constexpr float kPi = 3.14159265f;
inline float two(float x) { return std::exp2(x); }
inline float decayPerSample(float t60, float sr) { return std::exp(-6.9078f / (std::max(t60, 0.001f) * sr)); }
inline float tauPerSample(float tau, float sr) { return std::exp(-1.0f / (std::max(tau, 0.0002f) * sr)); }
inline float onePole(float hz, float sr) { return 1.0f - std::exp(-2.0f * kPi * std::min(hz, 0.45f * sr) / sr); }
inline float sine(double phase) { return std::sin(2.0f * kPi * (float)(phase - std::floor(phase))); }
inline float drive(float x, float amount) { const float k = 1.0f + amount * 5.0f; return std::tanh(k * x) / std::tanh(k); }

// a square without the aliasing its edges would make (polyBLEP)
inline float square(double& phase, float inc)
{
    phase += inc;
    if (phase >= 1.0) phase -= std::floor(phase);
    const float p = (float)phase;
    auto blep = [inc](float x) {
        if (x < inc) { x /= inc; return x + x - x * x - 1.0f; }
        if (x > 1.0f - inc) { x = (x - 1.0f) / inc; return x * x + x + x + 1.0f; }
        return 0.0f;
    };
    float half = p + 0.5f; if (half >= 1.0f) half -= 1.0f;
    return (p < 0.5f ? 1.0f : -1.0f) + blep(p) - blep(half);
}

} // namespace

void Svf::set(float hz, float q, float sr)
{
    hz = std::min(std::max(hz, 10.0f), 0.45f * sr);
    g = std::tan(kPi * hz / sr);
    k = 1.0f / std::max(q, 0.1f);
    a1 = 1.0f / (1.0f + g * (g + k)); a2 = g * a1; a3 = g * a2;
}

void Voice::prepare(float sampleRate, int which)
{
    sr = sampleRate;
    sound = which;
    noise.x = 0x2545F491u * (uint32_t)(which * 2 + 3);
    stop();
}

void Voice::stop()
{
    live = choked = false;
    t = 0; env = env2 = penv = cenv = fast = 0; chokeGain = 1;
    lp1 = lp2 = last = tail = lastSub = tailSub = peak = 0;
    for (auto& p : ph) p = 0;
    pos = 0;
    f1.reset(); f2.reset(); f3.reset();
}

void Voice::trigger(float velocity, int semitones)
{
    // what is still sounding fades out in half a millisecond under the new hit, so a retrigger does not click
    tail = last; tailSub = lastSub;
    vel = velocity; semis = semitones;
    amp = std::pow(std::max(velocity, 1.0f) / 100.0f, 1.6f);
    live = true; choked = false; chokeGain = 1;
    t = 0;
    env = env2 = penv = cenv = fast = 1;
    pos = 0;
    if (sound == BD || sound == TOM) { ph[0] = 0; lp1 = 0; }
    if (sound == SD) { ph[0] = ph[1] = 0; }
}

void Voice::choke() { if (live) choked = true; }

void Voice::render(float* out, float* sub, int n, const float* p, float pitchMul, const Sample* sample)
{
    for (int i = 0; i < n; i++) out[i] = sub[i] = 0;
    if (live) {
        if (p[P_SOURCE] >= 0.5f) { if (sample != nullptr && ! sample->data.empty()) play(out, n, p, pitchMul, *sample); else live = false; }
        else synth(out, sub, n, p, pitchMul);
    }
    const float fade = tauPerSample(0.0005f, sr), choke = tauPerSample(0.006f, sr);
    float high = 0;
    for (int i = 0; i < n; i++) {
        float x = out[i], s = sub[i];
        if (choked) { chokeGain *= choke; x *= chokeGain; s *= chokeGain; }
        tail *= fade; tailSub *= fade;
        last = x + tail; lastSub = s + tailSub;
        out[i] = last; sub[i] = lastSub;
        high = std::max(high, std::fabs(last + lastSub));
    }
    peak = std::max(peak, high);
    if (choked && chokeGain < 1e-4f) live = choked = false;
}

void Voice::play(float* out, int n, const float* p, float pitchMul, const Sample& s)
{
    const double size = (double)s.data.size();
    const double step = s.rate / sr * (double)(two((p[P_B0] - 0.5f) * 2.0f + semis / 12.0f) * pitchMul);
    const double start = std::min((double)p[P_START], 0.99) * size;
    const bool back = p[P_REVERSE] >= 0.5f;
    const bool whole = p[P_B1] > 0.995f;
    const float kd = whole ? 1.0f : decayPerSample(0.03f * two(p[P_B1] * 7.0f), sr);
    const float a = onePole(200.0f * two(p[P_B7] * 6.8f), sr);
    for (int i = 0; i < n; i++, t++) {
        const double at = back ? size - 1.001 - start - pos : start + pos;
        if (at < 0.0 || at >= size - 1.0) { live = false; break; }
        const auto j = (size_t)at;
        const float frac = (float)(at - (double)j);
        float x = s.data[j] + (s.data[j + 1] - s.data[j]) * frac;
        const float ramp = std::min(1.0f, t / (0.001f * sr));
        lp1 += a * (x - lp1);
        out[i] = (p[P_B7] > 0.995f ? x : lp1) * env * ramp * amp;
        env *= kd;
        pos += step;
        if (env < 1e-4f) { live = false; break; }
    }
}

void Voice::synth(float* out, float* sub, int n, const float* p, float pitchMul)
{
    const float tune = p[P_B0], decay = p[P_B1], c = p[P_B2], d = p[P_B3], e = p[P_B4], f = p[P_B5], g = p[P_B6], tone = p[P_B7];
    const float note = two(semis / 12.0f) * pitchMul;
    const float hard = std::min(vel / 100.0f, 1.27f);

    switch (sound) {
    case BD: {
        const float f0 = 30.0f * two(tune * 1.5f) * note;
        const float t60 = 0.08f * two(decay * 5.0f);
        const float kd = decayPerSample(t60, sr), ks = decayPerSample(t60 * 1.4f, sr);
        const float depth = 0.3f * c + 6.7f * c * c;
        const float kp = tauPerSample(0.006f * two(d * 4.0f), sr), kc = tauPerSample(0.0014f, sr);
        const float a = onePole(180.0f * two(tone * 6.6f), sr);
        for (int i = 0; i < n; i++, t++) {
            ph[0] += f0 * (1.0f + depth * penv) / sr;
            const float s = sine(ph[0]);
            const float ramp = std::min(1.0f, t / (0.0004f * sr));
            float body = g > 0.001f ? drive(s, g) : s;
            float click = 0;
            if (cenv > 1e-4f) click = (0.6f * noise.next() + 0.5f * sine(1900.0 * t / sr)) * cenv * e * hard * 1.4f;
            lp1 += a * (body * env * ramp + click - lp1);
            out[i] = lp1 * amp * 0.82f;
            sub[i] = s * env2 * f * ramp * amp * 0.62f;
            env *= kd; env2 *= ks; penv *= kp; cenv *= kc;
        }
        if (env < 1e-4f && env2 < 1e-4f) live = false;
        break;
    }
    case SD: {
        const float fa = 130.0f * two(tune * 1.2f) * note, fb = fa * 1.62f;
        const float kb = decayPerSample(0.05f + decay * 0.30f, sr), kn = decayPerSample(0.05f * two(decay * 4.0f), sr);
        const float kr = decayPerSample(0.07f * two(decay * 4.0f), sr), kp = tauPerSample(0.008f, sr), kc = tauPerSample(0.002f, sr);
        f1.set(700.0f * two(tone * 2.6f), 0.7f, sr);
        f2.set(5200.0f * two(tone * 0.6f), 2.5f, sr);
        const float a = onePole(3500.0f * two(tone * 2.6f), sr);
        for (int i = 0; i < n; i++, t++) {
            const float bend = 1.0f + 1.4f * e * penv;
            ph[0] += fa * bend / sr; ph[1] += fb * bend / sr;
            float body = sine(ph[0]) + (0.25f + f) * sine(ph[1]) * env2;
            body = drive(body * 0.7f, g) * env;
            float lp, bp, hp, lp2_, rattle, hp2;
            const float w = noise.next();
            f1.tick(w, lp, bp, hp);
            lp1 += a * (hp - lp1);
            f2.tick(w, lp2_, rattle, hp2);
            const float wires = rattle * d * env2 * (0.75f + 0.5f * std::fabs(sine(ph[0])));
            const float click = cenv * e * w * 0.5f * hard;
            const float ramp = std::min(1.0f, t / (0.0003f * sr));
            out[i] = (body * 0.62f + lp1 * c * 1.15f * fast + wires * 1.1f + click) * ramp * amp * 0.78f;
            env *= kb; env2 *= kr; fast *= kn; penv *= kp; cenv *= kc;
        }
        if (env < 1e-4f && env2 < 1e-4f && fast < 1e-4f) live = false;
        break;
    }
    case TOM: {
        const float f0 = 70.0f * two(tune * 2.0f) * note;
        const float t60 = 0.1f * two(decay * 4.0f);
        const float kd = decayPerSample(t60, sr), kn = decayPerSample(t60 * 0.35f, sr);
        const float depth = 1.8f * c * c + 0.2f * c;
        const float kp = tauPerSample(0.02f * two(d * 3.6f), sr), kc = tauPerSample(0.0018f, sr);
        const float a = onePole(300.0f * two(tone * 5.8f), sr);
        f1.set(f0 * 3.2f, 1.2f, sr);
        for (int i = 0; i < n; i++, t++) {
            ph[0] += f0 * (1.0f + depth * penv) / sr;
            float body = sine(ph[0]);
            if (g > 0.001f) body = drive(body, g);
            float lp, bp, hp;
            f1.tick(noise.next(), lp, bp, hp);
            const float ramp = std::min(1.0f, t / (0.0004f * sr));
            const float click = cenv * e * noise.next() * 0.7f * hard;
            lp1 += a * (body * env * ramp + bp * f * env2 * 2.2f + click - lp1);
            out[i] = lp1 * amp * 0.85f;
            env *= kd; env2 *= kn; penv *= kp; cenv *= kc;
        }
        if (env < 1e-4f) live = false;
        break;
    }
    case CP: {
        const int claps = 2 + (int)std::lround(d * 4.0f);
        const int gap = std::max(1, (int)((0.005f + c * 0.015f) * sr));
        const float kb = tauPerSample(0.0075f - e * 0.0058f, sr), kt = decayPerSample(0.05f * two(decay * 4.0f), sr);
        const float fc = 700.0f * two(tune * 1.6f) * note;
        f1.set(fc, 1.6f, sr);
        f2.set(fc * 0.45f, 1.4f, sr);
        f3.set(120.0f * two(tone * 3.6f), 0.7f, sr);
        const float a = onePole(2500.0f * two(tone * 3.0f), sr);
        for (int i = 0; i < n; i++, t++) {
            if (t % gap == 0 && t / gap < claps) cenv = 1;
            if (t == gap * (claps - 1)) env = 1;
            const bool tailing = t >= gap * (claps - 1);
            const float shape = cenv + (tailing ? env * f * 0.75f : 0.0f);
            float lp, bp, hp, lpb, bpb, hpb, lpc, bpc, hpc;
            const float w = noise.next();
            f1.tick(w, lp, bp, hp);
            f2.tick(w, lpb, bpb, hpb);
            f3.tick((bp + bpb * g) * shape, lpc, bpc, hpc);
            lp1 += a * (hpc - lp1);
            out[i] = lp1 * amp * 2.8f;
            cenv *= kb; if (tailing) env *= kt;
        }
        if (t > gap * claps && env < 1e-4f && cenv < 1e-4f) live = false;
        break;
    }
    case CB: {
        const float k = two((tune - 0.5f) * 1.5f) * note;
        const float inc1 = 540.0f * k / sr, inc2 = 800.0f * k * (1.0f + (c - 0.5f) * 0.25f) / sr;
        const float kd = decayPerSample(0.05f * two(decay * 4.5f), sr), kf = tauPerSample(0.009f, sr);
        f1.set(880.0f * k * two((tone - 0.5f) * 2.0f), 0.9f + f * 6.0f, sr);
        const float w1 = 1.3f - d, w2 = 0.3f + d;
        for (int i = 0; i < n; i++, t++) {
            float x = 0.5f * (square(ph[0], inc1) * w1 + square(ph[1], inc2) * w2);
            if (g > 0.001f) x = drive(x, g);
            float lp, bp, hp;
            f1.tick(x, lp, bp, hp);
            const float shape = env * 0.75f + fast * e * 1.2f * hard;
            const float ramp = std::min(1.0f, t / (0.0005f * sr));
            out[i] = bp * shape * ramp * amp * 1.85f;
            env *= kd; fast *= kf;
        }
        if (env < 1e-4f) live = false;
        break;
    }
    default: {          // the two hats and the cymbal: six squares, as the 808 has them, and noise
        static const float freq[6] = { 205.3f, 304.4f, 369.6f, 522.7f, 540.0f, 800.0f };
        static const float off[6] = { -0.061f, 0.043f, -0.019f, 0.071f, -0.047f, 0.029f };
        const float k = two((tune - 0.5f) * 1.5f) * note * (sound == CY ? 0.92f : 1.0f);
        float inc[6];
        for (int j = 0; j < 6; j++) inc[j] = std::min(0.45f, freq[j] * k * (1.0f + (f - 0.5f) * off[j] * 2.5f) / sr);
        const float t60 = sound == CH ? 0.02f * two(decay * 3.8f) : sound == OH ? 0.1f * two(decay * 3.9f) : 0.35f * two(decay * 3.7f);
        const float kd = decayPerSample(t60, sr), ksz = decayPerSample(t60 * (sound == CY ? 0.7f : 1.3f), sr);
        const float kf = tauPerSample(sound == CY ? 0.035f : 0.006f, sr);
        const float attack = std::max(0.0003f, g * g * 0.09f) * sr;
        f1.set((sound == CY ? 6200.0f : 8200.0f) * two((tone - 0.5f) * 1.2f), sound == CY ? 0.8f : 1.4f, sr);
        f2.set((sound == CY ? 3600.0f : 6400.0f) * two((tone - 0.5f) * 1.2f), 0.8f, sr);
        f3.set(10500.0f, 0.8f, sr);
        for (int i = 0; i < n; i++, t++) {
            float s[6];
            for (int j = 0; j < 6; j++) s[j] = square(ph[j], inc[j]);
            const float sum = (s[0] + s[1] + s[2] + s[3] + s[4] + s[5]) * (1.0f / 6.0f);
            const float ring = (s[0] * s[5] + s[1] * s[4] + s[2] * s[3]) * (1.0f / 3.0f);
            const float w = noise.next();
            const float src = sum + (ring - sum) * c + w * d * 0.9f;
            float lp, bp, hp, lpb, bpb, hpb, lpc, bpc, hpc;
            f1.tick(src, lp, bp, hp);
            f2.tick(bp, lpb, bpb, hpb);
            f3.tick(w, lpc, bpc, hpc);
            float shape = env * 0.8f + fast * 0.35f * hard;
            if (sound == CY) shape *= 1.0f + 0.25f * f * sine(6.3 * t / sr) * (1.0f - env);
            const float ramp = std::min(1.0f, t / attack);
            out[i] = (hpb * shape * 2.6f + hpc * e * env2 * 0.22f) * ramp * amp * (sound == CY ? 1.15f : sound == CH ? 1.35f : 1.1f);
            env *= kd; env2 *= ksz; fast *= kf;
        }
        if (env < 1e-4f && env2 < 1e-4f) live = false;
        break;
    }
    }
}

} // namespace drum
