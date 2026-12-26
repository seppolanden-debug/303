// SPDX-License-Identifier: GPL-3.0-only
// The drum engine alone: does each sound play, is the timing right, do the step features do what they say.
#include "Engine.h"
#include "Preview.h"
#include <chrono>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

using namespace drum;

static int failed = 0;
#define CHECK(c, ...) do { if (! (c)) { failed++; std::printf("FAIL %s:%d  ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

struct Out { std::vector<float> l, r; };

static float peak(const std::vector<float>& v) { float p = 0; for (float x : v) p = std::max(p, std::fabs(x)); return p; }
static float rms(const std::vector<float>& v) { double s = 0; for (float x : v) s += (double)x * x; return (float)std::sqrt(s / std::max<size_t>(v.size(), 1)); }
static bool finite(const std::vector<float>& v) { for (float x : v) if (! std::isfinite(x)) return false; return true; }

// run for n samples in blocks; host null = the host is stopped
static Out run(Engine& e, int n, int block, const HostInfo* host, std::vector<Midi> midi = {})
{
    Out o { std::vector<float>((size_t)n), std::vector<float>((size_t)n) };
    for (int at = 0; at < n;) {
        const int len = std::min(block, n - at);
        HostInfo h;
        if (host) { h = *host; h.ppq = host->ppq + at / 48000.0 * host->bpm / 60.0; }
        if (host && h.looping) { const double span = h.loopEnd - h.loopStart; while (h.ppq >= h.loopEnd) h.ppq -= span; }
        std::vector<Midi> here;
        for (const auto& m : midi) if (m.offset >= at && m.offset < at + len) { Midi x = m; x.offset -= at; here.push_back(x); }
        e.process(o.l.data() + at, o.r.data() + at, nullptr, len, h, here.data(), (int)here.size());
        at += len;
    }
    return o;
}

// no master effects, no sends, nothing that smears the onset
static void dry(Engine& e)
{
    for (int g : { G_PUMP, G_COMP, G_DRIVE, G_BITS, G_RATE }) e.setParam(gp(g), 0);
    e.setParam(gp(G_DTIME), 0); e.setParam(gp(G_RSIZE), 0); e.setParam(gp(G_TILT), .5f); e.setParam(gp(G_DJF), .5f);
    for (int s = 0; s < NSOUND; s++) e.setParam(sp(s, P_WIDTH), 0);
}
static void empty(Engine& e) { auto s = std::make_unique<PatternSet>(); e.setPatterns(*s); }
static Step on(int vel = 100) { Step s; s.on = 1; s.vel = (uint8_t)vel; return s; }

// where hits begin: a jump out of quiet
static std::vector<int> onsets(const std::vector<float>& v, float threshold = 0.02f, int hold = 2400)
{
    std::vector<int> at;
    int quietFor = hold;
    for (size_t i = 0; i < v.size(); i++) {
        if (std::fabs(v[i]) > threshold) { if (quietFor >= hold) at.push_back((int)i); quietFor = 0; }
        else quietFor++;
    }
    return at;
}

static void sounds()
{
    std::printf("sound        peak    rms(0.2s)  length(-60 dB)\n");
    for (int s = 0; s < NSOUND; s++) {
        auto e = std::make_unique<Engine>(); e->prepare(48000); empty(*e); dry(*e);
        e->setParam(sp(s, P_WIDTH), 0); e->setParam(sp(s, P_PAN), .5f);
        e->hit(s, 100);
        Out o = run(*e, 48000 * 6, 256, nullptr);
        int last = 0; for (size_t i = 0; i < o.l.size(); i++) if (std::fabs(o.l[i]) > 0.001f) last = (int)i;
        std::vector<float> head(o.l.begin(), o.l.begin() + 9600);
        std::printf("%-11s %6.3f  %8.4f   %6.0f ms\n", soundName[s], peak(o.l), rms(head), last / 48.0);
        CHECK(finite(o.l) && finite(o.r), "%s not finite", soundName[s]);
        CHECK(peak(o.l) > 0.15f && peak(o.l) < 0.95f, "%s peak %f", soundName[s], peak(o.l));
        CHECK(std::fabs(o.l[0]) < 0.01f && peak({ o.l.end() - 4800, o.l.end() }) < 0.001f, "%s does not start and end quiet", soundName[s]);
    }
}

