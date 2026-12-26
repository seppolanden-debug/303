// SPDX-License-Identifier: GPL-3.0-only
// What the sound page's screen draws: one hit of one sound, run through its whole chain by a second engine that nobody
// hears, so a picture cannot differ from the sound. Delay, reverb and the master are left out.
#pragma once
#include "Engine.h"
#include <memory>

namespace drum {

struct Picture {
    static constexpr int kColumns = 248, kBands = 80, kShape = 220;

    float hit = 0, window = 0;          // seconds: how long the drum sounds, and what the LFO's page shows (longer for a slow one)
    float lo[kColumns] = {}, hi[kColumns] = {};                          // both sides together; 1 is the top of the screen
    float llo[kColumns] = {}, lhi[kColumns] = {}, rlo[kColumns] = {}, rhi[kColumns] = {};
    float lfo[kColumns] = {};           // -1..1, shape times depth times fade, over the drum
    float longLo[kColumns] = {}, longHi[kColumns] = {}, longLfo[kColumns] = {};      // the same over the LFO's page
    float lfoHz = 0;
    float shapeIn[kShape] = {}, shapeOut[kShape] = {};                   // two waves of a test tone, before and after drive and crush
    float raw[kBands] = {}, done[kBands] = {};                           // the drum's spectrum before and after; dB, 0: raw's loudest
    float curve[kBands] = {};           // filter and EQ, dB
    float start[kBands] = {};           // the same as the hit starts, when the filter's envelope moves it
    float low[kBands] = {}, high[kBands] = {};                           // the two ends of the LFO's sweep of the cutoff
    bool hasStart = false, hasSweep = false;

    static float bandHz(int i);
};

class Preview {
public:
    // knobs: all NPARAM of them; bpm for a synced LFO
    void compute(const float* knobs, int sound, std::shared_ptr<const Sample>, double bpm, Picture&);
private:
    Engine engine;
};

} // namespace drum
