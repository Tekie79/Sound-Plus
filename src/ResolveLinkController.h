#pragma once
#include "DesignSession.h"
#include "ResolveSession.h"
#include "ResolveSpots.h"
#include "ResolveChase.h"
#include "SerialWorker.h"
#include "TimelineInterchange.h"
#include <juce_events/juce_events.h>
#include <atomic>
#include <memory>
namespace sp
{
// M10 message-thread façade over the persistent Resolve bridge. Every bridge call runs on one
// serial worker; results return to the message thread through callAsync guarded by `alive`.
// Nothing here touches the audio thread.
class ResolveLinkController final : private juce::Timer
{
  public:
    using Done = std::function<void(const juce::String &message, bool ok)>;
    explicit ResolveLinkController(DesignSession &s,
                                   juce::File interpreter = ResolveSession::defaultInterpreter(),
                                   juce::File script = ResolveSession::defaultScript())
        : session(s), bridge(std::move(interpreter), std::move(script))
    {
    }
    ~ResolveLinkController() override
    {
        stopTimer();
        *alive = false;
        worker.finish({});
    }
    // Aligns the design with the active Resolve timeline: design sample 0 = timeline start, or the
    // Resolve playhead when `atPlayhead`.
    void link(bool atPlayhead, Done done)
    {
        run([this, atPlayhead](juce::var &out) { out = bridge.request(op("timeline.read"), 10000); },
            [this, atPlayhead, done](const juce::var &read)
            {
                auto link = resolveLinkFromTimeline(
                    read, atPlayhead ? (juce::int64)read["timing"]["playheadFrame"] : (juce::int64)-1);
                session.editMetadata("Link to Resolve timeline", [&](auto &d) { d.resolveLink = link; });
                done("Linked to \"" + link.timelineName + "\" at " +
                         (atPlayhead ? read["timing"]["playheadTimecode"].toString() : link.startTimecode),
                     true);
            },
            done);
    }
    void importMarkers(Done done)
    {
        if (!session.document.resolveLink)
            return done("Link this design to a Resolve timeline first", false);
        run([this](juce::var &out) { out = bridge.request(op("timeline.read"), 10000); },
            [this, done](const juce::var &read)
            {
                const auto &link = *session.document.resolveLink;
                if (read["timeline"].toString() != link.timeline || read["project"].toString() != link.project)
                    return done("Resolve shows a different project or timeline than the linked one (\"" +
                                    link.timelineName + "\"). Open it, or link again.",
                                false);
                SpotMergeReport report;
                const auto markers = resolveMarkersFromJson(read["markers"]);
                session.editMetadata("Import Resolve markers",
                                     [&](auto &d)
                                     { report = mergeResolveMarkers(d.spots, markers, link, d.sampleRate); });
                done("Resolve markers: " + report.summary(), true);
            },
            done);
    }
    // Sync modes: off; chase (Resolve leads: SoundPlus follows locates and locks to Resolve playback);
    // two-way (also pushes SoundPlus stops/locates to Resolve's playhead).
    enum class SyncMode { off, chase, twoWay };
    SyncMode syncMode() const { return mode; }
    bool following() const { return mode != SyncMode::off; }
    // Shared bridge for other M10+ features (e.g. M12 proxy renders). Call from worker threads only.
    ResolveSession &bridgeSession() { return bridge; }
    void setFollow(bool enabled) { setSyncMode(enabled ? SyncMode::chase : SyncMode::off); }
    void setSyncMode(SyncMode m)
    {
        mode = m;
        chase = {};
        lastPlaying = false;
        lastPlayhead = -1;
        lastParkSample = -1;
        updateTimer();
    }
    bool markerSyncing() const { return markerSync; }
    // Live marker sync: re-imports editor markers when they change (every 2 s) and publishes
    // SoundPlus-owned spots (origin soundplus/detected) as markers with custom data "soundplus:<id>".
    void setMarkerSync(bool on)
    {
        markerSync = on;
        lastMarkersHash.clear();
        lastPushedSpotsHash.clear();
        lastMarkerPollMs = 0;
        updateTimer();
    }
    // SoundPlus output latency in samples (device + buffer); chase starts this much earlier.
    std::function<int64_t()> outputLatency;
    std::function<void(const juce::String &)> onSyncMessage;
    // Publishes SoundPlus-owned spots now. Editor markers (other custom data) are never touched.
    void pushSpots(Done done)
    {
        if (!session.document.resolveLink)
            return done("Link this design to a Resolve timeline first", false);
        auto request = spotsRequest();
        run([this, request](juce::var &out) { out = bridge.request(request, 15000); },
            [done](const juce::var &r)
            {
                const auto unresolved = markerProblems(r);
                done("Resolve markers: " + juce::String((int)r["added"]) + " added, " + juce::String((int)r["moved"]) +
                         " moved, " + juce::String((int)r["updated"]) + " updated, " + juce::String((int)r["removed"]) +
                         " removed (SoundPlus-owned only)" + (unresolved.isEmpty() ? juce::String() : ". " + unresolved),
                     unresolved.isEmpty());
            },
            done);
    }
    void sendPlayhead(Done done)
    {
        if (!session.document.resolveLink)
            return done("Link this design to a Resolve timeline first", false);
        const auto link = *session.document.resolveLink;
        const auto frame = sampleToResolveFrame(link, session.document.playhead, session.document.sampleRate);
        run(
            [this, link, frame](juce::var &out)
            {
                auto request = op("playhead.set");
                auto target = juce::var(new juce::DynamicObject());
                target.getDynamicObject()->setProperty("project", link.project);
                target.getDynamicObject()->setProperty("timeline", link.timeline);
                request.getDynamicObject()->setProperty("target", target);
                request.getDynamicObject()->setProperty("frame", (juce::int64)frame);
                out = bridge.request(request, 10000);
            },
            [done](const juce::var &r) { done("Resolve playhead at " + r["timecode"].toString(), true); }, done);
    }
    // Writes an FCPXML or OTIO timeline of the design's plain source clips and its spots.
    void exportTimeline(const juce::File &target, bool otio, Done done)
    {
        if (!session.document.resolveLink)
            return done("Link this design to a Resolve timeline first", false);
        try
        {
            juce::StringArray skipped;
            auto timeline = interchangeFromDesign(session.document, *session.document.resolveLink, skipped);
            const auto text = otio ? writeOtio(timeline) : writeFcpxml(timeline);
            juce::TemporaryFile staging(target);
            if (!staging.getFile().replaceWithText(text) || !staging.overwriteTargetFileWithTemporary())
                throw std::runtime_error("Cannot write the timeline file");
            // Receiver finding (Resolve Studio 21.1.2): its FCPXML import keeps exact positions but puts
            // non-overlapping connected audio on A1 and drops markers. OTIO keeps both.
            int lanes = 0;
            for (const auto &c : timeline.clips)
                lanes = std::max(lanes, c.lane);
            const auto caveat = !otio && (lanes > 1 || !timeline.markers.empty())
                                    ? juce::String(" Note: Resolve's FCPXML import places these clips on A1 and "
                                                   "ignores spots; use OTIO to keep tracks and spots.")
                                    : juce::String();
            done("Exported " + juce::String((int)timeline.clips.size()) + " clips and " +
                     juce::String((int)timeline.markers.size()) + " spots to " + target.getFileName() +
                     (skipped.isEmpty() ? juce::String()
                                        : " (" + juce::String(skipped.size()) +
                                              " clips need rendering and were skipped: " +
                                              skipped.joinIntoString(", ").substring(0, 120) + ")") +
                     caveat,
                 true);
        }
        catch (const std::exception &e)
        {
            done(juce::String::fromUTF8(e.what()), false);
        }
    }

