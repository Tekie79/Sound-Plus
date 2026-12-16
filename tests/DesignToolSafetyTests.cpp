// Review 15500f5 regressions for design tools: SP-01 (source identity), SP-02 (one verified edit),
// SP-06 (output/memory preflight). Generated fixtures in an isolated directory only.
#include "DesignSession.h"
#include "DesignToolJob.h"
#include "TrackModel.h"
#include <deque>
#include <iostream>
namespace
{
int checks = 0;
void check(bool ok, const char *why)
{
    ++checks;
    if (!ok)
        throw std::runtime_error(why);
}
juce::File tone(const juce::File &file, double hz, double rate, double seconds, int channels = 1, int bits = 24)
{
    file.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> w(
        wav.createWriterFor(file.createOutputStream().release(), rate, (unsigned)channels, bits, {}, 0));
    juce::AudioBuffer<float> b(channels, (int)(rate * seconds));
    for (int c = 0; c < channels; ++c)
        for (int i = 0; i < b.getNumSamples(); ++i)
            b.setSample(c, i, 0.5f * (float)std::sin(2 * M_PI * hz * i / rate));
    w->writeFromAudioSampleBuffer(b, 0, b.getNumSamples());
    return file;
}
int positiveCrossings(const juce::AudioBuffer<float> &b)
{
    int n = 0;
    for (int i = 1; i < b.getNumSamples(); ++i)
        n += b.getSample(0, i - 1) <= 0 && b.getSample(0, i) > 0;
    return n;
}
sp::ToolInput inputFor(const juce::File &file)
{
    sp::ToolInput in;
    in.role = "source";
    in.clipId = "clip";
    in.asset = sp::inspectDesignSource(file);
    in.name = in.asset.name;
    in.first = 0;
    in.last = in.asset.samples;
    return in;
}
template <class F> bool throwsContaining(F &&f, const char *text)
{
    try
    {
        f();
    }
    catch (const std::exception &e)
    {
        return juce::String(e.what()).contains(text);
    }
    return false;
}
struct Harness
{
    std::deque<std::function<void()>> io, ui;
    bool refuse = false;
    sp::DesignSessionServices services()
    {
        sp::DesignSessionServices s;
        s.automaticRecovery = false;
        s.timers = false;
        s.submit = [this](auto job)
        {
            if (refuse)
                return false;
            io.push_back(std::move(job));
            return true;
        };
        s.post = [this](auto job) { ui.push_back(std::move(job)); };
        s.now = [] { return 0.0; };
        s.resolve = [](auto &) {};
        s.retain = [](const auto &, const auto &, bool) {};
        s.status = [] { return sp::message("status"); };
        s.stop = [] {};
        s.play = [](const auto &, const auto &, int64_t, const auto &) { return (uint64_t)1; };
        s.parameters = [](const auto &, uint64_t, double) {};
        return s;
    }
    void drain()
    {
        while (!io.empty() || !ui.empty())
        {
            while (!io.empty())
            {
                auto j = std::move(io.front());
                io.pop_front();
                j();
            }
            while (!ui.empty())
            {
                auto j = std::move(ui.front());
                ui.pop_front();
                j();
            }
        }
    }
};
struct Fixture
{
    sp::DesignDocument document;
    juce::String track, clip;
};
Fixture design(const juce::File &source)
{
    Fixture f;
    auto asset = sp::inspectDesignSource(source);
    auto &mix = f.document.original;
    f.track = sp::addTrack(mix, sp::TrackKind::audio);
    auto layer = sp::makeDesignLayer(asset, 0, asset.samples, true);
    layer.trackId = f.track;
    layer.placement = 4800;
    f.clip = layer.id;
    mix.layers.push_back(layer);
    f.document.selectedLayer = layer.id;
    f.document.selectedTrack = f.track;
    return f;
}
sp::DesignSession::ToolPlacement placementFor(const sp::DesignSession &s, const Fixture &f)
{
    sp::DesignSession::ToolPlacement t;
    t.label = "Design tool: test";
    t.document = s.document.id;
    t.variation = s.document.activeVariation;
    t.take = s.document.activeTake;
    t.track = f.track;
    t.clip = f.clip;
    t.source = *sp::findClip(s.document.activeMix(), f.clip);
    t.placement = t.source.placement;
    return t;
}
} // namespace

