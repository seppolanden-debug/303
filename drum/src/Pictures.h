// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <juce_core/juce_core.h>

// the pictures behind the panel: copies the panel has already scaled down, and how they are shown.
// One set for every project on this computer; the files they came from are never touched.
class Pictures {
public:
    static constexpr int kMost = 300;
    static constexpr size_t kLargest = 4 * 1024 * 1024;

    static juce::File defaultFolder()
    {
        return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("DRUM-1").getChildFile("Pictures");
    }

    juce::File folder = defaultFolder();                 // the tests point this elsewhere

    juce::StringArray list() const;                      // our file names, in the order they were added
    juce::File file(const juce::String& name) const;     // one of ours, or no file
    bool add(const juce::String& base64);                // one JPEG
    void clear();
    juce::var look() const;                              // how they are shown, as the panel said it
    void setLook(const juce::var&);

private:
    static bool ours(const juce::String& name) { return name.startsWith("p") && name.endsWith(".jpg") && name.substring(1, name.length() - 4).containsOnly("0123456789-"); }
    int serial = 0;
};