  private:
    static juce::var op(const char *name)
    {
        auto v = juce::var(new juce::DynamicObject());
        v.getDynamicObject()->setProperty("operation", name);
        return v;
    }
    // Runs `call` on the worker; delivers its result (or error) on the message thread.
    void run(std::function<void(juce::var &)> call, std::function<void(const juce::var &)> onResult, Done done)
    {
        auto flag = alive;
        const bool queued = worker.submit(
            [call = std::move(call), onResult = std::move(onResult), done, flag]
            {
                juce::var result;
                juce::String error;
                try
                {
                    call(result);
                    if (!(bool)result["ok"])
                        error = result["error"].toString().isNotEmpty() ? result["error"].toString()
                                                                        : juce::String("Resolve reported an error");
                }
                catch (const std::exception &e)
                {
                    error = juce::String::fromUTF8(e.what());
                }
                juce::MessageManager::callAsync(
                    [flag, result, error, onResult, done]
                    {
                        if (!*flag)
                            return;
                        if (error.isNotEmpty())
                            return done(error, false);
                        try
                        {
                            onResult(result);
                        }
                        catch (const std::exception &e)
                        {
                            done(juce::String::fromUTF8(e.what()), false);
                        }
                    });
            });
        if (!queued)
            done("Resolve link is busy; try again", false);
    }
  public:
    // Conflicts and failures from a markers.sync reply (verified by the receiver's read-back); empty when
    // the reply is complete.
    static juce::String markerProblems(const juce::var &r)
    {
        if ((bool)r["complete"])
            return {};
        juce::StringArray parts;
        if (auto *c = r["conflicts"].getArray(); c && !c->isEmpty())
        {
            juce::StringArray frames;
            for (auto &x : *c)
                frames.add(juce::String((juce::int64)x["frame"]));
            parts.add(juce::String(c->size()) + " spot(s) not placed: frame occupied in Resolve (" +
                      frames.joinIntoString(", ").substring(0, 80) + "); existing markers were left in place");
        }
        if (auto *f = r["failed"].getArray(); f && !f->isEmpty())
            parts.add(juce::String(f->size()) + " marker change(s) not confirmed by Resolve");
        if (parts.isEmpty())
            parts.add("Resolve did not confirm the marker set");
        return parts.joinIntoString("; ");
    }

