// SPDX-License-Identifier: GPL-3.0-only
#include "Editor.h"
#include <BinaryData.h>

using namespace acid;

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

juce::File DragPattern::writeMidi() const
{
    PatternSet set;
    int cur = 0;
    processor.withEngine([&](Engine& e) { set = e.patterns(); cur = e.currentPattern(); });
    const int transpose = juce::roundToInt(processor.value(pTranspose));

    std::vector<int> order;
    if (set.chainLength >= 2) for (int i = 0; i < set.chainLength; i++) order.push_back(set.chain[i]);
    else order.push_back(cur);

    std::vector<step_t> steps;
    for (int p : order)
        for (int s = 0; s < set.pat[p].len; s++) steps.push_back(set.pat[p].step[s]);

    constexpr int step = 240;                                   // ticks: a 16th at 960 a quarter
    const int total = (int)steps.size() * step;
    juce::MidiMessageSequence seq;
    for (size_t i = 0; i < steps.size(); i++) {
        if (! (steps[i].flags & ST_NOTE)) continue;
        const int pitch = juce::jlimit(12, 108, steps[i].pitch + transpose);
        const bool accent = (steps[i].flags & ST_ACC) != 0;
        const int start = (int)i * step;
        // the core's gate: half a step, a slid one past the next step's start; a slide to the same note is a tie
        size_t j = i;
        while ((steps[j].flags & ST_SLIDE) && j + 1 < steps.size() && (steps[j + 1].flags & ST_NOTE) && steps[j + 1].pitch == steps[i].pitch) j++;
        const int end = juce::jmin(total, (int)j * step + ((steps[j].flags & ST_SLIDE) ? step + 30 : step / 2));
        seq.addEvent(juce::MidiMessage::noteOn(1, pitch, (juce::uint8)(accent ? 120 : 90)), start);
        seq.addEvent(juce::MidiMessage::noteOff(1, pitch), end);
        i = j;
    }
    seq.sort();
    seq.addEvent(juce::MidiMessage::endOfTrack(), total);

    juce::MidiFile file;
    file.setTicksPerQuarterNote(960);
    file.addTrack(seq);
    const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("ACID-1");
    folder.createDirectory();
    const auto name = set.chainLength >= 2 ? juce::String("ACID-1 chain.mid") : "ACID-1 pattern " + juce::String(cur + 1) + ".mid";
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
AcidEditor::AcidEditor(AcidProcessor& p) : AudioProcessorEditor(&p), processor(p), drag(p)
{
    static const char* const names[3] = { "Piano roll", "Desk", "Signal path" };
    for (int i = 0; i < 3; i++) {
        layouts[i].setButtonText(names[i]);
        layouts[i].setClickingTogglesState(false);
        layouts[i].setColour(juce::TextButton::buttonColourId, juce::Colour(0xff202225));
        layouts[i].setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff8f1508));
        layouts[i].setColour(juce::TextButton::textColourOffId, juce::Colour(0xffecebe7));
        layouts[i].setColour(juce::TextButton::textColourOnId, juce::Colours::white);
        layouts[i].onClick = [this, i] { chooseLayout(i); };
        layouts[i].setToggleState(processor.layout.load() == i, juce::dontSendNotification);
        addAndMakeVisible(layouts[i]);
    }
    addAndMakeVisible(drag);

    auto options = juce::WebBrowserComponent::Options {}
       #if JUCE_WINDOWS
        .withBackend(juce::WebBrowserComponent::Options::Backend::webview2)   // not the old Internet Explorer one
       #endif
        .withWinWebView2Options(juce::WebBrowserComponent::Options::WinWebView2 {}
            // a folder the host's user may write to: the default is beside the host's program
            .withUserDataFolder(juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("ACID-1")))
        .withNativeIntegrationEnabled()
        .withResourceProvider([](const juce::String& path) { return resource(path); })
        .withEventListener("ui", [this](const juce::var& v) { message(v); });

    if (juce::WebBrowserComponent::areOptionsSupported(options)) {
        web = std::make_unique<juce::WebBrowserComponent>(options);
        addAndMakeVisible(*web);
        web->goToURL(juce::WebBrowserComponent::getResourceProviderRoot());
    } else {
        missing.setText("ACID-1's panel needs the Microsoft Edge WebView2 Runtime. Install it from Microsoft, then reopen this window.",
                        juce::dontSendNotification);
        missing.setJustificationType(juce::Justification::centred);
        missing.setColour(juce::Label::textColourId, juce::Colours::white);
        addAndMakeVisible(missing);
    }

    // full size where the screen has room for it, smaller where it has not (Windows' display scaling counts)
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

void AcidEditor::paint(juce::Graphics& g) { g.fillAll(juce::Colour(0xff121315)); }

void AcidEditor::resized()
{
    auto area = getLocalBounds();
    auto bar = area.removeFromTop(kBar).reduced(8, 5);
    for (auto& b : layouts) { b.setBounds(bar.removeFromLeft(118)); bar.removeFromLeft(6); }
    drag.setBounds(bar.removeFromRight(230));
    if (web) web->setBounds(area);
    missing.setBounds(area.reduced(40));
}

