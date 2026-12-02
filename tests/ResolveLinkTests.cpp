// M10 regressions: Resolve clock mapping, marker→spot merge, timeline interchange, design JSON,
// and the persistent bridge session protocol (against a fake bridge; no Resolve required).
#include "DesignModel.h"
#include "ResolveSession.h"
#include "ResolveSpots.h"
#include "ResolveChase.h"
#include "ResolveLinkController.h"
#include "TimelineInterchange.h"
#include <iostream>
#include <thread>
namespace
{
int checks = 0;
void check(bool ok, const char *why)
{
    ++checks;
    if (!ok)
        throw std::runtime_error(why);
}
template <class F> bool rejects(F &&f)
{
    try
    {
        f();
    }
    catch (const std::exception &)
    {
        return true;
    }
    return false;
}
sp::ResolveLink link(int64_t num, int64_t den, int64_t start, int64_t anchor)
{
    sp::ResolveLink l;
    l.project = "p1";
    l.timeline = "t1";
    l.timelineName = "Reel 1";
    l.rateNum = num;
    l.rateDen = den;
    l.startFrame = start;
    l.anchorFrame = anchor;
    return l;
}
void writeWav(const juce::File &f, int frames, int rate = 48000)
{
    juce::WavAudioFormat wav;
    f.deleteFile();
    std::unique_ptr<juce::AudioFormatWriter> w(wav.createWriterFor(f.createOutputStream().release(), rate, 2, 24, {}, 0));
    juce::AudioBuffer<float> b(2, frames);
    b.clear();
    w->writeFromAudioSampleBuffer(b, 0, frames);
}
} // namespace
void runResolveLinkTests(const juce::File &base, const juce::File &fakeBridge)
{
    using namespace sp;
    juce::ScopedJuceInitialiser_GUI gui;
    auto root = base.getChildFile(juce::Uuid().toString());
    root.createDirectory();

    // Clock mapping: exact on rational rates, round-trips, anchor = design sample 0.
    for (auto [num, den] : {std::pair<int64_t, int64_t>{24, 1}, {24000, 1001}, {25, 1}, {30000, 1001}, {60000, 1001}})
        for (int rate : {44100, 48000, 96000})
        {
            auto l = link(num, den, 86400, 86500);
            check(resolveFrameToSample(l, 86500, rate) == 0, "Anchor maps to sample 0");
            for (int64_t f = 86500; f < 86500 + 100000; f += 997)
            {
                const auto sample = resolveFrameToSample(l, f, rate);
                check(sampleToResolveFrame(l, sample, rate) == f, "Frame → sample → frame round-trips exactly");
            }
        }
    {
        auto l = link(24000, 1001, 86314, 86314);
        check(resolveFrameToSample(l, 86314 + 24000, 48000) == 48048000, "24000 frames @23.976 = 1001 s");
        check(sampleToResolveFrame(l, 48047999, 48000) == 86314 + 23999, "A sample belongs to the frame containing it");
        check(rejects([&] { resolveFrameToSample(l, 0, 44100.5); }), "Non-integral sample rates are refused");
    }

    // Marker merge: add, unchanged, changed (updated + flagged), removed (flagged, kept), identity.
    {
        auto l = link(24, 1, 86400, 86424); // Anchor one second after the timeline start.
        std::vector<DesignSpot> spots;
        std::vector<ResolveMarker> markers{{48, 1, "Door", "slam", "Red", ""},
                                           {10, 1, "Early", "", "Blue", ""},
                                           {96, 2, "Car", "", "Green", "editor:car"}};
        auto r = mergeResolveMarkers(spots, markers, l, 48000);
        check(r.added == 2 && r.beforeAnchor == 1 && spots.size() == 2, "Markers before the anchor are skipped");
        check(spots[0].frame == 48000 && spots[0].resolveFrame == 86448, "Marker 48 frames in = 1 s after anchor");
        r = mergeResolveMarkers(spots, markers, l, 48000);
        check(r.unchanged == 2 && r.added == 0 && !spots[0].changedInResolve, "Re-import is idempotent");
        markers[2].frame = 120; // Editor moved the custom-data marker.
        markers[2].name = "Car pass";
        r = mergeResolveMarkers(spots, markers, l, 48000);
        check(r.updated == 1 && spots[1].changedInResolve && spots[1].name == "Car pass" &&
                  spots[1].frame == (120 - 24) * 2000,
              "Moved marker with custom data updates its spot and flags it");
        const auto carId = spots[1].id;
        markers.erase(markers.begin()); // Door deleted in Resolve.
        r = mergeResolveMarkers(spots, markers, l, 48000);
        check(r.removed == 1 && spots.size() == 2 && spots[0].removedInResolve, "Deleted marker is flagged, not deleted");
        markers.push_back({200, 1, "Ours", "", "Sand", "soundplus:" + carId});
        r = mergeResolveMarkers(spots, markers, l, 48000);
        check(spots.size() == 2 && spots[1].frame == (200 - 24) * 2000,
              "soundplus:<spotId> custom data maps back to the same spot");
        std::vector<DesignSpot> full(maxDesignSpots);
        r = mergeResolveMarkers(full, {{500, 1, "x", "", "", "new"}}, l, 48000);
        check(r.overLimit == 1, "Spot limit is enforced");
    }

    // Chase: Resolve playback inferred from playhead motion; SoundPlus locks to it.
    {
        auto l = link(24, 1, 86400, 86400);
        ChaseState c;
        ChaseSettings k;
        k.latencySamples = 512;
        double t = 0;
        int64_t frame = 86400 + 240; // 10 s in.
        auto poll = [&](int64_t f, bool playing, int64_t position) { t += 50; return updateChase(c, l, f, t, playing, position, 48000, k); };
        check(poll(frame, false, 0).kind == ChaseAction::none, "First observation only primes the state");
        // A big jump (scrub/locate) parks SoundPlus but never starts playback.
        frame += 480;
        auto a = poll(frame, false, 0);
        check(a.kind == ChaseAction::park && a.sample == resolveFrameToSample(l, frame, 48000), "Locate parks");
        // Playback: ~1.2 frames per 50 ms poll at 24 fps.
        a = poll(frame += 1, false, 0);
        check(a.kind == ChaseAction::none, "One step of motion is not yet playback");
        a = poll(frame += 1, false, 0);
        check(a.kind == ChaseAction::start && a.sample == resolveFrameToSample(l, frame, 48000) + 512,
              "Sustained motion starts SoundPlus, led by its output latency");
        int64_t position = a.sample;
        for (int i = 0; i < 5; ++i)
        {
            frame += i % 5 == 4 ? 2 : 1; // 1.2 frames per poll on average
            position = resolveFrameToSample(l, frame, 48000) + 512;
            check(poll(frame, true, position).kind == ChaseAction::none, "In-sync playback is left alone");
        }
        frame += 1;
        a = poll(frame, true, position - 48000); // SoundPlus fell a second behind.
        check(a.kind == ChaseAction::seek && a.sample == resolveFrameToSample(l, frame, 48000) + 512, "Drift re-seeks");
        poll(frame, true, position);
        poll(frame, true, position);
        a = poll(frame, true, position);
        check(a.kind == ChaseAction::stop && a.sample == resolveFrameToSample(l, frame, 48000), "Resolve stop stops and parks");
        check(poll(frame, false, 0).kind == ChaseAction::none, "Stillness after stopping does nothing");
        c.pushedFrame = frame + 100;
        check(poll(frame + 100, false, 0).kind == ChaseAction::none, "Our own push is not echoed back as a locate");
        check(poll(frame + 101, false, 0).kind == ChaseAction::none, "A single frame step waits to settle");
        a = poll(frame + 101, false, 0);
        check(a.kind == ChaseAction::park && a.sample == resolveFrameToSample(l, frame + 101, 48000),
              "A settled single-frame step is followed");
    }
    // SoundPlus-owned spots are compared against their own position (no false "changed in Resolve").
    {
        auto l = link(24, 1, 86400, 86400);
        std::vector<DesignSpot> spots(1);
        spots[0].origin = "detected";
        spots[0].name = "Cut";
        spots[0].frame = 48000; // 1 s = frame 86424
        std::vector<ResolveMarker> markers{{24, 1, "Cut", "", "Cyan", "soundplus:" + spots[0].id}};
        auto r = mergeResolveMarkers(spots, markers, l, 48000);
        check(r.unchanged == 1 && !spots[0].changedInResolve, "Published spot at its own position is unchanged");
        markers[0].frame = 48;
        markers[0].name = "Renamed in Resolve";
        r = mergeResolveMarkers(spots, markers, l, 48000);
        check(r.updated == 1 && spots[0].changedInResolve && spots[0].frame == 96000 && spots[0].name == "Cut",
              "Editor moved our marker: position follows, SoundPlus name kept");
    }

    // Design JSON: additive and absent when unused.
    {
        DesignDocument d;
        auto text = juce::JSON::toString(designToJson(d));
        check(!text.contains("resolveLink") && !text.contains("\"spots\""), "Unused M10 fields are not written");
        d.resolveLink = link(30000, 1001, 107892, 107892);
        d.resolveLink->dropFrame = true;
        DesignSpot spot;
        spot.name = "Hit";
        spot.frame = 4800;
        spot.changedInResolve = true;
        d.spots.push_back(spot);
        auto back = designFromJson(designToJson(d));
        check(back.resolveLink && *back.resolveLink == *d.resolveLink && back.spots == d.spots,
              "Link and spots round-trip");
    }

    // Timeline interchange: exact FCPXML times, OTIO round trip, validation.
    {
        auto a = root.getChildFile("door.wav"), b = root.getChildFile("car.wav");
        writeWav(a, 48000);
        writeWav(b, 96000);
        InterchangeTimeline t;
        t.name = "Reel 1 & <spots>";
        t.rateNum = 24000;
        t.rateDen = 1001;
        t.startFrame = 86314;
        t.clips.push_back({a, "Door", 0, 48000, 48000, 2, 86314 + 24, 1});
        t.clips.push_back({b, "Car", 4800, 48000, 48000, 2, 86314 + 48, 2});
        t.markers.push_back({86314 + 12, "Spot A", "note", "s1"});
        auto fcpxml = writeFcpxml(t);
        auto xml = juce::XmlDocument::parse(fcpxml);
        check(xml && xml->getStringAttribute("version") == "1.10", "FCPXML 1.10 parses");
        check(fcpxml.contains("<!DOCTYPE fcpxml>") && fcpxml.contains("frameDuration=\"1001/24000s\""),
              "FCPXML header and exact frame duration");
        check(fcpxml.contains("offset=\"43212169/12000s\""), // (86314+24)·1001/24000, reduced
              "Clip offset is the exact rational record time");
        check(fcpxml.contains("start=\"1/10s\"") && fcpxml.contains("duration=\"1s\""),
              "Source start/duration are exact sample times");
        check(fcpxml.contains("Reel 1 &amp; &lt;spots&gt;"), "Names are XML-escaped");
        auto otio = juce::JSON::parse(writeOtio(t));
        check(otio["OTIO_SCHEMA"] == "Timeline.1", "OTIO timeline schema");
        auto ranges = readOtioAudioRanges(otio, 24000, 1001);
        check(ranges.size() == 2 && ranges[0].track == 1 && ranges[0].first == 86314 + 24 &&
                  ranges[1].track == 2 && ranges[1].first == 86314 + 48,
              "OTIO reader recovers our record positions");
        auto overlap = t;
        overlap.clips[1].lane = 1;
        overlap.clips[1].recordFrame = 86314 + 30;
        check(rejects([&] { writeFcpxml(overlap); }), "Overlapping clips on one track are refused");
        auto missing = t;
        missing.clips[0].file = root.getChildFile("gone.wav");
        check(rejects([&] { writeOtio(missing); }), "Missing source files are refused");
    }

    // Persistent bridge session against a fake bridge (system python3).
    {
        const juce::File python("/usr/bin/python3");
        check(python.existsAsFile() && fakeBridge.existsAsFile(), "Fake bridge available");
        ResolveSession session(python, fakeBridge, 400);
        auto op = [](const char *name)
        {
            auto v = juce::var(new juce::DynamicObject());
            v.getDynamicObject()->setProperty("operation", name);
            return v;
        };
        check((bool)session.request(op("ping"), 5000)["pong"], "Session answers ping");
        const auto pid = (int)session.request(op("playhead.get"), 5000)["pid"];
        check((int)session.request(op("playhead.get"), 5000)["pid"] == pid, "One persistent process serves requests");
        std::vector<std::thread> threads;
        std::atomic<int> matched{0};
        for (int i = 0; i < 8; ++i)
            threads.emplace_back(
                [&, i]
                {
                    auto v = op("echo");
                    v.getDynamicObject()->setProperty("value", i);
                    if ((int)session.request(v, 5000)["value"] == i)
                        ++matched;
                });
        for (auto &t : threads)
            t.join();
        check(matched == 8, "Concurrent requests receive their own responses");
        auto slow = op("slow");
        slow.getDynamicObject()->setProperty("seconds", 2);
        check(rejects([&] { session.request(slow, 300); }), "Timeout raises");
        check((int)session.request(op("playhead.get"), 5000)["pid"] != pid, "Timeout restarts the bridge");
        check(rejects([&] { session.request(op("exit"), 2000); }), "Bridge exit fails the in-flight request");
        check((bool)session.request(op("ping"), 5000)["pong"], "Next request restarts after an exit");
        juce::Thread::sleep(1500);
        check(!session.running(), "Idle session stops");
        check((bool)session.request(op("ping"), 5000)["pong"], "Idle-stopped session restarts on demand");
        ResolveSession missing(juce::File("/nonexistent/ResolvePython"), fakeBridge);
        check(rejects([&] { missing.request(op("ping"), 1000); }), "Missing Resolve reports clearly");
    }
    // Receiver finding: a spot whose own marker could not move keeps its SoundPlus position.
    {
        sp::DesignSpot a, b;
        a.id = "a";
        a.frame = 50000;
        a.resolveFrame = 25;
        b.id = "b";
        b.frame = 76000;
        b.resolveFrame = 38;
        std::vector<sp::DesignSpot> before{a, b}, merged = before;
        merged[0].frame = 30000; // What a merge derives from the stale marker after a re-link.
        merged[0].changedInResolve = true;
        merged[1].frame = 70000;
        sp::keepConflictedSpots(merged, before, {"a"});
        check(merged[0].frame == 50000 && !merged[0].changedInResolve && merged[0].resolveFrame == 25,
              "Conflicted spot keeps its SoundPlus position");
        check(merged[1].frame == 70000, "Other spots still follow Resolve");
    }
    // Review SP-05: only a complete, read-back-verified marker sync counts as done.
    {
        auto reply = [](const char *json) { return juce::JSON::parse(juce::String(json)); };
        check(sp::ResolveLinkController::markerProblems(reply(R"({"ok":true,"complete":true})")).isEmpty(),
              "Complete marker sync has no problems");
        const auto conflict = sp::ResolveLinkController::markerProblems(
            reply(R"({"ok":true,"complete":false,"conflicts":[{"id":"a","frame":40,"reason":"editor marker"}],"failed":[]})"));
        check(conflict.contains("1 spot(s) not placed") && conflict.contains("40") && conflict.contains("left in place"),
              "Conflict is reported with its frame");
        check(sp::ResolveLinkController::markerProblems(reply(R"({"ok":true,"complete":false,"conflicts":[],"failed":[{"id":"a"}]})"))
                  .contains("not confirmed"),
              "Unconfirmed change is reported");
        check(sp::ResolveLinkController::markerProblems(reply(R"({"ok":true,"added":1})")).isNotEmpty(),
              "A reply without read-back confirmation is not treated as complete");
    }
    std::cout << "Resolve link (M10): " << checks << " checks passed\n";
}

