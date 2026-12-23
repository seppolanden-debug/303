// SPDX-License-Identifier: GPL-3.0-only
#include "Processor.h"
#include "Editor.h"

using namespace acid;

AcidProcessor::AcidProcessor()
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      state(*this, nullptr, "params", makeParameters())
{
    for (const auto& d : paramDefs()) {
        raw.push_back(state.getRawParameterValue(d.id));
        parameters.push_back(state.getParameter(d.id));
        applied.push_back(raw.back()->load());
    }
    events.reserve(4096);
}

juce::AudioProcessorValueTreeState::ParameterLayout AcidProcessor::makeParameters()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layoutOfParams;
    for (const auto& d : paramDefs()) {
        const juce::ParameterID pid { d.id, 1 };
        if (! d.choices.empty()) {
            juce::StringArray names;
            for (auto* c : d.choices) names.add(c);
            layoutOfParams.add(std::make_unique<juce::AudioParameterChoice>(pid, d.name, names, (int)d.def));
        } else if (d.stepped) {
            layoutOfParams.add(std::make_unique<juce::AudioParameterInt>(pid, d.name, (int)d.min, (int)d.max, (int)d.def));
        } else {
            const bool tune = juce::String(d.id) == "tune";
            auto text = juce::AudioParameterFloatAttributes().withStringFromValueFunction([tune](float v, int) {
                return tune ? juce::String(v, 2) + " st" : juce::String(juce::roundToInt(v * 100.0f));
            }).withValueFromStringFunction([tune](const juce::String& s) {
                return tune ? s.getFloatValue() : s.getFloatValue() / 100.0f;
            });
            layoutOfParams.add(std::make_unique<juce::AudioParameterFloat>(pid, d.name,
                               juce::NormalisableRange<float>(d.min, d.max), d.def, text));
        }
    }
    return layoutOfParams;
}

bool AcidProcessor::isBusesLayoutSupported(const BusesLayout& l) const
{
    const auto out = l.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo();
}

void AcidProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    const juce::ScopedLock sl(lock);
    mono.assign((size_t)juce::jmax(samplesPerBlock, 8192), 0.0f);
    rate = sampleRate > 0 ? sampleRate : 48000.0;
    engine.prepare(sampleRate);
}

// a controller moves its parameter, so the host and the panel see it (the FM-1's own numbers, core/acid1.c)
void AcidProcessor::controller(int number, int data)
{
    int index = -1;
    float n = data == 64 ? 0.5f : (float)data / 127.0f;         // 0..1 of the parameter's range
    const float onOff = data >= 64 ? 1.0f : 0.0f;
    for (int i = 0; i < acid1_cc_n; i++) {
        const auto& c = acid1_cc_map[i];
        if (c.cc != number) continue;
        if (c.role >= 0)
            index = c.role == KN_CUTOFF ? pCutoff : c.role == KN_RESO ? pReso : c.role == KN_ENVMOD ? pEnvMod
                  : c.role == KN_DECAY ? pDecay : c.role == KN_ACCENT ? pAccent : c.role == KN_TUNING ? pTune : -1;
        else if (c.fx >= 0) index = pFx0 + c.fx;
        else if (number == 70) { index = pWave; n = onOff * 0.5f; }   // saw or square, of the three
        else if (number == 23) { index = pPedal; n = onOff; }
        else if (number == 26) { index = pThrowDelay; n = onOff; }
        else if (number == 29) { index = pThrowHall; n = onOff; }
        else if (number == 27) { index = pMute; n = onOff; }
        else if (number == 85) { index = pBypass; n = onOff; }
        break;
    }
    if (index >= 0) parameters[(size_t)index]->setValueNotifyingHost(n);
}

void AcidProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    buffer.clear();
    if (n <= 0 || buffer.getNumChannels() == 0) return;

    HostInfo host;
    host.bpm = lastBpm;
    if (auto* head = getPlayHead())
        if (auto position = head->getPosition()) {
            host.playing = position->getIsPlaying() || position->getIsRecording();
            if (auto bpm = position->getBpm(); bpm && *bpm > 0) host.bpm = lastBpm = *bpm;
            if (auto ppq = position->getPpqPosition()) { host.ppq = *ppq; host.hasPosition = true; }
        }

    events.clear();
    for (const auto meta : midi) {
        if (meta.numBytes < 2 || meta.numBytes > 3) continue;
        const uint8_t status = meta.data[0], d1 = meta.data[1], d2 = meta.numBytes > 2 ? meta.data[2] : 0;
        const int type = status & 0xF0;
        if (type == 0xB0 && d1 != 120 && d1 != 123) controller(d1, d2);
        else if (type == 0xC0) {
            if (d1 < NPAT) parameters[pPattern]->setValueNotifyingHost(parameters[pPattern]->convertTo0to1((float)(d1 + 1)));
        } else if (events.size() < events.capacity()) events.push_back({ meta.samplePosition, status, d1, d2 });
    }
    midi.clear();

    const juce::ScopedLock sl(lock);
    for (int i = 0; i < kNumParams; i++) {
        const float v = raw[(size_t)i]->load();
        if (v != applied[(size_t)i]) { applied[(size_t)i] = v; engine.setParam(i, v); }
    }
    // the engine is mono; a block longer than promised is taken in pieces
    int done = 0;
    size_t first = 0;
    std::vector<Midi>& ev = events;
    while (done < n) {
        const int chunk = juce::jmin(n - done, (int)mono.size());
        if (chunk <= 0) break;
        size_t last = first;
        while (last < ev.size() && (ev[last].offset < done + chunk || done + chunk >= n)) { ev[last].offset -= done; last++; }
        HostInfo h = host;
        h.ppq += done / rate * host.bpm / 60.0;
        engine.process(mono.data(), chunk, h, ev.data() + first, (int)(last - first));
        for (int c = 0; c < buffer.getNumChannels(); c++) buffer.copyFrom(c, done, mono.data(), chunk);
        first = last;
        done += chunk;
    }
}

void AcidProcessor::setValue(int index, float v)
{
    auto* p = parameters[(size_t)index];
    p->setValueNotifyingHost(p->convertTo0to1(v));
}

void AcidProcessor::gesture(int index, bool starting)
{
    if (starting) parameters[(size_t)index]->beginChangeGesture();
    else parameters[(size_t)index]->endChangeGesture();
}

// ---------------------------------------------------------------- saved with the project ---
void AcidProcessor::getStateInformation(juce::MemoryBlock& dest)
{
    PatternSet set;
    int scale;
    { const juce::ScopedLock sl(lock); set = engine.patterns(); scale = engine.scale(); }

    juce::MemoryOutputStream bytes;
    for (int p = 0; p < NPAT; p++) {
        bytes.writeByte((char)set.pat[p].len);
        for (int s = 0; s < SEQ_STEPS; s++) { bytes.writeByte((char)set.pat[p].step[s].flags); bytes.writeByte((char)set.pat[p].step[s].pitch); }
    }
    bytes.writeByte((char)set.chainLength);
    for (int i = 0; i < 16; i++) bytes.writeByte((char)set.chain[i]);

    juce::ValueTree root("ACID1");
    root.setProperty("version", 1, nullptr);
    root.setProperty("patterns", juce::Base64::toBase64(bytes.getData(), bytes.getDataSize()), nullptr);
    root.setProperty("scale", scale, nullptr);
    root.setProperty("layout", layout.load(), nullptr);
    root.appendChild(state.copyState(), nullptr);
    juce::MemoryOutputStream out(dest, false);
    root.writeToStream(out);
}

void AcidProcessor::setStateInformation(const void* data, int size)
{
    const auto root = juce::ValueTree::readFromData(data, (size_t)size);
    if (! root.hasType("ACID1")) return;
    if (auto params = root.getChildWithName("params"); params.isValid()) state.replaceState(params.createCopy());
    layout = juce::jlimit(0, 2, (int)root.getProperty("layout", 0));

    juce::MemoryOutputStream decoded;
    const bool ok = juce::Base64::convertFromBase64(decoded, root.getProperty("patterns").toString())
                    && decoded.getDataSize() >= (size_t)(NPAT * (1 + 2 * SEQ_STEPS) + 17);

    const juce::ScopedLock sl(lock);
    for (int i = 0; i < kNumParams; i++) {
        applied[(size_t)i] = raw[(size_t)i]->load();
        engine.setParam(i, applied[(size_t)i], true);
    }
    if (ok) {
        PatternSet set {};
        const auto* b = static_cast<const uint8_t*>(decoded.getData());
        for (int p = 0; p < NPAT; p++) {
            set.pat[p].len = *b++;
            for (int s = 0; s < SEQ_STEPS; s++) { set.pat[p].step[s].flags = *b++; set.pat[p].step[s].pitch = *b++; }
        }
        set.chainLength = juce::jlimit(0, 16, (int)*b++);
        for (int i = 0; i < 16; i++) set.chain[i] = (uint8_t)(*b++ % NPAT);
        engine.setPatterns(set);
    }
    engine.setScale((int)root.getProperty("scale", 0));
}

juce::AudioProcessorEditor* AcidProcessor::createEditor() { return new AcidEditor(*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new AcidProcessor(); }