static void drives()
{
    std::printf("\ndrive level against the clean bass drum (rms of the first 0.25 s):\n");
    for (int s : { (int)BD, (int)SD, (int)CH }) {
        float clean = 0;
        for (int mode = 0; mode < NDRV; mode++) {
            std::printf("  %-3s mode %d:", soundShort[s], mode);
            for (float amt : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f }) {
                auto e = std::make_unique<Engine>(); e->prepare(48000); empty(*e); dry(*e);
                e->setParam(sp(s, P_DRVTYPE), (float)mode); e->setParam(sp(s, P_DRVAMT), amt); e->setParam(sp(s, P_B5), s == BD ? 0 : .5f);
                e->hit(s, 100);
                Out o = run(*e, 12000, 256, nullptr);
                const float r = rms(o.l);
                if (mode == 0 && amt == 0) clean = r;
                std::printf("  %5.2f", r / clean);
                CHECK(finite(o.l), "drive %d not finite", mode);
                CHECK(r / clean > 0.45f && r / clean < 2.2f, "%s drive %d amount %.2f level %.2f of clean", soundShort[s], mode, amt, r / clean);
            }
            std::printf("\n");
        }
    }
}

static void polarity()
{
    // a parallel drive mix must add, not cancel
    for (int mode : { DRV_WARM, DRV_BX, DRV_RAT }) {
        auto level = [&](float mix) {
            auto e = std::make_unique<Engine>(); e->prepare(48000); empty(*e); dry(*e);
            e->setParam(sp(BD, P_DRVTYPE), (float)mode); e->setParam(sp(BD, P_DRVAMT), .2f); e->setParam(sp(BD, P_DRVMIX), mix);
            e->setParam(sp(BD, P_B5), 0);
            e->hit(BD, 100);
            return rms(run(*e, 12000, 256, nullptr).l);
        };
        const float a = level(0), b = level(1), half = level(.5f);
        std::printf("drive %d: dry %.3f, half %.3f, wet %.3f\n", mode, a, half, b);
        CHECK(half > 0.6f * 0.5f * (a + b), "drive %d cancels when mixed in parallel: %.3f %.3f %.3f", mode, a, half, b);
    }
}

static void timing()
{
    for (int block : { 32, 441, 512, 4096 }) {
        auto e = std::make_unique<Engine>(); e->prepare(48000); empty(*e); dry(*e);
        for (int i : { 0, 4, 8, 12 }) e->setStep(0, CH, i, on());
        HostInfo h; h.playing = true; h.hasPosition = true; h.bpm = 120; h.ppq = 0;
        Out o = run(*e, 48000 * 4, block, &h);                    // two bars
        const auto at = onsets(o.l, 0.02f, 4800);
        CHECK(at.size() == 8, "block %d: %zu hits, wanted 8", block, at.size());
        for (size_t i = 0; i < at.size() && i < 8; i++)
            CHECK(std::abs(at[i] - (int)(i * 24000 + kLatency)) <= 20, "block %d: hit %zu at %d, wanted %zu", block, i, at[i], i * 24000 + kLatency);
    }
}

static int count(Engine& e, int bars, int block = 512, double from = 0, const HostInfo* loop = nullptr)
{
    HostInfo h; h.playing = true; h.hasPosition = true; h.bpm = 120; h.ppq = from;
    if (loop) h = *loop;
    Out o = run(e, 96000 * bars, block, &h);
    return (int)onsets(o.l, 0.02f, 600).size();
}

