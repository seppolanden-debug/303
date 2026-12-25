// SPDX-License-Identifier: GPL-3.0-only
// The plugin's engine: the ACID-1 core (core/acid1.c, v303.c, fx.c) locked to a host's song position.
// Plain C++, no JUCE, so it can be tested on its own (test/engine_test.cpp). Not thread safe: the caller locks.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

extern "C" {
#include "acid1.h"
}

namespace acid {

// ---------------------------------------------------------------- parameters ---
// Knobs are 0..1, except Tune (semitones) and the stepped ones (their step number).
enum Param {
    pCutoff, pReso, pEnvMod, pDecay, pAccent, pTune, pWave, pCharacter,
    pFx0,                                   // the strip's 30 knobs, in fx.h's order
    pPedal = pFx0 + NFX, pMod, pPump, pDelayTime, pHallSize,
    pBypass, pMute, pGate, pThrowDelay, pThrowHall,
    pSeq, pPattern, pTranspose, pVary,
    kNumParams
};

struct ParamDef {
    const char* id;
    const char* name;
    float min, max, def;
    bool stepped;                           // whole numbers only
    std::vector<const char*> choices;       // names of the steps, if it has them
};
const std::vector<ParamDef>& paramDefs();

struct HostInfo {
    bool playing = false;
    bool hasPosition = false;
    double ppq = 0.0;                       // quarter notes since the song's start
    double bpm = 138.0;
};

struct Midi { int offset; uint8_t status, d1, d2; };

struct PatternSet {
    pattern_t pat[NPAT];
    uint8_t chain[16];
    int chainLength = 0;
};

// what the panel draws
struct Snapshot {
    bool running = false, hostLocked = false, hostPlaying = false, audition = false;
    int pos = -1, cur = 0, next = -1;
    float bpm = 138.f;
    int chainLength = 0; uint8_t chain[16] = {};
    pattern_t pattern = {};
    uint16_t hasNotes = 0;                  // a bit per pattern
    bool gateCut = false;
    float compDb = 0.f, pumpDb = 0.f;       // what the compressor and the pump take off now, dB (the FM-1's two meters)
    // the acid face
    float fbl = 0.f, cutHz = 500.f, noteHz = 55.f;
    bool accented = false;
    int16_t scope[2048] = {};
    uint32_t scopeWrite = 0;
    float sampleRate = 48000.f;
};

class Engine {
public:
    Engine();

    // may be called again with a new rate: the patterns and settings survive
    void prepare(double sampleRate);

    void setParam(int index, float value, bool immediately = false);
    float getParam(int index) const { return params[(size_t)index]; }

    // one block of mono audio; midi must be sorted by offset
    void process(float* out, int numSamples, const HostInfo& host, const Midi* midi, int numMidi);

    // the panel's own Play button, for when the host is stopped
    void setAudition(bool on) { audition = on; }
    bool isAuditioning() const { return audition; }

    // patterns
    void setStep(int pattern, int step, int flags, int pitch);
    void setLength(int pattern, int length);
    void setChain(const uint8_t* patterns, int count);
    void selectPattern(int pattern);        // stopped: at once; playing: after this pattern's last step
    void toolNewLine();
    void toolVary();
    void toolRotate(int direction);         // +1 left, -1 right
    void toolClear();
    bool undo();
    bool canUndo() const { return !history.empty(); }
    void copyPattern(int to);              // the current pattern onto another
    void setScale(int scale) { if (scale >= 0 && scale < NGEN) a->gen_scale = scale; }
    int scale() const { return a->gen_scale; }
    int currentPattern() const { return a->cur; }
    int queuedPattern() const { return a->next; }

    PatternSet patterns() const;
    void setPatterns(const PatternSet& set);

    void snapshot(Snapshot& s) const;

private:
    std::unique_ptr<acid1_t> a;
    std::unique_ptr<fx_t> fx;
    std::vector<float> params;
    std::vector<PatternSet> history;        // for undo
    int64_t lastEditAt = -1000000;
    int lastEditKey = -1;

    double sr = 48000.0;
    bool prepared = false;
    bool audition = false;
    bool locked = false;                    // following the host's position
    bool hostWasPlaying = false;
    double expectedPpq = 0.0;
    int64_t nextStep = 0;                   // host-locked: the next 16th to fire
    int64_t lastFired = 0;
    uint32_t ms = 0;
    double msFraction = 0.0;

    void remember(int editKey);             // the patterns as they are, before a change
    void pressTool(int blackKey);
    void applyParam(int index, float value, bool immediately);
    void stopSequencer();
    void startLocked(const HostInfo& host);
    void fireStep(int64_t step);
    void render(float* out, int numSamples);
    void midiEvent(const Midi& m);
};

} // namespace acid
