// SPDX-License-Identifier: GPL-3.0-only
#include "Processor.h"
#include "Editor.h"

using namespace drum;

juce::AudioProcessor::BusesProperties DrumProcessor::makeBuses()
{
    auto buses = BusesProperties().withOutput("Main", juce::AudioChannelSet::stereo(), true);
    for (int s = 0; s < NSOUND; s++) buses = buses.withOutput(soundName[s], juce::AudioChannelSet::stereo(), false);
    return buses;
}

DrumProcessor::DrumProcessor()
    : AudioProcessor(makeBuses()), state(*this, nullptr, "params", makeParameters())
{
    for (const auto& d : paramDefs()) {
        raw.push_back(state.getRawParameterValue(d.id));
        parameters.push_back(state.getParameter(d.id));
        applied.push_back(raw.back()->load());
    }
    events.reserve(4096);
}

juce::AudioProcessorValueTreeState::ParameterLayout DrumProcessor::makeParameters()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    for (const auto& d : paramDefs()) {
        const juce::ParameterID pid { d.id, 1 };
        if (! d.choices.empty()) {
            juce::StringArray names;
            for (const auto& c : d.choices) names.add(c);
            layout.add(std::make_unique<juce::AudioParameterChoice>(pid, d.name, names, (int)d.def));
        } else if (d.stepped) {
            layout.add(std::make_unique<juce::AudioParameterInt>(pid, d.name, (int)d.min, (int)d.max, (int)d.def));
        } else {
            auto text = juce::AudioParameterFloatAttributes()
                .withStringFromValueFunction([](float v, int) { return juce::String(juce::roundToInt(v * 100.0f)); })
                .withValueFromStringFunction([](const juce::String& s) { return s.getFloatValue() / 100.0f; });
            layout.add(std::make_unique<juce::AudioParameterFloat>(pid, d.name, juce::NormalisableRange<float>(d.min, d.max), d.def, text));
        }
    }
    return layout;
}

bool DrumProcessor::isBusesLayoutSupported(const BusesLayout& l) const
{
    const auto main = l.getMainOutputChannelSet();
    if (main != juce::AudioChannelSet::stereo() && main != juce::AudioChannelSet::mono()) return false;
    for (int b = 1; b < l.outputBuses.size(); b++)
        if (! l.outputBuses[b].isDisabled() && l.outputBuses[b] != juce::AudioChannelSet::stereo()) return false;
    return true;
}

void DrumProcessor::pushParams(bool all)
{
    for (int i = 0; i < NPARAM; i++) {
        const float v = raw[(size_t)i]->load();
        if (all || v != applied[(size_t)i]) { applied[(size_t)i] = v; engine.setParam(i, v); }
    }
}

void DrumProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    const juce::ScopedLock sl(lock);
    spare.setSize(2, juce::jmax(samplesPerBlock, 8192));
    engine.prepare(sampleRate);
    pushParams(true);
    setLatencySamples(kLatency);
}

void DrumProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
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
            if (position->getIsLooping())
                if (auto loop = position->getLoopPoints()) { host.looping = true; host.loopStart = loop->ppqStart; host.loopEnd = loop->ppqEnd; }
        }

    tempo.store(host.bpm, std::memory_order_relaxed);

    events.clear();
    for (const auto meta : midi) {
        if (meta.numBytes != 3) continue;
        if (events.size() < events.capacity()) events.push_back({ meta.samplePosition, meta.data[0], meta.data[1], meta.data[2] });
    }
    midi.clear();

    const juce::ScopedLock sl(lock);
    pushParams(false);

    auto main = getBusBuffer(buffer, false, 0);
    float* left = main.getWritePointer(0);
    const bool mono = main.getNumChannels() < 2;
    if (mono && n > spare.getNumSamples()) return;
    float* right = mono ? spare.getWritePointer(1) : main.getWritePointer(1);

    float* aux[2 * NSOUND] = {};
    bool any = false;
    for (int s = 0; s < NSOUND; s++) {
        auto* bus = getBus(false, s + 1);
        if (bus == nullptr || ! bus->isEnabled()) continue;
        auto b = getBusBuffer(buffer, false, s + 1);
        if (b.getNumChannels() < 2) continue;
        aux[2 * s] = b.getWritePointer(0); aux[2 * s + 1] = b.getWritePointer(1);
        any = true;
    }
    engine.process(left, right, any ? aux : nullptr, n, host, events.data(), (int)events.size());
    if (mono) for (int i = 0; i < n; i++) left[i] = 0.5f * (left[i] + right[i]);
}

