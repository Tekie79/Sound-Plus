#pragma once
#include "DesignSession.h"
#include "DesignToolJob.h"
#include "DesignTools.h"
#include "TrackModel.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>
namespace sp
{
// M16 non-destructive design tools. A tool verifies and reads the selected clip's source range, renders
// a new 32-bit float WAV (+ provenance JSON) into "<output folder>/Design Tools", then inserts it on the
// same track and mutes the source clip as one undoable edit, only if the design context is unchanged.
// Rendering never runs on the message or audio thread; sources are only read.
class DesignToolController
{
  public:
    using Done = std::function<void(const juce::String &, bool)>;
    struct Param
    {
        juce::String key, label;
        double value, min, max;
    };
    struct Tool
    {
        juce::String id, name;
        std::vector<Param> params;
        int clips = 1; // Required selected clips.
    };
    static const std::vector<Tool> &tools()
    {
        static const std::vector<Tool> list{
            {"time-stretch", "Render stretched copy (keep pitch)", {{"factor", "Length factor (0.25–4)", 2.0, 0.25, 4.0}}},
            {"pitch-shift", "Pitch shift (keep length)", {{"semitones", "Semitones (−24…24)", -5, -24, 24}}},
            {"doppler", "Doppler pass-by", {{"speed", "Speed m/s", 40, 1, 150}, {"closest", "Closest distance m", 4, 0.5, 100},
                                            {"seconds", "Length s", 6, 1, 60}}},
            {"loop", "Seamless loop / ambience bed", {{"crossfade", "Crossfade s", 0.5, 0.01, 5}, {"repeats", "Repeats", 1, 1, 32}}},
            {"upmix", "Upmix stereo to 5.1", {{"centre", "Centre amount (0–1)", 0.5, 0, 1}, {"surround", "Surround amount (0–1)", 0.6, 0, 1}}},
            {"reverse-reverb", "Reverse reverb swell", {{"decay", "Swell s", 2.0, 0.2, 10}, {"wet", "Wet (0–1)", 0.7, 0, 1}}},
            {"tape-stop", "Tape stop", {{"seconds", "Stop time s", 1.0, 0.05, 10}}},
            {"tape-start", "Tape start", {{"seconds", "Start time s", 0.6, 0.05, 10}}},
            {"frequency-shift", "Frequency shift", {{"hz", "Shift Hz (−2000…2000)", 150, -2000, 2000}}},
            {"ring-mod", "Ring modulation", {{"hz", "Carrier Hz", 300, 1, 5000}, {"mix", "Mix (0–1)", 1.0, 0, 1}}},
            {"cross-synthesis", "Cross-synthesis (vocoder): selected clip shaped by the next selected clip", {}, 2},
            {"align", "Align transients (impact stacker)", {}, 2}};
        return list;
    }
    explicit DesignToolController(DesignSession &s) : session(s) {}
    ~DesignToolController() { *alive = false; }