static void stepFeatures()
{
    auto fresh = [] { auto e = std::make_unique<Engine>(); e->prepare(48000); empty(*e); dry(*e); return e; };
    { auto e = fresh(); Step s = on(); s.rep = 4; e->setStep(0, CH, 0, s); e->setParam(sp(CH, P_B1), 0);
      const int n = count(*e, 1); CHECK(n == 4, "4 repeats gave %d hits", n); }
    { auto e = fresh(); Step s = on(); s.rep = 1; e->setStep(0, CH, 4, s); e->setParam(sp(CH, P_B1), 0);
      HostInfo h; h.playing = true; h.hasPosition = true; h.bpm = 120;
      const auto at = onsets(run(*e, 48000, 256, &h).l, 0.02f, 300);
      CHECK(at.size() == 2 && std::abs((at.size() == 2 ? at[1] - at[0] : 0) - 1152) < 60, "flam: %zu hits", at.size()); }
    { auto e = fresh(); Step s = on(); s.cond = 8; e->setStep(0, CH, 0, s); const int n = count(*e, 4); CHECK(n == 2, "1:2 over 4 bars gave %d", n); }
    { auto e = fresh(); Step s = on(); s.cond = 16; e->setStep(0, CH, 0, s); const int n = count(*e, 8); CHECK(n == 2, "4:4 over 8 bars gave %d", n); }
    { auto e = fresh(); Step s = on(); s.cond = 17; e->setStep(0, CH, 4, s); const int n = count(*e, 4); CHECK(n == 1, "'first' gave %d", n); }
    { auto e = fresh(); Step s = on(); s.cond = 19; e->setStep(0, CH, 0, s); CHECK(count(*e, 2) == 0, "fill played without Fill");
      e->setParam(gp(G_FILL), 1); auto f = fresh(); f->setStep(0, CH, 0, s); f->setParam(gp(G_FILL), 1); CHECK(count(*f, 2) == 2, "fill did not play with Fill"); }
    { auto e = fresh(); Step s = on(); s.cond = 4; e->setStep(0, CH, 0, s); const int n = count(*e, 64, 2048); CHECK(n > 18 && n < 46, "50%% gave %d of 64", n); }
    // nudged early and late, and swung
    for (int nudge : { -40, 40 }) {
        auto e = fresh(); Step s = on(); s.nudge = (int8_t)nudge; e->setStep(0, CH, 4, s);
        HostInfo h; h.playing = true; h.hasPosition = true; h.bpm = 120;
        const auto at = onsets(run(*e, 96000, 300, &h).l, 0.02f, 300);
        CHECK(at.size() == 1 && std::abs(at[0] - (24000 + nudge * 60 + kLatency)) <= 20, "nudge %d: %d", nudge, at.empty() ? -1 : at[0]);
    }
    { auto e = fresh(); Step s = on(); s.nudge = -30; e->setStep(0, CH, 0, s); const int n = count(*e, 4); CHECK(n == 5, "an early downbeat: %d hits in 4 bars", n); }   // bar 5's falls inside
    // a row of its own length turns against the bar: 12 against 16, over three bars there are four starts
    { auto e = fresh(); e->setStep(0, CH, 0, on()); e->setRowLength(0, CH, 12); const int n = count(*e, 3); CHECK(n == 4, "12-step row: %d", n); }
    // the host looping one bar: no doubles at the seam, and 1:2 still alternates
    for (int nudge : { 0, -30, 30 }) {
        auto e = fresh(); Step s = on(); s.nudge = (int8_t)nudge; e->setStep(0, CH, 0, s);
        Step t = on(); t.cond = 8; e->setStep(0, CH, 8, t);
        HostInfo h; h.playing = true; h.hasPosition = true; h.bpm = 120; h.looping = true; h.loopStart = 0; h.loopEnd = 4;
        const int n = count(*e, 4, 512, 0, &h);
        const int wanted = nudge < 0 ? 7 : 6;      // nudged early, the fifth bar's downbeat falls inside the four
        CHECK(n == wanted, "looped bar, nudge %d: %d hits, wanted %d", nudge, n, wanted);
    }
    // a chain: pattern 1 then 2
    { auto e = fresh(); e->setStep(0, CH, 0, on()); e->setStep(1, CH, 0, on()); e->setStep(1, CH, 8, on());
      const uint8_t list[2] = { 0, 1 }; e->setChain(list, 2); const int n = count(*e, 4); CHECK(n == 6, "chain 1,2 twice: %d", n); }
    // a change of pattern waits for the bar line
    { auto e = fresh(); e->setStep(1, CH, 0, on()); e->setStep(1, CH, 4, on());
      HostInfo h; h.playing = true; h.hasPosition = true; h.bpm = 120;
      run(*e, 24000, 512, &h); e->setParam(gp(G_PATTERN), 2);
      h.ppq = 1; Out o = run(*e, 168000, 512, &h);                // to the end of bar 2
      const auto at = onsets(o.l, 0.02f, 600);
      CHECK(at.size() == 2 && std::abs(at[0] - (72000 + kLatency)) < 30, "pattern switch: %zu hits, first at %d", at.size(), at.empty() ? -1 : at[0]); }
    // a locked knob holds for its own hit only
    { auto e = fresh(); e->setParam(sp(CH, P_LEVEL), .8f); Step s = on(); s.lock[0] = { P_LEVEL, 0 };
      e->setStep(0, CH, 0, s); e->setStep(0, CH, 8, on());
      const int n = count(*e, 1); CHECK(n == 1, "a level lock at 0 should silence only its own step: %d", n); }
    // the preview, with the host stopped
    { auto e = fresh(); e->setStep(0, CH, 0, on()); e->setAudition(true); Out o = run(*e, 192000, 512, nullptr);
      CHECK(onsets(o.l, 0.02f, 600).size() >= 2, "audition did not play"); }
}

