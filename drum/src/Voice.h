// SPDX-License-Identifier: GPL-3.0-only
// The eight synthesized drums, and the sample player that can stand in for any of them.
#pragma once
#include "Params.h"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace drum {

struct Sample {                 // mono, at its own rate
    std::vector<float> data;
    double rate = 48000.0;
    std::string name;
};

struct Noise {
    uint32_t x = 0x2545F491u;
    float next() { x ^= x << 13; x ^= x >> 17; x ^= x << 5; return (float)(int32_t)x * (1.0f / 2147483648.0f); }
};

struct Svf {                    // Zavalishin's TPT state-variable filter
    float s1 = 0, s2 = 0, g = 0, k = 1, a1 = 1, a2 = 0, a3 = 0;
    void set(float hz, float q, float sr);
    void reset() { s1 = s2 = 0; }
    void tick(float x, float& lp, float& bp, float& hp)
    {
        const float v3 = x - s2, v1 = a1 * s1 + a2 * v3, v2 = s2 + a2 * s1 + a3 * v3;
        s1 = 2 * v1 - s1; s2 = 2 * v2 - s2;
        lp = v2; bp = v1 * k; hp = x - k * v1 - v2;
    }
};

class Voice {
public:
    void prepare(float sampleRate, int sound);
    void trigger(float velocity, int semitones);    // velocity 1..127
    void choke();
    void stop();
    bool active() const { return live; }
    // n samples; out is the drum, sub the bass drum's clean low layer (nothing from the other sounds).
    // p: this sound's NPS knobs, with the step's locks and the LFO on them already
    void render(float* out, float* sub, int n, const float* p, float pitchMul, const Sample* sample);
    float level() const { return peak; }            // for the panel's lights
    void fadePeak() { peak *= 0.85f; }

private:
    void synth(float* out, float* sub, int n, const float* p, float pitchMul);
    void play(float* out, int n, const float* p, float pitchMul, const Sample& s);

    float sr = 48000;
    int sound = 0;
    bool live = false, choked = false;
    double ph[6] = {}, pos = 0;
    int t = 0;                                      // samples since the hit
    float amp = 1, vel = 100;                       // the hit's loudness and how hard
    int semis = 0;
    float env = 0, env2 = 0, penv = 0, cenv = 0, fast = 0, chokeGain = 1;
    float lp1 = 0, lp2 = 0;
    float last = 0, tail = 0, lastSub = 0, tailSub = 0, peak = 0;
    Noise noise;
    Svf f1, f2, f3;
};

} // namespace drum
