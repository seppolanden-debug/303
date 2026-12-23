// SPDX-License-Identifier: GPL-3.0-only
// The plugin's own layer, driven as a host drives it: a transport, MIDI, controllers, and a saved project.
#include "Editor.h"
#include "Processor.h"
#include <array>
#include <cstdio>
#if JUCE_WINDOWS
 #define NOMINMAX
 #define WIN32_LEAN_AND_MEAN
 #include <windows.h>
#endif

static int failures = 0;
#define CHECK(c, ...) do { if (!(c)) { std::printf("FAIL line %d: ", __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); failures++; } } while (0)

struct Transport : juce::AudioPlayHead {
    bool playing = false;
    double ppq = 0.0, bpm = 138.0;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p;
        p.setIsPlaying(playing); p.setBpm(bpm); p.setPpqPosition(ppq);
        return p;
    }
};

struct Result { float peak = 0.f; double rms = 0.0; };

static Result run(AcidProcessor& a, Transport& t, double seconds, juce::MidiBuffer first = {})
{
    const double sr = 48000.0;
    juce::AudioBuffer<float> buffer(2, 512);
    Result r;
    double sum = 0.0;
    int count = 0;
    bool sent = false;
    for (int i = 0; i < (int)(seconds * sr / 512); i++) {
        juce::MidiBuffer midi;
        if (!sent) { midi = first; sent = true; }
        a.processBlock(buffer, midi);
        for (int n = 0; n < 512; n++) {
            const float v = buffer.getSample(0, n);
            CHECK(std::isfinite(v), "not a number");
            CHECK(v == buffer.getSample(1, n), "the channels differ");
            r.peak = std::max(r.peak, std::abs(v));
            sum += (double)v * v; count++;
        }
        if (t.playing) t.ppq += 512.0 / sr * t.bpm / 60.0;
        if (failures > 20) break;
    }
    r.rms = count ? std::sqrt(sum / count) : 0.0;
    return r;
}

static juce::MidiBuffer one(const juce::MidiMessage& m) { juce::MidiBuffer b; b.addEvent(m, 0); return b; }