void runDesignToolSafetyTests(const juce::File &root)
{
    using namespace sp;
    juce::ScopedJuceInitialiser_GUI gui;
    root.deleteRecursively();
    root.createDirectory();

    // --- SP-01: source identity -------------------------------------------------------------------
    {
        auto file = tone(root.getChildFile("source.wav"), 440, 48000, 1);
        auto in = inputFor(file);
        double rate = 0;
        auto ok = readToolInput(in, rate);
        check(rate == 48000 && positiveCrossings(ok) == 440, "Unchanged source reads");
        juce::Thread::sleep(1100); // A distinct modification time as well as content.
        tone(root.getChildFile("replacement.wav"), 880, 48000, 1);
        check(root.getChildFile("replacement.wav").moveFileTo(file), "Same-path replacement");
        check(throwsContaining([&] { readToolInput(in, rate); }, "changed on disk"),
              "Same-path replacement is refused (SP-01)");
        // Same stamp, different reader facts: the saved layout no longer matches.
        auto wrong = inputFor(file);
        wrong.asset.channels = 2;
        check(throwsContaining([&] { readToolInput(wrong, rate); }, "no longer matches"),
              "Reader channel count must match the saved clip");
        auto range = inputFor(file);
        range.last = range.asset.samples + 10;
        check(throwsContaining([&] { readToolInput(range, rate); }, "outside its source"), "Out-of-range clip refused");
        file.deleteFile();
        check(throwsContaining([&] { readToolInput(in, rate); }, "missing"), "Deleted source refused");
        // Valid mixed-rate input (44.1 kHz in a 48 kHz design) reads at its own rate.
        auto mixed = tone(root.getChildFile("mixed.wav"), 441, 44100, 1);
        auto mi = inputFor(mixed);
        auto mb = readToolInput(mi, rate);
        check(rate == 44100 && mb.getNumSamples() == 44100, "Mixed-rate source accepted at its own rate");
        auto identity = toolInputIdentity(mi, rate);
        check((juce::int64)identity["inode"] == mi.asset.inode && (double)identity["sampleRate"] == 44100,
              "Provenance records the verified identity");
    }

    // --- SP-06: preflight limits and streamed loops -----------------------------------------------
    {
        std::map<juce::String, double> loop{{"crossfade", 0.01}, {"repeats", 32}};
        // Review case: 600 s 48 kHz stereo, 32 repeats → no longer one 6.87 GiB buffer.
        auto e = estimateTool("loop", loop, 600 * 48000, 2, 48000);
        check(e.repeats == 32 && e.frames == (600 * 48000 - 480) * 32LL && e.bytes < 600LL * 48000 * 2 * 4 * 2 + 1,
              "Loop bed streams: memory is input + one cycle");
        // Review case: 192 kHz input would exceed the signed 32-bit frame range.
        check(throwsContaining([&] { estimateTool("loop", loop, 600 * 192000, 2, 192000); }, "would exceed"),
              "192 kHz × 32 loop refused before allocation");
        // Largest supported output passes, one frame more is refused.
        const int64_t cycle = maxToolFrames / 2;
        std::map<juce::String, double> two{{"crossfade", 0}, {"repeats", 2}};
        auto atLimit = estimateTool("loop", two, cycle + 1, 1, 48000); // fade clamps to 1 frame
        check(atLimit.frames == maxToolFrames - 1, "Near-limit loop accepted");
        check(throwsContaining([&] { estimateTool("doppler", {{"seconds", (maxToolFrames + 1.0) / 48000}}, 48000, 1, 48000); },
                               "longer than"),
              "One frame above the output limit refused");
        check(estimateTool("doppler", {{"seconds", maxToolFrames / 48000.0}}, 48000, 1, 48000).frames <= maxToolFrames,
              "Doppler at the frame limit accepted");
        check(throwsContaining([&] { estimateTool("time-stretch", {{"factor", 4}}, 600000000, 2, 192000); }, "longer than"),
              "Stretch beyond the frame range refused");
        // Found in the native run (UT-REV-04): a 10-min ×32 bed renders fine but can never be placed in a
        // 1-hour design. It is refused before any work, naming the repeats that fit.
        check(throwsContaining([&] { checkDesignFit(e, 48000, 48000, 0); }, "at most 6 repeats"),
              "Loop past the 1-hour design limit refused up front");
        auto six = estimateTool("loop", {{"crossfade", 0.01}, {"repeats", 6}}, 600 * 48000, 2, 48000);
        checkDesignFit(six, 48000, 48000, 0);
        auto hi = estimateTool("loop", {{"crossfade", 0.01}, {"repeats", 6}}, 600 * 192000, 2, 192000);
        checkDesignFit(hi, 192000, 48000, 0); // 192 kHz source in a 48 kHz design: same duration fits.
        check(throwsContaining([&] { checkDesignFit(six, 48000, 48000, 48000); }, "at most 5 repeats"),
              "Placement counts toward the limit");
        check(throwsContaining([&] { checkDesignFit(estimateTool("time-stretch", {{"factor", 4}}, 600 * 48000, 2, 48000),
                                                    48000, 48000, 1300LL * 48000); },
                               "1-hour limit"),
              "Any tool past the limit is refused");
        ++checks;
        // Shared memory budget across simultaneous jobs.
        {
            const auto base = ToolMemoryReservation::reserved();
            ToolMemoryReservation a(600, 1000 + base), b(600, 1000 + base);
            check(a.ok() && !b.ok(), "Second job refused while the first holds the budget");
        }
        ToolMemoryReservation c(600, 1000 + ToolMemoryReservation::reserved());
        check(c.ok(), "Budget released when a job finishes");
        // Streamed repeats: file length = cycle × repeats, provenance lists inputs.
        juce::AudioBuffer<float> cycleBuf(2, 1000);
        for (int i = 0; i < 1000; ++i)
            cycleBuf.setSample(0, i, (float)i / 1000), cycleBuf.setSample(1, i, -(float)i / 1000);
        juce::Array<juce::var> inputs{juce::var("a"), juce::var("b")};
        auto folder = root.getChildFile("Design Tools");
        auto out = writeToolResult(cycleBuf, 48000, 7, folder, "bed.wav", "loop", {{"repeats", 7}}, inputs);
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r(fm.createReaderFor(out));
        juce::AudioBuffer<float> back(2, 7000);
        r->read(&back, 0, 7000, 0, true, true);
        check(r->lengthInSamples == 7000 && back.getSample(0, 6999) == cycleBuf.getSample(0, 999) &&
                  back.getSample(0, 3000) == cycleBuf.getSample(0, 0),
              "Streamed repeats write exact cycles");
        r.reset();
        auto json = juce::JSON::parse(out.withFileExtension("json"));
        check((int)json["version"] == 2 && json["inputs"].size() == 2 && (int)json["repeats"] == 7,
              "Provenance v2 lists every input");
        discardToolResult(out);
        check(!out.exists() && !out.withFileExtension("json").exists(), "Refused output cleaned up");
        check(throwsContaining([] { tools::seamlessLoop(juce::AudioBuffer<float>(1, 70000), 48000, 0.01, 40000); }, "32-bit"),
              "In-memory loop bed checks its 64-bit length");
    }

    // --- SP-02: one verified edit ------------------------------------------------------------------
    auto source = tone(root.getChildFile("clip.wav"), 220, 48000, 1);
    auto render = tone(root.getChildFile("render.wav"), 330, 48000, 1);
    auto bad = root.getChildFile("bad.wav");
    bad.replaceWithText("not audio");
    auto layers = [](DesignSession &s) { return s.document.activeMix().layers.size(); };
    auto sourceMuted = [](DesignSession &s, const Fixture &f) { return findClip(s.document.activeMix(), f.clip)->mute; };
    // Dragging a trimmed, reversed clip with linked rate stretches only its audible range.
    {
        Harness h;
        DesignSession s(root.getChildFile("library.sqlite"), h.services());
        auto f = design(source);
        s.document = f.document;
        auto folder = root.getChildFile("edge-" + juce::Uuid().toString());
        s.document.outputFolder = folder.getFullPathName();
        auto &layer = s.document.activeMix().layers.front();
        layer.region.startSample = 6000;
        layer.region.endSample = 42000;
        layer.sync = 18000;
        layer.reverse = true;
        layer.rate = 1.5;
        layer.gainDb = -6;
        auto original = layer;
        auto originalBytes = source.getSize();
        s.stretchClip(original, 36000);
        h.drain();
        auto placed = *findClip(s.document.activeMix(), f.clip);
        auto rendered = juce::File(placed.source.path);
        check(placed.source.samples == 54000 && layerDuration(placed, 48000) == 36000 &&
                  placed.sync == 18000 && placed.placement == original.placement && placed.reverse &&
                  placed.gainDb == -6 && placed.rate == 1.5 && placed.trackId == f.track,
              "Trim, reverse, gain, speed, sync and track survive a pitch-preserving edge edit");
        check(rendered != source && rendered.existsAsFile() &&
                  rendered.withFileExtension("json").existsAsFile() && source.getSize() == originalBytes &&
                  inspectDesignSource(source).modified == original.source.modified,
              "Stretch writes derived audio and provenance without changing the original");
        auto reopened = designFromJson(designToJson(s.document));
        check(findClip(reopened.activeMix(), f.clip)->source.path == placed.source.path,
              "Stretched clip identity survives a design round trip");
        s.undo();
        check(findClip(s.document.activeMix(), f.clip)->source.id == original.source.id,
              "Stretch Undo restores the original identity");
        s.redo();
        check(findClip(s.document.activeMix(), f.clip)->source.id == placed.source.id,
              "Stretch Redo reuses the completed artifact");
        check(std::abs(clipStretchRatio(reopened.activeMix().layers.front()) - 1.5) < 1e-9 &&
                  stretchFramesForRatio(placed, 48000, 1.) == 24000 &&
                  stretchRatioForFrames(placed, 48000, 27000) == 1.125,
              "Inspector and edge share absolute time stretch across save and reopen");
        {
            auto trimmed = placed;
            trimmed.region.startSample = 7;
            trimmed.region.endSample -= 11;
            const auto [start, end] = stretchInputRange(trimmed);
            const auto frames = stretchFramesForRatio(trimmed, 44100, 1.);
            check(start == 6005 && end == 41993 &&
                      frames == (int64_t)std::ceil((end - start) * 44100. / 72000.) &&
                      stretchRatioForFrames(trimmed, 44100, frames) == 1.,
                  "Mixed sample rates and a later trim reset to the exact clean range");
        }
        s.stretchClip(placed, 27000);
        check(s.pendingStretch(placed.id) == 27000, "Inspector reflects pending edge duration");
        s.edit("Move during render", [&](auto &d) { findClip(d.activeMix(), f.clip)->placement += 1200; });
        h.drain();
        check(findClip(s.document.activeMix(), f.clip)->source.id == placed.source.id &&
                  folder.getChildFile("Design Tools")
                          .findChildFiles(juce::File::findFiles, false, "*.wav")
                          .size() == 1 &&
                  folder.getChildFile("Design Tools")
                          .findChildFiles(juce::File::findFiles, false, "*.json")
                          .size() == 1,
              "Stale stretch cannot overwrite a later edit or leave an orphan render");
        check(!s.pendingStretch(placed.id), "Stale completion clears the pending duration");
        s.stretchClip(*findClip(s.document.activeMix(), f.clip), 24000);
        h.drain();
        const auto &reset = *findClip(s.document.activeMix(), f.clip);
        check(reset.stretchOrigin && reset.stretchOrigin->source.id == original.source.id &&
                  reset.stretchOrigin->region.startSample == 6000 && reset.source.samples == 36000 &&
                  clipStretchRatio(reset) == 1. && reset.rate == 1.5,
              "Reset to 100 percent renders the original trimmed range and preserves linked rate");
    }
    // Accepted: one edit inserts and mutes; one undo restores; one redo reapplies.
    {
        Harness h;
        DesignSession s(root.getChildFile("library.sqlite"), h.services());
        auto f = design(source);
        s.document = f.document;
        auto target = placementFor(s, f);
        int calls = 0;
        juce::String added;
        s.placeToolRender(render, target, [&](bool ok, const juce::String &d) { calls += ok ? 1 : 100, added = d; });
        check(layers(s) == 1 && !sourceMuted(s, f), "Nothing changes before inspection completes");
        h.drain();
        check(calls == 1 && layers(s) == 2 && sourceMuted(s, f), "Render inserted and source muted together");
        auto *clip = findClip(s.document.activeMix(), added);
        check(clip && clip->trackId == f.track && clip->placement == 4800 && !clip->mute,
              "Render lands on the source track at the source position");
        s.undo();
        check(layers(s) == 1 && !sourceMuted(s, f), "One undo restores the original audible state (SP-02)");
        s.redo();
        check(layers(s) == 2 && sourceMuted(s, f), "One redo reapplies the replacement");
    }
    // Queue refusal: no mute, no insert, refusal reported.
    {
        Harness h;
        h.refuse = true;
        DesignSession s(root.getChildFile("library.sqlite"), h.services());
        auto f = design(source);
        s.document = f.document;
        int calls = 0;
        bool ok = true;
        s.placeToolRender(render, placementFor(s, f), [&](bool a, const juce::String &) { ++calls, ok = a; });
        h.drain();
        check(calls == 1 && !ok && layers(s) == 1 && !sourceMuted(s, f), "Queue refusal leaves the design unchanged (SP-02)");
    }
    // Refusals after inspection: bad media, document/variation switch, moved and deleted source, removed track.
    struct Case
    {
        const char *what, *text;
        std::function<void(DesignSession &, const Fixture &)> change;
        bool badMedia = false;
    };
    std::vector<Case> cases{
        {"Bad media refused", "could not be inspected", {}, true},
        {"Document switch refused", "changed while rendering", [](auto &s, auto &) { s.document.id = "other-document"; }},
        {"Variation switch refused", "changed while rendering", [](auto &s, auto &) { s.document.activeVariation = "v2"; }},
        {"Moved source refused", "moved, trimmed", [](auto &s, auto &f) { findClip(s.document.activeMix(), f.clip)->placement += 1; }},
        {"Trimmed source refused", "moved, trimmed", [](auto &s, auto &f) { findClip(s.document.activeMix(), f.clip)->region.endSample = 100; }},
        {"Deleted source refused", "clip was removed",
         [](auto &s, auto &f)
         {
             auto &l = s.document.activeMix().layers;
             l.erase(std::remove_if(l.begin(), l.end(), [&](auto &x) { return x.id == f.clip; }), l.end());
         }},
        {"Removed track refused", "track was removed",
         [](auto &s, auto &f)
         {
             auto &t = s.document.activeMix().tracks;
             t.erase(std::remove_if(t.begin(), t.end(), [&](auto &x) { return x.id == f.track; }), t.end());
         }}};
    for (auto &c : cases)
    {
        Harness h;
        DesignSession s(root.getChildFile("library.sqlite"), h.services());
        auto f = design(source);
        s.document = f.document;
        int calls = 0;
        bool ok = true;
        juce::String detail;
        s.placeToolRender(c.badMedia ? bad : render, placementFor(s, f),
                          [&](bool a, const juce::String &d) { ++calls, ok = a, detail = d; });
        if (c.change)
            c.change(s, f);
        const auto snapshot = juce::JSON::toString(designToJson(s.document));
        const auto undoDepth = s.canUndo();
        h.drain();
        check(calls == 1 && !ok && detail.contains(c.text), c.what);
        check(juce::JSON::toString(designToJson(s.document)) == snapshot && s.canUndo() == undoDepth,
              "A refused placement changes nothing");
    }
    // The design is replaced while inspecting: the dropped completion still reports once.
    {
        Harness h;
        DesignSession s(root.getChildFile("library.sqlite"), h.services());
        auto f = design(source);
        s.document = f.document;
        int calls = 0;
        bool ok = true;
        s.placeToolRender(render, placementFor(s, f), [&](bool a, const juce::String &) { ++calls, ok = a; });
        s.newDesign();
        h.drain();
        check(calls == 1 && !ok, "Replaced design cancels the placement exactly once");
    }
    root.deleteRecursively();
    std::cout << "Design tool safety (review SP-01/02/06): " << checks << " checks passed\n";
}
