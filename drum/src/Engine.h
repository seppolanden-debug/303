// SPDX-License-Identifier: GPL-3.0-only
// DRUM-1 without JUCE: the sequencer, the eight sounds' chains and the master. The plugin calls it, the tests too.
#pragma once
#include "Analog.h"
#include "Params.h"
#include "Voice.h"
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace drum {

constexpr int NPAT = 16, NSTEP = 64, NLOCK = 4, NCHAIN = 16;
constexpr int NREP = 7;            // one, flam, 2, 3, 4, 6, 8
constexpr int NCOND = 21;          // always, 7 chances, 1:2 2:2, 1:3..3:3, 1:4..4:4, first, not first, fill, not fill
constexpr int kLatency = 2 * AN_LATENCY;

struct Lock { uint8_t p = 255, v = 0; };      // a knob of this sound, and where it stands for this one hit
struct Step {
    uint8_t on = 0, vel = 100, rep = 0, cond = 0;
    int8_t nudge = 0;                          // -50..50, % of a step early or late
    Lock lock[NLOCK];
};
struct Pattern {
    uint8_t len = 16;
    uint8_t rowLen[NSOUND] = {};               // 0: as long as the pattern
    Step step[NSOUND][NSTEP];
};
struct PatternSet {
    Pattern pat[NPAT];
    uint8_t chainLength = 0, chain[NCHAIN] = {};
};
void factoryPatterns(PatternSet&);

struct HostInfo {
    bool playing = false, hasPosition = false, looping = false;
    double ppq = 0, bpm = 128, loopStart = 0, loopEnd = 0;
};
struct Midi { int offset; uint8_t status, d1, d2; };
struct NoteEvent { double step; int sound, vel; };      // for the MIDI file

struct Snapshot {
    bool hostPlaying = false, audition = false, running = false;
    int cur = 0, next = -1;
    int pos[NSOUND] = {};                       // the step each row is on, -1 stopped
    long step = -1;                             // where the song, or Play, is in 16ths; -1 stopped
    float level[NSOUND] = {};
    float compDb = 0, pumpDb = 0, out = 0;
};

class Engine {
public:
    Engine();
    ~Engine();
    void prepare(double sampleRate);
    void setParam(int i, float v);
    float param(int i) const { return knob[(size_t)i]; }

    // left and right, n samples. aux: 16 pointers (a left and a right for each sound) or null
    void process(float* left, float* right, float* const* aux, int n, const HostInfo&, const Midi* events, int count);

    const PatternSet& patterns() const { return *set; }
    void setPatterns(const PatternSet&);
    void setStep(int p, int sound, int step, const Step&);
    void setLength(int p, int len);
    void setRowLength(int p, int sound, int len);
    void selectPattern(int p);                  // at the next bar line while playing
    int currentPattern() const { return cur; }
    void setChain(const uint8_t* list, int n);
    void copyPattern(int to);
    void clearRow(int sound);
    void clearPattern();
    void rotateRow(int sound, int by);
    bool canUndo() const { return ! undoList.empty(); }
    void undo();
    void keepForUndo();

    void setAudition(bool on);
    bool auditioning() const { return audition; }
    void hit(int sound, int velocity);          // the panel's Hit
    void setSample(int sound, std::shared_ptr<const Sample>);
    std::shared_ptr<const Sample> sample(int sound) const { return samples[(size_t)sound]; }
    void snapshot(Snapshot&);
    std::vector<NoteEvent> render(int bars) const;      // the current pattern (or chain) as notes

    // for the panel's screen (Preview.cpp), which runs an engine of its own, out of earshot
    void silence();                                     // every tail, LFO and noise back to the start
    void watch(int sound, std::vector<float>* lfoTrace);  // write down that sound's LFO (-1..1 by depth), even while it goes nowhere
    void probe(const float* tone, size_t n);            // the watched sound's drive, filter and so on get this instead of its drum
    // what the filter and the EQ do at each of n frequencies, in dB. p: the sound's knobs; since: samples after the hit
    static void toneCurve(const float* p, float sampleRate, double since, const float* hz, int n, float* db);

private:
    struct Hit { int offset; int sound; float vel; int semis; Lock lock[NLOCK]; };
    struct Chain;
    struct Master;

    void addHit(int offset, int sound, float vel, int semis, const Lock* locks);
    void sequence(int n, const HostInfo&);
    template <class Emit> void stepHits(long k, long kc, long m, double flam, Emit&&) const;
    void start(const Hit&);
    void renderSlice(float* l, float* r, float* const* aux, int offset, int n, double bpm);
    bool allowed(const Step&, int sound, long m, int len) const;
    const Pattern& patternFor(long m, long& startOfIt) const;

    float sr = 48000;
    std::vector<float> knob;
    std::unique_ptr<PatternSet> set;
    std::vector<std::unique_ptr<Pattern>> undoList;
    std::vector<int> undoIndex;
    std::array<std::shared_ptr<const Sample>, NSOUND> samples;
    std::array<Voice, NSOUND> voices;
    std::array<std::unique_ptr<Chain>, NSOUND> chains;
    std::unique_ptr<Master> master;
    std::array<std::array<Lock, NLOCK>, NSOUND> held;

    // the transport
    bool audition = false, hostPlaying = false, running = false;
    double songStep = -1;                       // the host's place in 16ths, pattern on or off
    double auditionStep = 0, lastEnd = 0, blockStart = 0;
    long wrap = 0, runStart = 0, patternStart = 0, switchAt = 0;
    long loopLo = 0, loopHi = 0;
    int cur = 0, queued = -1, chainPos = 0;
    int lastPatternKnob = 1;
    double stepsPerSample = 0;

    int watched = -1;
    std::vector<float>* trace = nullptr;
    const float* probeTone = nullptr;
    size_t probeLeft = 0;

    std::vector<Hit> hits, manual;
};

} // namespace drum
