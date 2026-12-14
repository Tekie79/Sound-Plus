#include "DesignSession.h"
#include "MidiInput.h"
#include "TrackModel.h"
#include "DesignLive.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <deque>
#include <map>
namespace sp
{
namespace
{
// Convert musical positions directly to project ticks. Never round through
// seconds or apply a file's tempo map to the rest of the project.
MidiClip readMidiScore(const juce::File &source)
{
    juce::FileInputStream input(source);
    if (!input.openedOk() || input.getTotalLength() <= 0 || input.getTotalLength() > 2 * 1024 * 1024)
        throw std::runtime_error("Choose a readable MIDI file up to 2 MB");
    juce::MidiFile file;
    int format = -1;
    if (!file.readFrom(input, false, &format) || (format != 0 && format != 1) || file.getTimeFormat() <= 0 ||
        file.getNumTracks() == 0 || (format == 0 && file.getNumTracks() != 1))
        throw std::runtime_error("Expected a type 0 or 1 MIDI file with musical ticks (PPQ)");
    MidiClip clip;
    clip.name = source.getFileNameWithoutExtension();
    clip.origin = clip.id;
    clip.length = 0;
    for (int track = 0; track < file.getNumTracks(); ++track)
    {
        auto &events = *file.getTrack(track);
        if (events.getNumEvents() == 0 ||
            !events.getEventPointer(events.getNumEvents() - 1)->message.isEndOfTrackMetaEvent())
            throw std::runtime_error("Incomplete MIDI track");
        // FIFO matching also preserves overlapping notes of the same pitch.
        std::map<std::pair<int, int>, std::deque<size_t>> held;
        for (auto *event : events)
        {
            const auto &msg = event->message;
            double beat = msg.getTimeStamp() / file.getTimeFormat();
            if (!std::isfinite(beat) || beat < 0 || beat > 18000)
                throw std::runtime_error("MIDI score exceeds the project length limit");
            auto tick = (int64_t)std::llround(beat * midiPpq);
            clip.length = std::max(clip.length, tick);
            if (msg.isMetaEvent())
                continue;
            if (msg.isNoteOn())
            {
                MidiNote n;
                n.tick = tick;
                n.channel = msg.getChannel();
                n.pitch = msg.getNoteNumber();
                n.velocity = msg.getVelocity();
                held[{n.channel, n.pitch}].push_back(clip.notes.size());
                clip.notes.push_back(n);
            }
            else if (msg.isNoteOff())
            {
                auto &pending = held[{msg.getChannel(), msg.getNoteNumber()}];
                if (pending.empty())
                    continue; // redundant all-clear note-off
                auto &n = clip.notes[pending.front()];
                pending.pop_front();
                n.duration = std::max<int64_t>(1, tick - n.tick);
                n.releaseVelocity = msg.getVelocity();
                clip.length = std::max(clip.length, n.tick + n.duration);
            }
            else if (msg.isController() || msg.isPitchWheel() || msg.isProgramChange())
            {
                MidiControl control;
                control.channel = msg.getChannel();
                control.tick = tick;
                control.type = msg.isController() ? "cc" : msg.isPitchWheel() ? "bend" : "program";
                control.number = msg.isController() ? msg.getControllerNumber() : 0;
                control.value = msg.isController()   ? msg.getControllerValue()
                                : msg.isPitchWheel() ? msg.getPitchWheelValue()
                                                     : msg.getProgramChangeNumber();
                clip.controls.push_back(control);
                // The sequencer uses a half-open interval for controllers.
                clip.length = std::max(clip.length, tick + 1);
            }
            if (clip.notes.size() + clip.controls.size() > 8192)
                throw std::runtime_error("MIDI file exceeds 8192 notes and controllers");
        }
        for (auto &entry : held)
            if (!entry.second.empty())
                throw std::runtime_error("Incomplete MIDI file. A note has no matching release");
    }
    if (clip.notes.empty() && clip.controls.empty())
        throw std::runtime_error("MIDI file contains no supported notes or controllers");
    auto byTick = [](auto &a, auto &b) { return a.tick < b.tick; };
    std::stable_sort(clip.notes.begin(), clip.notes.end(), byTick);
    std::stable_sort(clip.controls.begin(), clip.controls.end(), byTick);
    return clip;
}
} // namespace

void DesignSession::importMidi(const juce::StringArray &files, const juce::String &track, int64_t frame)
{
    if (replacing || files.isEmpty())
        return;
    if (files.size() != 1 || !juce::File(files[0]).hasFileExtension("mid;midi"))
    {
        message = "Import one MIDI file at a time";
        notify();
        return;
    }
    protectStartupEdits();
    auto token = stamp(Operation::import);
    auto variation = document.activeVariation;
    working = true;
    juce::Component::SafePointer<DesignSession> safe(this);
    enqueue(token,
            [safe, source = juce::File(files[0]), frame, variation, track]
            {
                auto score = readMidiScore(source);
                return [safe, frame, variation, track, score = std::move(score)]() mutable
                {
                    safe->working = !safe->acceptedImports.empty();
                    if (safe->document.activeVariation != variation)
                        return;
                    auto id = score.id;
                    safe->edit("Import MIDI",
                               [&](auto &d)
                               {
                                   auto &mix = d.activeMix();
                                   auto owner = track;
                                   if (owner.isEmpty())
                                   {
                                       owner = addTrack(mix, TrackKind::midiInstrument);
                                       findTrack(mix, owner)->name = score.name;
                                   }
                                   auto *destination = findTrack(mix, owner);
                                   if (!destination || destination->kind != TrackKind::midiInstrument)
                                       throw std::runtime_error("MIDI destination no longer available");
                                   score.track = owner;
                                   score.start =
                                       midiTick(std::max<int64_t>(0, frame), mix.midiTiming, d.sampleRate);
                                   mix.midiClips.push_back(std::move(score));
                                   d.selectedMidiClip = id;
                                   d.selectedTrack = owner;
                                   d.selectedLayer.clear();
                               });
                    if (auto *c = findMidiClip(safe->document.activeMix(), id))
                    {
                        auto *t = findTrack(safe->document.activeMix(), c->track);
                        safe->message = juce::String((int)c->notes.size()) +
                                        (c->notes.size() == 1 ? " note" : " notes") +
                                        " imported at project tempo";
                        if (!t->instrument || t->instrument->format == "none")
                            safe->message += ". Load a sample or instrument to hear this track";
                        safe->selectMidiClip(id);
                        if (safe->onMidiImported)
                            safe->onMidiImported(id);
                    }
                };
            });
}

void DesignSession::configureMidiInput(const juce::String &owner, const juce::String &uid, int channel)
{
    if (midiBusy())
        return;
    armMidiTrack(owner, false);
    editMetadata("MIDI input",
                 [&](auto &d)
                 {
                     if (auto *t = findTrack(d.activeMix(), owner); t && t->kind == TrackKind::midiInstrument)
                     {
                         t->midiInputUID = uid;
                         t->midiChannel = channel;
                     }
                 });
}
void DesignSession::armMidiTrack(const juce::String &owner, bool enabled)
{
    if (midiBusy() || takeBusy() || inputBusy() || replacing || document.activeTake.isNotEmpty())
        return;
    auto *t = findTrack(document.activeMix(), owner);
    if (!t || t->kind != TrackKind::midiInstrument)
        return;
    if (enabled)
    {
        if (t->midiInputUID.isEmpty())
        {
            message = "Choose a MIDI device in Track options";
            notify();
            return;
        }
        if (!armedMidi.empty())
        {
            auto *other = findTrack(document.activeMix(), *armedMidi.begin());
            if (other && (other->midiInputUID != t->midiInputUID || other->midiChannel != t->midiChannel))
            {
                message = "This MIDI pass uses one device and channel filter for its armed tracks";
                notify();
                return;
            }
        }
        if (armedMidi.size() >= 16)
        {
            message = "At most16 armed MIDI Tracks";
            notify();
            return;
        }
        if (!armedInputs.empty() || !pendingInputArms.empty())
        {
            armedInputs.clear();
            monitoredInputs.clear();
            pendingInputArms.clear();
            updateInputDevice();
        }
        midiIncarnation = lifetime;
        armedMidi.insert(owner);
    }
    else
    {
        armedMidi.erase(owner);
        monitoredMidi.erase(owner);
    }
    updateMidiDevice();
    notify();
}
void DesignSession::updateMidiDevice()
{
    try
    {
        auto c = sp::message("midi_configure");
        auto *o = c.getDynamicObject();
        juce::String uid;
        int channel = 0;
        juce::Array<juce::var> owners, monitor;
        std::erase_if(armedMidi,
                      [&](auto &id)
                      {
                          auto *t = findTrack(document.activeMix(), id);
                          return !t || t->kind != TrackKind::midiInstrument;
                      });
        for (auto &id : armedMidi)
        {
            auto *t = findTrack(document.activeMix(), id);
            uid = t->midiInputUID;
            channel = t->midiChannel;
            owners.add(id);
            if (monitoredMidi.contains(id))
                monitor.add(id);
        }
        o->setProperty("uid", uid);
        o->setProperty("channel", channel);
        o->setProperty("owners", owners);
        o->setProperty("monitored", monitor);
        services.inputCommand(c);
    }
    catch (const std::exception &e)
    {
        message = e.what();
        armedMidi.clear();
        monitoredMidi.clear();
    }
}
void DesignSession::monitorMidiTrack(const juce::String &id, bool enabled)
{
    if (midiBusy())
        return;
    if (!armedMidi.contains(id))
    {
        message = "Arm the MIDI Track before monitoring";
        notify();
        return;
    }
    if (enabled)
    {
        auto *t = findTrack(document.activeMix(), id);
        if (!t || !t->instrument || t->instrument->format == "none")
        {
            message = "Choose an Instrument before monitoring MIDI";
            notify();
            return;
        }
        monitoredMidi.insert(id);
    }
    else
        monitoredMidi.erase(id);
    updateMidiDevice();
    if (enabled && !ownsPlayback())
    {
        active = true;
        schedulePreview("midi-monitor");
    }
    notify();
}
void DesignSession::previewMidiNote(const juce::String &owner, int pitch, bool on, int velocity)
{
    if (inputBusy() || takeBusy() || midiBusy() || replacing)
        return;
    auto *t = findTrack(document.activeMix(), owner);
    if (!t || !t->instrument || t->instrument->format == "none")
    {
        message = "Choose an Instrument before auditioning keys";
        notify();
        return;
    }
    if (on && !ownsPlayback())
    {
        active = true;
        schedulePreview("midi-monitor");
    }
    auto c = sp::message("midi_note");
    auto *p = c.getDynamicObject();
    p->setProperty("owner", owner);
    p->setProperty("status", on ? 0x90 : 0x80);
    p->setProperty("a", pitch);
    p->setProperty("b", on ? velocity : 64);
    try
    {
        services.inputCommand(c);
    }
    catch (const std::exception &e)
    {
        message = e.what();
        notify();
    }
}
void DesignSession::startMidiRecording()
{
    if (midiBusy() || inputBusy() || takeBusy() || replacing || working || rendering ||
        document.activeTake.isNotEmpty())
        return;
    if (armedMidi.empty() || !(bool)midiStatus()["open"])
    {
        message = "Arm a connected MIDI input first";
        notify();
        return;
    }
    if (document.activeMix().midiClips.size() + armedMidi.size() > 64)
    {
        message = "Recording exceeds64 MIDI clips";
        notify();
        return;
    }
    if (flushLive(
            [safe = juce::Component::SafePointer<DesignSession>(this)]
            {
                if (safe)
                    safe->startMidiRecording();
            }))
        return;
    stop();
    endGesture();
    midiOperation = juce::Uuid().toString();
    midiContext = document.id + ":" + document.activeVariation;
    midiIncarnation = lifetime;
    midiProcess = (uint64_t)(int64_t)services.status()["processGeneration"];
    midiStarted = services.now();
    midiReadPending = midiStopping = false;
    auto token = stamp(Operation::midi);
    auto snapshot = document;
    int existingEvents = 0;
    for (auto &clip : snapshot.activeMix().midiClips)
        existingEvents += (int)(clip.notes.size() + clip.controls.size());
    const int eventBudget = (8192 - existingEvents) / (int)armedMidi.size();
    snapshot.activeMix().duration = (int64_t)std::llround(snapshot.sampleRate * 3600);
    auto file = directory.getChildFile("designer-preview").getChildFile(midiOperation + ".soundplus");
    auto position = document.playhead;
    auto operation = midiOperation;
    auto root = midiRecordingRoot();
    active = previewWaiting = true;
    juce::Component::SafePointer<DesignSession> safe(this);
    enqueue(
        token,
        [safe, snapshot, file, position, operation, root, eventBudget, resolve = services.resolve]() mutable
        {
            resolve(snapshot);
            saveDesignAtomic(file, snapshot);
            return [safe, snapshot, file, position, operation, root, eventBudget]
            {
                if (!safe || safe->midiOperation != operation)
                    return;
                try
                {
                    safe->expectedGeneration =
                        safe->services.play("design:" + snapshot.id, file, position, "midi-record");
                    safe->publishedStructure = designStructure(snapshot);
                    safe->auditionContext = designPlaybackContext(snapshot);
                    safe->previewWaiting = false;
                    auto c = sp::message("midi_record");
                    auto *o = c.getDynamicObject();
                    o->setProperty("maxEvents", eventBudget);
                    o->setProperty("id", operation);
                    o->setProperty("document", snapshot.id);
                    o->setProperty("variation", snapshot.activeVariation);
                    o->setProperty("root", root.getFullPathName());
                    o->setProperty("first", (juce::int64)position);
                    o->setProperty("generation", (juce::int64)safe->expectedGeneration);
                    o->setProperty("rate", snapshot.sampleRate);
                    o->setProperty("bpm", snapshot.activeMix().midiTiming.bpm);
                    o->setProperty("numerator", snapshot.activeMix().midiTiming.numerator);
                    o->setProperty("denominator", snapshot.activeMix().midiTiming.denominator);
                    safe->midiPlan = c.clone();
                    safe->services.inputCommand(c);
                    safe->message = "Recording MIDI";
                }
                catch (const std::exception &e)
                {
                    safe->message = e.what();
                    safe->clearMidiContext();
                }
            };
        });
    notify();
}
void DesignSession::stopMidiRecording(bool cancel)
{
    if (!midiBusy() || midiStopping)
        return;
    midiStopping = true;
    auto c = sp::message("midi_finish");
    c.getDynamicObject()->setProperty("cancel", cancel);
    try
    {
        services.inputCommand(c);
    }
    catch (const std::exception &e)
    {
        midiStopping = false;
        message = e.what();
        notify();
        return;
    }
    message = cancel ? "Cancelling MIDI pass; journal retained" : "Finalizing MIDI pass";
    notify();
}
void DesignSession::clearMidiContext()
{
    midiOperation.clear();
    midiPlan = juce::var();
    midiReadPending = midiStopping = false;
    active = previewWaiting = false;
    services.stop();
    auditionContext.clear();
    previewDue = 0;
    notify();
    if (midiClose)
        juce::MessageManager::callAsync(std::exchange(midiClose, {}));
}
void DesignSession::applyMidiReceipt(juce::var receipt)
{
    try
    {

        if (midiBusy() && receipt["id"].toString() != midiOperation)
            throw std::runtime_error("MIDI receipt operation mismatch; journal retained");
        if (midiBusy())
            for (auto key : {"generation", "first", "rate", "bpm", "numerator", "denominator"})
                if (juce::String(key) == "rate" || juce::String(key) == "bpm"
                        ? (double)receipt[key] != (double)midiPlan[key]
                        : (int64_t)receipt[key] != (int64_t)midiPlan[key])
                    throw std::runtime_error("MIDI receipt plan mismatch; journal retained");
        if ((double)receipt["rate"] != document.sampleRate ||
            (double)receipt["bpm"] != document.activeMix().midiTiming.bpm ||
            (int)receipt["numerator"] != document.activeMix().midiTiming.numerator ||
            (int)receipt["denominator"] != document.activeMix().midiTiming.denominator)
            throw std::runtime_error("Restore this MIDI pass's tempo/signature/rate before recovery");
        if (receipt["document"].toString() != document.id ||
            receipt["variation"].toString() != document.activeVariation)
            throw std::runtime_error("MIDI recovery belongs to another document/variation");
        std::vector<MidiClip> clips;
        for (auto &v : *receipt["clips"].getArray())
        {
            auto c = midiClipFromJson(v);
            auto existing =
                std::find_if(document.activeMix().midiClips.begin(), document.activeMix().midiClips.end(),
                             [&](const auto &clip)
                             {
                                 return clip.track == c.track &&
                                        clip.recordingOrigin["journal"] == c.recordingOrigin["journal"] &&
                                        clip.recordingOrigin["sha256"] == c.recordingOrigin["sha256"];
                             });
            if (existing != document.activeMix().midiClips.end())
                continue;
            auto *t = findTrack(document.activeMix(), c.track);
            if (!t || t->kind != TrackKind::midiInstrument)
                throw std::runtime_error("MIDI recording owner missing");
            clips.push_back(std::move(c));
        }
        if (clips.empty())
        {
            message = "This MIDI pass is already retained in this mix";
            notify();
            return;
        }
        if (document.activeMix().midiClips.size() + clips.size() > 64)
            throw std::runtime_error("MIDI recovery exceeds clip capacity");
        auto candidate = document;
        for (auto &c : clips)
            candidate.activeMix().midiClips.push_back(c);
        validateDesign(candidate);
        midiMutation = true;
        edit((bool)receipt["recovered"] ? "Recover MIDI recording" : "Record MIDI",
             [&](auto &d)
             {
                 for (auto &c : clips)
                     d.activeMix().midiClips.push_back(c);
                 if (!clips.empty())
                 {
                     d.selectedMidiClip = clips.front().id;
                     d.selectedLayer.clear();
                     d.selectedTrack = clips.front().track;
                 }
             });
        midiMutation = false;
        for (auto &c : clips)
            if (!findMidiClip(document.activeMix(), c.id))
                throw std::runtime_error("MIDI clips were not retained: " + message.toStdString());
        message = "MIDI clips retained; journal preserved";
    }
    catch (const std::exception &e)
    {
        midiMutation = false;
        message = e.what();
        notify();
    }
}
void DesignSession::pollMidi(const juce::var &state)
{
    if (!midiBusy())
    {
        if (!armedMidi.empty())
        {
            auto context = document.id + ":" + document.activeVariation;
            bool missing = std::any_of(armedMidi.begin(), armedMidi.end(),
                                       [&](const auto &id) { return !findTrack(document.activeMix(), id); });
            if (missing || (midiIncarnation && midiIncarnation != lifetime))
            {
                armedMidi.clear();
                monitoredMidi.clear();
                updateMidiDevice();
            }
        }
        return;
    }
    auto s = state["midi"], r = s["receipt"];
    if (s["error"].toString().isNotEmpty() && r["id"].toString() != midiOperation)
    {
        message = "MIDI input failed: " + s["error"].toString();
        clearMidiContext();
        return;
    }
    if (midiIncarnation != lifetime || midiContext != document.id + ":" + document.activeVariation)
    {
        message = "MIDI context changed; recover the retained journal deliberately";
        clearMidiContext();
        return;
    }
    auto process = (uint64_t)(int64_t)state["processGeneration"];
    if ((midiProcess && process && process != midiProcess) || state["error"].toString().isNotEmpty() ||
        (services.now() - midiStarted > 20000 && !(bool)s["recording"] &&
         r["id"].toString() != midiOperation))
    {
        message = "MIDI service failed; acknowledged journal retained for recovery";
        clearMidiContext();
        return;
    }
    if (r["id"].toString() != midiOperation || (bool)s["recording"] || midiReadPending)
        return;
    if (!(bool)r["complete"])
    {
        message = r["cancelled"] == juce::var(true)
                      ? "MIDI pass cancelled; journal retained"
                      : "Incomplete MIDI pass; recover its acknowledged journal deliberately";
        clearMidiContext();
        return;
    }
    midiReadPending = true;
    auto file = juce::File(r["journal"].toString());
    auto token = stamp(Operation::midi);
    juce::Component::SafePointer<DesignSession> safe(this);
    enqueue(token,
            [safe, file]
            {
                auto receipt = MidiInputService::recover(file);
                receipt.getDynamicObject()->setProperty("recovered", false);
                return [safe, receipt]
                {
                    if (!safe)
                        return;
                    safe->applyMidiReceipt(receipt);
                    safe->clearMidiContext();
                };
            });
}
void DesignSession::recoverMidiRecording(const juce::File &file)
{
    if (inputBusy() || takeBusy() || midiBusy() || replacing)
        return;
    stop();
    auto token = stamp(Operation::midi);
    juce::Component::SafePointer<DesignSession> safe(this);
    enqueue(token,
            [safe, file]
            {
                auto receipt = MidiInputService::recover(file);
                return [safe, receipt]
                {
                    if (safe)
                        safe->applyMidiReceipt(receipt);
                };
            });
}
} // namespace sp
