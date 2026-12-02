#pragma once
#include "DesignSession.h"
#include "ResolveSession.h"
#include "ResolveSpots.h"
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
    bool following() const { return isTimerRunning(); }
    // Shared bridge for other M10+ features (e.g. M12 proxy renders). Call from worker threads only.
    ResolveSession &bridgeSession() { return bridge; }
    void setFollow(bool enabled)
    {
        lastFollowed = -1;
        if (enabled)
            startTimerHz(10);
        else
            stopTimer();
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
    void timerCallback() override
    {
        // Follow: Resolve playhead → SoundPlus, only while SoundPlus is not playing.
        if (polling || !session.document.resolveLink || session.ownsPlayback())
            return;
        polling = true;
        auto flag = alive;
        const auto link = *session.document.resolveLink;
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
                juce::MessageManager::callAsync(
                    [this, flag, link, r]
                    {
                        if (!*flag)
                            return;
                        polling = false;
                        if (!(bool)r["ok"] || r["timeline"].toString() != link.timeline || session.ownsPlayback())
                            return;
                        const auto frame = (juce::int64)r["frame"];
                        if (frame == lastFollowed)
                            return;
                        lastFollowed = frame;
                        const auto sample = resolveFrameToSample(link, frame, session.document.sampleRate);
                        if (sample >= 0 && sample != session.document.playhead)
                            session.seek(sample);
                    });
            });
    }
    DesignSession &session;
    ResolveSession bridge;
    SerialWorker worker;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    bool polling = false;
    int64_t lastFollowed = -1;
};
} // namespace sp
