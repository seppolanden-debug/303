// SPDX-License-Identifier: GPL-3.0-only
// Plays the five starting patterns, each with its kit, into a WAV:  demo out.wav
#include "Engine.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>

using namespace drum;

int main(int argc, char** argv)
{
    if (argc < 2) return 1;
    const double sr = 48000, bpm[NKIT] = { 130, 124, 134, 142, 120 };
    std::vector<float> all;
    for (int kit = 0; kit < NKIT; kit++) {
        auto e = std::make_unique<Engine>(); e->prepare(sr);
        std::vector<float> v(NPARAM);
        for (int i = 0; i < NPARAM; i++) v[(size_t)i] = e->param(i);
        kitValues(kit, v.data());
        for (int i = 0; i < NPARAM; i++) if (kitSets(i)) e->setParam(i, v[(size_t)i]);
        e->setParam(gp(G_PATTERN), (float)(kit + 1));
        const int total = (int)(4 * 4 * 60.0 / bpm[kit] * sr);          // four bars
        const int tail = kit == NKIT - 1 ? (int)(sr * 3) : 0;
        std::vector<float> l(512), r(512);
        for (int at = 0; at < total + tail; at += 512) {
            HostInfo h; h.playing = at < total; h.hasPosition = true; h.bpm = bpm[kit]; h.ppq = at / sr * h.bpm / 60.0;
            const int n = std::min(512, total + tail - at);
            e->process(l.data(), r.data(), nullptr, n, h, nullptr, 0);
            for (int i = 0; i < n; i++) { all.push_back(l[(size_t)i]); all.push_back(r[(size_t)i]); }
        }
    }
    FILE* f = std::fopen(argv[1], "wb");
    if (! f) return 1;
    const uint32_t bytes = (uint32_t)(all.size() * 2), rate = (uint32_t)sr;
    auto u32 = [&](uint32_t x) { std::fwrite(&x, 4, 1, f); };
    auto u16 = [&](uint16_t x) { std::fwrite(&x, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f); u32(36 + bytes); std::fwrite("WAVEfmt ", 1, 8, f); u32(16); u16(1); u16(2); u32(rate); u32(rate * 4); u16(4); u16(16);
    std::fwrite("data", 1, 4, f); u32(bytes);
    for (float x : all) u16((uint16_t)(int16_t)std::lround(std::max(-1.0f, std::min(1.0f, x)) * 32767.0f));
    std::fclose(f);
    std::printf("%.1f s\n", all.size() / 2 / sr);
    return 0;
}
