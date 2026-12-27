// SPDX-License-Identifier: GPL-3.0-only
#include "Pictures.h"

juce::StringArray Pictures::list() const
{
    juce::StringArray names;
    for (const auto& f : folder.findChildFiles(juce::File::findFiles, false, "p*.jpg"))
        if (ours(f.getFileName())) names.add(f.getFileName());
    names.sort(false);
    return names;
}

juce::File Pictures::file(const juce::String& name) const
{
    if (! ours(name)) return {};                         // nothing but our own: no path gets in through a name
    const auto f = folder.getChildFile(name);
    return f.existsAsFile() ? f : juce::File {};
}

bool Pictures::add(const juce::String& base64)
{
    if (base64.length() > (int)(kLargest * 4 / 3 + 4) || list().size() >= kMost) return false;
    juce::MemoryOutputStream bytes;
    if (! juce::Base64::convertFromBase64(bytes, base64) || bytes.getDataSize() < 4) return false;
    const auto* d = static_cast<const juce::uint8*>(bytes.getData());
    if (d[0] != 0xff || d[1] != 0xd8) return false;      // a JPEG
    if (! folder.createDirectory()) return false;
    // names that sort in the order they came, and are never used twice (the panel's browser keeps what it has seen)
    const auto name = "p" + juce::String(juce::Time::currentTimeMillis()).paddedLeft('0', 15) + "-"
                    + juce::String(++serial).paddedLeft('0', 6) + ".jpg";
    return folder.getChildFile(name).replaceWithData(bytes.getData(), bytes.getDataSize());
}

void Pictures::clear()
{
    for (const auto& name : list()) folder.getChildFile(name).deleteFile();
}

juce::var Pictures::look() const
{
    return juce::JSON::parse(folder.getChildFile("look.json"));
}

void Pictures::setLook(const juce::var& v)
{
    if (v.getDynamicObject() == nullptr || ! folder.createDirectory()) return;
    folder.getChildFile("look.json").replaceWithText(juce::JSON::toString(v));
}