  private:
    juce::var spotsRequest() const
    {
        const auto &d = session.document;
        const auto &link = *d.resolveLink;
        auto request = op("markers.sync");
        auto target = juce::var(new juce::DynamicObject());
        target.getDynamicObject()->setProperty("project", link.project);
        target.getDynamicObject()->setProperty("timeline", link.timeline);
        request.getDynamicObject()->setProperty("target", target);
        juce::Array<juce::var> markers;
        for (const auto &spot : d.spots)
            if ((spot.origin == "soundplus" || spot.origin == "detected") && !spot.removedInResolve)
            {
                const auto frame = sampleToResolveFrame(link, spot.frame, d.sampleRate) - link.startFrame;
                if (frame < 0)
                    continue;
                auto m = juce::var(new juce::DynamicObject());
                m.getDynamicObject()->setProperty("id", spot.id);
                m.getDynamicObject()->setProperty("frame", (juce::int64)frame);
                m.getDynamicObject()->setProperty("name", spot.name);
                m.getDynamicObject()->setProperty("note", spot.note);
                m.getDynamicObject()->setProperty("color", spot.color.isNotEmpty() ? spot.color : juce::String("Sand"));
                markers.add(m);
            }
        request.getDynamicObject()->setProperty("markers", markers);
        return request;
    }
    void updateTimer()
    {
        if (mode != SyncMode::off || markerSync)
            startTimerHz(20);
        else
            stopTimer();
    }
    void pushPlayhead(const ResolveLink &link, int64_t sample)
    {
        const auto frame = sampleToResolveFrame(link, sample, session.document.sampleRate);
        chase.pushedFrame = frame;
        auto flag = alive;
        worker.submit(
            [this, flag, link, frame]
            {
                auto request = op("playhead.set");
                auto target = juce::var(new juce::DynamicObject());
                target.getDynamicObject()->setProperty("project", link.project);
                target.getDynamicObject()->setProperty("timeline", link.timeline);
                request.getDynamicObject()->setProperty("target", target);
                request.getDynamicObject()->setProperty("frame", (juce::int64)frame);
                try
                {
                    bridge.request(request, 3000);
                }
                catch (const std::exception &)
                {
                }
            });
    }
    void timerCallback() override
    {
        if (!session.document.resolveLink)
            return;
        const auto link = *session.document.resolveLink;
        auto flag = alive;
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (mode != SyncMode::off && !polling)
        {
            polling = true;
            worker.submit(
                [this, flag, link]
                {
                    juce::var r;
                    try
                    {
                        r = bridge.request(op("playhead.get"), 2000);
                    }
                    catch (const std::exception &)
                    {
                    }
                    const double seen = juce::Time::getMillisecondCounterHiRes();
                    juce::MessageManager::callAsync(
                        [this, flag, link, r, seen]
                        {
                            if (!*flag)
                                return;
                            polling = false;
                            if ((bool)r["ok"] && r["timeline"].toString() == link.timeline)
                                observe(link, (juce::int64)r["frame"], seen);
                        });
                });
        }
        if (markerSync && !markerPolling && now - lastMarkerPollMs > 2000)
        {
            markerPolling = true;
            lastMarkerPollMs = now;
            const auto push = spotsRequest();
            const auto pushHash = juce::String(juce::JSON::toString(push["markers"]).hashCode64());
            const bool needPush = pushHash != lastPushedSpotsHash;
            worker.submit(
                [this, flag, push, pushHash, needPush]
                {
                    juce::var read, pushed;
                    try
                    {
                        if (needPush)
                            pushed = bridge.request(push, 15000);
                        read = bridge.request(op("timeline.read"), 10000);
                    }
                    catch (const std::exception &)
                    {
                    }
                    juce::MessageManager::callAsync(
                        [this, flag, read, pushed, pushHash, needPush]
                        {
                            if (!*flag)
                                return;
                            markerPolling = false;
                            if (needPush && (bool)pushed["ok"])
                            {
                                // Only a complete, read-back-verified sync is remembered; otherwise the
                                // next poll retries and the problem stays visible (review SP-05).
                                const auto problems = markerProblems(pushed);
                                if (problems.isEmpty())
                                    lastPushedSpotsHash = pushHash;
                                conflictedSpots.clear();
                                for (const char *key : {"conflicts", "failed"})
                                    if (auto *list = pushed[key].getArray())
                                        for (auto &c : *list)
                                            if (c["id"].toString().isNotEmpty())
                                                conflictedSpots.insert(c["id"].toString());
                                if (problems != lastMarkerProblems && onSyncMessage)
                                    onSyncMessage(problems.isEmpty() ? juce::String("Resolve markers in sync")
                                                                     : "Resolve markers: " + problems + ". Retrying.");
                                lastMarkerProblems = problems;
                            }
                            if (!(bool)read["ok"] || !session.document.resolveLink ||
                                read["timeline"].toString() != session.document.resolveLink->timeline)
                                return;
                            const auto hash = juce::String(juce::JSON::toString(read["markers"]).hashCode64());
                            if (hash == lastMarkersHash && conflictedSpots.empty())
                                return;
                            lastMarkersHash = hash;
                            SpotMergeReport report;
                            const auto markers = resolveMarkersFromJson(read["markers"]);
                            auto spots = session.document.spots;
                            report = mergeResolveMarkers(spots, markers, *session.document.resolveLink,
                                                         session.document.sampleRate);
                            keepConflictedSpots(spots, session.document.spots, conflictedSpots);
                            if (spots != session.document.spots)
                            {
                                session.editMetadata("Sync Resolve markers", [&](auto &d) { d.spots = spots; });
                                if (onSyncMessage)
                                    onSyncMessage("Resolve markers synced: " + report.summary());
                            }
                        });
                });
        }
    }
    juce::String lastMarkerProblems;
    std::set<juce::String> conflictedSpots;
    void observe(const ResolveLink &link, int64_t frame, double nowMs)
    {
        const bool playing = session.ownsPlayback();
        const auto position = playing ? session.automationFrame().value_or(session.document.playhead)
                                      : session.document.playhead;
        // Two-way: SoundPlus-originated stops and locates move Resolve's playhead too.
        if (mode == SyncMode::twoWay && !chase.chasing && !chase.resolvePlaying)
        {
            const bool stoppedHere = lastPlaying && !playing;
            const bool locatedHere = !playing && lastPlayhead >= 0 && session.document.playhead != lastPlayhead &&
                                     session.document.playhead != lastParkSample;
            if (stoppedHere || locatedHere)
                pushPlayhead(link, session.document.playhead);
        }
        ChaseSettings settings;
        settings.latencySamples = outputLatency ? std::max<int64_t>(0, outputLatency()) : 0;
        const auto action =
            updateChase(chase, link, frame, nowMs, playing, position, session.document.sampleRate, settings);
        // Opt-in diagnostics: SOUNDPLUS_CHASE_LOG=<file> appends one line per observation.
        static const juce::File chaseLog(juce::SystemStats::getEnvironmentVariable("SOUNDPLUS_CHASE_LOG", {}));
        if (chaseLog != juce::File())
            chaseLog.appendText(juce::String(nowMs, 1) + " frame " + juce::String(frame) + " playing " +
                                juce::String((int)playing) + " adv " + juce::String(chase.advancing) + " still " +
                                juce::String(chase.still) + " resolvePlaying " + juce::String((int)chase.resolvePlaying) +
                                " action " + juce::String((int)action.kind) + "\n");
        auto say = [&](const juce::String &m)
        {
            if (onSyncMessage)
                onSyncMessage(m);
        };
        switch (action.kind)
        {
        case ChaseAction::start:
            session.seek(action.sample);
            session.play();
            say("Chasing Resolve playback from frame " + juce::String(frame - link.startFrame));
            break;
        case ChaseAction::seek:
            session.seek(action.sample);
            break;
        case ChaseAction::stop:
            session.stop();
            session.seek(action.sample);
            lastParkSample = session.document.playhead;
            say("Resolve stopped: parked at frame " + juce::String(frame - link.startFrame) + " (sample " +
                juce::String(session.document.playhead) + ")");
            break;
        case ChaseAction::park:
            session.seek(action.sample);
            lastParkSample = session.document.playhead;
            break;
        case ChaseAction::none:
            break;
        }
        lastPlaying = session.ownsPlayback();
        lastPlayhead = session.document.playhead;
    }
    DesignSession &session;
    ResolveSession bridge;
    SerialWorker worker;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    SyncMode mode = SyncMode::off;
    ChaseState chase;
    bool polling = false, markerSync = false, markerPolling = false, lastPlaying = false;
    int64_t lastPlayhead = -1, lastParkSample = -1;
    double lastMarkerPollMs = 0;
    juce::String lastMarkersHash, lastPushedSpotsHash;
};
} // namespace sp