// Manual, read-only evidence against a running Resolve (not registered in CTest).
void runResolveLiveReadOnly(const juce::File &script)
{
    juce::ScopedJuceInitialiser_GUI gui;
    sp::ResolveSession session(sp::ResolveSession::defaultInterpreter(), script);
    auto op = [](const char *name)
    {
        auto v = juce::var(new juce::DynamicObject());
        v.getDynamicObject()->setProperty("operation", name);
        return v;
    };
    auto read = session.request(op("timeline.read"), 10000);
    if (!(bool)read["ok"])
        throw std::runtime_error(read["error"].toString().toStdString());
    auto link = sp::resolveLinkFromTimeline(read);
    std::vector<double> ms;
    for (int i = 0; i < 50; ++i)
    {
        auto t = juce::Time::getMillisecondCounterHiRes();
        auto r = session.request(op("playhead.get"), 2000);
        ms.push_back(juce::Time::getMillisecondCounterHiRes() - t);
        if (!(bool)r["ok"] || r["timeline"].toString() != link.timeline)
            throw std::runtime_error("playhead.get failed");
    }
    std::sort(ms.begin(), ms.end());
    std::cout << "Live read-only: timeline \"" << link.timelineName << "\" " << link.rateNum << "/" << link.rateDen
              << " fps, start " << link.startTimecode << ", markers " << read["markers"].size()
              << "; playhead.get median " << ms[25] << " ms, p95 " << ms[47] << " ms\n";
}

