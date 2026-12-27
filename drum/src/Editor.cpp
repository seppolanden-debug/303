// SPDX-License-Identifier: GPL-3.0-only
#include "Editor.h"
#include <BinaryData.h>

using namespace drum;

namespace {

constexpr int kWidth = 1280, kBar = 40, kPanel = 820;

std::optional<juce::WebBrowserComponent::Resource> resource(const juce::String& path)
{
    const auto name = path == "/" ? juce::String("index.html") : path.fromLastOccurrenceOf("/", false, false);
    for (int i = 0; i < BinaryData::namedResourceListSize; i++) {
        if (name != BinaryData::originalFilenames[i]) continue;
        int size = 0;
        const auto* data = reinterpret_cast<const std::byte*>(BinaryData::getNamedResource(BinaryData::namedResourceList[i], size));
        const juce::String mime = name.endsWith(".html") ? "text/html" : "font/ttf";
        return juce::WebBrowserComponent::Resource { std::vector<std::byte>(data, data + size), mime };
    }
    return std::nullopt;
}

juce::var object(std::initializer_list<std::pair<const char*, juce::var>> pairs)
{
    auto* o = new juce::DynamicObject();
    for (const auto& p : pairs) o->setProperty(p.first, p.second);
    return juce::var(o);
}

} // namespace

// ---------------------------------------------------------------- drag to the host ---
void DragPattern::paint(juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced(1.0f);
    g.setColour(isMouseOver() ? juce::Colour(0xff3a1512) : juce::Colour(0xff202225));
    g.fillRoundedRectangle(r, 7.0f);
    g.setColour(juce::Colour(0xffff6b5a));
    const float dash[] = { 5.0f, 4.0f };
    juce::Path outline, dashed;
    outline.addRoundedRectangle(r, 7.0f);
    juce::PathStrokeType(1.4f).createDashedStroke(dashed, outline, dash, 2);
    g.fillPath(dashed);
    g.setColour(juce::Colour(0xffecebe7));
    g.setFont(juce::FontOptions(15.0f, juce::Font::bold));
    g.drawText("Drag pattern to a track", getLocalBounds(), juce::Justification::centred);
}

// the pattern (or the chain) with its repeats, nudges and conditions played out: General MIDI notes on channel 10.
// Four times round when a step has a condition, so that 1:4 and its like show
juce::File DragPattern::writeMidi() const
{
    static const int notes[NSOUND] = { 36, 38, 45, 39, 56, 42, 46, 49 };
    std::vector<NoteEvent> events;
    int cur = 0, loops = 1;
    bool chain = false;
    processor.withEngine([&](Engine& e) {
        cur = e.currentPattern();
        const auto& set = e.patterns();
        chain = set.chainLength >= 2;
        for (int i = 0; i < (chain ? set.chainLength : 1); i++) {
            const auto& p = set.pat[chain ? set.chain[i] : cur];
            for (const auto& row : p.step) for (const auto& st : row) if (st.on && st.cond) loops = 4;
        }
        events = e.render(loops);
    });

    constexpr int ticks = 240;                                  // a 16th at 960 a quarter
    juce::MidiMessageSequence seq;
    double last = 0;
    for (const auto& n : events) {
        const double at = n.step * ticks;
        auto on = juce::MidiMessage::noteOn(10, notes[n.sound], (juce::uint8)n.vel);
        on.setTimeStamp(at);
        auto off = juce::MidiMessage::noteOff(10, notes[n.sound]);
        off.setTimeStamp(at + 60);                             // short: two hits of a repeat stay two notes
        seq.addEvent(on); seq.addEvent(off);
        last = juce::jmax(last, at + 60);
    }
    seq.sort();
    seq.updateMatchedPairs();
    int total = 0;
    processor.withEngine([&](Engine& e) {
        const auto& set = e.patterns();
        for (int i = 0; i < (chain ? set.chainLength : 1); i++) total += set.pat[chain ? set.chain[i] : cur].len;
    });
    seq.addEvent(juce::MidiMessage::endOfTrack(), juce::jmax(last, (double)(total * loops * ticks)));

    juce::MidiFile file;
    file.setTicksPerQuarterNote(960);
    file.addTrack(seq);
    const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("DRUM-1");
    folder.createDirectory();
    const auto name = chain ? juce::String("DRUM-1 chain.mid") : "DRUM-1 pattern " + juce::String(cur + 1) + ".mid";
    const auto target = folder.getChildFile(name);
    target.deleteFile();
    if (auto out = target.createOutputStream()) { file.writeTo(*out); out->flush(); return target; }
    return {};
}