void AcidEditor::chooseLayout(int which)
{
    processor.layout = which;
    for (int i = 0; i < 3; i++) layouts[i].setToggleState(i == which, juce::dontSendNotification);
}

void AcidEditor::sendInit()
{
    juce::Array<juce::var> params;
    for (const auto& d : paramDefs()) {
        auto* o = new juce::DynamicObject();
        o->setProperty("id", d.id);
        o->setProperty("name", d.name);
        o->setProperty("min", d.min);
        o->setProperty("max", d.max);
        o->setProperty("def", d.def);
        o->setProperty("stepped", d.stepped);
        juce::Array<juce::var> choices;
        for (auto* c : d.choices) choices.add(juce::String(c));
        o->setProperty("choices", choices);
        params.add(juce::var(o));
    }
    auto* init = new juce::DynamicObject();
    init->setProperty("params", params);
    if (web) web->emitEventIfBrowserIsVisible("init", juce::var(init));
}

void AcidEditor::message(const juce::var& m)
{
    const auto type = m["t"].toString();
    const auto index = [&] { return juce::jlimit(0, kNumParams - 1, (int)m["i"]); };
    if (type == "ready") { sendInit(); ready = true; }
    else if (type == "param") processor.setValue(index(), (float)(double)m["v"]);
    else if (type == "gesture") processor.gesture(index(), (bool)m["on"]);
    else processor.withEngine([&](Engine& e) {
        if (type == "step") e.setStep((int)m["p"], (int)m["s"], (int)m["flags"], (int)m["pitch"]);
        else if (type == "len") e.setLength((int)m["p"], (int)m["n"]);
        else if (type == "scale") e.setScale((int)m["s"]);
        else if (type == "audition") e.setAudition((bool)m["on"]);
        else if (type == "copy") e.copyPattern((int)m["to"]);
        else if (type == "chain") {
            uint8_t list[16] = {};
            int n = 0;
            if (const auto* a = m["list"].getArray())
                for (const auto& v : *a) if (n < 16) list[n++] = (uint8_t)juce::jlimit(0, NPAT - 1, (int)v);
            e.setChain(list, n);
        } else if (type == "tool") {
            const auto name = m["name"].toString();
            if (name == "new") e.toolNewLine();
            else if (name == "vary") e.toolVary();
            else if (name == "undo") e.undo();
            else if (name == "rotl") e.toolRotate(1);
            else if (name == "rotr") e.toolRotate(-1);
            else if (name == "clear") e.toolClear();
        }
    });
    if (type == "pattern") {                                    // a tap on a pattern: it, and no chain
        const int p = juce::jlimit(0, NPAT - 1, (int)m["p"]);
        processor.withEngine([&](Engine& e) { e.selectPattern(p); });
        processor.setValue(pPattern, (float)(p + 1));
    }
}

void AcidEditor::timerCallback()
{
    for (int i = 0; i < 3; i++) layouts[i].setToggleState(processor.layout.load() == i, juce::dontSendNotification);
    if (! ready || web == nullptr) return;

    Snapshot s;
    int scale = 0;
    bool canUndo = false;
    processor.withEngine([&](Engine& e) { e.snapshot(s); scale = e.scale(); canUndo = e.canUndo(); });
    face.update(s, processor.value(pReso), juce::Time::getMillisecondCounterHiRes() * 0.001);

    auto* o = new juce::DynamicObject();
    juce::Array<juce::var> values, flags, pitch, chain, mouth;
    for (int i = 0; i < kNumParams; i++) values.add(processor.value(i));
    for (int i = 0; i < SEQ_STEPS; i++) { flags.add((int)s.pattern.step[i].flags); pitch.add((int)s.pattern.step[i].pitch); }
    for (int i = 0; i < s.chainLength; i++) chain.add((int)s.chain[i]);
    for (float y : face.mouth) mouth.add(std::round(y * 10.0f) / 10.0);
    static const char* const names[3] = { "roll", "desk", "path" };
    o->setProperty("layout", names[juce::jlimit(0, 2, processor.layout.load())]);
    o->setProperty("v", values);
    o->setProperty("playing", s.hostPlaying);
    o->setProperty("audition", s.audition);
    o->setProperty("pos", s.pos);
    o->setProperty("cur", s.cur);
    o->setProperty("next", s.next);
    o->setProperty("chain", chain);
    o->setProperty("len", (int)s.pattern.len);
    o->setProperty("flags", flags);
    o->setProperty("pitch", pitch);
    o->setProperty("has", (int)s.hasNotes);
    o->setProperty("scale", scale);
    o->setProperty("canUndo", canUndo);
    o->setProperty("gc", s.compDb);
    o->setProperty("gp", s.pumpDb);
    o->setProperty("lv", face.level);
    o->setProperty("phi", face.phi);
    o->setProperty("sx", face.shakeX);
    o->setProperty("sy", face.shakeY);
    o->setProperty("mouth", mouth);
    web->emitEventIfBrowserIsVisible("state", juce::var(o));
}
