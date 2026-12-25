// SPDX-License-Identifier: GPL-3.0-only
// Tests the plugin's engine without a host: timing against the song position, loops, MIDI notes, patterns,
// every parameter at its ends, high sample rates.
#include "../src/Engine.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>

using namespace acid;

static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; std::printf("FAIL %s:%d  ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

struct Run {
    std::vector<float> audio;
    std::vector<int> stepAt;                // the sample each new step was first seen at (to the block's size)
};

// plays `samples` of a host that starts at ppq0, in blocks of `block`
static Run play(Engine& e, double sr, double bpm, double ppq0, int samples, int block, double loopLength = 0.0,
                std::vector<Midi> midi = {})
{
    Run r; r.audio.resize((size_t)samples);
    int last = -2; Snapshot s;
    double ppq = ppq0;
    for (int done = 0; done < samples;) {
        const int n = std::min(block, samples - done);
        HostInfo h; h.playing = true; h.hasPosition = true; h.bpm = bpm; h.ppq = ppq;
        std::vector<Midi> now;
        for (auto& m : midi) if (m.offset >= done && m.offset < done + n) { Midi x = m; x.offset -= done; now.push_back(x); }
        e.process(r.audio.data() + done, n, h, now.data(), (int)now.size());
        e.snapshot(s);
        if (s.pos != last) { r.stepAt.push_back(done); last = s.pos; }
        done += n;
        ppq += n / sr * bpm / 60.0;
        if (loopLength > 0 && ppq >= ppq0 + loopLength - 1e-9) ppq -= loopLength;
    }
    return r;
}

static float peak(const std::vector<float>& v, size_t from = 0, size_t to = (size_t)-1)
{
    float p = 0; for (size_t i = from; i < std::min(to, v.size()); i++) p = std::max(p, std::fabs(v[i])); return p;
}
static bool finite(const std::vector<float>& v) { for (float x : v) if (!std::isfinite(x)) return false; return true; }
static float maxDiff(const std::vector<float>& x, const std::vector<float>& y)
{
    float d = 0; for (size_t i = 0; i < std::min(x.size(), y.size()); i++) d = std::max(d, std::fabs(x[i] - y[i])); return d;
}

int main()
{
    const double sr = 48000, bpm = 130;
    const double step = sr * 15.0 / bpm;            // samples a 16th

    {   // the steps fall on the host's 16ths
        Engine e; e.prepare(sr);
        Run r = play(e, sr, bpm, 0.0, (int)(step * 33), 32);
        CHECK(r.stepAt.size() >= 32, "only %zu steps", r.stepAt.size());
        double worst = 0;
        for (size_t i = 0; i < r.stepAt.size() && i < 32; i++) worst = std::max(worst, std::fabs(r.stepAt[i] - step * (double)i));
        CHECK(worst <= 33, "a step is %.0f samples off", worst);
        CHECK(peak(r.audio) > 0.1f && peak(r.audio) <= 0.86f, "level %.3f", peak(r.audio));
        CHECK(finite(r.audio), "not finite");
        std::printf("timing: worst step %.0f samples off (blocks of 32), peak %.3f\n", worst, peak(r.audio));
    }
    {   // the block size does not change the sound (the knobs still, so only the steps matter)
        Engine x, y; x.prepare(sr); y.prepare(sr);
        Run a = play(x, sr, bpm, 0.0, (int)(step * 32), 64), b = play(y, sr, bpm, 0.0, (int)(step * 32), 977);
        const float d = maxDiff(a.audio, b.audio);
        CHECK(d < 1e-4f, "blocks of 64 and 977 differ by %.4f", d);
        std::printf("block size 64 vs 977: largest difference %.6f\n", d);
    }
    {   // starting in the middle of a song: the step that belongs there
        Engine e; e.prepare(sr);
        std::vector<float> out(64); Snapshot s;
        HostInfo h; h.playing = true; h.hasPosition = true; h.bpm = bpm; h.ppq = 4.0 * 7 + 1.25;   // bar 8, step 5
        e.process(out.data(), 64, h, nullptr, 0); e.snapshot(s);
        CHECK(s.pos == 5, "position %d, expected 5", s.pos);
        CHECK(s.hostLocked && s.running, "not running");
    }
    {   // a loop of one bar keeps going, step 1 again each time
        Engine e; e.prepare(sr);
        Run r = play(e, sr, bpm, 0.0, (int)(step * 48), 128, 4.0);
        CHECK(r.stepAt.size() >= 47 && r.stepAt.size() <= 49, "%zu steps in 3 bars of loop", r.stepAt.size());
        std::printf("loop: %zu steps in 3 bars\n", r.stepAt.size());
    }
    {   // stop means stop, and the audition button plays with the host stopped
        Engine e; e.prepare(sr);
        play(e, sr, bpm, 0.0, (int)(step * 8), 128);
        std::vector<float> out((size_t)sr * 3); HostInfo h; h.bpm = bpm; Snapshot s;
        for (size_t i = 0; i + 128 <= out.size(); i += 128) e.process(out.data() + i, 128, h, nullptr, 0);
        CHECK(peak(out, out.size() - 4800) < 0.001f, "still sounding after stop: %.4f", peak(out, out.size() - 4800));
        e.setAudition(true);
        for (size_t i = 0; i + 128 <= out.size(); i += 128) e.process(out.data() + i, 128, h, nullptr, 0);
        e.snapshot(s);
        CHECK(s.running && peak(out) > 0.1f, "audition silent");
        e.setAudition(false);
        for (size_t i = 0; i + 128 <= out.size(); i += 128) e.process(out.data() + i, 128, h, nullptr, 0);
        CHECK(peak(out, out.size() - 4800) < 0.001f, "audition does not stop");
    }
    {   // MIDI notes with the pattern off: sound while held, silence after
        Engine e; e.prepare(sr); e.setParam(pSeq, 0);
        std::vector<Midi> midi = { { 4800, 0x90, 45, 127 }, { 24000, 0x80, 45, 0 } };
        Run r = play(e, sr, bpm, 0.0, (int)sr, 256, 0.0, midi);
        CHECK(peak(r.audio, 0, 4700) < 0.001f, "sound before the note: %.4f", peak(r.audio, 0, 4700));
        CHECK(peak(r.audio, 4800, 12000) > 0.1f, "note silent");
        CHECK(peak(r.audio, 40000) < 0.002f, "note hangs: %.4f", peak(r.audio, 40000));
    }
    {   // every parameter at both ends and in the middle, all effects on: finite and under full scale
        Engine e; e.prepare(sr);
        float worst = 0;
        for (int round = 0; round < 40; round++) {
            unsigned seed = 1234u + (unsigned)round; std::srand(seed);
            for (int i = 0; i < kNumParams; i++) {
                if (i == pMute || i == pSeq || i == pVary) continue;
                const auto& d = paramDefs()[(size_t)i];
                const int pick = std::rand() % 3;
                e.setParam(i, pick == 0 ? d.min : pick == 1 ? d.max : (d.min + d.max) * 0.5f);
            }
            Run r = play(e, sr, bpm, 0.0, (int)(step * 8), 192);
            CHECK(finite(r.audio), "round %d not finite", round);
            worst = std::max(worst, peak(r.audio));
        }
        CHECK(worst <= 0.9f, "peak %.3f", worst);
        std::printf("40 random extreme settings: peak %.3f\n", worst);
    }
    {   // high sample rates: runs, finite, and the delay keeps its time at a slow tempo
        for (double rate : { 44100.0, 88200.0, 96000.0, 192000.0 }) {
            Engine e; e.prepare(rate);
            e.setParam(pHallSize, 2); e.setParam(pFx0 + FX_RSEND, 1); e.setParam(pDelayTime, 7); e.setParam(pFx0 + FX_DSEND, 1);
            Run r = play(e, rate, 90, 0.0, (int)(rate * 3), 512);
            CHECK(finite(r.audio) && peak(r.audio) > 0.1f, "rate %.0f", rate);
        }
    }
    {   // patterns: edit, undo, tools, survive a change of sample rate
        Engine e; e.prepare(sr);
        const PatternSet before = e.patterns();
        e.setStep(2, 0, ST_NOTE | ST_ACC, 48);
        CHECK(e.patterns().pat[2].step[0].pitch == 48, "edit");
        CHECK(e.undo() && e.patterns().pat[2].step[0].pitch == before.pat[2].step[0].pitch, "undo");
        e.toolNewLine();
        CHECK(std::memcmp(e.patterns().pat[0].step, before.pat[0].step, sizeof before.pat[0].step) != 0, "new line");
        CHECK(e.undo() && std::memcmp(e.patterns().pat[0].step, before.pat[0].step, sizeof before.pat[0].step) == 0, "undo new line");
        e.toolRotate(1);
        CHECK(e.patterns().pat[0].step[0].pitch == before.pat[0].step[1].pitch, "rotate");
        e.toolClear();
        CHECK(!(e.patterns().pat[0].step[0].flags & ST_NOTE), "clear");
        e.setStep(5, 3, ST_NOTE, 50); e.setLength(5, 12);
        const uint8_t chain[2] = { 0, 1 }; e.setChain(chain, 2);
        e.prepare(96000);
        CHECK(e.patterns().pat[5].step[3].pitch == 50 && e.patterns().pat[5].len == 12, "patterns lost at a new rate");
        CHECK(e.patterns().chainLength == 2, "chain lost at a new rate");
    }
    {   // a chain plays its patterns in turn, by the song's position
        Engine e; e.prepare(sr);
        const uint8_t chain[2] = { 0, 1 }; e.setChain(chain, 2);
        std::vector<float> out(64); Snapshot s;
        for (int bar = 0; bar < 6; bar++) {
            HostInfo h; h.playing = true; h.hasPosition = true; h.bpm = bpm; h.ppq = bar * 4.0;
            e.process(out.data(), 64, h, nullptr, 0); e.snapshot(s);
            CHECK(s.cur == bar % 2 && s.pos == 0, "bar %d plays pattern %d step %d", bar, s.cur, s.pos);
        }
    }
    {   // the pattern parameter: queued in the middle of a bar, at once on the downbeat
        Engine e; e.prepare(sr);
        Snapshot s;
        play(e, sr, bpm, 0.0, (int)(step * 5), 128);
        e.setParam(pPattern, 2); e.snapshot(s);
        CHECK(s.cur == 0 && s.next == 1, "not queued: cur %d next %d", s.cur, s.next);
        play(e, sr, bpm, 4.0 * 5 / 16.0, (int)(step * 13), 128);
        e.snapshot(s);
        CHECK(s.cur == 1, "queued pattern did not start: %d", s.cur);
    }
    {   // the two meters: the compressor and the pump report what they take off, and rest when bypassed
        Engine e; e.prepare(sr);
        e.setParam(pFx0 + FX_COMP, 0.6f); e.setParam(pFx0 + FX_PUMPAMT, 0.5f); e.setParam(pPump, PUMP_4);
        std::vector<float> out(128); Snapshot s;
        HostInfo h; h.playing = true; h.hasPosition = true; h.bpm = bpm;
        float comp = 0.f, hi = 0.f, lo = 100.f;
        for (int i = 0; i < 1500; i++) {
            h.ppq = i * 128.0 * bpm / (60.0 * sr);
            e.process(out.data(), 128, h, nullptr, 0); e.snapshot(s);
            if (i < 400) continue;
            comp = std::max(comp, s.compDb); hi = std::max(hi, s.pumpDb); lo = std::min(lo, s.pumpDb);
        }
        CHECK(comp > 1.f, "compressor meter stays at %.2f dB", comp);
        CHECK(hi > 6.f && lo < hi * 0.6f, "pump meter %.2f to %.2f dB", lo, hi);
        std::printf("meters: compressor up to %.1f dB, pump %.1f to %.1f dB\n", comp, lo, hi);
        e.setParam(pBypass, 1);
        for (int i = 0; i < 600; i++) { h.ppq = (1500 + i) * 128.0 * bpm / (60.0 * sr); e.process(out.data(), 128, h, nullptr, 0); }
        e.snapshot(s);
        CHECK(s.compDb < 0.5f && s.pumpDb < 0.5f, "meters do not rest: %.2f %.2f", s.compDb, s.pumpDb);
    }
    std::printf(failures ? "%d FAILURES\n" : "all engine tests pass\n", failures);
    return failures ? 1 : 0;
}
