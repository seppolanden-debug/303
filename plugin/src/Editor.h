// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Face.h"
#include "Processor.h"
#include <juce_gui_extra/juce_gui_extra.h>

// a handle that drags the pattern, as a MIDI file, out of the window (onto a track in Reaper)
class DragPattern : public juce::Component {
public:
    explicit DragPattern(AcidProcessor& p) : processor(p) { setMouseCursor(juce::MouseCursor::DraggingHandCursor); }
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override { dragging = false; }
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseEnter(const juce::MouseEvent&) override { repaint(); }
    void mouseExit(const juce::MouseEvent&) override { repaint(); }
    juce::File writeMidi() const;

private:
    AcidProcessor& processor;
    bool dragging = false;
};

class AcidEditor : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit AcidEditor(AcidProcessor&);
    ~AcidEditor() override { stopTimer(); }
    void paint(juce::Graphics&) override;
    void resized() override;
    bool pageReady() const { return ready; }       // the panel has loaded and spoken

private:
    void timerCallback() override;
    void message(const juce::var&);
    void sendInit();
    void chooseLayout(int which);

    AcidProcessor& processor;
    juce::TextButton layouts[3];
    juce::Label missing;
    DragPattern drag;
    std::unique_ptr<juce::WebBrowserComponent> web;
    acid::Face face;
    bool ready = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AcidEditor)
};