void DragPattern::mouseDrag(const juce::MouseEvent& e)
{
    if (dragging || e.getDistanceFromDragStart() < 6) return;
    dragging = true;
    const auto file = writeMidi();
    if (file.existsAsFile())
        juce::DragAndDropContainer::performExternalDragDropOfFiles({ file.getFullPathName() }, false, this);
}

// ---------------------------------------------------------------- the window ---
DrumEditor::DrumEditor(DrumProcessor& p) : AudioProcessorEditor(&p), processor(p), drag(p)
{
    addAndMakeVisible(drag);
    note.setColour(juce::Label::textColourId, juce::Colour(0xffffb020));
    note.setFont(juce::FontOptions(14.0f));
    addAndMakeVisible(note);

    auto options = juce::WebBrowserComponent::Options {}
       #if JUCE_WINDOWS
        .withBackend(juce::WebBrowserComponent::Options::Backend::webview2)
       #endif
        .withWinWebView2Options(juce::WebBrowserComponent::Options::WinWebView2 {}
            .withUserDataFolder(juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("DRUM-1")))
        .withNativeIntegrationEnabled()
        .withResourceProvider([this](const juce::String& path) -> std::optional<juce::WebBrowserComponent::Resource> {
            if (! path.startsWith("/pic/")) return resource(path);
            const auto file = pictures.file(path.substring(5));
            juce::MemoryBlock block;
            if (file == juce::File {} || ! file.loadFileAsData(block)) return std::nullopt;
            const auto* data = static_cast<const std::byte*>(block.getData());
            return juce::WebBrowserComponent::Resource { std::vector<std::byte>(data, data + block.getSize()), "image/jpeg" };
        })
        .withEventListener("ui", [this](const juce::var& v) { message(v); });

    if (juce::WebBrowserComponent::areOptionsSupported(options)) {
        web = std::make_unique<juce::WebBrowserComponent>(options);
        addAndMakeVisible(*web);
        web->goToURL(juce::WebBrowserComponent::getResourceProviderRoot());
    } else {
        missing.setText("DRUM-1's panel needs the Microsoft Edge WebView2 Runtime. Install it from Microsoft, then reopen this window.",
                        juce::dontSendNotification);
        missing.setJustificationType(juce::Justification::centred);
        missing.setColour(juce::Label::textColourId, juce::Colours::white);
        addAndMakeVisible(missing);
    }

    double scale = 1.0;
    if (const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
        scale = juce::jlimit(0.6, 1.0, juce::jmin((display->userBounds.getWidth() - 40) / (double)kWidth,
                                                   (display->userBounds.getHeight() - 90) / (double)(kPanel + kBar)));
    setResizable(true, true);
    setResizeLimits(768, 516, 1920, 1290);
    getConstrainer()->setFixedAspectRatio(kWidth / (double)(kPanel + kBar));
    setSize(juce::roundToInt(kWidth * scale), juce::roundToInt((kPanel + kBar) * scale));
    startTimerHz(30);
}

void DrumEditor::paint(juce::Graphics& g) { g.fillAll(juce::Colour(0xff121315)); }

void DrumEditor::resized()
{
    auto area = getLocalBounds();
    auto bar = area.removeFromTop(kBar).reduced(8, 5);
    drag.setBounds(bar.removeFromRight(230));
    note.setBounds(bar);
    if (web) web->setBounds(area);
    missing.setBounds(area.reduced(40));
}

void DrumEditor::sendInit()
{
    juce::Array<juce::var> params, sounds, shorts, body, kits;
    for (const auto& d : paramDefs()) {
        juce::Array<juce::var> choices;
        for (const auto& c : d.choices) choices.add(juce::String(c));
        params.add(object({ { "id", juce::String(d.id) }, { "name", juce::String(d.name) }, { "min", d.min }, { "max", d.max },
                            { "def", d.def }, { "stepped", d.stepped }, { "choices", choices } }));
    }
    for (int s = 0; s < NSOUND; s++) {
        sounds.add(soundName[s]);
        shorts.add(soundShort[s]);
        juce::Array<juce::var> names;
        for (int i = 0; i < 8; i++) names.add(bodyName[s][i]);
        body.add(names);
    }
    for (int k = 0; k < NKIT; k++) kits.add(kitName[k]);
    if (web) web->emitEventIfBrowserIsVisible("init", object({ { "params", params }, { "sounds", sounds }, { "shorts", shorts },
                                                              { "body", body }, { "kits", kits }, { "perSound", NPS } }));
}

// the current pattern: for each step 0 when it is empty, else [velocity, repeat, condition, nudge, knob, value, ...]
void DrumEditor::sendPatterns()
{
    auto copy = std::make_unique<Pattern>();
    int cur = 0, has = 0;
    processor.withEngine([&](Engine& e) {
        cur = e.currentPattern();
        *copy = e.patterns().pat[cur];
        for (int p = 0; p < NPAT; p++)
            for (const auto& row : e.patterns().pat[p].step)
                for (const auto& st : row) if (st.on) has |= 1 << p;
    });
    juce::Array<juce::var> rows, lengths;
    for (int s = 0; s < NSOUND; s++) {
        juce::Array<juce::var> row;
        for (const auto& st : copy->step[s]) {
            if (! st.on) { row.add(0); continue; }
            juce::Array<juce::var> v { (int)st.vel, (int)st.rep, (int)st.cond, (int)st.nudge };
            for (const auto& l : st.lock) if (l.p < NPS) { v.add((int)l.p); v.add((int)l.v); }
            row.add(v);
        }
        rows.add(row);
        lengths.add((int)copy->rowLen[s]);
    }
    if (web) web->emitEventIfBrowserIsVisible("pattern", object({ { "p", cur }, { "len", (int)copy->len }, { "rowLen", lengths },
                                                                 { "rows", rows }, { "has", has } }));
}

void DrumEditor::sendPictures()
{
    juce::Array<juce::var> names;
    for (const auto& n : pictures.list()) names.add(n);
    if (web) web->emitEventIfBrowserIsVisible("pics", object({ { "list", names }, { "look", pictures.look() }, { "most", Pictures::kMost } }));
}

// the selected sound's next hit, through everything it goes through, for the screen on its page
void DrumEditor::sendWave()
{
    const int s = processor.selected.load();
    std::vector<float> now((size_t)NPARAM + 2);
    for (int i = 0; i < NPARAM; i++) now[(size_t)i] = processor.value(i);
    // only what changes the picture: this sound's knobs, and "Effects on"
    std::vector<float> key { (float)s, now[(size_t)gp(G_FXON)], (float)processor.tempo.load() };
    for (int i = 0; i < NPS; i++) key.push_back(now[(size_t)sp(s, i)]);
    if (key == waveFor) return;
    const auto time = juce::Time::getMillisecondCounter();
    if (time - waveAt < 60u) return;            // a knob being turned: a dozen pictures a second is plenty
    waveFor = key;
    waveAt = time;

    std::shared_ptr<const Sample> sample;
    processor.withEngine([&](Engine& e) { sample = e.sample(s); });
    if (preview == nullptr) preview = std::make_unique<Preview>();
    auto picture = std::make_unique<Picture>();
    preview->compute(now.data(), s, sample, processor.tempo.load(), *picture);

    auto list = [](const float* v, int n, float scale) {
        juce::Array<juce::var> a;
        a.ensureStorageAllocated(n);
        for (int i = 0; i < n; i++) a.add(juce::roundToInt(juce::jlimit(-10000.0f, 10000.0f, v[i] * scale)));
        return juce::var(a);
    };
    const auto& pic = *picture;
    constexpr int c = Picture::kColumns, n = Picture::kBands;
    if (web) web->emitEventIfBrowserIsVisible("wave", object({
        { "s", s }, { "ms", juce::roundToInt(pic.hit * 1000.0f) }, { "win", juce::roundToInt(pic.window * 1000.0f) },
        { "lo", list(pic.lo, c, 1000) }, { "hi", list(pic.hi, c, 1000) },
        { "llo", list(pic.llo, c, 1000) }, { "lhi", list(pic.lhi, c, 1000) }, { "rlo", list(pic.rlo, c, 1000) }, { "rhi", list(pic.rhi, c, 1000) },
        { "lfo", list(pic.lfo, c, 1000) }, { "lfoHz", pic.lfoHz },
        { "longLo", list(pic.longLo, c, 1000) }, { "longHi", list(pic.longHi, c, 1000) }, { "longLfo", list(pic.longLfo, c, 1000) },
        { "in", list(pic.shapeIn, Picture::kShape, 1000) }, { "out", list(pic.shapeOut, Picture::kShape, 1000) },
        { "raw", list(pic.raw, n, 10) }, { "done", list(pic.done, n, 10) }, { "curve", list(pic.curve, n, 10) },
        { "start", pic.hasStart ? list(pic.start, n, 10) : juce::var() },
        { "low", pic.hasSweep ? list(pic.low, n, 10) : juce::var() }, { "high", pic.hasSweep ? list(pic.high, n, 10) : juce::var() } }));
}

void DrumEditor::chooseSample(int sound)
{
    chooser = std::make_unique<juce::FileChooser>("A sample for " + juce::String(soundName[sound]), juce::File {}, "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
    juce::Component::SafePointer<DrumEditor> safe(this);
    chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                         [safe, sound](const juce::FileChooser& c) {
        if (safe == nullptr) return;
        const auto file = c.getResult();
        if (file == juce::File {}) return;
        const bool ok = safe->processor.loadSample(sound, file);
        safe->note.setText(ok ? juce::String() : "Could not read " + file.getFileName(), juce::dontSendNotification);
        safe->noteFor = 150;
        safe->waveFor.clear();
    });
}

void DrumEditor::message(const juce::var& m)
{
    const auto type = m["t"].toString();
    const auto index = [&] { return juce::jlimit(0, NPARAM - 1, (int)m["i"]); };
    const auto sound = [&] { return juce::jlimit(0, NSOUND - 1, (int)m["s"]); };
    const auto pattern = [&] { return juce::jlimit(0, NPAT - 1, (int)m["p"]); };
    if (type == "ready") { sendInit(); sendPictures(); ready = true; sentRevision = -1; waveFor.clear(); }
    else if (type == "picAdd") pictures.add(m["data"].toString());      // one at a time, then "picEnd"
    else if (type == "picEnd") sendPictures();
    else if (type == "picClear") { pictures.clear(); sendPictures(); }
    else if (type == "look") pictures.setLook(m["look"]);
    else if (type == "param") processor.setValue(index(), (float)(double)m["v"]);
    else if (type == "gesture") processor.gesture(index(), (bool)m["on"]);
    else if (type == "view") { processor.view = juce::jlimit(0, 3, (int)m["v"]); processor.selected = sound(); waveFor.clear(); }
    else if (type == "kit") processor.applyKit((int)m["k"]);
    else if (type == "soundKit") processor.applySoundKit(sound(), (int)m["k"]);
    else if (type == "sample") chooseSample(sound());
    else if (type == "sampleClear") { processor.clearSample(sound()); waveFor.clear(); }
    else if (type == "pattern") {                               // a tap on a pattern: it, and no chain
        processor.withEngine([&](Engine& e) { e.setChain(nullptr, 0); e.selectPattern(pattern()); });
        processor.setValue(gp(G_PATTERN), (float)(pattern() + 1));
        processor.patternsChanged();
    } else {
        processor.withEngine([&](Engine& e) {
            if (type == "step") {
                Step st;
                st.on = (bool)m["on"] ? 1 : 0;
                st.vel = (uint8_t)juce::jlimit(1, 127, (int)m["vel"]);
                st.rep = (uint8_t)juce::jlimit(0, NREP - 1, (int)m["rep"]);
                st.cond = (uint8_t)juce::jlimit(0, NCOND - 1, (int)m["cond"]);
                st.nudge = (int8_t)juce::jlimit(-50, 50, (int)m["nudge"]);
                if (const auto* locks = m["locks"].getArray())
                    for (int i = 0; i < NLOCK && 2 * i + 1 < locks->size(); i++)
                        st.lock[i] = { (uint8_t)juce::jlimit(0, NPS - 1, (int)(*locks)[2 * i]), (uint8_t)juce::jlimit(0, 127, (int)(*locks)[2 * i + 1]) };
                e.setStep(pattern(), sound(), juce::jlimit(0, NSTEP - 1, (int)m["i"]), st);
            }
            else if (type == "keep") e.keepForUndo();
            else if (type == "len") e.setLength(pattern(), (int)m["n"]);
            else if (type == "rowLen") e.setRowLength(pattern(), sound(), (int)m["n"]);
            else if (type == "copy") e.copyPattern(pattern());
            else if (type == "chain") {
                uint8_t list[NCHAIN] = {};
                int n = 0;
                if (const auto* a = m["list"].getArray())
                    for (const auto& v : *a) if (n < NCHAIN) list[n++] = (uint8_t)juce::jlimit(0, NPAT - 1, (int)v);
                e.setChain(list, n >= 2 ? n : 0);
            }
            else if (type == "tool") {
                const auto name = m["name"].toString();
                if (name == "undo") e.undo();
                else if (name == "clear") e.clearPattern();
                else if (name == "clearRow") e.clearRow(sound());
                else if (name == "rotl") e.rotateRow(sound(), -1);
                else if (name == "rotr") e.rotateRow(sound(), 1);
            }
            else if (type == "audition") e.setAudition((bool)m["on"]);
            else if (type == "hit") e.hit(sound(), juce::jlimit(1, 127, (int)m["vel"]));
        });
        if (type == "step" || type == "len" || type == "rowLen" || type == "copy" || type == "chain" || type == "tool")
            processor.patternsChanged();
    }
}

void DrumEditor::timerCallback()
{
    if (noteFor > 0 && --noteFor == 0) note.setText({}, juce::dontSendNotification);
    if (! ready || web == nullptr) return;

    Snapshot s;
    bool canUndo = false;
    juce::Array<juce::var> chain;
    processor.withEngine([&](Engine& e) {
        e.snapshot(s);
        canUndo = e.canUndo();
        for (int i = 0; i < e.patterns().chainLength; i++) chain.add((int)e.patterns().chain[i]);
    });
    const int revision = processor.revision.load();
    if (revision != sentRevision || s.cur != sentPattern) { sentRevision = revision; sentPattern = s.cur; sendPatterns(); }
    if (processor.view.load() == 2) sendWave();

    juce::Array<juce::var> values, pos, level, samples;
    for (int i = 0; i < NPARAM; i++) values.add(processor.value(i));
    for (int i = 0; i < NSOUND; i++) {
        pos.add(s.pos[i]);
        level.add(juce::roundToInt(juce::jmin(s.level[i], 2.0f) * 100.0f));
        samples.add(processor.sampleName(i));
    }
    web->emitEventIfBrowserIsVisible("state", object({ { "v", values }, { "playing", s.hostPlaying }, { "audition", s.audition },
        { "running", s.running }, { "step", (int)s.step }, { "pos", pos }, { "cur", s.cur }, { "next", s.next }, { "chain", chain }, { "level", level },
        { "samples", samples }, { "gc", s.compDb }, { "gp", s.pumpDb }, { "out", s.out }, { "canUndo", canUndo },
        { "kit", processor.kit.load() }, { "view", processor.view.load() }, { "selected", processor.selected.load() } }));
}
