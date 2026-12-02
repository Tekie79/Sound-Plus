#include "ResolveSpots.h"
#include <cmath>
#include <map>
#include <set>
namespace sp
{
namespace
{
// Sample rates are integral in practice (44.1k/48k/96k); reject anything else instead of rounding.
int64_t integralRate(double rate)
{
    const auto r = (int64_t)std::llround(rate);
    if (r <= 0 || std::abs(rate - (double)r) > 1e-9)
        throw std::runtime_error("Resolve spots need an integral sample rate");
    return r;
}
} // namespace
int64_t resolveFrameToSample(const ResolveLink &l, int64_t absoluteFrame, double sampleRate)
{
    // sample = ceil((frame - anchor) * rate * den / num): the first sample at or after the frame boundary,
    // so sampleToResolveFrame(resolveFrameToSample(f)) == f exactly. 128-bit avoids overflow.
    const __int128 numerator = (__int128)(absoluteFrame - l.anchorFrame) * integralRate(sampleRate) * l.rateDen;
    const __int128 denominator = l.rateNum;
    __int128 q = numerator / denominator;
    if (numerator > 0 && q * denominator != numerator)
        ++q;
    return (int64_t)q;
}
int64_t sampleToResolveFrame(const ResolveLink &l, int64_t sample, double sampleRate)
{
    const __int128 numerator = (__int128)sample * l.rateNum;
    const __int128 denominator = (__int128)integralRate(sampleRate) * l.rateDen;
    __int128 frames = numerator / denominator;
    if (numerator < 0 && frames * denominator != numerator)
        --frames; // floor for negative values
    return l.anchorFrame + (int64_t)frames;
}
ResolveLink resolveLinkFromTimeline(const juce::var &read, int64_t anchorFrame)
{
    const auto timing = read["timing"];
    if (!timing.isObject())
        throw std::runtime_error("Resolve did not report the timeline clock");
    ResolveLink l;
    l.project = read["project"].toString();
    l.timeline = read["timeline"].toString();
    l.projectName = read["projectName"].toString();
    l.timelineName = read["timelineName"].toString();
    l.rateNum = (juce::int64)timing["rateNum"];
    l.rateDen = (juce::int64)timing["rateDen"];
    l.dropFrame = (bool)timing["dropFrame"];
    l.startFrame = (juce::int64)timing["startFrame"];
    l.startTimecode = timing["startTimecode"].toString();
    l.anchorFrame = anchorFrame < 0 ? l.startFrame : anchorFrame;
    if (l.rateNum <= 0 || l.rateDen <= 0 || l.anchorFrame < l.startFrame)
        throw std::runtime_error("Resolve reported an invalid timeline clock or anchor");
    return l;
}
juce::String resolveMarkerKey(const ResolveMarker &m)
{
    return m.customData.isNotEmpty() ? "custom:" + m.customData
                                     : "frame:" + juce::String(m.frame) + "|" + m.name;
}
juce::String SpotMergeReport::summary() const
{
    juce::StringArray parts;
    auto add = [&](int n, const char *what)
    {
        if (n > 0)
            parts.add(juce::String(n) + " " + what);
    };
    add(added, "added");
    add(updated, "changed in Resolve");
    add(removed, "removed in Resolve (kept, flagged)");
    add(unchanged, "unchanged");
    add(beforeAnchor, "before the link anchor (skipped)");
    add(overLimit, "over the spot limit (skipped)");
    return parts.isEmpty() ? juce::String("No Resolve markers") : parts.joinIntoString(", ");
}
std::vector<ResolveMarker> resolveMarkersFromJson(const juce::var &markers)
{
    std::vector<ResolveMarker> out;
    if (auto *a = markers.getArray())
        for (auto &m : *a)
            out.push_back({(juce::int64)m["frame"], std::max<int64_t>(1, (juce::int64)m["duration"]),
                           m["name"].toString(), m["note"].toString(), m["color"].toString(),
                           m["customData"].toString()});
    return out;
}
SpotMergeReport mergeResolveMarkers(std::vector<DesignSpot> &spots, const std::vector<ResolveMarker> &markers,
                                    const ResolveLink &link, double sampleRate)
{
    SpotMergeReport report;
    std::map<juce::String, size_t> byId, byKey;
    for (size_t i = 0; i < spots.size(); ++i)
    {
        byId[spots[i].id] = i;
        if (spots[i].resolveKey.isNotEmpty())
            byKey[spots[i].resolveKey] = i;
    }
    std::set<size_t> seen;
    for (const auto &m : markers)
    {
        const auto absolute = link.startFrame + m.frame;
        if (absolute < link.anchorFrame)
        {
            ++report.beforeAnchor;
            continue;
        }
        const auto sample = resolveFrameToSample(link, absolute, sampleRate);
        // Spots SoundPlus exported carry their own id; everything else uses the marker key.
        std::optional<size_t> match;
        if (m.customData.startsWith("soundplus:"))
            if (auto f = byId.find(m.customData.fromFirstOccurrenceOf("soundplus:", false, false)); f != byId.end())
                match = f->second;
        const auto key = resolveMarkerKey(m);
        if (!match)
            if (auto f = byKey.find(key); f != byKey.end())
                match = f->second;
        if (match)
        {
            auto &spot = spots[*match];
            seen.insert(*match);
            // SoundPlus-owned spots are published from their own position; compare against that.
            const auto current = spot.origin == "resolve" ? spot.resolveFrame
                                                          : sampleToResolveFrame(link, spot.frame, sampleRate);
            const bool owned = spot.origin != "resolve";
            const bool differs = current != absolute ||
                                 (!owned && (spot.name != m.name || spot.note != m.note || spot.color != m.color ||
                                             spot.durationFrames != m.duration));
            spot.removedInResolve = false;
            if (!differs)
            {
                ++report.unchanged;
                continue;
            }
            spot.frame = sample;
            spot.resolveFrame = absolute;
            if (!owned) // Names of SoundPlus-owned spots are authored in SoundPlus.
            {
                spot.name = m.name;
                spot.note = m.note;
                spot.color = m.color;
                spot.durationFrames = m.duration;
            }
            spot.changedInResolve = true;
            ++report.updated;
            continue;
        }
        if (spots.size() >= maxDesignSpots)
        {
            ++report.overLimit;
            continue;
        }
        DesignSpot spot;
        spot.name = m.name;
        spot.note = m.note;
        spot.color = m.color;
        spot.frame = sample;
        spot.resolveFrame = absolute;
        spot.durationFrames = m.duration;
        spot.resolveKey = key;
        spot.origin = "resolve";
        byKey[key] = spots.size();
        seen.insert(spots.size());
        spots.push_back(std::move(spot));
        ++report.added;
    }
    for (size_t i = 0; i < spots.size(); ++i)
        if (spots[i].origin == "resolve" && !seen.count(i) && !spots[i].removedInResolve)
        {
            spots[i].removedInResolve = true;
            ++report.removed;
        }
    return report;
}
void keepConflictedSpots(std::vector<DesignSpot> &merged, const std::vector<DesignSpot> &before,
                         const std::set<juce::String> &conflicted)
{
    for (auto &spot : merged)
        if (conflicted.count(spot.id))
            for (const auto &old : before)
                if (old.id == spot.id)
                {
                    spot.frame = old.frame;
                    spot.resolveFrame = old.resolveFrame;
                    spot.changedInResolve = old.changedInResolve;
                    spot.removedInResolve = old.removedInResolve;
                }
}
} // namespace sp