static void stereo()
{
    auto render = [](float width, int s) {
        auto e = std::make_unique<Engine>(); e->prepare(48000); empty(*e); dry(*e);
        e->setParam(sp(s, P_PAN), .5f); e->setParam(sp(s, P_WIDTH), width);
        e->hit(s, 100);
        return run(*e, 24000, 256, nullptr);
    };
    for (int s : { (int)CH, (int)OH, (int)CY, (int)CP }) {
        const Out narrow = render(0, s), wide = render(1, s);
        float diff = 0, monoErr = 0;
        for (size_t i = 0; i < wide.l.size(); i++) {
            diff = std::max(diff, std::fabs(wide.l[i] - wide.r[i]));
            monoErr = std::max(monoErr, std::fabs((wide.l[i] + wide.r[i]) - (narrow.l[i] + narrow.r[i])));
        }
        std::printf("%-3s width 1: left-right %.3f, mono changed by %.6f\n", soundShort[s], diff, monoErr);
        CHECK(diff > 0.05f, "width does nothing on %s", soundShort[s]);
        CHECK(monoErr < 0.002f, "width changes %s in mono by %f", soundShort[s], monoErr);
        for (size_t i = 0; i < narrow.l.size(); i++) if (std::fabs(narrow.l[i] - narrow.r[i]) > 1e-4f) { CHECK(false, "%s is not centred at width 0", soundShort[s]); break; }
    }
}

static void stress()
{
    // every knob anywhere, every sound with every feature, odd block sizes and rates: nothing breaks
    std::srand(7);
    auto rnd = [] { return (float)std::rand() / (float)RAND_MAX; };
    for (double sr : { 44100.0, 48000.0, 96000.0, 192000.0 }) {
        auto e = std::make_unique<Engine>(); e->prepare(sr);
        for (int round = 0; round < 40; round++) {
            const auto& defs = paramDefs();
            for (int i = 0; i < NPARAM; i++) {
                if (i == gp(G_PATTERN) || i == gp(G_RUN)) continue;
                const float v = defs[(size_t)i].min + rnd() * (defs[(size_t)i].max - defs[(size_t)i].min);
                e->setParam(i, defs[(size_t)i].stepped ? std::round(v) : rnd() < .1f ? defs[(size_t)i].max : rnd() < .1f ? defs[(size_t)i].min : v);
            }
            for (int s = 0; s < NSOUND; s++) {
                Step st = on(1 + std::rand() % 127); st.rep = (uint8_t)(std::rand() % NREP); st.cond = (uint8_t)(std::rand() % NCOND);
                st.nudge = (int8_t)(std::rand() % 101 - 50); st.lock[0] = { (uint8_t)(std::rand() % NPS), (uint8_t)(std::rand() % 128) };
                e->setStep(0, s, std::rand() % 16, st);
                e->hit(s, 1 + std::rand() % 127);
            }
            std::vector<float> l(2048), r(2048);
            HostInfo h; h.playing = round % 3 != 0; h.hasPosition = true; h.bpm = 60 + rnd() * 180; h.ppq = rnd() * 64;
            const int n = 1 + std::rand() % 2048;
            e->process(l.data(), r.data(), nullptr, n, h, nullptr, 0);
            const bool ok = finite(l) && finite(r) && peak(l) <= 1.0f && peak(r) <= 1.0f;
            CHECK(ok, "rate %.0f round %d: peak %f %f", sr, round, peak(l), peak(r));
            if (! ok) break;
        }
    }
}

