// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Engine.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>

class DrumProcessor : public juce::AudioProcessor {
public:
    DrumProcessor();

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "DRUM-1"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 8.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return "Default"; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // for the editor (message thread)
    float value(int index) const { return raw[(size_t)index]->load(); }
    void setValue(int index, float value);
    void gesture(int index, bool starting);
    template <class F> auto withEngine(F&& f) { const juce::ScopedLock sl(lock); return f(engine); }
    void applyKit(int kit);                        // every sound and the master
    void applySoundKit(int sound, int kit);        // one sound, as that kit has it
    bool loadSample(int sound, const juce::File&);
    void clearSample(int sound);
    juce::String sampleName(int sound);
    void patternsChanged() { revision++; }

    std::atomic<int> revision { 1 };               // counts edits of the patterns, so the panel knows to reread
    std::atomic<int> kit { 0 };
    std::atomic<int> view { 0 };                   // 0 desk, 1 grid, 2 sound, 3 master
    std::atomic<int> selected { 0 };               // the sound the panel is on
    std::atomic<double> tempo { 128.0 };           // the host's, for the screen's synced LFO

    static constexpr double kMaxSampleSeconds = 10.0;

private:
    juce::AudioProcessorValueTreeState::ParameterLayout makeParameters();
    static BusesProperties makeBuses();
    std::shared_ptr<const drum::Sample> readSample(std::unique_ptr<juce::AudioFormatReader>, const juce::String& name);
    void pushParams(bool all);

    juce::AudioProcessorValueTreeState state;
    std::vector<std::atomic<float>*> raw;
    std::vector<juce::RangedAudioParameter*> parameters;
    std::vector<float> applied;

    drum::Engine engine;
    juce::CriticalSection lock;                    // the engine: the audio thread, and the editor's short visits
    juce::AudioBuffer<float> spare;                // for a host that gives one channel
    std::vector<drum::Midi> events;
    double lastBpm = 128.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DrumProcessor)
};
