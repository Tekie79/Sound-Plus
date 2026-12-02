#pragma once
#include <set>
#include "DesignModel.h"
namespace sp
{
// M10.2: exact conversions between a Resolve timeline's rational frame clock and design samples,
// and the identity-preserving merge of Resolve markers into design spots.
struct ResolveMarker
{
    int64_t frame = 0; // Offset from the Resolve timeline start (GetMarkers key).
    int64_t duration = 1;
    juce::String name, note, color, customData;
};
// Absolute Resolve frame → design sample: the first sample at or after the frame boundary (exact).
int64_t resolveFrameToSample(const ResolveLink &, int64_t absoluteFrame, double sampleRate);
// Design sample → absolute Resolve frame (floor: the frame that contains the sample).
int64_t sampleToResolveFrame(const ResolveLink &, int64_t sample, double sampleRate);
// The link for the active Resolve timeline, from the bridge's `timeline.read` response.
// `anchorFrame` < 0 anchors at the timeline start.
ResolveLink resolveLinkFromTimeline(const juce::var &timelineRead, int64_t anchorFrame = -1);
juce::String resolveMarkerKey(const ResolveMarker &);
struct SpotMergeReport
{
    int added = 0, unchanged = 0, updated = 0, removed = 0, beforeAnchor = 0, overLimit = 0;
    juce::String summary() const;
};
// Merges a full marker read-back into `spots`:
// - identity is the marker's custom data ("soundplus:<spotId>" for spots SoundPlus wrote, otherwise
//   the editor's own custom data); markers without custom data match by original frame and name.
// - Resolve-origin spots whose marker changed are updated *and flagged* (changedInResolve);
//   spots whose marker is gone are flagged removedInResolve, never deleted.
// - markers before the anchor (negative design time) are reported and skipped.
SpotMergeReport mergeResolveMarkers(std::vector<DesignSpot> &spots, const std::vector<ResolveMarker> &markers,
                                    const ResolveLink &, double sampleRate);
std::vector<ResolveMarker> resolveMarkersFromJson(const juce::var &markers);
// Live sync (review SP-05, found in the receiver run): while SoundPlus could not move a spot's own marker
// (its destination is held in Resolve), the marker Resolve still shows is SoundPlus's stale position, not
// an editor move. Restores those spots' position after a merge so the conflict stays visible instead of
// silently moving the spot. `conflicted` are spot ids from the last markers.sync reply.
void keepConflictedSpots(std::vector<DesignSpot> &merged, const std::vector<DesignSpot> &before,
                         const std::set<juce::String> &conflicted);
} // namespace sp
