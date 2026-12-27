// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Pictures.h"
#include "Preview.h"
#include "Processor.h"
#include <juce_gui_extra/juce_gui_extra.h>

// a handle that drags the pattern, as a MIDI file, out of the window (onto a track in Reaper)
class DragPattern : public juce::Component {
public:
    explicit DragPattern(DrumProcessor& p) : processor(p) { setMouseCursor(juce::MouseCursor::DraggingHandCursor); }
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override { dragging = false; }
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseEnter(const juce::MouseEvent&) override { repaint(); }
    void mouseExit(const juce::MouseEvent&) override { repaint(); }
    juce::File writeMidi() const;

private:
    DrumProcessor& processor;
    bool dragging = false;
};

class DrumEditor : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit DrumEditor(DrumProcessor&);
    ~DrumEditor() override { stopTimer(); }
    void paint(juce::Graphics&) override;
    void resized() override;
    bool pageReady() const { return ready; }       // the panel has loaded and spoken
    void message(const juce::var&);                // what the panel says (the tests say it too)
    Pictures pictures;                             // behind the panel

private:
    void timerCallback() override;
    void sendInit();
    void sendPatterns();
    void sendWave();
    void chooseSample(int sound);
    void sendPictures();

    DrumProcessor& processor;
    juce::Label missing, note;
    DragPattern drag;
    std::unique_ptr<juce::WebBrowserComponent> web;
    std::unique_ptr<juce::FileChooser> chooser;
    bool ready = false;
    int sentRevision = -1, sentPattern = -1, noteFor = 0;
    std::vector<float> waveFor;                 // what the screen's picture was last made from
    juce::uint32 waveAt = 0;
    std::unique_ptr<drum::Preview> preview;     // an engine of its own that only draws

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DrumEditor)
};