int main()
{
    juce::ScopedJuceInitialiser_GUI juceRunning;
    using namespace acid;

    Transport t;
    AcidProcessor a;
    a.setPlayHead(&t);
    a.enableAllBuses();
    a.prepareToPlay(48000.0, 512);

    auto idle = run(a, t, 1.0);
    CHECK(idle.peak < 1e-4f, "sound with the transport stopped: %g", idle.peak);
    t.playing = true;
    auto playing = run(a, t, 4.0);
    CHECK(playing.rms > 0.01 && playing.peak <= 1.0f, "playing: rms %g peak %g", playing.rms, playing.peak);
    std::printf("playing: rms %.3f, peak %.3f\n", playing.rms, playing.peak);
    t.playing = false;
    run(a, t, 3.0);
    auto after = run(a, t, 1.0);
    CHECK(after.peak < 1e-3f, "still sounding 3 s after stop: %g", after.peak);

    // controllers move parameters; a program change picks a pattern
    run(a, t, 0.05, one(juce::MidiMessage::controllerEvent(1, 74, 127)));
    CHECK(a.value(pCutoff) > 0.999f, "CC74: cutoff %g", a.value(pCutoff));
    run(a, t, 0.05, one(juce::MidiMessage::controllerEvent(1, 104, 64)));
    CHECK(std::abs(a.value(pTune)) < 1e-4f, "CC104 64: tune %g", a.value(pTune));
    run(a, t, 0.05, one(juce::MidiMessage::controllerEvent(1, 70, 127)));
    CHECK((int)a.value(pWave) == 1, "CC70: wave %g", a.value(pWave));
    run(a, t, 0.05, one(juce::MidiMessage::programChange(1, 1)));
    CHECK((int)a.value(pPattern) == 2, "program change: pattern %g", a.value(pPattern));
    CHECK(a.withEngine([](Engine& e) { return e.currentPattern(); }) == 1, "the engine is not on pattern 2");

    // a played note, with the pattern switched off
    a.setValue(pSeq, 0.f);
    auto note = run(a, t, 0.5, one(juce::MidiMessage::noteOn(1, 36, (juce::uint8)100)));
    CHECK(note.rms > 0.01, "a played note is silent: %g", note.rms);
    run(a, t, 0.1, one(juce::MidiMessage::noteOff(1, 36)));

    // the project: everything comes back
    a.setValue(pReso, 0.25f);
    a.setValue(pPattern, 3.f);
    run(a, t, 0.05);
    a.withEngine([](Engine& e) {
        e.setStep(2, 0, ST_NOTE | ST_ACC, 50);
        e.setStep(2, 1, ST_NOTE | ST_SLIDE, 62);
        e.setLength(2, 7);
        const uint8_t chain[3] = { 2, 0, 1 };
        e.setChain(chain, 3);
        e.setScale(3);
    });
    a.layout = 2;
    juce::MemoryBlock saved;
    a.getStateInformation(saved);

    AcidProcessor b;
    b.setPlayHead(&t);
    b.enableAllBuses();
    b.prepareToPlay(44100.0, 512);
    b.setStateInformation(saved.getData(), (int)saved.getSize());
    for (int i = 0; i < kNumParams; i++) CHECK(std::abs(a.value(i) - b.value(i)) < 1e-4f, "parameter %s: %g, was %g", paramDefs()[(size_t)i].id, b.value(i), a.value(i));
    const auto pa = a.withEngine([](Engine& e) { return e.patterns(); });
    const auto pb = b.withEngine([](Engine& e) { return e.patterns(); });
    for (int p = 0; p < NPAT; p++) {
        CHECK(pa.pat[p].len == pb.pat[p].len, "pattern %d length", p + 1);
        CHECK(std::memcmp(pa.pat[p].step, pb.pat[p].step, sizeof pa.pat[p].step) == 0, "pattern %d steps", p + 1);
    }
    CHECK(pb.chainLength == 3 && pb.chain[0] == 2 && pb.chain[1] == 0 && pb.chain[2] == 1, "chain: %d", pb.chainLength);
    CHECK(b.layout.load() == 2, "layout %d", b.layout.load());
    CHECK(b.withEngine([](Engine& e) { return e.scale(); }) == 3, "scale");
    run(b, t, 0.2);
    CHECK(b.withEngine([](Engine& e) { return e.patterns().chainLength; }) == 3, "the chain is lost on the first block");

    // the pattern as a MIDI file, for dragging onto a track
    {
        AcidProcessor c;
        c.prepareToPlay(48000.0, 512);
        c.withEngine([](Engine& e) {
            for (int s = 0; s < 16; s++) e.setStep(0, s, 0, 36);
            e.setStep(0, 0, ST_NOTE | ST_ACC, 36);                  // step 1: accented
            e.setStep(0, 1, ST_NOTE | ST_SLIDE, 38);                // step 2 slides into step 3
            e.setStep(0, 2, ST_NOTE, 41);
            e.setStep(0, 4, ST_NOTE | ST_SLIDE, 43);                // step 5 slides to the same note: a tie
            e.setStep(0, 5, ST_NOTE, 43);
            e.setLength(0, 8);
        });
        c.setValue(pTranspose, 2.f);
        const auto file = DragPattern(c).writeMidi();
        juce::MidiFile midi;
        juce::FileInputStream in(file);
        CHECK(in.openedOk() && midi.readFrom(in), "no MIDI file");
        CHECK(midi.getNumTracks() == 1 && midi.getTimeFormat() == 960, "tracks or time format");
        std::vector<std::array<int, 4>> got;                        // start, end, note, velocity
        if (midi.getNumTracks() == 1) {
            auto track = *midi.getTrack(0);
            track.updateMatchedPairs();
            for (auto* ev : track)
                if (ev->message.isNoteOn())
                    got.push_back({ (int)ev->message.getTimeStamp(), ev->noteOffObject ? (int)ev->noteOffObject->message.getTimeStamp() : -1,
                                    ev->message.getNoteNumber(), ev->message.getVelocity() });
            CHECK((int)track.getEndTime() == 8 * 240, "length %g", track.getEndTime());
        }
        const std::vector<std::array<int, 4>> want = { { 0, 120, 38, 120 }, { 240, 510, 40, 90 }, { 480, 600, 43, 90 }, { 960, 1320, 45, 90 } };
        CHECK(got == want, "%d notes", (int)got.size());
        if (got != want) for (auto& n : got) std::printf("  start %d end %d note %d velocity %d\n", n[0], n[1], n[2], n[3]);
        file.deleteFile();
    }

   #if JUCE_WINDOWS
    // the panel in the real WebView2: the page must load and speak to the plugin
    {
        AcidProcessor c;
        c.prepareToPlay(48000.0, 512);
        std::unique_ptr<juce::AudioProcessorEditor> editor(c.createEditor());
        editor->addToDesktop(0);
        editor->setVisible(true);
        auto* panel = dynamic_cast<AcidEditor*>(editor.get());
        const auto until = juce::Time::getMillisecondCounter() + 60000u;
        while (panel != nullptr && ! panel->pageReady() && juce::Time::getMillisecondCounter() < until) {
            MSG m;
            while (PeekMessage(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessage(&m); }
            juce::Thread::sleep(10);
        }
        CHECK(panel != nullptr && panel->pageReady(), "the panel's page did not load");
        if (panel != nullptr && panel->pageReady()) std::printf("the panel loaded in WebView2\n");
    }
   #endif

    const char junk[] = "this is not a project";
    b.setStateInformation(junk, (int)sizeof junk);
    run(b, t, 0.1);

    std::printf(failures ? "%d failures\n" : "all plugin tests pass\n", failures);
    return failures ? 1 : 0;
}