    // Asks for parameters, then runs. `done` reports the outcome on the message thread.
    void choose(const Tool &tool, Done done)
    {
        auto clips = selectedClips();
        if ((int)clips.size() < tool.clips)
            return done(tool.clips == 1 ? "Select a clip first" : "Select " + juce::String(tool.clips) + " clips first", false);
        if (tool.params.empty())
            return run(tool, {}, done);
        auto *prompt = new juce::AlertWindow(tool.name, "Non-destructive: renders a new clip and mutes the source.",
                                             juce::MessageBoxIconType::NoIcon);
        for (auto &p : tool.params)
            prompt->addTextEditor(p.key, juce::String(p.value), p.label);
        prompt->addButton("Render", 1, juce::KeyPress(juce::KeyPress::returnKey));
        prompt->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
        // Typing replaces a value straight away: every field selects its text on focus, and the first
        // field has focus when the prompt opens (Tab moves to the next one).
        for (auto &p : tool.params)
            if (auto *editor = prompt->getTextEditor(p.key))
                editor->setSelectAllWhenFocused(true);
        auto flag = alive;
        prompt->enterModalState(true, juce::ModalCallbackFunction::create([this, flag, tool, prompt, done](int ok)
        {
            if (!*flag || !ok)
                return;
            std::map<juce::String, double> values;
            for (auto &p : tool.params)
            {
                const auto text = prompt->getTextEditorContents(p.key).trim();
                const double v = text.getDoubleValue();
                if (!text.containsOnly("-0123456789.") || text.isEmpty() || v < p.min || v > p.max)
                    return done(p.label + " must be between " + juce::String(p.min) + " and " + juce::String(p.max), false);
                values[p.key] = v;
            }
            run(tool, values, done);
        }), true);
        if (auto *first = prompt->getTextEditor(tool.params.front().key))
            first->grabKeyboardFocus();
    }
    void run(const Tool &tool, std::map<juce::String, double> values, Done done)
    {
        auto clips = selectedClips();
        if ((int)clips.size() < tool.clips)
            return done("The selection changed", false);
        if (tool.id == "align")
            return align(clips, done);
        // Preflight (SP-06): output length and peak memory from checked 64-bit arithmetic, against the
        // budget shared by every running tool job, before anything is read or allocated.
        std::shared_ptr<ToolMemoryReservation> reservation;
        try
        {
            const auto &a = clips[0].input.asset;
            const int64_t frames = clips[0].input.last - clips[0].input.first;
            int64_t second = 0;
            int secondChannels = 0;
            if (tool.clips > 1)
            {
                second = clips[1].input.last - clips[1].input.first;
                secondChannels = clips[1].input.asset.channels;
            }
            const auto estimate = estimateTool(tool.id, values, frames, std::max(1, a.channels),
                                               a.sampleRate > 0 ? a.sampleRate : session.document.sampleRate,
                                               second, secondChannels);
            // Refuse before rendering when the result could never be placed in the design.
            const auto offset = tool.id == "reverse-reverb"
                                    ? -(int64_t)std::llround(values["decay"] * session.document.sampleRate)
                                    : 0;
            checkDesignFit(estimate, a.sampleRate > 0 ? a.sampleRate : session.document.sampleRate,
                           session.document.sampleRate, clips[0].layer.placement + offset);
            reservation = std::make_shared<ToolMemoryReservation>(estimate.bytes);
            if (!reservation->ok())
                return done(tool.name + " needs about " + juce::File::descriptionOfSizeInBytes(estimate.bytes) +
                                " of memory" + (ToolMemoryReservation::reserved() > 0
                                                    ? juce::String(" and other design tools are still rendering")
                                                    : juce::String()) +
                                "; shorten the clip or reduce the length/repeats",
                            false);
        }
        catch (const std::exception &e)
        {
            return done(tool.name + ": " + juce::String::fromUTF8(e.what()), false);
        }
        const auto folder = session.outputFolder().getChildFile("Design Tools");
        const double designRate = session.document.sampleRate;
        DesignSession::ToolPlacement target;
        target.label = "Design tool: " + tool.name.upToFirstOccurrenceOf(" (", false, false);
        target.document = session.document.id;
        target.variation = session.document.activeVariation;
        target.take = session.document.activeTake;
        target.track = clips[0].layer.trackId;
        target.clip = clips[0].layer.id;
        target.source = clips[0].layer;
        target.placement = clips[0].layer.placement;
        auto flag = alive;
        done("Rendering " + tool.name + juce::String::fromUTF8("…"), true);
        juce::Thread::launch(
            [this, flag, tool, values, clips, folder, designRate, done, target, reservation]() mutable
            {
                juce::String error;
                juce::File file;
                int64_t offset = 0;
                try
                {
                    double rate = 0;
                    auto source = readToolInput(clips[0].input, rate);
                    juce::Array<juce::var> inputs{toolInputIdentity(clips[0].input, rate)};
                    tools::Buffer result;
                    int repeats = 1;
                    auto v = [&](const char *k) { return values.at(k); };
                    if (tool.id == "time-stretch")
                        result = tools::timeStretch(source, rate, v("factor"));
                    else if (tool.id == "pitch-shift")
                        result = tools::pitchShift(source, rate, v("semitones"));
                    else if (tool.id == "doppler")
                    {
                        tools::PassBy p;
                        p.speed = v("speed");
                        p.closest = v("closest");
                        p.seconds = v("seconds");
                        p.passTime = p.seconds / 2;
                        result = tools::dopplerPassBy(source, rate, p);
                    }
                    else if (tool.id == "loop")
                    {
                        // One cycle in memory; the writer streams the repeats.
                        result = tools::seamlessLoop(source, rate, v("crossfade"), 1);
                        repeats = (int)v("repeats");
                    }
                    else if (tool.id == "upmix")
                    {
                        if (source.getNumChannels() != 2)
                            throw std::runtime_error("Upmix needs a stereo clip");
                        result = tools::upmixTo51(source, rate, v("centre"), v("surround"));
                    }
                    else if (tool.id == "reverse-reverb")
                    {
                        result = tools::reverseReverb(source, rate, v("decay"), v("wet"));
                        offset = -(int64_t)std::llround(v("decay") * designRate); // Dry stays where it was.
                    }
                    else if (tool.id == "tape-stop" || tool.id == "tape-start")
                        result = tools::tapeStop(source, rate, v("seconds"), tool.id == "tape-start");
                    else if (tool.id == "frequency-shift")
                        result = tools::frequencyShift(source, rate, v("hz"));
                    else if (tool.id == "ring-mod")
                        result = tools::ringModulate(source, rate, v("hz"), v("mix"));
                    else if (tool.id == "cross-synthesis")
                    {
                        double modRate = 0;
                        auto modulator = readToolInput(clips[1].input, modRate);
                        if (std::abs(modRate - rate) > 0.5)
                            throw std::runtime_error("Cross-synthesis needs clips at the same sample rate");
                        inputs.add(toolInputIdentity(clips[1].input, modRate));
                        result = tools::crossSynthesis(source, modulator, rate);
                    }
                    else
                        throw std::runtime_error("Unknown tool");
                    source = {};
                    file = writeToolResult(result, rate, repeats, folder, clips[0].input.name, tool.id, values, inputs);
                }
                catch (const std::exception &e)
                {
                    error = juce::String::fromUTF8(e.what());
                }
                reservation.reset(); // Release the memory budget before handing back to the UI.
                target.placement = std::max<int64_t>(0, target.placement + offset);
                juce::MessageManager::callAsync([this, flag, file, error, done, tool, target]
                {
                    if (!*flag)
                        return discardToolResult(file);
                    if (error.isNotEmpty())
                        return done(tool.name + " failed: " + error + ". Nothing was changed", false);
                    session.placeToolRender(file, target, [flag, file, done, tool](bool ok, const juce::String &detail)
                    {
                        if (!ok)
                            discardToolResult(file); // Unreferenced output is not left behind.
                        if (!*flag)
                            return;
                        if (!ok)
                            return done(tool.name + " not placed: " + detail +
                                            ". The rendered file was removed and the source clip is unchanged",
                                        false);
                        done(tool.name + juce::String::fromUTF8(" → ") + file.getFileName() +
                                 " (source clip muted; one undo restores it)",
                             true);
                    });
                });
            });
    }

