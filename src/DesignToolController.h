#pragma once
#include "DesignSession.h"
#include "DesignTools.h"
#include "FileSync.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <fcntl.h>
#include <unistd.h>
namespace sp
{
// M16 non-destructive design tools. A tool reads the selected clip's source range, renders a new
// 32-bit float WAV (+ provenance JSON) into "<output folder>/Design Tools", adds it on the same track
// at the matching position and mutes the source clip (undoable). Rendering never runs on the message
// or audio thread; sources are only read.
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
            {"time-stretch", "Time stretch (keep pitch)", {{"factor", "Length factor (0.25–4)", 2.0, 0.25, 4.0}}},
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
    }
    void run(const Tool &tool, std::map<juce::String, double> values, Done done)
    {
        auto clips = selectedClips();
        if ((int)clips.size() < tool.clips)
            return done("The selection changed", false);
        if (tool.id == "align")
            return align(clips, done);
        const auto folder = session.outputFolder().getChildFile("Design Tools");
        const double designRate = session.document.sampleRate;
        auto flag = alive;
        done("Rendering " + tool.name + juce::String::fromUTF8("…"), true);
        juce::Thread::launch(
            [this, flag, tool, values, clips, folder, designRate, done]
            {
                juce::String error;
                juce::File file;
                int64_t offset = 0;
                try
                {
                    double rate = 0;
                    auto source = readClip(clips[0], rate);
                    tools::Buffer result;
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
                        result = tools::seamlessLoop(source, rate, v("crossfade"), (int)v("repeats"));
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
                        auto modulator = readClip(clips[1], modRate);
                        if (std::abs(modRate - rate) > 0.5)
                            throw std::runtime_error("Cross-synthesis needs clips at the same sample rate");
                        result = tools::crossSynthesis(source, modulator, rate);
                    }
                    else
                        throw std::runtime_error("Unknown tool");
                    file = writeResult(result, rate, folder, clips[0], tool, values);
                }
                catch (const std::exception &e)
                {
                    error = juce::String::fromUTF8(e.what());
                }
                juce::MessageManager::callAsync([this, flag, clips, file, offset, error, done, tool]
                {
                    if (!*flag)
                        return;
                    if (error.isNotEmpty())
                        return done(tool.name + " failed: " + error, false);
                    place(clips[0], file, offset);
                    done(tool.name + juce::String::fromUTF8(" → ") + file.getFileName() +
                             " (source clip muted; undo to revert)",
                         true);
                });
            });
    }

  private:
    struct Clip
    {
        juce::String id, trackId, path, name;
        int64_t first = 0, last = 0, placement = 0;
        double rate = 0;
    };
    std::vector<Clip> selectedClips() const
    {
        // The focused clip first, then the rest of the selection in timeline order.
        std::vector<Clip> clips;
        const auto &mix = session.document.activeMix();
        auto add = [&](const DesignLayer &l)
        {
            if (std::any_of(clips.begin(), clips.end(), [&](auto &c) { return c.id == l.id; }) || l.source.path.isEmpty())
                return;
            clips.push_back({l.id, l.trackId, l.source.path, l.name.isNotEmpty() ? l.name : l.source.name,
                             std::max<int64_t>(0, l.region.startSample),
                             l.region.endSample < 0 ? l.source.samples : l.region.endSample, l.placement,
                             l.source.sampleRate});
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
    static tools::Buffer readClip(const Clip &clip, double &rate)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(juce::File(clip.path)));
        if (!reader)
            throw std::runtime_error("Cannot read " + clip.name.toStdString());
        rate = reader->sampleRate;
        const auto length = clip.last - clip.first;
        if (length <= 0 || length > (int64_t)(rate * 600))
            throw std::runtime_error("Design tools work on clips up to 10 minutes");
        tools::Buffer b((int)reader->numChannels, (int)length);
        if (!reader->read(&b, 0, (int)length, clip.first, true, true))
            throw std::runtime_error("Read failed for " + clip.name.toStdString());
        return b;
    }
    static juce::File writeResult(const tools::Buffer &audio, double rate, const juce::File &folder, const Clip &clip,
                                  const Tool &tool, const std::map<juce::String, double> &values)
    {
        if (!folder.createDirectory())
            throw std::runtime_error("Cannot create the Design Tools folder");
        float peak = 0;
        for (int c = 0; c < audio.getNumChannels(); ++c)
            peak = std::max(peak, audio.getMagnitude(c, 0, audio.getNumSamples()));
        if (!std::isfinite(peak))
            throw std::runtime_error("The tool produced invalid samples");
        const auto base = juce::File::createLegalFileName(juce::File(clip.name).getFileNameWithoutExtension() + " - " + tool.id);
        auto file = folder.getNonexistentChildFile(base, ".wav", false);
        juce::WavAudioFormat wav;
        juce::StringPairArray tags;
        tags.set(juce::WavAudioFormat::bwavDescription, "SoundPlus design tool " + tool.id);
        tags.set(juce::WavAudioFormat::bwavOriginator, "SoundPlus");
        std::unique_ptr<juce::AudioFormatWriter> writer(
            audio.getNumChannels() == 6
                ? wav.createWriterFor(file.createOutputStream().release(), rate, juce::AudioChannelSet::create5point1(), 32, tags, 0)
                : wav.createWriterFor(file.createOutputStream().release(), rate, (unsigned)audio.getNumChannels(), 32, tags, 0));
        if (!writer || !writer->writeFromAudioSampleBuffer(audio, 0, audio.getNumSamples()))
            throw std::runtime_error("Cannot write the rendered clip");
        writer.reset();
        auto provenance = juce::var(new juce::DynamicObject());
        auto *o = provenance.getDynamicObject();
        o->setProperty("version", 1);
        o->setProperty("tool", tool.id);
        auto params = juce::var(new juce::DynamicObject());
        for (auto &[k, v] : values)
            params.getDynamicObject()->setProperty(k, v);
        o->setProperty("params", params);
        o->setProperty("source", clip.path);
        o->setProperty("sourceFirst", (juce::int64)clip.first);
        o->setProperty("sourceLast", (juce::int64)clip.last);
        o->setProperty("peak", peak);
        o->setProperty("created", juce::Time::getCurrentTime().toISO8601(true));
        file.withFileExtension("json").replaceWithText(juce::JSON::toString(provenance));
        const int fd = ::open(file.getFullPathName().toRawUTF8(), O_RDONLY);
        fullSync(fd);
        if (fd >= 0)
            ::close(fd);
        return file;
    }
    void place(const Clip &clip, const juce::File &file, int64_t offset)
    {
        session.document.selectedTrack = clip.trackId; // New clip lands on the source's track.
        session.addExternal(file, std::max<int64_t>(0, clip.placement + offset));
        session.edit("Mute design-tool source", [&](auto &d)
        {
            for (auto &l : d.activeMix().layers)
                if (l.id == clip.id)
                    l.mute = true;
        });
    }
    // Impact stacker: moves every other selected clip so its transient onset meets the first's.
    void align(const std::vector<Clip> &clips, Done done)
    {
        auto flag = alive;
        const double designRate = session.document.sampleRate;
        juce::Thread::launch([this, flag, clips, designRate, done]
        {
            std::vector<double> onsets;
            juce::String error;
            try
            {
                for (auto &c : clips)
                {
                    double rate = 0;
                    auto b = readClip(c, rate);
                    const double onset = tools::onsetSample(b, rate);
                    // Onset on the design timeline (placement + onset converted to design samples).
                    onsets.push_back(onset < 0 ? -1 : (double)c.placement + onset * designRate / rate);
                }
            }
            catch (const std::exception &e)
            {
                error = juce::String::fromUTF8(e.what());
            }
            juce::MessageManager::callAsync([this, flag, clips, onsets, error, done]
            {
                if (!*flag)
                    return;
                if (error.isNotEmpty())
                    return done("Align failed: " + error, false);
                const auto offsets = tools::alignmentOffsets(onsets);
                int moved = 0;
                session.edit("Align transients", [&](auto &d)
                {
                    for (size_t i = 1; i < clips.size(); ++i)
                        for (auto &l : d.activeMix().layers)
                            if (l.id == clips[i].id && offsets[i] != 0)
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