void DrumProcessor::setValue(int index, float v)
{
    auto* p = parameters[(size_t)index];
    p->setValueNotifyingHost(p->convertTo0to1(v));
}

void DrumProcessor::gesture(int index, bool starting)
{
    if (starting) parameters[(size_t)index]->beginChangeGesture();
    else parameters[(size_t)index]->endChangeGesture();
}

// ---------------------------------------------------------------- kits and samples ---
void DrumProcessor::applyKit(int k)
{
    k = juce::jlimit(0, NKIT - 1, k);
    std::vector<float> v((size_t)NPARAM, 0.0f);
    for (int i = 0; i < NPARAM; i++) v[(size_t)i] = value(i);
    kitValues(k, v.data());
    for (int i = 0; i < NPARAM; i++)
        if (kitSets(i) && std::fabs(v[(size_t)i] - value(i)) > 1e-6f) { gesture(i, true); setValue(i, v[(size_t)i]); gesture(i, false); }
    kit = k;
}

void DrumProcessor::applySoundKit(int sound, int k)
{
    sound = juce::jlimit(0, NSOUND - 1, sound);
    std::vector<float> v((size_t)NPARAM, 0.0f);
    kitValues(juce::jlimit(0, NKIT - 1, k), v.data());
    for (int p = 0; p < NPS; p++) {
        const int i = sp(sound, p);
        if (kitSets(i) && p != P_SOURCE && std::fabs(v[(size_t)i] - value(i)) > 1e-6f) { gesture(i, true); setValue(i, v[(size_t)i]); gesture(i, false); }
    }
}

std::shared_ptr<const Sample> DrumProcessor::readSample(std::unique_ptr<juce::AudioFormatReader> reader, const juce::String& name)
{
    if (reader == nullptr || reader->lengthInSamples < 2 || reader->sampleRate <= 0 || reader->numChannels < 1) return {};
    const int n = (int)juce::jmin<juce::int64>(reader->lengthInSamples, (juce::int64)(reader->sampleRate * kMaxSampleSeconds));
    const int channels = juce::jmin(2, (int)reader->numChannels);
    juce::AudioBuffer<float> in(channels, n);
    if (! reader->read(&in, 0, n, 0, true, true)) return {};
    auto s = std::make_shared<Sample>();
    s->rate = reader->sampleRate;
    s->name = name.toStdString();
    s->data.resize((size_t)n);
    for (int i = 0; i < n; i++)               // one channel: the panel's Width makes it wide again
        s->data[(size_t)i] = channels > 1 ? 0.5f * (in.getSample(0, i) + in.getSample(1, i)) : in.getSample(0, i);
    return s;
}

bool DrumProcessor::loadSample(int sound, const juce::File& file)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    auto s = readSample(std::unique_ptr<juce::AudioFormatReader>(formats.createReaderFor(file)), file.getFileNameWithoutExtension());
    if (s == nullptr) return false;
    withEngine([&](Engine& e) { e.setSample(sound, s); });
    const int source = sp(sound, P_SOURCE);
    gesture(source, true); setValue(source, 1.0f); gesture(source, false);
    return true;
}

void DrumProcessor::clearSample(int sound)
{
    withEngine([&](Engine& e) { e.setSample(sound, nullptr); });
    const int source = sp(sound, P_SOURCE);
    gesture(source, true); setValue(source, 0.0f); gesture(source, false);
}

juce::String DrumProcessor::sampleName(int sound)
{
    const juce::ScopedLock sl(lock);
    const auto s = engine.sample(sound);
    return s ? juce::String(s->name) : juce::String();
}