// Receiver QA helpers (manual; used by tests/m10_receiver.py against a throwaway Resolve project).
// Writes SoundPlus's own FCPXML and OTIO for two clips + two spots on the given clock.
void writeM10ReceiverFiles(const juce::File &out, int64_t num, int64_t den, bool drop, int64_t start,
                           const juce::File &a, const juce::File &b)
{
    sp::InterchangeTimeline t;
    t.name = "SoundPlus M10 interchange";
    t.rateNum = num;
    t.rateDen = den;
    t.dropFrame = drop;
    t.startFrame = start;
    t.clips.push_back({a, "Door hit", 0, 48000, 48000, 2, start + 24, 1});
    t.clips.push_back({b, "Car pass", 4800, 96000, 48000, 2, start + 72, 2});
    t.markers.push_back({start + 12, "Spot A", "from SoundPlus", "s-a"});
    t.markers.push_back({start + 60, "Spot B", "", "s-b"});
    out.createDirectory();
    out.getChildFile("m10.fcpxml").replaceWithText(sp::writeFcpxml(t));
    out.getChildFile("m10.otio").replaceWithText(sp::writeOtio(t));
    std::cout << "wrote " << out.getFullPathName() << "\n";
}
// Merges a real `timeline.read` response into spots twice (idempotence) and prints the result.
void mergeM10Read(const juce::File &readJson)
{
    auto read = juce::JSON::parse(readJson);
    auto link = sp::resolveLinkFromTimeline(read);
    std::vector<sp::DesignSpot> spots;
    auto markers = sp::resolveMarkersFromJson(read["markers"]);
    auto first = sp::mergeResolveMarkers(spots, markers, link, 48000);
    auto second = sp::mergeResolveMarkers(spots, markers, link, 48000);
    auto out = juce::var(new juce::DynamicObject());
    out.getDynamicObject()->setProperty("first", first.summary());
    out.getDynamicObject()->setProperty("second", second.summary());
    juce::Array<juce::var> list;
    for (auto &s : spots)
    {
        auto v = juce::var(new juce::DynamicObject());
        v.getDynamicObject()->setProperty("name", s.name);
        v.getDynamicObject()->setProperty("sample", (juce::int64)s.frame);
        v.getDynamicObject()->setProperty("resolveFrame", (juce::int64)s.resolveFrame);
        v.getDynamicObject()->setProperty("backToFrame", (juce::int64)sp::sampleToResolveFrame(link, s.frame, 48000));
        list.add(v);
    }
    out.getDynamicObject()->setProperty("spots", list);
    std::cout << juce::JSON::toString(out, true) << "\n";
}
