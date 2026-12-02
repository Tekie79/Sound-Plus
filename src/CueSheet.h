#pragma once
#include <juce_core/juce_core.h>
#include <vector>
namespace sp
{
// CUE spotting import. Each TRACK's INDEX 01 (mm:ss:ff at 75 CD frames per second) becomes a named
// cue point; TITLE (track level) names it. Malformed lines are rejected with their line number rather
// than guessed, so a bad sheet never places markers at wrong times.
struct CuePoint
{
    juce::String name;
    double seconds = 0;
};
inline std::vector<CuePoint> parseCueSheet(const juce::String &text, size_t limit = 128)
{
    std::vector<CuePoint> cues;
    juce::String pendingTitle;
    bool inTrack = false;
    int number = 0;
    auto lines = juce::StringArray::fromLines(text);
    for (int i = 0; i < lines.size(); ++i)
    {
        auto line = lines[i].trim();
        auto keyword = line.upToFirstOccurrenceOf(" ", false, false).toUpperCase();
        auto rest = line.fromFirstOccurrenceOf(" ", false, false).trim();
        auto fail = [&](const juce::String &why)
        { throw std::runtime_error(("CUE line " + juce::String(i + 1) + ": " + why).toStdString()); };
        if (keyword == "TRACK")
        {
            inTrack = true;
            pendingTitle.clear();
            number = rest.upToFirstOccurrenceOf(" ", false, false).getIntValue();
        }
        else if (keyword == "TITLE" && inTrack)
            pendingTitle = rest.unquoted().substring(0, 128);
        else if (keyword == "INDEX" && inTrack)
        {
            auto parts = juce::StringArray::fromTokens(rest, " ", "");
            if (parts.size() != 2)
                fail("INDEX needs a number and mm:ss:ff");
            if (parts[0].getIntValue() != 1)
                continue; // Only INDEX 01 marks the audible start; INDEX 00 is pregap.
            auto time = juce::StringArray::fromTokens(parts[1], ":", "");
            if (time.size() != 3 || !time[0].containsOnly("0123456789") || !time[1].containsOnly("0123456789") ||
                !time[2].containsOnly("0123456789") || time[1].getIntValue() >= 60 || time[2].getIntValue() >= 75)
                fail("invalid time \"" + parts[1] + "\" (expected mm:ss:ff, 75 frames per second)");
            if (cues.size() >= limit)
                fail("more than " + juce::String((int)limit) + " cues");
            CuePoint cue;
            cue.seconds = time[0].getIntValue() * 60.0 + time[1].getIntValue() + time[2].getIntValue() / 75.0;
            cue.name = pendingTitle.isNotEmpty() ? pendingTitle : "Cue " + juce::String(number);
            if (!cues.empty() && cue.seconds < cues.back().seconds)
                fail("cue times must not go backwards");
            cues.push_back(std::move(cue));
        }
    }
    if (cues.empty())
        throw std::runtime_error("The CUE sheet has no TRACK with INDEX 01");
    return cues;
}
} // namespace sp