static void extras()
{
    auto e = std::make_unique<Engine>(); e->prepare(48000); empty(*e); dry(*e);
    // MIDI, both ways
    auto one = [&](uint8_t status, uint8_t note) { Engine& x = *e; Out o = run(x, 9600, 256, nullptr, { { 100, status, note, 100 } }); run(x, 96000 * 2, 512, nullptr); return o; };
    CHECK(peak(one(0x99, 36).l) > 0.2f, "note 36 is silent");
    CHECK(peak(one(0x99, 42).l) > 0.1f, "note 42 is silent");
    CHECK(peak(one(0x99, 100).l) < 0.001f, "an unmapped note sounds");
    e->setParam(gp(G_MIDI), 1);
    CHECK(peak(one(0x90, 60).l) > 0.2f, "channel 1 is silent");
    CHECK(peak(one(0x95, 60).l) > 0.1f, "channel 6 is silent");
    CHECK(peak(one(0x9A, 60).l) < 0.001f, "channel 11 sounds");
    // a sample in a slot
    auto s = std::make_shared<Sample>(); s->rate = 44100; s->data.resize(22050);
    for (size_t i = 0; i < s->data.size(); i++) s->data[i] = 0.5f * std::sin((float)i * 0.05f);
    e->setSample(BD, s); e->setParam(sp(BD, P_SOURCE), 1); e->setParam(sp(BD, P_B1), 1); e->setParam(gp(G_MIDI), 0); e->setParam(sp(BD, P_DRVTYPE), 0);
    Out o = one(0x90, 36); CHECK(peak(o.l) > 0.15f, "the sample is silent");
    e->setParam(sp(BD, P_REVERSE), 1); o = one(0x90, 36); CHECK(peak(o.l) > 0.15f, "the reversed sample is silent");
    e->setSample(BD, nullptr); o = one(0x90, 36); CHECK(peak(o.l) < 0.001f, "an empty slot sounds");
    // separate outputs
    auto f = std::make_unique<Engine>(); f->prepare(48000); empty(*f); dry(*f);
    f->setParam(sp(SD, P_OUTBUS), 1);
    std::vector<float> l(4800), r(4800), own((size_t)4800 * 16);
    float* aux[16]; for (int i = 0; i < 16; i++) aux[i] = own.data() + 4800 * i;
    f->hit(SD, 100); HostInfo h;
    f->process(l.data(), r.data(), aux, 4800, h, nullptr, 0);
    std::vector<float> sd(aux[2 * SD], aux[2 * SD] + 4800);
    CHECK(peak(sd) > 0.15f && peak(l) < 0.001f, "own output: %f on it, %f on main", peak(sd), peak(l));
    // the pattern as notes
    auto g = std::make_unique<Engine>();
    const auto notes = g->render(4);
    CHECK(notes.size() > 80, "render gave %zu notes", notes.size());
}

