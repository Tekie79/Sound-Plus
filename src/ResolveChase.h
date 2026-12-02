#pragma once
#include "ResolveSpots.h"
namespace sp
{
// Resolve's scripting API cannot start or stop its transport, but its playhead can be read in ~1.5 ms.
// Chase infers Resolve's transport from playhead motion and locks SoundPlus to it. Pure logic: the
// caller feeds observations and executes the returned action on the message thread.
// Receiver finding (Resolve Studio 21.1.2): during playback GetCurrentTimecode keeps returning the
// start position and only reports the stop position afterwards, so in practice chase follows locates
// and stop positions; the playback-lock branch only engages if a Resolve build reports live motion.
struct ChaseState
{
    int64_t lastFrame = -1;
    double lastMs = 0;
    int advancing = 0, still = 0; // Consecutive polls with / without playhead motion.
    bool resolvePlaying = false, chasing = false; // chasing = SoundPlus playback was started by chase.
    int64_t pushedFrame = -1;     // Last frame SoundPlus sent to Resolve (echo suppression).
    int64_t parkedFrame = -1;     // Last Resolve frame SoundPlus parked on while stopped.
};
struct ChaseAction
{
    enum Kind { none, start, seek, stop, park } kind = none;
    int64_t sample = 0;
};
struct ChaseSettings
{
    int startPolls = 2;        // Polls of motion before SoundPlus starts (rejects single scrub steps).
    int stopPolls = 3;         // Polls without motion before SoundPlus stops.
    double driftFrames = 2.0;  // Re-seek threshold while both play.
    int64_t latencySamples = 0; // SoundPlus output latency: start this much earlier to land in sync.
};
// One observation of Resolve's playhead (absolute frame) at `nowMs`. `playing`/`position` describe
// SoundPlus (position in design samples while it plays).
inline ChaseAction updateChase(ChaseState &s, const ResolveLink &link, int64_t frame, double nowMs, bool playing,
                               int64_t position, double sampleRate, const ChaseSettings &k = {})
{
    ChaseAction action;
    const bool moved = s.lastFrame >= 0 && frame != s.lastFrame;
    const bool forward = s.lastFrame >= 0 && frame > s.lastFrame;
    // A single jump (scrub, click, or our own push) is a locate, not playback.
    const double expectedStep = (nowMs - s.lastMs) * (double)link.rateNum / (double)link.rateDen / 1000.0;
    const bool playLike = forward && expectedStep > 0 && (double)(frame - s.lastFrame) <= expectedStep * 2.5 + 2;
    s.advancing = playLike ? s.advancing + 1 : 0;
    s.still = moved ? 0 : s.still + 1;
    const auto target = resolveFrameToSample(link, frame, sampleRate);
    if (!s.resolvePlaying && s.advancing >= k.startPolls)
    {
        s.resolvePlaying = true;
        if (!playing && target >= 0)
        {
            s.chasing = true;
            action = {ChaseAction::start, std::max<int64_t>(0, target + k.latencySamples)};
        }
    }
    else if (s.resolvePlaying && s.still >= k.stopPolls)
    {
        s.resolvePlaying = false;
        if (s.chasing && target >= 0)
            action = {ChaseAction::stop, target};
        s.chasing = false;
    }
    else if (s.resolvePlaying && s.chasing && playing && target >= 0)
    {
        const double frameSamples = sampleRate * (double)link.rateDen / (double)link.rateNum;
        if (std::abs((double)(position - (target + k.latencySamples))) > k.driftFrames * frameSamples)
            action = {ChaseAction::seek, target + k.latencySamples};
    }
    else if (!s.resolvePlaying && !playing && !playLike && frame != s.parkedFrame && frame != s.pushedFrame &&
             target >= 0 && s.lastFrame >= 0)
    {
        // Resolve located while both are stopped (a jump now, a single-frame step once it settles).
        action = {ChaseAction::park, target};
        s.parkedFrame = frame;
    }
    if (action.kind == ChaseAction::stop)
        s.parkedFrame = frame;
    s.lastFrame = frame;
    s.lastMs = nowMs;
    return action;
}
} // namespace sp
