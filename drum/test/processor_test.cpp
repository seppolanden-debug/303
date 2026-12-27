// SPDX-License-Identifier: GPL-3.0-only
// The plugin's own layer, driven as a host drives it: a transport, MIDI, the panel's messages, and a saved project.
#include "Editor.h"
#include "Processor.h"
#include <cstdio>
#include <cstring>
#if ! JUCE_WINDOWS
 #include <csignal>
#endif
#if JUCE_WINDOWS
 #define NOMINMAX
 #define WIN32_LEAN_AND_MEAN
 #include <windows.h>
#endif

using namespace drum;

static int failures = 0;
#define CHECK(c, ...) do { if (!(c)) { std::printf("FAIL line %d: ", __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); failures++; } } while (0)

struct Transport : juce::AudioPlayHead {
    bool playing = false;
    double ppq = 0.0, bpm = 130.0;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p;
        p.setIsPlaying(playing); p.setBpm(bpm); p.setPpqPosition(ppq);
        return p;
    }
};

struct Result { float peak = 0.f, side = 0.f, aux = 0.f; double rms = 0.0; };

static Result run(DrumProcessor& a, Transport& t, double seconds, juce::MidiBuffer first = {})
{
    juce::AudioBuffer<float> buffer(a.getTotalNumOutputChannels(), 512);
    Result r;
    double sum = 0.0;
    int count = 0;
    bool sent = false;
    for (int i = 0; i < juce::jmax(1, (int)(seconds * 48000.0 / 512)); i++) {
        juce::MidiBuffer midi;
        if (! sent) { midi = first; sent = true; }
        a.processBlock(buffer, midi);
        for (int c = 0; c < buffer.getNumChannels(); c++)
            for (int n = 0; n < 512; n++) {
                const float v = buffer.getSample(c, n);
                CHECK(std::isfinite(v), "not a number");
                if (c < 2) { r.peak = juce::jmax(r.peak, std::abs(v)); sum += (double)v * v; count++; }
                else r.aux = juce::jmax(r.aux, std::abs(v));
            }
        for (int n = 0; n < 512; n++) r.side = juce::jmax(r.side, std::abs(buffer.getSample(0, n) - buffer.getSample(1, n)));
        if (t.playing) t.ppq += 512.0 / 48000.0 * t.bpm / 60.0;
        if (failures > 20) break;
    }
    r.rms = count ? std::sqrt(sum / count) : 0.0;
    return r;
}

static juce::var msg(std::initializer_list<std::pair<const char*, juce::var>> pairs)
{
    auto* o = new juce::DynamicObject();
    for (const auto& p : pairs) o->setProperty(p.first, p.second);
    return juce::var(o);
}
static juce::MidiBuffer one(const juce::MidiMessage& m) { juce::MidiBuffer b; b.addEvent(m, 0); return b; }