// ---------------------------------------------------------------- saved with the project ---
void DrumProcessor::getStateInformation(juce::MemoryBlock& dest)
{
    auto set = std::make_unique<PatternSet>();
    std::shared_ptr<const Sample> samples[NSOUND];
    { const juce::ScopedLock sl(lock); *set = engine.patterns(); for (int s = 0; s < NSOUND; s++) samples[s] = engine.sample(s); }

    juce::MemoryOutputStream packed;
    {
        juce::GZIPCompressorOutputStream zip(packed);
        for (const auto& p : set->pat) {
            zip.writeByte((char)p.len);
            for (int s = 0; s < NSOUND; s++) zip.writeByte((char)p.rowLen[s]);
            for (int s = 0; s < NSOUND; s++)
                for (const auto& st : p.step[s]) {
                    for (auto b : { st.on, st.vel, st.rep, st.cond, (uint8_t)st.nudge }) zip.writeByte((char)b);
                    for (const auto& l : st.lock) { zip.writeByte((char)l.p); zip.writeByte((char)l.v); }
                }
        }
        zip.writeByte((char)set->chainLength);
        for (auto c : set->chain) zip.writeByte((char)c);
    }

    juce::ValueTree root("DRUM1");
    root.setProperty("version", 1, nullptr);
    root.setProperty("patterns", juce::var(packed.getData(), packed.getDataSize()), nullptr);
    root.setProperty("kit", kit.load(), nullptr);
    root.setProperty("view", view.load(), nullptr);
    root.setProperty("selected", selected.load(), nullptr);
    for (int s = 0; s < NSOUND; s++) {
        if (samples[s] == nullptr) continue;
        juce::MemoryBlock flac;
        {
            std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::MemoryOutputStream>(flac, false);
            juce::FlacAudioFormat format;
            const auto options = juce::AudioFormatWriterOptions {}.withSampleRate(samples[s]->rate).withNumChannels(1).withBitsPerSample(24);
            if (auto writer = format.createWriterFor(stream, options)) {
                const float* data = samples[s]->data.data();
                writer->writeFromFloatArrays(&data, 1, (int)samples[s]->data.size());
            }
        }
        root.setProperty("sample" + juce::String(s), juce::var(flac.getData(), flac.getSize()), nullptr);
        root.setProperty("sampleName" + juce::String(s), juce::String(samples[s]->name), nullptr);
    }
    root.appendChild(state.copyState(), nullptr);
    juce::MemoryOutputStream out(dest, false);
    root.writeToStream(out);
}

void DrumProcessor::setStateInformation(const void* data, int size)
{
    const auto root = juce::ValueTree::readFromData(data, (size_t)size);
    if (! root.hasType("DRUM1")) return;
    if (auto params = root.getChildWithName("params"); params.isValid()) state.replaceState(params.createCopy());
    kit = juce::jlimit(0, NKIT - 1, (int)root.getProperty("kit", 0));
    view = juce::jlimit(0, 3, (int)root.getProperty("view", 0));
    selected = juce::jlimit(0, NSOUND - 1, (int)root.getProperty("selected", 0));

    std::shared_ptr<const Sample> samples[NSOUND];
    for (int s = 0; s < NSOUND; s++) {
        const auto v = root.getProperty("sample" + juce::String(s));
        if (const auto* block = v.getBinaryData()) {
            juce::FlacAudioFormat format;
            samples[s] = readSample(std::unique_ptr<juce::AudioFormatReader>(
                                        format.createReaderFor(new juce::MemoryInputStream(*block, false), true)),
                                    root.getProperty("sampleName" + juce::String(s)).toString());
        }
    }

    // the patterns, taken only if the whole block is there
    auto set = std::make_unique<PatternSet>();
    bool ok = false;
    if (const auto* block = root.getProperty("patterns").getBinaryData()) {
        juce::MemoryInputStream packed(*block, false);
        juce::GZIPDecompressorInputStream zip(packed);
        juce::MemoryBlock all;
        zip.readIntoMemoryBlock(all);
        const size_t wanted = (size_t)NPAT * (1 + NSOUND + NSOUND * NSTEP * (5 + 2 * NLOCK)) + 1 + NCHAIN;
        if (all.getSize() == wanted) {
            const auto* b = static_cast<const uint8_t*>(all.getData());
            for (auto& p : set->pat) {
                p.len = *b++;
                for (int s = 0; s < NSOUND; s++) p.rowLen[s] = *b++;
                for (int s = 0; s < NSOUND; s++)
                    for (auto& st : p.step[s]) {
                        st.on = *b++ ? 1 : 0;
                        st.vel = (uint8_t)juce::jlimit(1, 127, (int)*b++);
                        st.rep = (uint8_t)juce::jmin((int)*b++, NREP - 1);
                        st.cond = (uint8_t)juce::jmin((int)*b++, NCOND - 1);
                        st.nudge = (int8_t)juce::jlimit(-50, 50, (int)(int8_t)*b++);
                        for (auto& l : st.lock) { l.p = *b++; l.v = *b++; }
                    }
            }
            set->chainLength = *b++;
            for (auto& c : set->chain) c = *b++;
            ok = true;
        }
    }

    {
        const juce::ScopedLock sl(lock);
        pushParams(true);
        for (int s = 0; s < NSOUND; s++) engine.setSample(s, samples[s]);
        if (ok) engine.setPatterns(*set);
        engine.selectPattern(juce::roundToInt(value(gp(G_PATTERN))) - 1);
    }
    patternsChanged();
}

juce::AudioProcessorEditor* DrumProcessor::createEditor() { return new DrumEditor(*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new DrumProcessor(); }
