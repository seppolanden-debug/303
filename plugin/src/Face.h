// SPDX-License-Identifier: GPL-3.0-only
// The acid face's movement, as the device's screen draws it (core/screen.c): spiral eyes that turn with the cutoff,
// a mouth that is two periods of the note, a glow from the resonance, a kick on an accent. Plain C++.
#pragma once
#include "Engine.h"
#include <algorithm>
#include <cstdlib>

namespace acid {

struct Face {
    float level = 0.f, phi = 1.5708f, shakeX = 0.f, shakeY = 0.f;
    float mouth[63] = {};
    float glow = 0.f;
    double kickAt = -10.0, last = -1.0;
    int lastPos = -1;
    uint32_t noise = 2463534242u;

    void update(const Snapshot& s, float resonance, double seconds)
    {
        double dt = last < 0 ? 0.0 : seconds - last;
        if (dt < 0.0 || dt > 0.1) dt = 0.0;
        last = seconds;
        if (!s.running) {                                   // at rest: a smile, lit by the RESO knob
            level = resonance < 0.5f ? 1.f : 1.f + std::floor((resonance - 0.5f) * 6.f + 0.5f);
            phi = 1.5708f; shakeX = shakeY = 0.f; glow = 0.f; lastPos = -1;
            for (int i = 0; i < 63; i++) {
                const float x = (float)(i - 31), u = x / 31.f;
                mouth[i] = 9.f + 10.f * (1.f - u * u) + 2.5f * std::sin(x * 0.42f);
            }
            return;
        }
        float ring = std::min(1.f, std::max(0.f, (s.fbl - 0.25f) / 0.3f));
        const float cut = std::max(30.f, s.cutHz);
        const float bright = std::min(1.f, std::max(0.3f, std::log2(cut / 250.f) / 4.f));
        const float g = ring * bright;
        glow += (g > glow ? 0.6f : 0.15f) * (g - glow);
        level = 2.f + std::floor(7.f * glow + 0.5f);
        const float cn = std::min(1.f, std::max(0.f, std::log2(cut / 100.f) / 6.f));
        phi = std::fmod(phi + (float)dt * 6.2831853f * (s.bpm / 240.f) * (0.5f + 2.5f * cn), 6.2831853f);
        if (s.pos != lastPos) { lastPos = s.pos; if (s.accented) kickAt = seconds; }
        const float since = (float)(seconds - kickAt);
        const float kick = since < 0.15f ? 2.f * (1.f - since / 0.15f) : 0.f;
        const float amp = std::max(kick, glow > 0.75f ? 1.f : 0.f);
        noise ^= noise << 13; noise ^= noise >> 17; noise ^= noise << 5;
        shakeX = amp * ((float)((noise >> 8) & 255u) / 127.5f - 1.f);
        shakeY = amp * ((float)((noise >> 16) & 255u) / 127.5f - 1.f);
        // the mouth: two periods of the note from a rising zero crossing (the scope holds every 2nd sample)
        const float f0 = s.noteHz > 20.f ? s.noteHz : 55.f, per = 0.5f * s.sampleRate / f0;
        const int w = std::min(1024, std::max(64, (int)(2.f * per)));
        const uint32_t end = s.scopeWrite;
        uint32_t start = end - (uint32_t)w - 1u;
        const int search = std::min(900, (int)per);
        for (int k = 0; k < search; k++) {
            const uint32_t j = start - (uint32_t)k;
            if (s.scope[(j - 1u) & 2047u] < 0 && s.scope[j & 2047u] >= 0) { start = j; break; }
        }
        int pk = 0;
        for (int k = 0; k < w; k += 2) pk = std::max(pk, std::abs((int)s.scope[(start + (uint32_t)k) & 2047u]));
        const float a = pk > 80 ? (3.f + 4.f * glow) / (float)pk : 0.f;
        for (int i = 0; i < 63; i++) {
            const float u = (float)(i - 31) / 31.f, x = (float)s.scope[(start + (uint32_t)(i * w / 62)) & 2047u];
            mouth[i] = 9.f + 10.f * (1.f - u * u) - a * x;
        }
    }
};

} // namespace acid
