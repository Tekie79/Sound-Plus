#pragma once
#include "DesignModel.h"
#include <juce_core/juce_core.h>
#include <vector>
namespace sp
{
// M10.3: timeline-file interchange with Resolve (works without Studio scripting).
// All positions are exact: record positions are whole timeline frames on the rational clock
// rateNum/rateDen; source ranges and durations are whole samples.
struct InterchangeClip
{
    juce::File file;
    juce::String name;
    int64_t sourceFirst = 0, samples = 0; // Source range in file samples.
    int64_t sampleRate = 48000;
    int channels = 2;
    int64_t recordFrame = 0;              // Absolute timeline frame.
    int lane = 1;                         // 1-based audio track.
};
struct InterchangeMarker
{
    int64_t recordFrame = 0;              // Absolute timeline frame.
    juce::String name, note, id;
};
struct InterchangeTimeline
{
    juce::String name;
    int64_t rateNum = 24, rateDen = 1;
    bool dropFrame = false;
    int64_t startFrame = 0;               // Absolute frame of the timeline start (e.g. 86400 = 01:00:00:00 @24).
    std::vector<InterchangeClip> clips;
    std::vector<InterchangeMarker> markers;
};
// Validates ranges, files and per-lane overlaps; throws with an actionable message.
void validateInterchange(const InterchangeTimeline &);
juce::String writeFcpxml(const InterchangeTimeline &);
juce::String writeOtio(const InterchangeTimeline &);
// Occupied audio ranges from an OTIO timeline (e.g. Resolve's EXPORT_OTIO), in absolute timeline
// frames per 1-based audio track: {track, firstFrame, endFrame (exclusive), name}.
struct OccupiedRange
{
    int track = 0;
    int64_t first = 0, end = 0;
    juce::String name;
};
std::vector<OccupiedRange> readOtioAudioRanges(const juce::var &otio, int64_t rateNum, int64_t rateDen);
// Design layers that are plain source placements (rate 1, forward) on the link's clock. Layers that
// need rendering (rate change, reverse, inserts, pools) are skipped and reported in `skipped`.
InterchangeTimeline interchangeFromDesign(const DesignDocument &, const ResolveLink &, juce::StringArray &skipped);
} // namespace sp
