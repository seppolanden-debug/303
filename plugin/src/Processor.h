// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Engine.h"
#include <juce_audio_processors/juce_audio_processors.h>

class AcidProcessor : public juce::AudioProcessor {
public:
    AcidProcessor();

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "ACID-1"; }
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

    std::atomic<int> layout { 0 };          // 0 piano roll, 1 desk, 2 signal path

private:
    juce::AudioProcessorValueTreeState::ParameterLayout makeParameters();
    void controller(int number, int data);

    juce::AudioProcessorValueTreeState state;
    std::vector<std::atomic<float>*> raw;
    std::vector<juce::RangedAudioParameter*> parameters;
    std::vector<float> applied;

    acid::Engine engine;
    juce::CriticalSection lock;             // the engine: the audio thread, and the editor's short visits
    std::vector<float> mono;
    std::vector<acid::Midi> events;
    double lastBpm = 138.0, rate = 48000.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AcidProcessor)
};