  private:
    struct Clip
    {
        ToolInput input;
        DesignLayer layer; // Snapshot for the placement context check.
    };
    std::vector<Clip> selectedClips() const
    {
        // The focused clip first, then the rest of the selection in timeline order.
        std::vector<Clip> clips;
        const auto &mix = session.document.activeMix();
        auto add = [&](const DesignLayer &l)
        {
            if (std::any_of(clips.begin(), clips.end(), [&](auto &c) { return c.layer.id == l.id; }) ||
                l.source.path.isEmpty())
                return;
            Clip c;
            c.layer = l;
            c.input.role = clips.empty() ? "source" : "modulator";
            c.input.clipId = l.id;
            c.input.trackId = l.trackId;
            c.input.name = l.name.isNotEmpty() ? l.name : l.source.name;
            c.input.asset = l.source;
            c.input.first = std::max<int64_t>(0, l.region.startSample);
            c.input.last = l.region.endSample < 0 ? l.source.samples : l.region.endSample;
            c.input.placement = l.placement;
            clips.push_back(std::move(c));
        };
        for (auto &l : mix.layers)
            if (l.id == session.document.selectedLayer)
                add(l);
        std::vector<const DesignLayer *> others;
        for (auto &l : mix.layers)
            if (session.selectedIds.count(l.id))
                others.push_back(&l);
        std::sort(others.begin(), others.end(), [](auto *a, auto *b) { return a->placement < b->placement; });
        for (auto *l : others)
            add(*l);
        return clips;
    }
    // Impact stacker: moves every other selected clip so its transient onset meets the first's.
    void align(const std::vector<Clip> &clips, Done done)
    {
        auto flag = alive;
        const double designRate = session.document.sampleRate;
        const auto document = session.document.id, variation = session.document.activeVariation;
        juce::Thread::launch([this, flag, clips, designRate, done, document, variation]
        {
            std::vector<double> onsets;
            juce::String error;
            try
            {
                for (auto &c : clips)
                {
                    double rate = 0;
                    auto b = readToolInput(c.input, rate);
                    const double onset = tools::onsetSample(b, rate);
                    // Onset on the design timeline (placement + onset converted to design samples).
                    onsets.push_back(onset < 0 ? -1 : (double)c.layer.placement + onset * designRate / rate);
                }
            }
            catch (const std::exception &e)
            {
                error = juce::String::fromUTF8(e.what());
            }
            juce::MessageManager::callAsync([this, flag, clips, onsets, error, done, document, variation]
            {
                if (!*flag)
                    return;
                if (error.isNotEmpty())
                    return done("Align failed: " + error + ". Nothing was moved", false);
                if (session.document.id != document || session.document.activeVariation != variation)
                    return done("Align cancelled: the design changed while measuring", false);
                for (auto &c : clips)
                {
                    const auto *now = findClip(session.document.activeMix(), c.layer.id);
                    if (!now || now->placement != c.layer.placement)
                        return done("Align cancelled: a selected clip moved while measuring", false);
                }
                const auto offsets = tools::alignmentOffsets(onsets);
                int moved = 0;
                session.edit("Align transients", [&](auto &d)
                {
                    for (size_t i = 1; i < clips.size(); ++i)
                        for (auto &l : d.activeMix().layers)
                            if (l.id == clips[i].layer.id && offsets[i] != 0)
                            {
                                l.placement = std::max<int64_t>(0, l.placement + offsets[i]);
                                ++moved;
                            }
                });
                done("Aligned " + juce::String(moved) + " clip(s) to the first clip's transient", true);
            });
        });
    }
    DesignSession &session;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
};
} // namespace sp