int main()
{
    juce::ScopedJuceInitialiser_GUI juceRunning;
   #if ! JUCE_WINDOWS
    std::signal(SIGPIPE, SIG_IGN);     // on Linux the web view is a helper program, and there is none behind a test
   #endif

    Transport t;
    DrumProcessor a;
    a.setPlayHead(&t);
    CHECK(a.enableAllBuses() && a.getTotalNumOutputChannels() == 18, "outputs: %d", a.getTotalNumOutputChannels());
    a.prepareToPlay(48000.0, 512);
    CHECK(a.getLatencySamples() == kLatency, "latency %d", a.getLatencySamples());

    auto idle = run(a, t, 1.0);
    CHECK(idle.peak < 1e-4f, "sound with the transport stopped: %g", idle.peak);
    t.playing = true;
    auto playing = run(a, t, 4.0);
    CHECK(playing.rms > 0.02 && playing.peak <= 1.0f && playing.side > 0.01f, "playing: rms %g peak %g side %g", playing.rms, playing.peak, playing.side);
    std::printf("playing: rms %.3f, peak %.3f, left-right %.3f\n", playing.rms, playing.peak, playing.side);
    t.playing = false;
    run(a, t, 8.0);
    auto after = run(a, t, 1.0);
    CHECK(after.peak < 2e-3f, "still sounding 8 s after stop: %g", after.peak);

    // played notes, and a sound on its own output
    auto note = run(a, t, 0.3, one(juce::MidiMessage::noteOn(10, 38, (juce::uint8)100)));
    CHECK(note.peak > 0.1f && note.aux < 1e-4f, "a played snare: main %g, own %g", note.peak, note.aux);
    run(a, t, 3.0);
    a.setValue(sp(SD, P_OUTBUS), 1.f);
    auto own = run(a, t, 0.3, one(juce::MidiMessage::noteOn(10, 38, (juce::uint8)100)));
    CHECK(own.aux > 0.1f, "the snare on its own output: %g", own.aux);
    a.setValue(sp(SD, P_OUTBUS), 0.f);

    // a kit moves the knobs, and one sound can start from another kit
    a.applyKit(2);
    CHECK(a.value(sp(BD, P_DRVTYPE)) == (float)DRV_BX && a.kit.load() == 2, "kit 3: drive type %g", a.value(sp(BD, P_DRVTYPE)));
    a.applySoundKit(BD, 1);
    CHECK(std::abs(a.value(sp(BD, P_B1)) - .82f) < 1e-3f && std::abs(a.value(sp(SD, P_B4)) - .7f) < 1e-3f,
          "one sound from a kit: %g %g", a.value(sp(BD, P_B1)), a.value(sp(SD, P_B4)));

    // a sample from a file
    const auto wav = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("drum1-test.wav");
    wav.deleteFile();
    {
        juce::AudioBuffer<float> tone(2, 22050);
        for (int c = 0; c < 2; c++) for (int i = 0; i < 22050; i++) tone.setSample(c, i, 0.5f * std::sin((float)i * 0.05f));
        std::unique_ptr<juce::OutputStream> stream = wav.createOutputStream();
        juce::WavAudioFormat format;
        auto writer = format.createWriterFor(stream, juce::AudioFormatWriterOptions {}.withSampleRate(44100).withNumChannels(2).withBitsPerSample(16));
        CHECK(writer != nullptr && writer->writeFromAudioSampleBuffer(tone, 0, 22050), "cannot write the test file");
    }
    CHECK(a.loadSample(CB, wav) && a.sampleName(CB) == "drum1-test" && a.value(sp(CB, P_SOURCE)) == 1.f, "the sample did not load");
    CHECK(! a.loadSample(CB, juce::File()), "a file that is not there loaded");

    // the panel's messages, then the project: everything comes back
    {
        std::unique_ptr<juce::AudioProcessorEditor> editor(a.createEditor());
        auto* panel = dynamic_cast<DrumEditor*>(editor.get());
        CHECK(panel != nullptr, "no editor");
        juce::Array<juce::var> locks { (int)P_LEVEL, 30, (int)P_DSEND, 90 }, chain { 2, 0, 1 };
        panel->message(msg({ { "t", "step" }, { "p", 2 }, { "s", 1 }, { "i", 40 }, { "on", true }, { "vel", 33 }, { "rep", 4 }, { "cond", 9 }, { "nudge", -20 }, { "locks", locks } }));
        panel->message(msg({ { "t", "len" }, { "p", 2 }, { "n", 48 } }));
        panel->message(msg({ { "t", "rowLen" }, { "p", 2 }, { "s", 2 }, { "n", 12 } }));
        panel->message(msg({ { "t", "chain" }, { "list", chain } }));
        panel->message(msg({ { "t", "view" }, { "v", 2 }, { "s", 4 } }));
    }
    a.setValue(sp(CY, P_PAN), 0.2f);
    a.setValue(gp(G_PATTERN), 3.f);
    run(a, t, 0.05);
    juce::MemoryBlock saved;
    a.getStateInformation(saved);
    std::printf("saved project: %d bytes\n", (int)saved.getSize());

    DrumProcessor b;
    b.setPlayHead(&t);
    b.prepareToPlay(44100.0, 512);
    b.setStateInformation(saved.getData(), (int)saved.getSize());
    for (int i = 0; i < NPARAM; i++) CHECK(std::abs(a.value(i) - b.value(i)) < 1e-4f, "parameter %s: %g, was %g", paramDefs()[(size_t)i].id.c_str(), b.value(i), a.value(i));
    const auto pa = a.withEngine([](Engine& e) { return std::make_unique<PatternSet>(e.patterns()); });
    const auto pb = b.withEngine([](Engine& e) { return std::make_unique<PatternSet>(e.patterns()); });
    CHECK(std::memcmp(pa.get(), pb.get(), sizeof(PatternSet)) == 0, "the patterns differ");
    const auto& st = pb->pat[2].step[1][40];
    CHECK(st.on && st.vel == 33 && st.rep == 4 && st.cond == 9 && st.nudge == -20 && st.lock[1].p == P_DSEND && st.lock[1].v == 90, "the painted step");
    CHECK(pb->pat[2].len == 48 && pb->pat[2].rowLen[2] == 12 && pb->chainLength == 3, "lengths and chain");
    CHECK(b.kit.load() == 2 && b.view.load() == 2 && b.selected.load() == 4, "what the panel showed");
    CHECK(b.sampleName(CB) == "drum1-test", "the sample is lost: '%s'", b.sampleName(CB).toRawUTF8());
    b.setValue(gp(G_RUN), 0.f);
    auto bell = run(b, t, 0.3, one(juce::MidiMessage::noteOn(10, 56, (juce::uint8)100)));
    CHECK(bell.peak > 0.1f, "the sample from the saved project is silent: %g", bell.peak);
    wav.deleteFile();

    // the pattern as a MIDI file, for dragging onto a track
    {
        DrumProcessor c;
        c.prepareToPlay(48000.0, 512);
        c.withEngine([](Engine& e) {
            e.setPatterns(*std::make_unique<PatternSet>());
            Step s; s.on = 1;
            e.setStep(0, BD, 0, s);
            s.rep = 3; e.setStep(0, CH, 4, s);                       // three in a step
            s.rep = 0; s.cond = 13; e.setStep(0, CY, 0, s);          // 1:4
            e.setLength(0, 8);
        });
        const auto file = DragPattern(c).writeMidi();
        juce::MidiFile midi;
        juce::FileInputStream in(file);
        CHECK(in.openedOk() && midi.readFrom(in), "no MIDI file");
        int bd = 0, ch = 0, cy = 0;
        if (midi.getNumTracks() == 1) {
            for (auto* ev : *midi.getTrack(0))
                if (ev->message.isNoteOn()) { bd += ev->message.getNoteNumber() == 36; ch += ev->message.getNoteNumber() == 42; cy += ev->message.getNoteNumber() == 49; }
            CHECK((int)midi.getTrack(0)->getEndTime() == 4 * 8 * 240, "length %g", midi.getTrack(0)->getEndTime());
        }
        CHECK(bd == 4 && ch == 12 && cy == 1, "notes: %d bass drum, %d hat, %d cymbal", bd, ch, cy);
        file.deleteFile();
    }

   #if JUCE_WINDOWS
    // the panel in the real WebView2: the page must load and speak to the plugin
    {
        DrumProcessor c;
        c.prepareToPlay(48000.0, 512);
        std::unique_ptr<juce::AudioProcessorEditor> editor(c.createEditor());
        editor->addToDesktop(0);
        editor->setVisible(true);
        auto* panel = dynamic_cast<DrumEditor*>(editor.get());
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

    // the pictures behind the panel: only JPEGs, only our own files, and how they are shown is kept
    {
        const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("drum1-test-pictures");
        folder.deleteRecursively();
        std::unique_ptr<juce::AudioProcessorEditor> editor(a.createEditor());
        auto* panel = dynamic_cast<DrumEditor*>(editor.get());
        panel->pictures.folder = folder;
        juce::Image image(juce::Image::RGB, 64, 48, true);
        juce::MemoryOutputStream jpeg;
        CHECK(juce::JPEGImageFormat().writeImageToStream(image, jpeg), "cannot write a test picture");
        const auto data = juce::Base64::toBase64(jpeg.getData(), jpeg.getDataSize());
        panel->message(msg({ { "t", "picAdd" }, { "data", data } }));
        panel->message(msg({ { "t", "picAdd" }, { "data", data } }));
        panel->message(msg({ { "t", "picAdd" }, { "data", juce::Base64::toBase64("not a picture", 13) } }));
        panel->message(msg({ { "t", "picEnd" } }));
        const auto names = panel->pictures.list();
        CHECK(names.size() == 2 && names[0] < names[1], "%d pictures kept", names.size());
        CHECK(panel->pictures.file(names[0]).getSize() == (juce::int64)jpeg.getDataSize(), "the picture changed on the way");
        CHECK(panel->pictures.file("../" + names[0]) == juce::File() && panel->pictures.file("look.json") == juce::File(), "a name got out of the folder");
        panel->message(msg({ { "t", "look" }, { "look", msg({ { "on", true }, { "every", "b4" }, { "fit", "fit" }, { "show", 35 } }) } }));
        CHECK(panel->pictures.look()["every"].toString() == "b4" && (int)panel->pictures.look()["show"] == 35, "the look was not kept");
        panel->message(msg({ { "t", "picClear" } }));
        CHECK(panel->pictures.list().isEmpty(), "pictures left after Remove all");
        folder.deleteRecursively();
    }

    // the song position the panel counts bars from, with the pattern on and off
    for (float on : { 1.0f, 0.0f }) {
        DrumProcessor c;
        Transport song;
        c.setPlayHead(&song);
        c.prepareToPlay(48000.0, 512);
        c.setValue(gp(G_RUN), on);
        song.playing = true; song.ppq = 9.0;
        run(c, song, 0.05);
        Snapshot s;
        c.withEngine([&](Engine& e) { e.snapshot(s); });
        CHECK(s.step >= 36 && s.step <= 38, "pattern %g: at beat 9 the panel is told step %ld", on, s.step);
        song.playing = false;
        run(c, song, 0.05);
        c.withEngine([&](Engine& e) { e.snapshot(s); });
        CHECK(s.step == -1, "stopped, yet step %ld", s.step);
    }

    const char junk[] = "this is not a project";
    b.setStateInformation(junk, (int)sizeof junk);
    run(b, t, 0.1);

    std::printf(failures ? "%d failures\n" : "all plugin tests pass\n", failures);
    return failures ? 1 : 0;
}
