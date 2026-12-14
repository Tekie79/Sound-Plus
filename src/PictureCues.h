#pragma once
#include "PictureClock.h"
#include <set>
namespace sp
{
inline juce::String pictureIdentity(const PictureLink &p)
{
    if (p.collectedIdentity.isNotEmpty())
        return p.collectedIdentity;
    return juce::String::toHexString((p.path + "|" + juce::String(p.fileSize) + "|" +
        juce::String(p.fileModified) + "|" + juce::String(p.fpsNum) + "/" +
        juce::String(p.fpsDen) + "|" + p.signature).hashCode64());
}
inline bool samePicture(PictureLink a, const PictureLink &b)
{
    a.offsetSample = b.offsetSample;
    return a == b;
}
inline bool currentPictureFile(const PictureLink &p)
{
    const juce::File f(p.path);
    return f.existsAsFile() && f.getSize() == p.fileSize &&
           f.getLastModificationTime().toMilliseconds() == p.fileModified;
}
inline SpotProposal proposedCue(const PictureLink &p, int64_t rate, juce::String kind, int64_t frame, float score)
{
    return {kind, pictureFrameToSample(p, frame, rate), score, frame,
            pictureIdentity(p) + "/" + kind + "/" + juce::String(frame)};
}
inline std::vector<DesignSpot> newPictureSpots(const DesignDocument &d, const std::vector<SpotProposal> &pending)
{
    std::vector<DesignSpot> result;
    if (!d.picture)
        return result;
    std::set<juce::String> keys;
    std::set<std::pair<juce::String, int64_t>> legacy;
    for (const auto &s : d.spots)
        if (s.origin == "detected")
        {
            if (s.detectionKey.isEmpty())
                legacy.emplace(s.name, s.frame);
            else
                keys.insert(s.detectionKey);
        }
    for (const auto &p : pending)
    {
        const auto event = proposedCue(*d.picture, (int64_t)d.sampleRate, p.kind, p.videoFrame, p.score);
        const juce::String name = p.kind == "cut" ? "Cut" : "Hit";
        if (event.frame < 0 || event.detectionKey != p.detectionKey || legacy.count({name, event.frame}) ||
            !keys.insert(p.detectionKey).second)
            continue;
        DesignSpot s;
        s.name = name;
        s.origin = "detected";
        s.detectionKey = p.detectionKey;
        s.color = p.kind == "cut" ? "Cyan" : "Yellow";
        s.frame = event.frame;
        result.push_back(std::move(s));
    }
    return result;
}
} // namespace sp