// the screen's picture must follow the knobs
static void screen()
{
    auto e = std::make_unique<Engine>();
    std::vector<float> k((size_t)NPARAM);
    for (int i = 0; i < NPARAM; i++) k[(size_t)i] = e->param(i);
    auto pv = std::make_unique<Preview>();
    auto draw = [&](int s) { auto p = std::make_unique<Picture>(); pv->compute(k.data(), s, nullptr, 128.0, *p); return p; };
    auto apart = [](const float* a, const float* b, int n) { float d = 0; for (int i = 0; i < n; i++) d = std::max(d, std::fabs(a[i] - b[i])); return d; };
    constexpr int C = Picture::kColumns, B = Picture::kBands, S = Picture::kShape;

    for (int s = 0; s < NSOUND; s++) {
        const auto a = draw(s), b = draw(s);
        float top = 0; for (int i = 0; i < C; i++) top = std::max(top, a->hi[i]);
        CHECK(top > 0.3f && top <= 1.0f && a->hit > 0.02f && a->window >= a->hit * 0.99f, "%s picture: top %f, %f s of %f", soundName[s], top, a->hit, a->window);
        CHECK(apart(a->lo, b->lo, C) == 0 && apart(a->hi, b->hi, C) == 0, "%s picture flickers: %f", soundName[s], apart(a->hi, b->hi, C));
    }
    const auto plain = draw(BD);
    auto with = [&](std::initializer_list<std::pair<int, float>> turns) {
        const auto was = k;
        for (auto& t : turns) k[(size_t)sp(BD, t.first)] = t.second;
        auto p = draw(BD);
        k = was;
        return p;
    };
    const auto lp = with({ { P_FTYPE, (float)FLT_LP }, { P_CUT, 0.3f } });
    CHECK(apart(plain->hi, lp->hi, C) > 0.02f && lp->curve[B - 1] < -30 && std::fabs(lp->curve[0]) < 1, "filter: %f %f %f", apart(plain->hi, lp->hi, C), lp->curve[B - 1], lp->curve[0]);
    const auto eq = with({ { P_EQHI, 1.0f } });
    CHECK(eq->curve[B - 1] > 10 && std::fabs(eq->curve[0]) < 1, "eq curve: %f", eq->curve[B - 1]);
    const auto lfo = with({ { P_LDEST, (float)LD_LEVEL }, { P_LDEPTH, 1.0f }, { P_LSPEED, 0.85f } });
    float lo = 0, hi = 0; for (int i = 0; i < C; i++) { lo = std::min(lo, lfo->lfo[i]); hi = std::max(hi, lfo->lfo[i]); }
    CHECK(hi > 0.9f && lo < -0.9f && apart(plain->hi, lfo->hi, C) > 0.1f, "lfo: %f to %f, wave moved %f", lo, hi, apart(plain->hi, lfo->hi, C));
    const auto idle = with({ { P_LDEPTH, 1.0f }, { P_LSPEED, 0.85f } });                  // goes nowhere: drawn, not heard
    CHECK(apart(plain->hi, idle->hi, C) == 0 && apart(plain->lfo, idle->lfo, C) > 0.5f, "idle lfo: %f", apart(plain->hi, idle->hi, C));
    const auto slow = with({ { P_LDEST, (float)LD_PITCH }, { P_LSPEED, 0.0f } });
    CHECK(slow->window > 3.9f && slow->window > slow->hit, "slow lfo window %f, hit %f", slow->window, slow->hit);
    for (int mode = DRV_WARM; mode < NDRV; mode++) {
        const auto d = with({ { P_DRVTYPE, (float)mode }, { P_DRVAMT, 0.8f }, { P_DRVMIX, 1.0f } });
        CHECK(apart(d->shapeOut, d->shapeIn, S) > 0.05f, "drive %d does not show: %f", mode, apart(d->shapeOut, d->shapeIn, S));
    }
    CHECK(apart(plain->shapeOut, plain->shapeIn, S) > 0.0f, "no tone");          // (the bass drum's kit has warm drive)
    const auto clean = with({ { P_DRVTYPE, (float)DRV_OFF } });
    CHECK(apart(clean->shapeOut, clean->shapeIn, S) < 0.03f, "the tone is not clean with the drive off: %f", apart(clean->shapeOut, clean->shapeIn, S));
    const auto wide = with({ { P_PAN, 0.1f } });
    float l = 0, r = 0; for (int i = 0; i < C; i++) { l = std::max(l, wide->lhi[i]); r = std::max(r, wide->rhi[i]); }
    CHECK(l > 3 * r, "pan does not show: %f %f", l, r);

    // what a picture costs while a knob is turned
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 10; i++) draw(i % NSOUND);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 10;
    k[(size_t)sp(CY, P_B1)] = 1.0f; k[(size_t)sp(CY, P_LSPEED)] = 0.0f;
    const auto t1 = std::chrono::steady_clock::now();
    draw(CY);
    std::printf("a picture: %.0f ms, the longest %.0f ms\n", ms, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count());
}

int main()
{
    screen();
    sounds();
    drives();
    polarity();
    stereo();
    timing();
    stepFeatures();
    extras();
    stress();
    std::printf(failed ? "\n%d checks FAILED\n" : "\nall checks passed\n", failed);
    return failed ? 1 : 0;
}
