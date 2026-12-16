#include "ProjectPackage.h"
#include "SurroundTouch.h"
#include "AdvancedIR.h"
#include "DesignSession.h"
#include "DesignToolJob.h"
#include "PictureCues.h"
#include "TrackModel.h"
#include "PerformanceState.h"
#include "DesignLive.h"
#include "Performance.h"
#include "SourcePools.h"
#include "MacSources.h"
#include <cmath>

namespace sp
{
namespace
{
DesignLayer *layerById(DesignDocument &document, const juce::String &id)
{
    for (auto &layer : document.activeMix().layers)
        if (layer.id == id)
            return &layer;
    return nullptr;
}
bool sameTakes(const DesignDocument &a, const DesignDocument &b)
{
    if (a.takes.size() != b.takes.size() || a.activeTake != b.activeTake)
        return false;
    for (size_t i = 0; i < a.takes.size(); ++i)
    {
        auto &x = a.takes[i];
        auto &y = b.takes[i];
        if (x.recipe.identity() != y.recipe.identity() || x.events.identity() != y.events.identity())
            return false;
        // Metadata is small; immutable recipe/events need not be serialized for
        // every live control edit or copied into every Undo snapshot.
        auto header = [](const PerformTake &t)
        {
            auto o = juce::var(new juce::DynamicObject());
            auto *v = o.getDynamicObject();
            v->setProperty("id", t.id);
            v->setProperty("orderedRecipe", t.orderedRecipe);
            v->setProperty("trackRecipe", t.trackRecipe);
            v->setProperty("pluginAware", t.pluginAware);
            v->setProperty("name", t.name);
            v->setProperty("session", t.session);
            v->setProperty("reason", t.reason);
            v->setProperty("recipeHash", t.recipeHash);
            v->setProperty("eventHash", t.eventHash);
            v->setProperty("checkpoint", t.checkpoint);
            v->setProperty("kept", t.kept);
            v->setProperty("complete", t.complete);
            v->setProperty("bodyEnd", (juce::int64)t.bodyEnd);
            v->setProperty("outputFrames", (juce::int64)t.outputFrames);
            v->setProperty("generation", (juce::int64)t.generation);
            v->setProperty("rate", t.sampleRate);
            v->setProperty("captureRate", t.captureRate);
            v->setProperty("processing", t.processing);
            v->setProperty("correctedFrom", t.correctedFrom);
            v->setProperty("originalRecipeHash", t.originalRecipeHash);
            v->setProperty("originalEventHash", t.originalEventHash);
            v->setProperty("poolOrigins", t.poolOrigins);
            juce::Array<juce::var> s;
            for (auto &source : t.sources)
            {
                s.add(source.id);
                s.add(source.sha256);
                s.add(source.overridePath);
                s.add((juce::int64)source.overrideSize);
                s.add((juce::int64)source.overrideModified);
                s.add((juce::int64)source.overrideInode);
            }
            v->setProperty("sources", s);
            return juce::JSON::toString(o, true);
        };
        if (header(x) != header(y))
            return false;
    }
    return true;
}
DesignSessionServices nativeServices(AudioClient &audio)
{
    DesignSessionServices services;
    services.status = [&audio] { return audio.status(); };
    services.play = [&audio](const auto &id, const auto &file, int64_t frame, const auto &mode)
    { return audio.playDesign(id, file, frame, {}, mode); };
    services.playArmed = [&audio](const auto &id, const auto &file, int64_t frame, const auto &command)
    { return audio.playDesign(id, file, frame, {}, "play", command); };
    services.parameters = [&audio](const auto &document, uint64_t generation, double event)
    { audio.updateDesign(document, generation, event); };
    services.stop = [&audio] { audio.stop(); };
    services.finishTake = [&audio](bool cancel) { audio.finishTake(cancel); };
    services.reserveTake = [&audio](bool reserve) { audio.reserveTake(reserve); };
    services.squareTouchCommand = [&audio](auto command) { audio.squareTouch(std::move(command)); };
    services.inputCommand = [&audio](juce::var command) { audio.inputCommand(std::move(command)); };
    services.inputPermission = [](auto done) { requestAudioInputPermission(std::move(done)); };
    return services;
}
} // namespace

DesignSession::DesignSession(juce::File file, AudioClient &audio)
    : DesignSession(std::move(file), nativeServices(audio))
{
    liveAudio = &audio;
    juce::Component::SafePointer<DesignSession> safe(this);
    liveInserts = std::make_unique<LiveInsertSession>(
        directory,
        [safe](auto capture)
        {
            if (safe)
                safe->receiveLive(std::move(capture));
        },
        [safe](auto error)
        {
            if (safe)
            {
                safe->message = error;
                safe->notify();
            }
        });
    syncLive();
}

DesignSession::DesignSession(juce::File file, DesignSessionServices supplied)
    : catalog(std::move(file)), directory(catalog.getParentDirectory()), services(std::move(supplied)),
      recovery(std::make_shared<DesignRecoveryStore>(directory.getChildFile("designer-autosave")))
{
    document.original.layout = channelLayout("stereo-v1");
    document.renderSettings.layout = "same";
    if (!services.now)
        services.now = [] { return monotonicMs(); };
    if (!services.reserveTake)
        services.reserveTake = [](bool) {};
    if (!services.inputCommand)
        services.inputCommand = [](auto) { throw std::runtime_error("Input recording service unavailable"); };
    if (!services.inputPermission)
        services.inputPermission = [](auto done) { done(false); };
    if (!services.post)
        services.post = [](auto callback) { juce::MessageManager::callAsync(std::move(callback)); };
    if (!services.write)
        services.write = [](const auto &path, const auto &snapshot) { saveDesignAtomic(path, snapshot); };
    if (!services.resolve)
        services.resolve = [db = catalog](auto &snapshot) { resolveDesignSources(snapshot, db); };
    if (!services.retain)
        services.retain = [store = recovery](const auto &snapshot, const auto &path, bool changed)
        { store->retain(snapshot, path, changed); };
    if (!services.submit)
    {
        worker = std::make_unique<SerialWorker>();
        services.submit = [this](auto job) { return worker->submit(std::move(job)); };
    }
    if (services.timers)
        startTimer(16);
    if (services.automaticRecovery)
    {
        const auto initialId = document.id;
        const auto initialRevision = document.revision;
        const auto initialActivity = startupActivity;
        auto token = stamp(Operation::transition);
        juce::Component::SafePointer<DesignSession> safe(this);
        enqueue(
            token,
            [store = recovery, resolve = services.resolve, safe, initialId, initialRevision, initialActivity]
            {
                auto entries = store->entries();
                bool migrated = false;
                if (!entries.empty())
                {
                    resolve(entries.front().document);
                    migrated = upgradeLiveSpatial(entries.front().document);
                    if (migrated)
                    {
                        ++entries.front().document.revision;
                        entries.front().dirty = true;
                    }
                    entries.front().dirty |= recoverTakeDrafts(entries.front().document);
                }
                return [safe, entries = std::move(entries), initialId, initialRevision, initialActivity,
                        migrated]() mutable
                {
                    if (!safe)
                        return;
                    safe->recoveries = std::move(entries);
                    if (!safe->recoveries.empty() && safe->document.id == initialId &&
                        safe->document.revision == initialRevision &&
                        safe->startupActivity == initialActivity && !safe->dirty)
                    {
                        auto latest = safe->recoveries.front();
                        safe->document = std::move(latest.document);
                        safe->savedFile = latest.savedFile;
                        safe->dirty = latest.dirty;
                        safe->autoRevision = migrated ? 0 : safe->document.revision;
                        safe->autoDocument = safe->document.id;
                        safe->message = latest.dirty ? "Recovered latest changes" : "Reopened saved design";
                        if (migrated)
                            safe->message = "Live spatial processing updated; recorded takes preserved";
                        safe->restoreDerivedState();
                    }
                    safe->notify();
                };
            });
    }
}

DesignSession::~DesignSession()
{
    invalidatePoolWork();
    stopTimer();
    liveInserts.reset();
    services.reserveTake(false);
    // Capture on the owner thread. The worker never reads the mutable document.
    auto snapshot = document;
    auto path = savedFile;
    bool changed = dirty;
    auto retain = services.retain;
    quitting = true;
    ++*lifetimeGate;
    ++*previewSerial;
    renderCancelled = true;
    if (renderWorker.joinable())
        renderWorker.join();
    auto finalWrite = [snapshot = std::move(snapshot), path, changed, retain, store = recovery]
    {
        if (!changed && path == juce::File() && snapshot.original.layers.empty())
            return;
        try
        {
            retain(snapshot, path, changed);
            store->activate(snapshot.id);
        }
        catch (const std::exception &error)
        {
            juce::Logger::writeToLog("Final Designer recovery failed: " + juce::String(error.what()));
        }
    };
    if (worker)
        worker->finish(std::move(finalWrite));
    else
        finalWrite();
}

DesignSession::Stamp DesignSession::stamp(Operation kind)
{
    auto serial = ++operations[(size_t)kind];
    if (kind == Operation::import)
        acceptedImports.insert(serial);
    return {lifetime, serial, kind};
}
bool DesignSession::accepts(Stamp token) const
{
    return token.lifetime == lifetime && !quitting &&
           (token.kind == Operation::import ? acceptedImports.contains(token.operation)
                                            : token.operation == operations[(size_t)token.kind]);
}
void DesignSession::finishOperation(Stamp token)
{
    if (token.kind == Operation::import)
    {
        acceptedImports.erase(token.operation);
        if (token.operation == stretchJob)
            stretchJob = 0;
    }
}
void DesignSession::protectStartupEdits()
{
    ++startupActivity;
}
DesignSession::DialogToken DesignSession::beginDialog()
{
    protectStartupEdits();
    return {lifetime, ++dialogSerial};
}
bool DesignSession::accepts(DialogToken token) const
{
    return token.lifetime == lifetime && token.operation == dialogSerial && !quitting;
}

bool DesignSession::enqueue(Stamp token, std::function<std::function<void()>()> task)
{
    juce::Component::SafePointer<DesignSession> safe(this);
    auto post = services.post;
    bool accepted = services.submit(
        [safe, token, task = std::move(task), post]
        {
            try
            {
                auto completion = task();
                post(
                    [safe, token, completion = std::move(completion)]
                    {
                        if (safe && safe->accepts(token))
                        {
                            safe->finishOperation(token);
                            completion();
                            safe->notify();
                        }
                    });
            }
            catch (const std::exception &error)
            {
                auto message = juce::String(error.what());
                post(
                    [safe, token, message]
                    {
                        if (!safe || !safe->accepts(token))
                            return;
                        safe->finishOperation(token);
                        safe->working = !safe->acceptedImports.empty();
                        if (token.kind == Operation::transition)
                            safe->replacing = false;
                        if (token.kind == Operation::autosave)
                        {
                            safe->autoPending = false;
                            safe->autosaveRetry = safe->services.now() + 1000;
                        }
                        if (token.kind == Operation::preview)
                            safe->stop();
                        if (token.kind == Operation::input)
                            safe->finishInputContext();
                        if (token.kind == Operation::midi)
                            safe->clearMidiContext();
                        // Source verification also uses this operation serial. A rejected
                        // relocation leaves an existing complete take and its audition intact.
                        if (token.kind == Operation::take && safe->takeBusy())
                        {
                            safe->services.reserveTake(false);
                            safe->takeState = TakeState::incomplete;
                            safe->takeReadPending = false;
                            safe->active = false;
                        }
                        safe->message = "Operation failed; current design retained. " + message;
                        safe->notify();
                    });
            }
        });
    if (!accepted)
    {
        finishOperation(token);
        if (token.kind == Operation::preview)
            stop();
        if (token.kind == Operation::input)
            finishInputContext();
        if (token.kind == Operation::midi)
            clearMidiContext();
        if (token.kind == Operation::take && takeBusy())
        {
            services.reserveTake(false);
            takeState = TakeState::incomplete;
            takeReadPending = false;
        }
        working = replacing = autoPending = false;
        message = "Background queue is busy; current design retained. Try again.";
        notify();
    }
    return accepted;
}

juce::File DesignSession::outputFolder() const
{
    if (document.outputFolder.isNotEmpty())
        return juce::File(document.outputFolder);
    return juce::File::getSpecialLocation(juce::File::userMusicDirectory).getChildFile("SoundPlus/Renders");
}
void DesignSession::addMarker(int64_t frame)
{
    if (takeBusy() || document.markers.size() >= 128)
        return;
    editMetadata("Add marker",
                 [&](auto &d)
                 {
                     d.markers.push_back({juce::Uuid().toString(),
                                          "Marker " + juce::String(d.markers.size() + 1),
                                          std::max<int64_t>(0, frame < 0 ? d.playhead : frame)});
                 });
}
int DesignSession::importCueMarkers(const std::vector<CuePoint> &cues)
{
    if (takeBusy())
        throw std::runtime_error("Finish the current take before importing markers");
    if (document.markers.size() + cues.size() > 128)
        throw std::runtime_error("A design holds at most 128 markers; remove some before importing");
    editMetadata("Import CUE markers",
                 [&](auto &d)
                 {
                     for (auto &cue : cues)
                         d.markers.push_back({juce::Uuid().toString(), cue.name,
                                              (int64_t)std::llround(cue.seconds * d.sampleRate)});
                 });
    return (int)cues.size();
}
void DesignSession::navigateMarker(int direction)
{
    int64_t target = direction < 0 ? 0 : std::max<int64_t>(0, designPreviewEnd(document) - 1);
    std::vector<int64_t> frames;
    for (auto &marker : document.markers)
        frames.push_back(marker.frame);
    for (auto &spot : document.spots) // M10: Resolve spots navigate like markers.
        if (!spot.removedInResolve)
            frames.push_back(spot.frame);
    for (auto frame : frames)
    {
        if (direction < 0 && frame < document.playhead)
            target = std::max(target, frame);
        if (direction > 0 && frame > document.playhead)
            target = std::min(target, frame);
    }
    seek(target);
}
void DesignSession::syncLive()
{
    liveIntentBase = document;
    if (!liveInserts)
        return;
    document.liveInserts = true;
    liveInserts->suspendEditors(takeBusy() || document.activeTake.isNotEmpty());
    if (liveAudio)
        // A live endpoint requests exclusive access to the hosted processors.
        // Stock-only edits can keep sounding while the replacement is prepared.
        liveAudio->liveInsertRoot(hasHostedInserts(document.activeMix()) && document.activeTake.isEmpty()
                                      ? liveInserts->rootFor(document, lifetime)
                                      : juce::File());
    liveInserts->sync(document, lifetime);
}
bool DesignSession::openLiveEditor(const juce::String &slot)
{
    if (takeBusy() || document.activeTake.isNotEmpty())
    {
        message = "Plugin state is frozen for this take; return to Live Design to edit";
        notify();
        return false;
    }
    if (!liveInserts)
        return false;
    juce::String owner;
    for (auto &candidate : document.activeMix().inserts.hosted.slots)
        if (candidate.id == slot)
            owner = "master";
    for (auto &layer : document.activeMix().layers)
        for (auto &candidate : layer.inserts.hosted.slots)
            if (candidate.id == slot)
                owner = layer.id;
    for (auto &t : document.activeMix().tracks)
        for (auto &s : t.inserts.hosted.slots)
            if (s.id == slot)
                owner = t.id;
    for (auto &t : document.activeMix().tracks)
        if (t.instrument)
            for (auto &s : t.instrument->hostedInstrument.hosted.slots)
                if (s.id == slot)
                    owner = "instrument:" + t.id;
    if (owner.isEmpty())
        return false;
    syncLive();
    liveInserts->editor(slot, liveInserts->rootFor(document, lifetime), owner);
    message = "Opening editor...";
    return true;
}
void DesignSession::receiveLive(LiveInsertSession::Capture capture)
{
    if (!liveInserts || !liveInserts->accepts(capture) || capture.incarnation != lifetime ||
        capture.document != document.id || capture.variation != document.activeVariation ||
        document.activeTake.isNotEmpty())
        return;
    if (capture.editorAction != InsertEditorAction::none)
    {
        if (!takeBusy() && onEditorAction)
            onEditorAction(capture.owner, capture.slot, capture.editorAction);
        return;
    }
    receiveHostedTouches(capture);
    if (capture.touchOnly)
        return;
    auto rack = [&](DesignDocument &d) -> HostedRack *
    {
        if (capture.owner == "master")
            return &d.activeMix().inserts.hosted;
        if (auto *c = ownerInserts(d.activeMix(), capture.owner))
            return &c->hosted;
        return nullptr;
    };
    if ((bool)capture.evidence["editorVisible"] && message == "Opening editor...")
    {
        message = "Live";
        notify();
    }
    auto *r = rack(document);
    if (!r)
        return;
    auto found =
        std::find_if(r->slots.begin(), r->slots.end(), [&](auto &s) { return s.id == capture.slot; });
    if (found == r->slots.end() || found->settings != capture.expected || found->settings == capture.settings)
        return;
    if (!capture.evidence.hasProperty("uiReceivedTicks"))
        capture.evidence.getDynamicObject()->setProperty("uiReceivedTicks",
                                                         (juce::int64)juce::Time::getHighResolutionTicks());
    if (liveAudio)
    {
        auto status = liveAudio->status();
        auto device = juce::var(new juce::DynamicObject());
        for (auto key : {"device", "sampleRate", "bufferFrames", "activeDeviceOutputChannels", "sourceSample",
                         "playGeneration", "playing"})
            device.getDynamicObject()->setProperty(key, status[key]);
        capture.evidence.getDynamicObject()->setProperty("device", device);
    }
    if (capture.native && gesture)
    {
        capture.evidence.getDynamicObject()->setProperty("deferredByGesture", true);
        deferredNativeCaptures[capture.slot] = std::move(capture);
        return;
    }
    if (takeBusy() && !takeCapturingPlugins)
    {
        deferredNativeCaptures[capture.slot] = std::move(capture);
        return;
    }
    const bool observedOnly = (bool)capture.evidence["opaqueObservation"],
               historyNative = capture.native && !observedOnly;
    const auto historyRevision = document.revision;
    bool merge =
        historyNative && liveHistoryKey == capture.gesture && liveHistoryRevision == document.revision;
    liveApplying = true;
    liveSuppressHistory = !historyNative || merge;
    liveInvalidateRedo = historyNative;
    const auto previousMutation = takeMutation;
    if (takeState == TakeState::arming && takeCapturingPlugins)
        takeMutation = true;
    edit("Plugin edit",
         [&](auto &d)
         {
             auto *target = rack(d);
             for (auto &slot : target->slots)
                 if (slot.id == capture.slot)
                     slot.settings = capture.settings;
         });
    takeMutation = previousMutation;
    liveApplying = false;
    liveSuppressHistory = liveInvalidateRedo = false;
    if (observedOnly)
    {
        if (liveHistoryRevision == historyRevision)
            liveHistoryRevision = document.revision;
    }
    else
    {
        liveHistoryKey = historyNative ? capture.gesture : juce::String();
        liveHistoryRevision = document.revision;
    }
    capture.evidence.getDynamicObject()->setProperty("uiAppliedTicks",
                                                     (juce::int64)juce::Time::getHighResolutionTicks());
    liveInserts->trace(capture.evidence);
}
void DesignSession::drainLiveCaptures()
{
    if (gesture)
        return;
    auto pending = std::move(deferredNativeCaptures);
    deferredNativeCaptures.clear();
    for (auto &[id, capture] : pending)
        receiveLive(std::move(capture));
}
void DesignSession::withLiveState(std::function<void()> continuation, std::function<void()> rejected)
{
    auto safe = juce::Component::SafePointer<DesignSession>(this);
    if (!flushLive(
            [safe, continuation, rejected]
            {
                if (safe)
                    safe->withLiveState(continuation, rejected);
            },
            false, rejected))
        continuation();
}
bool DesignSession::flushLive(std::function<void()> continuation, bool allowFailure,
                              std::function<void()> rejected)
{
    if (writerPass)
    {
        endAutomationWrite();
        if (afterWriter)
        {
            if (rejected) rejected();
            message = "Finishing automation pass";
        }
        else afterWriter = std::move(continuation);
        return true;
    }
    if (squarePass)
    {
        endSquareTouch();
        if (afterSquareTouch)
        {
            message = "Finishing Square Surround Touch";
            if (rejected)
                rejected();
            return true;
        }
        afterSquareTouch = std::move(continuation);
        return true;
    }
    if (gesture)
        endGesture();
    if (liveReady)
    {
        liveReady = false;
        return false;
    }
    if (!liveFlushing && liveCommands.empty() &&
        ((!liveInserts && !services.captureLive) || !hasHostedInserts(document.activeMix()) ||
         document.activeTake.isNotEmpty()))
        return false;
    if (liveCommands.size() >= 128)
    {
        message = "Pending command cancelled: queue is full";
        if (rejected)
            rejected();
        notify();
        return true;
    }
    liveCommands.push_back({lifetime, document.id, document.activeVariation, document.activeTake,
                            std::move(continuation), allowFailure, std::move(rejected)});
    runLiveCommands();
    return true;
}
void DesignSession::runLiveCommands()
{
    if (liveFlushing || liveCommands.empty())
        return;
    const auto &command = liveCommands.front();
    if (command.incarnation != lifetime || command.document != document.id ||
        command.variation != document.activeVariation || command.take != document.activeTake)
    {
        auto rejected = command.rejected;
        liveCommands.pop_front();
        if (rejected)
            rejected();
        message = "Pending command cancelled: design context changed";
        notify();
        runLiveCommands();
        return;
    }
    if ((!liveInserts && !services.captureLive) || !hasHostedInserts(document.activeMix()) ||
        document.activeTake.isNotEmpty())
    {
        finishLiveCommand(true);
        return;
    }
    syncLive();
    liveFlushing = true;
    message = "Capturing live insert state...";
    if (onChange)
        onChange();
    const auto edits = liveUserEdits;
    juce::Component::SafePointer<DesignSession> safe(this);
    auto captured = [safe, edits](bool success)
    {
        if (!safe)
            return;
        safe->liveFlushing = false;
        if (safe->liveUserEdits != edits)
        {
            // Keep the accepted command at the head. No hosted work remaining
            // is a successful immediate barrier, not a dropped continuation.
            safe->runLiveCommands();
            return;
        }
        safe->finishLiveCommand(success);
    };
    if (services.captureLive)
        services.captureLive(std::move(captured));
    else
        liveInserts->flush(std::move(captured));
}
void DesignSession::finishLiveCommand(bool success)
{
    if (liveCommands.empty())
        return;
    auto command = std::move(liveCommands.front());
    liveCommands.pop_front();
    const bool matches = command.incarnation == lifetime && command.document == document.id &&
                         command.variation == document.activeVariation && command.take == document.activeTake;
    if (matches && (success || command.allowFailure))
    {
        liveReady = true;
        juce::Component::SafePointer<DesignSession> safe(this);
        command.continuation();
        if (!safe)
            return;
        liveReady = false;
    }
    else
    {
        if (command.rejected)
            command.rejected();
        message = matches ? "Live insert unavailable; pending command cancelled. Last checkpoint retained."
                          : "Pending command cancelled: design context changed";
        notify();
    }
    runLiveCommands();
}
void DesignSession::notify()
{
    if (!spotProposals.empty() && proposalSource)
    {
        if (lifetime != proposalGeneration || !document.picture || !samePicture(*proposalSource, *document.picture))
            spotProposals.clear();
        else if (proposalSource->offsetSample != document.picture->offsetSample)
        {
            proposalSource = document.picture;
            for (auto &cue : spotProposals)
                cue.frame = pictureFrameToSample(*proposalSource, cue.videoFrame, (int64_t)document.sampleRate);
        }
    }
    syncLive();
    if (onChange)
        onChange();
}
void DesignSession::restoreDerivedState()
{
    restoreTakeDrafts();
    selectedIds.clear();
    if (layerById(document, document.selectedLayer))
        selectedIds.insert(document.selectedLayer);
    selectContextOutput();
}
void DesignSession::reconcileSelection(const DesignDocument *before)
{
    if (auto *c = findMidiClip(document.activeMix(), document.selectedMidiClip))
    {
        if (before && before->selectedLayer != document.selectedLayer && document.selectedLayer.isNotEmpty())
            document.selectedMidiClip.clear();
        else
        {
            document.selectedTrack = c->track;
            document.selectedLayer.clear();
            selectedIds.clear();
            return;
        }
    }
    else
        document.selectedMidiClip.clear();
    if (document.activeMix().trackSchema && document.selectedTrack != "master" &&
        !findTrack(document.activeMix(), document.selectedTrack))
        document.selectedTrack.clear();
    if (before && (before->selectedLayer != document.selectedLayer ||
                   before->activeVariation != document.activeVariation))
        selectedIds.clear();
    std::erase_if(selectedIds, [&](const auto &id) { return !layerById(document, id); });
    if (auto *clip = layerById(document, document.selectedLayer))
    {
        selectedIds.insert(document.selectedLayer);
        if (document.activeMix().trackSchema)
            document.selectedTrack = clip->trackId;
    }
    else
        document.selectedLayer = selectedIds.empty() ? juce::String() : *selectedIds.begin();
}
void DesignSession::stampLiveIntents(int64_t ticks)
{
    std::map<juce::String, const HostedSlot *> previous;
    if (liveIntentBase && liveIntentBase->id == document.id &&
        liveIntentBase->activeVariation == document.activeVariation)
    {
        auto add = [&](const HostedRack &rack)
        {
            for (auto &slot : rack.slots)
                previous[slot.id] = &slot;
        };
        add(liveIntentBase->activeMix().inserts.hosted);
        for (auto &t : liveIntentBase->activeMix().tracks)
        {
            add(t.inserts.hosted);
            if (t.instrument)
                add(t.instrument->hostedInstrument.hosted);
        }
        for (auto &layer : liveIntentBase->activeMix().layers)
            add(layer.inserts.hosted);
    }
    auto stamp = [&](HostedRack &rack)
    {
        for (auto &slot : rack.slots)
        {
            auto at = previous.find(slot.id);
            if (at != previous.end() && at->second->settings == slot.settings)
                continue;
            auto before = at == previous.end() ? juce::var() : juce::JSON::parse(at->second->settings);
            auto after = juce::JSON::parse(slot.settings);
            if (before["stateHash"] != after["stateHash"] || before["program"] != after["program"])
                slot.runtimeRestoreOrigin = ticks;
            std::map<int, juce::var> oldParameters;
            if (auto *old = before["parameters"].getArray())
                for (auto &p : *old)
                    oldParameters[(int)p["index"]] = p;
            if (auto *parameters = after["parameters"].getArray())
                for (auto &parameter : *parameters)
                {
                    const int index = (int)parameter["index"];
                    const auto old = oldParameters.find(index);
                    if (old == oldParameters.end() || old->second["value"] != parameter["value"] ||
                        old->second["stableId"] != parameter["stableId"])
                        slot.runtimeParameterOrigins[index] = ticks;
                }
        }
    };
    stamp(document.activeMix().inserts.hosted);
    for (auto &t : document.activeMix().tracks)
    {
        stamp(t.inserts.hosted);
        if (t.instrument)
            stamp(t.instrument->hostedInstrument.hosted);
    }
    for (auto &layer : document.activeMix().layers)
        stamp(layer.inserts.hosted);
}
void DesignSession::changed(ChangeImpact impact)
{
    if (!liveApplying)
    {
        ++liveUserEdits;
        document.liveControlTicks = juce::Time::getHighResolutionTicks();
        stampLiveIntents(document.liveControlTicks);
    }
    if ((active || previewWaiting) && auditionContext.isNotEmpty() &&
        auditionContext != designPlaybackContext(document))
        stop(); // Undo/context restoration must not label A's audio as another take or Live Design.
    dirty = true;
    lastEdit = services.now();
    selectContextOutput();
    if (impact == ChangeImpact::audio && document.activeTake.isEmpty() && active && previewDue <= 0)
        previewDue = std::max(lastEdit, lastAudioUpdate + 25);
    notify();
}
void DesignSession::edit(const juce::String &label, const std::function<void(DesignDocument &)> &edit,
                         ChangeImpact impact)
{
    if (midiBusy() && !midiMutation && impact != ChangeImpact::metadata)
    {
        message = "Stop MIDI recording before editing";
        notify();
        return;
    }
    if (inputBusy() && !inputMutation && !liveApplying && impact != ChangeImpact::metadata)
    {
        message = "Stop input recording before editing the design";
        notify();
        return;
    }
    if (takeBusy() && !takeMutation)
    {
        if (takeState != TakeState::recording)
            return;
        if (label != "Macro" && label != "Macro bypass" && label != "Reset macro" &&
            label != "Blend position" && label != "Blend bypass" && label != "Spatial motion" &&
            label != "Pad level" && label != "Pad mute" && label != "Pad solo")
        {
            message = "Stop recording before editing the frozen design";
            notify();
            return;
        }
        auto controls = document;
        controls.activeMix() = takeDisplay;
        edit(controls);
        takeDisplay = controls.activeMix();
        // Capture controls do not modify the editable recipe or UI undo history.
        services.parameters(controls, expectedGeneration, services.now());
        notify();
        return;
    }
    if (document.activeTake.isNotEmpty() && !takeMutation && impact != ChangeImpact::metadata)
    {
        message = "Choose Live Design before editing";
        notify();
        return;
    }
    if (replacing)
        return;
    protectStartupEdits();
    auto before = document;
    auto beforeSelection = selectedIds;
    try
    {
        edit(document);
        if (before.id == document.id && before.activeVariation == document.activeVariation)
            followAutomationClips(before.activeMix(), document.activeMix());
        auto normalise = [](DesignMix &m)
        {
            normaliseInsertChain(m.inserts);
            for (auto &l : m.layers)
            {
                if (l.splitHistory && !usesSplitHistory(l))
                    l.splitHistory.reset();
                normaliseInsertChain(l.inserts);
            }
            for (auto &t : m.tracks)
            {
                normaliseInsertChain(t.inserts);
                if (t.instrument)
                    normaliseInsertChain(t.instrument->hostedInstrument);
            }
        };
        normalise(document.original);
        for (auto &v : document.variations)
            normalise(v.mix);
        if (before.activeVariation != document.activeVariation || before.activeTake != document.activeTake)
            invalidatePoolWork();
        syncPoolSelection(document.activeMix());
        if (before.id == document.id && before.activeVariation == document.activeVariation)
            unlinkManuallyEditedTargets(before.activeMix(), document.activeMix());
        reconcileSelection(&before);
        bool unchangedTakes = sameTakes(before, document);
        auto validation = document;
        // Keep current take identities available to metadata validation even
        // when immutable recipe/event content was already proved unchanged.
        validateDesign(validation, !unchangedTakes);
        if (unchangedTakes)
        {
            validation.takes.clear();
            validation.activeTake.clear();
        }
        auto comparison = before;
        if (unchangedTakes)
        {
            comparison.takes.clear();
            comparison.activeTake.clear();
        }
        if (unchangedTakes && juce::JSON::toString(designToJson(comparison), true) ==
                                  juce::JSON::toString(designToJson(validation), true))
            return;
        document.revision = before.revision + 1;
    }
    catch (const std::exception &error)
    {
        document = std::move(before);
        selectedIds = std::move(beforeSelection);
        message = error.what();
        notify();
        return;
    }
    if (ownsPlayback() && pooledSourcesDiffer(before.activeMix(), document.activeMix()))
        stop();
    if (!gesture)
    {
        if (!liveApplying || !liveSuppressHistory)
        {
            undoHistory.push_back({std::move(before), std::move(beforeSelection), label});
            if (undoHistory.size() > 100)
                undoHistory.erase(undoHistory.begin());
        }
        if (!liveApplying || liveInvalidateRedo)
            redoHistory.clear();
    }
    changed(impact);
}
void DesignSession::beginGesture()
{
    if (takeBusy())
    {
        takeGestureStart = mixControls(takeDisplay);
        return;
    }
    protectStartupEdits();
    if (!gesture && !replacing)
        gesture = History{document, selectedIds, "Canvas edit"};
}
void DesignSession::endGesture()
{
    if (takeBusy())
    {
        takeGestureStart.reset();
        return;
    }
    if (!gesture)
        return;
    bool committed = document.revision != gesture->document.revision;
    if (committed)
    {
        undoHistory.push_back(std::move(*gesture));
        if (undoHistory.size() > 100)
            undoHistory.erase(undoHistory.begin());
        redoHistory.clear();
    }
    gesture.reset();
    drainLiveCaptures();
    if (committed)
        notify();
}
void DesignSession::cancelGesture()
{
    if (takeBusy())
    {
        if (takeGestureStart)
        {
            applyMixControls(takeDisplay, *takeGestureStart);
            auto d = document;
            d.activeMix() = takeDisplay;
            services.parameters(d, expectedGeneration, services.now());
            takeGestureStart.reset();
            notify();
        }
        return;
    }
    if (!gesture)
        return;
    if (document.revision == gesture->document.revision)
    {
        document.selectedLayer = gesture->document.selectedLayer;
        selectedIds = gesture->selection;
        gesture.reset();
        drainLiveCaptures();
        notify();
        return;
    }
    auto revision = document.revision + 1;
    document = std::move(gesture->document);
    document.revision = revision;
    selectedIds = std::move(gesture->selection);
    gesture.reset();
    drainLiveCaptures();
    changed();
}
void DesignSession::undo()
{
    invalidatePoolWork();
    if (takeBusy() || inputBusy() || midiBusy())
    {
        message = "Stop recording before Undo";
        notify();
        return;
    }
    if (replacing)
        return;
    endGesture();
    if (undoHistory.empty())
        return;
    if (ownsPlayback() && pooledSourcesDiffer(document.activeMix(), undoHistory.back().document.activeMix()))
        stop();
    auto revision = document.revision + 1;
    redoHistory.push_back({document, selectedIds, undoHistory.back().label});
    document = std::move(undoHistory.back().document);
    selectedIds = std::move(undoHistory.back().selection);
    undoHistory.pop_back();
    reconcileSelection();
    document.revision = revision;
    if (auto *t = selectedTake(document))
    {
        takeDisplay = takeDisplayMix(*t);
        takeState = t->complete ? TakeState::ready : TakeState::incomplete;
    }
    else
        takeState = TakeState::idle;
    selectContextOutput();
    changed();
}
void DesignSession::redo()
{
    invalidatePoolWork();
    if (takeBusy() || inputBusy() || midiBusy())
        return;
    if (replacing)
        return;
    endGesture();
    if (redoHistory.empty())
        return;
    if (ownsPlayback() && pooledSourcesDiffer(document.activeMix(), redoHistory.back().document.activeMix()))
        stop();
    auto revision = document.revision + 1;
    undoHistory.push_back({document, selectedIds, redoHistory.back().label});
    document = std::move(redoHistory.back().document);
    selectedIds = std::move(redoHistory.back().selection);
    redoHistory.pop_back();
    reconcileSelection();
    document.revision = revision;
    if (auto *t = selectedTake(document))
    {
        takeDisplay = takeDisplayMix(*t);
        takeState = t->complete ? TakeState::ready : TakeState::incomplete;
    }
    else
        takeState = TakeState::idle;
    selectContextOutput();
    changed();
}
DesignLayer *DesignSession::selectedLayer()
{
    return layerById(document, document.selectedLayer);
}

void DesignSession::transition(const juce::File &file, bool recover, std::function<void()> close)
{
    auto liveSafe = juce::Component::SafePointer<DesignSession>(this);
    if (flushLive(
            [liveSafe, file, recover, close]
            {
                if (liveSafe)
                    liveSafe->transition(file, recover, close);
            },
            (bool)close))
        return;
    if (takeBusy() || inputBusy() || midiBusy())
    {
        message = "Stop or cancel the take before closing or changing designs";
        notify();
        return;
    }
    if (rendering)
    {
        message = "Cancel or finish rendering before changing designs";
        notify();
        return;
    }
    endGesture();
    stop();
    invalidatePoolWork();
    ++lifetime;
    acceptedImports.clear();
    stretchJob = 0;
    *lifetimeGate = lifetime;
    ++dialogSerial;
    replacing = working = true;
    autoPending = false;
    auto token = stamp(Operation::transition);
    auto snapshot = document;
    auto path = savedFile;
    bool changed = dirty;
    message = juce::String::fromUTF8("Retaining current design…");
    notify();
    juce::Component::SafePointer<DesignSession> safe(this);
    auto next = DesignDocument();
    next.original.layout = channelLayout("stereo-v1");
    next.renderSettings.layout = "same";
    enqueue(token,
            [safe, snapshot, path, changed, file, recover, close, next, retain = services.retain,
             resolve = services.resolve, store = recovery, gate = lifetimeGate, epoch = lifetime]() mutable
            {
                if (changed || path != juce::File())
                    retain(snapshot, path, changed);
                DesignRecovery replacement;
                bool historicalRecall = false;
                if (file != juce::File())
                {
                    if (recover)
                        replacement = store->read(file);
                    else
                    {
                        if (file.isDirectory())
                        {
                            replacement.document = openPackage(file);
                            replacement.document.id = juce::Uuid().toString();
                            replacement.dirty = true;
                        }
                        else
                        {
                            replacement.document = loadDesign(file);
                            replacement.savedFile = file;
                            replacement.dirty = false;
                        }
                    }
                    resolve(replacement.document);
                    if (upgradeLiveSpatial(replacement.document))
                    {
                        ++replacement.document.revision;
                        replacement.dirty = true;
                    }
                    replacement.dirty |= recoverTakeDrafts(replacement.document);
                }
                else
                {
                    replacement.document = std::move(next);
                    replacement.dirty = false;
                }
                if (gate->load() == epoch)
                {
                    if (close)
                        store->activate(snapshot.id);
                    else
                    {
                        if (file != juce::File())
                        {
                            auto recalledRevision = replacement.document.revision;
                            replacement = store->prepareRecall(std::move(replacement));
                            historicalRecall = replacement.document.revision != recalledRevision;
                        }
                        retain(replacement.document, replacement.savedFile, replacement.dirty);
                        store->activate(replacement.document.id);
                    }
                }
                auto entries = store->entries();
                return [safe, replacement = std::move(replacement), close, historicalRecall,
                        entries = std::move(entries)]() mutable
                {
                    if (!safe)
                        return;
                    safe->working = safe->replacing = false;
                    safe->recoveries = std::move(entries);
                    if (close)
                    {
                        close();
                        return;
                    }
                    safe->document = std::move(replacement.document);
                    safe->savedFile = replacement.savedFile;
                    safe->dirty = replacement.dirty;
                    safe->autoDocument = safe->document.id;
                    safe->autosaveRetry = 0;
                    safe->autoRevision = safe->dirty ? 0 : safe->document.revision;
                    safe->undoHistory.clear();
                    safe->redoHistory.clear();
                    safe->gesture.reset();
                    safe->publishedStructure.clear();
                    safe->restoreDerivedState();
                    safe->message = historicalRecall
                                        ? "Opened historical recipe; newer work retained in recovery"
                                    : safe->dirty ? "Recovered latest changes"
                                                  : "Design ready";
                };
            });
}
void DesignSession::newDesign()
{
    transition({}, false);
}
void DesignSession::open(const juce::File &file)
{
    transition(file, false);
}
void DesignSession::closeWhenSafe(std::function<void()> close)
{
    if (midiBusy())
    {
        midiClose = std::move(close);
        stopMidiRecording();
        message = "Finalizing MIDI before closing";
        notify();
        return;
    }
    if (inputBusy())
    {
        inputClose = std::move(close);
        stopInputRecording();
        return;
    }
    cancelRender();
    rendering = false;
    transition({}, false, std::move(close));
}
void DesignSession::recoverAutosave(const juce::File &file)
{
    if (file != juce::File())
        transition(file, true);
    else if (!recoveries.empty())
        transition(recoveries.front().snapshot, true);
    else
    {
        message = "No retained designs available";
        refreshRecoveries();
    }
}
void DesignSession::refreshRecoveries()
{
    auto token = stamp(Operation::recoveryList);
    juce::Component::SafePointer<DesignSession> safe(this);
    enqueue(token,
            [safe, store = recovery]
            {
                auto entries = store->entries();
                return [safe, entries = std::move(entries)]() mutable
                {
                    if (safe)
                        safe->recoveries = std::move(entries);
                };
            });
}
void DesignSession::save(const juce::File &file)
{
    if (flushLive(
            [safe = juce::Component::SafePointer<DesignSession>(this), file]
            {
                if (safe)
                    safe->save(file);
            }))
        return;
    if (replacing)
        return;
    auto token = stamp(Operation::save);
    auto snapshot = document;
    working = true;
    message = juce::String::fromUTF8("Saving design…");
    notify();
    juce::Component::SafePointer<DesignSession> safe(this);
    enqueue(token,
            [safe, file, snapshot, write = services.write, retain = services.retain, store = recovery,
             gate = lifetimeGate, epoch = lifetime]
            {
                write(file, snapshot);
                retain(snapshot, file, false);
                if (gate->load() == epoch)
                    store->activate(snapshot.id);
                auto entries = store->entries();
                return [safe, file, snapshot, entries = std::move(entries)]() mutable
                {
                    if (!safe)
                        return;
                    safe->savedFile = file;
                    safe->working = false;
                    if (safe->document.revision == snapshot.revision)
                        safe->dirty = false;
                    safe->autoDocument = snapshot.id;
                    safe->autoRevision = snapshot.revision;
                    safe->recoveries = std::move(entries);
                    safe->message = "Saved " + file.getFileName();
                };
            });
}

void DesignSession::add(const Asset &source, int64_t first, int64_t last, bool external, int pair,
                        int64_t placement, bool tracksForNewDesign, int blendSlot)
{
    edit("Add layer",
         [&](auto &d)
         {
             if (tracksForNewDesign && d.revision == 1 && savedFile == juce::File() &&
                 d.activeMix().layers.empty() && !d.activeMix().layout.id.isEmpty())
                 enableTrackSchema(d.activeMix());
             if (!d.activeMix().layout.id.isEmpty() && d.activeMix().layers.empty() && source.channels > 2 &&
                 source.channels <= 16)
             {
                 auto detected =
                     source.layoutOverride.id.isNotEmpty() ? source.layoutOverride : source.detectedChannels;
                 setMixLayout(d.activeMix(), detected.id.isEmpty() || detected.id.startsWith("unknown-")
                                                 ? discreteLayout(source.channels)
                                                 : detected);
                 d.renderSettings.layout = "same";
             }
             auto layer = makeDesignLayer(source, first, last, external);
             if (pair == -2 && d.activeMix().layout.id.isEmpty())
                 throw std::runtime_error("Choose a Design layout before adding a complete multichannel bed; "
                                          "legacy designs retain stereo-pair semantics");
             layer.region.auditionPair = pair == -2 || pair == -3 ? 0 : pair;
             if (!d.activeMix().layout.id.isEmpty())
                 initialiseRouting(layer, d.activeMix().layout, pair >= 0);
             layer.placement = std::max<int64_t>(0, placement < 0 ? d.playhead : placement);
             attachClip(d, layer);
             d.selectedLayer = layer.id;
             d.activeMix().layers.push_back(std::move(layer));
             if (blendSlot >= 0)
                 assignBlendLayer(d.activeMix(), blendSlot, d.selectedLayer, d.performPad);
         });
}
void DesignSession::chooseImpulse(const juce::String &owner, const juce::String &id, const juce::File &file,
                                  const juce::String &mapping, bool relink)
{
    if (replacing || takeBusy() || document.activeTake.isNotEmpty())
        return;
    auto *chain = owner.isEmpty() ? &document.activeMix().inserts : ownerInserts(document.activeMix(), owner);
    if (!chain)
        return;
    auto at = std::find_if(chain->stock.begin(), chain->stock.end(),
                           [&](auto &e) { return e.id == id && e.type == "convolution-reverb"; });
    if (at == chain->stock.end())
        return;
    auto bus = designLayout(document);
    if (auto *track = findTrack(document.activeMix(), owner))
        bus = track->layout;
    else
        for (auto &layer : document.activeMix().layers)
            if (layer.id == owner && !document.activeMix().layout.id.isEmpty())
                bus = layer.routing.interpretation;
    const auto original = at->impulse;
    if (relink && !original)
        return;
    protectStartupEdits();
    auto token = stamp(Operation::import);
    auto variation = document.activeVariation, key = variation + ":" + owner + ":" + id;
    auto request = ++impulseRequests[key];
    working = true;
    juce::Component::SafePointer<DesignSession> safe(this);
    enqueue(token,
            [safe, original, file, bus, mapping, relink, owner, id, variation, key, request]
            {
                auto ir = relink ? relinkImpulse(*original, file, bus) : inspectImpulse(file, bus, mapping);
                return [safe, ir = std::move(ir), owner, id, variation, key, request]
                {
                    if (!safe)
                        return;
                    safe->working = !safe->acceptedImports.empty();
                    if (safe->document.activeVariation != variation ||
                        safe->impulseRequests[key] != request || safe->document.activeTake.isNotEmpty())
                        return;
                    safe->edit("Choose impulse response",
                               [&](auto &d)
                               {
                                   auto *c = owner.isEmpty() ? &d.activeMix().inserts
                                                             : ownerInserts(d.activeMix(), owner);
                                   if (c)
                                       for (auto &e : c->stock)
                                           if (e.id == id && e.type == "convolution-reverb")
                                               e.impulse = ir;
                               });
                };
            });
}
void DesignSession::addExternal(const juce::File &file, int64_t placement)
{
    addExternals({file.getFullPathName()}, placement < 0 ? document.playhead : placement);
}
void DesignSession::addExternals(const juce::StringArray &files, int64_t placement)
{
    if (replacing || files.isEmpty())
        return;
    protectStartupEdits();
    auto token = stamp(Operation::import);
    const auto targetTrack = document.selectedTrack;
    working = true;
    juce::Component::SafePointer<DesignSession> safe(this);
    enqueue(token,
            [safe, files, placement, targetTrack]
            {
                std::vector<Asset> sources;
                for (auto &file : files)
                    sources.push_back(inspectDesignSource(juce::File(file)));
                return [safe, sources = std::move(sources), placement, targetTrack]
                {
                    if (!safe)
                        return;
                    safe->working = !safe->acceptedImports.empty();
                    safe->edit(
                        "Drop sources",
                        [&](auto &d)
                        {
                            for (auto &source : sources)
                            {
                                if (!d.activeMix().layout.id.isEmpty() && d.activeMix().layers.empty() &&
                                    source.channels > 2 && source.channels <= 16)
                                {
                                    auto detected = source.layoutOverride.id.isNotEmpty()
                                                        ? source.layoutOverride
                                                        : source.detectedChannels;
                                    setMixLayout(d.activeMix(),
                                                 detected.id.isEmpty() || detected.id.startsWith("unknown-")
                                                     ? discreteLayout(source.channels)
                                                     : detected);
                                    d.renderSettings.layout = "same";
                                }
                                auto layer = makeDesignLayer(source, 0, source.samples, true);
                                if (!d.activeMix().layout.id.isEmpty())
                                    initialiseRouting(layer, d.activeMix().layout);
                                layer.placement = placement;
                                attachClip(d, layer, targetTrack);
                                d.selectedLayer = layer.id;
                                d.activeMix().layers.push_back(std::move(layer));
                            }
                        });
                };
            });
}
namespace
{
// Settles a design-tool placement exactly once. If the queued completion is dropped (the design was
// closed or replaced while inspecting), the last owner reports the cancellation through `post`.
struct ToolPlacementOutcome
{
    std::function<void(bool, const juce::String &)> done;
    std::function<void(std::function<void()>)> post;
    bool settled = false;
    void settle(bool ok, const juce::String &detail)
    {
        if (settled)
            return;
        settled = true;
        if (auto d = std::move(done))
            d(ok, detail);
    }
    ~ToolPlacementOutcome()
    {
        if (settled || !done)
            return;
        if (post)
            post([d = std::move(done)] { d(false, "Design changed before the render was placed"); });
    }
};
bool sameToolSource(const DesignLayer &a, const DesignLayer &b)
{
    return a.trackId == b.trackId && a.placement == b.placement && a.source.path == b.source.path &&
           a.source.size == b.source.size && a.source.modified == b.source.modified &&
           a.source.inode == b.source.inode && a.region.startSample == b.region.startSample &&
           a.region.endSample == b.region.endSample && a.reverse == b.reverse;
}
} // namespace
juce::String DesignSession::toolPlacementProblem(const ToolPlacement &target) const
{
    if (replacing || quitting)
        return "Design is changing";
    if (document.id != target.document || document.activeVariation != target.variation ||
        document.activeTake != target.take)
        return "Design, variation or take changed while rendering";
    const auto &mix = document.activeMix();
    if (target.track.isNotEmpty() && mix.trackSchema)
    {
        const auto *track = findTrack(mix, target.track);
        if (!track || track->kind != TrackKind::audio)
            return "The source track was removed";
    }
    const auto *clip = findClip(mix, target.clip);
    if (!clip)
        return "The source clip was removed";
    if (!sameToolSource(*clip, target.source))
        return "The source clip was moved, trimmed or relinked while rendering";
    return {};
}
void DesignSession::placeToolRender(const juce::File &file, const ToolPlacement &target,
                                    std::function<void(bool, const juce::String &)> done)
{
    auto outcome = std::make_shared<ToolPlacementOutcome>();
    outcome->done = std::move(done);
    outcome->post = services.post;
    if (auto problem = toolPlacementProblem(target); problem.isNotEmpty())
        return outcome->settle(false, problem);
    protectStartupEdits();
    auto token = stamp(Operation::import);
    working = true;
    juce::Component::SafePointer<DesignSession> safe(this);
    auto pending = outcome;
    const bool accepted = enqueue(
        token,
        [safe, file, target, pending]() mutable -> std::function<void()>
        {
            // Only the completion owns the outcome from here, so a dropped completion reports once.
            auto owner = std::move(pending);
            Asset asset;
            juce::String error;
            try
            {
                asset = inspectDesignSource(file);
            }
            catch (const std::exception &e)
            {
                error = "Rendered file could not be inspected: " + juce::String(e.what());
            }
            return [safe, owner, asset, error, target]
            {
                if (!safe)
                    return;
                safe->working = !safe->acceptedImports.empty();
                if (error.isNotEmpty())
                    return owner->settle(false, error);
                if (auto problem = safe->toolPlacementProblem(target); problem.isNotEmpty())
                    return owner->settle(false, problem);
                const auto revision = safe->document.revision;
                juce::String added;
                safe->edit(target.label,
                           [&](auto &d)
                           {
                               auto &mix = d.activeMix();
                               auto layer = makeDesignLayer(asset, 0, asset.samples, true);
                               if (!mix.layout.id.isEmpty())
                                   initialiseRouting(layer, mix.layout);
                               layer.placement = std::max<int64_t>(0, target.placement);
                               attachClip(d, layer, target.track);
                               added = layer.id;
                               for (auto &l : mix.layers)
                                   if (l.id == target.clip)
                                       l.mute = true;
                               d.selectedLayer = layer.id;
                               mix.layers.push_back(std::move(layer));
                           });
                const auto *clip = findClip(safe->document.activeMix(), added);
                const auto *source = findClip(safe->document.activeMix(), target.clip);
                if (safe->document.revision == revision || !clip || !source || !source->mute)
                    return owner->settle(false, safe->message.isNotEmpty() ? safe->message
                                                                           : juce::String("The design refused the edit"));
                owner->settle(true, added);
            };
        });
    if (!accepted)
        outcome->settle(false, "Background queue is busy; nothing was changed");
}
void DesignSession::stretchClip(const DesignLayer &original, int64_t timelineFrames)
{
    const auto designRate = document.sampleRate;
    const auto duration = layerDuration(original, designRate);
    if (duration <= 0 || timelineFrames == duration)
        return;
    const double factor = (double)timelineFrames / duration;
    const auto ratio = stretchRatioForFrames(original, designRate, timelineFrames);
    ToolPlacement target{
        "Time stretch", document.id, document.activeVariation, document.activeTake, original.trackId,
        original.id,    original,    original.placement};
    auto problem = toolPlacementProblem(target);
    if (problem.isEmpty() && (original.pool || original.locked || document.activeTake.isNotEmpty() ||
                              midiBusy() || takeBusy() || inputBusy()))
        problem = "Stretch requires an unlocked audio clip outside recording, takes and source pools";
    if (stretchJob)
        problem = "Wait for the current stretch to finish";
    if (timelineFrames < stretchFramesForRatio(original, designRate, .25) ||
        timelineFrames > stretchFramesForRatio(original, designRate, 4.))
        problem = "Stretch must fit the timeline and stay between 25% and 400%";
    if (problem.isNotEmpty())
    {
        message = problem;
        notify();
        return;
    }

    // Only a successful edit adopts the render. A cancelled job, stale completion
    // or rejected edit releases both the generated WAV and its provenance.
    struct PendingStretch
    {
        juce::File file;
        bool adopted = false;
        ~PendingStretch()
        {
            if (!adopted && file != juce::File())
                discardToolResult(file);
        }
    };
    auto folder = outputFolder().getChildFile("Design Tools");
    protectStartupEdits();
    working = true;
    message = "Stretching " + original.name + " to " + juce::String(timelineFrames / designRate, 3) + " s";
    juce::Component::SafePointer<DesignSession> safe(this);
    auto token = stamp(Operation::import);
    stretchJob = token.operation;
    stretchFrames = timelineFrames;
    stretchClipId = original.id;
    enqueue(
        token,
        [safe, target, designRate, factor, ratio, folder]
        {
            const auto &l = target.source;
            // A second edit refers to the clean input. Map trims and splits back to
            // its sample coordinates instead of passing processed audio through the FFT again.
            SourcePoolEntry origin;
            if (l.stretchOrigin)
            {
                origin = *l.stretchOrigin;
                const auto [first, last] = stretchInputRange(l);
                origin.region.startSample = first;
                origin.region.endSample = last;
                verifyPoolEntry(origin);
            }
            else
                origin = inspectPoolEntry(l.source, l.region.startSample, l.region.endSample, l.external);
            ToolInput input{"source",
                            l.id,
                            l.trackId,
                            l.name,
                            origin.source,
                            origin.region.startSample,
                            origin.region.endSample,
                            l.placement};
            const std::map<juce::String, double> params{{"factor", ratio}};
            auto estimate = estimateTool("time-stretch", params, input.last - input.first,
                                         input.asset.channels, input.asset.sampleRate);
            ToolMemoryReservation memory(estimate.bytes);
            if (!memory.ok())
                throw std::runtime_error(
                    "Not enough memory for this stretch. Shorten the clip or try again later.");
            double rate = 0;
            auto buffer = readToolInput(input, rate);
            auto result =
                std::abs(ratio - 1.) < 1e-10 ? std::move(buffer) : tools::timeStretch(buffer, rate, ratio);
            auto output = std::make_shared<PendingStretch>();
            auto leaf =
                input.asset.name.substring(0, 80) + "-" + juce::Uuid().toString().substring(0, 10) + ".wav";
            output->file = writeToolResult(result, rate, 1, folder, leaf, "time-stretch", params,
                                           {toolInputIdentity(input, rate)});
            FileStamp current;
            if (!fileStamp(juce::File(l.source.path), current) || current.size != l.source.size ||
                current.modified != l.source.modified || current.inode != l.source.inode)
                throw std::runtime_error("Source changed while stretching. The clip was left unchanged.");
            auto asset = inspectDesignSource(output->file);
            if (asset.channels != l.source.channels || asset.samples != result.getNumSamples())
                throw std::runtime_error("Could not verify stretched audio");
            asset.layoutOverride = l.source.layoutOverride;
            asset.detectedChannels = l.source.detectedChannels;
            asset.layoutConfidence = l.source.layoutConfidence;
            auto clean = std::make_shared<const SourcePoolEntry>(std::move(origin));
            return [safe, target, asset, output, designRate, factor, clean]
            {
                safe->working = !safe->acceptedImports.empty();
                if (auto issue = safe->toolPlacementProblem(target); issue.isNotEmpty())
                {
                    safe->message = issue;
                    return;
                }
                const auto *current = findClip(safe->document.activeMix(), target.clip);
                if (safe->gesture || safe->document.sampleRate != designRate ||
                    current->rate != target.source.rate || current->locked || current->pool ||
                    current->source.id != target.source.source.id ||
                    current->source.revision != target.source.source.revision ||
                    current->source.layoutOverride.id != target.source.source.layoutOverride.id ||
                    safe->midiBusy() || safe->takeBusy() || safe->inputBusy())
                {
                    safe->message = "Stretch cancelled because the clip or recording state changed";
                    return;
                }
                safe->edit(target.label,
                           [&](auto &d)
                           {
                               auto &clip = *findClip(d.activeMix(), target.clip);
                               const auto offset = clip.sync - clip.region.startSample;
                               auto rendered = makeDesignLayer(asset, 0, asset.samples, true);
                               clip.stretchOrigin = clean;
                               rendered.region.auditionPair = clip.region.auditionPair;
                               clip.source = rendered.source;
                               clip.region = rendered.region;
                               clip.external = true;
                               clip.splitHistory.reset();
                               clip.sync =
                                   std::clamp<int64_t>(std::llround(offset * factor), 0, asset.samples - 1);
                               clip.fadeIn = std::llround(clip.fadeIn * factor);
                               clip.fadeOut = std::llround(clip.fadeOut * factor);
                           });
                const auto *placed = findClip(safe->document.activeMix(), target.clip);
                if (placed && placed->source.id == asset.id)
                {
                    output->adopted = true;
                    safe->message = "Stretched " + placed->name + " to " +
                                    juce::String(layerDuration(*placed, designRate) / designRate, 3) + " s";
                }
            };
        });
    notify();
}
void DesignSession::replaceSource(const juce::String &id, const juce::File &file)
{
    for (auto &l : document.activeMix().layers)
        if (l.id == id && l.pool)
        {
            relinkPoolEntry(id, l.pool->selected, file);
            return;
        }
    protectStartupEdits();
    auto token = stamp(Operation::relink);
    juce::Component::SafePointer<DesignSession> safe(this);
    enqueue(token,
            [safe, file, id]
            {
                auto source = inspectDesignSource(file);
                return [safe, source, id]
                {
                    if (!safe)
                        return;
                    safe->edit("Relink source",
                               [&](auto &d)
                               {
                                   if (auto *layer = layerById(d, id))
                                   {
                                       layer->stretchOrigin.reset();
                                       layer->source = source;
                                       layer->external = true;
                                       layer->region.startSample = std::clamp<int64_t>(
                                           layer->region.startSample, 0, source.samples - 1);
                                       layer->region.endSample =
                                           std::clamp<int64_t>(layer->region.endSample,
                                                               layer->region.startSample + 1, source.samples);
                                       layer->sync = std::clamp(layer->sync, layer->region.startSample,
                                                                layer->region.endSample - 1);
                                       layer->region.size = source.size;
                                       layer->region.modified = source.modified;
                                       layer->region.inode = source.inode;
                                       layer->region.revision = source.revision;
                                       if (layer->region.auditionPair * 2 >= source.channels)
                                           layer->region.auditionPair = 0;
                                   }
                               });
                };
            });
}
void DesignSession::selectLayer(const juce::String &id, bool additive)
{
    protectStartupEdits();
    document.selectedMidiClip.clear();
    if (id.isEmpty())
    {
        selectedIds.clear();
        document.selectedLayer.clear();
        notify();
        return;
    }
    if (!layerById(document, id))
        return;
    if (!additive)
        selectedIds.clear();
    if (additive && selectedIds.contains(id))
        selectedIds.erase(id);
    else
        selectedIds.insert(id);
    if (selectedIds.contains(id))
        document.selectedLayer = id;
    else if (!selectedIds.contains(document.selectedLayer))
        document.selectedLayer = selectedIds.empty() ? juce::String() : *selectedIds.begin();
    if (auto *clip = selectedLayer(); clip && document.activeMix().trackSchema)
        document.selectedTrack = clip->trackId;
    notify();
}
void DesignSession::selectMidiClip(const juce::String &id)
{
    protectStartupEdits();
    if (auto *c = findMidiClip(document.activeMix(), id))
    {
        document.selectedMidiClip = id;
        document.selectedLayer.clear();
        selectedIds.clear();
        document.selectedTrack = c->track;
        notify();
    }
}
void DesignSession::assignSampler(const juce::String &track, const juce::File &file, bool alternate,
                                  int64_t first, int64_t last, std::optional<Asset> catalogSource)
{
    if (replacing || inputBusy() || takeBusy() || midiBusy())
        return;
    auto *t = findTrack(document.activeMix(), track);
    if (!t || t->kind != TrackKind::midiInstrument)
        return;
    protectStartupEdits();
    auto token = stamp(Operation::midiSource);
    auto bus = t->layout;
    auto variation = document.activeVariation;
    working = true;
    juce::Component::SafePointer<DesignSession> safe(this);
    enqueue(token,
            [safe, track, file, bus, alternate, first, last, variation, catalogSource]
            {
                auto asset = inspectDesignSource(file);
                if (catalogSource)
                {
                    auto &source = *catalogSource;
                    if (!source.deliverable() || source.size != asset.size ||
                        source.modified != asset.modified || source.inode != asset.inode ||
                        source.samples != asset.samples || source.sampleRate != asset.sampleRate)
                        throw std::runtime_error("Library source changed before sampler assignment");
                    asset = source;
                }
                const bool external = !catalogSource || catalogSource->rootId.isEmpty();
                auto entry = inspectPoolEntry(asset, first, last > first ? last : asset.samples, external);
                auto layer = makeDesignLayer(asset, first, last > first ? last : asset.samples, external);
                initialiseRouting(layer, bus);
                reviewPoolEntry(entry, layer.routing, bus);
                return [safe, track, entry, bus, alternate, variation]
                {
                    if (!safe)
                        return;
                    safe->working = false;
                    if (safe->document.activeVariation != variation)
                        return;
                    safe->edit("Assign sampler source",
                               [&](auto &d)
                               {
                                   auto *owner = findTrack(d.activeMix(), track);
                                   if (!owner || owner->layout != bus)
                                       return;
                                   if (!alternate || !owner->instrument ||
                                       owner->instrument->format != "SoundPlus")
                                   {
                                       InstrumentSlot slot;
                                       slot.version = 1;
                                       slot.format = "SoundPlus";
                                       slot.identifier = "sampler-v1";
                                       owner->instrument = slot;
                                   }
                                   if (owner->instrument->samples.size() >= 8)
                                       throw std::runtime_error("At most eight sampler alternates");
                                   owner->instrument->samples.push_back(entry);
                                   d.activeMix().midiEnabled = true;
                               });
                };
            });
}
void DesignSession::selectVariation(const juce::String &id)
{
    auto safe = juce::Component::SafePointer<DesignSession>(this);
    if (flushLive(
            [safe, id]
            {
                if (safe)
                    safe->selectVariation(id);
            }))
        return;
    endGesture();
    edit("Select variation",
         [&](auto &d)
         {
             d.activeVariation = id;
             if (!d.activeMix().layers.empty())
                 d.selectedLayer = d.activeMix().layers.front().id;
             else
                 d.selectedLayer.clear();
         });
}
void DesignSession::generate(uint64_t seed)
{
    if (flushLive(
            [safe = juce::Component::SafePointer<DesignSession>(this), seed]
            {
                if (safe)
                    safe->generate(seed);
            }))
        return;
    if ((document.variationSettings.enabled & varySource) && hasSourcePools(document))
    {
        generatePoolVariations(seed);
        return;
    }
    edit("Generate variations",
         [&](auto &d)
         {
             auto generated = generateVariations(d, seed);
             if (d.variations.size() + generated.size() > 32)
                 throw std::runtime_error("Discard candidates before generating more (32 maximum)");
             for (auto &variation : generated)
                 d.variations.push_back(std::move(variation));
         });
}

std::optional<int64_t> DesignSession::automationFrame() const
{
    auto state = services.status();
    if (!active || previewWaiting || !(bool)state["playing"] ||
        state["id"].toString() != "design:" + document.id ||
        (uint64_t)(int64_t)state["playGeneration"] != expectedGeneration)
        return {};
    return std::max<int64_t>(0, (int64_t)state["sourceSample"]);
}
void DesignSession::sendSquareTouch(const char *phase, juce::Point<double> point)
{
    if (!squarePass || !services.squareTouchCommand)
        return;
    auto command = sp::message("square_touch");
    auto *o = command.getDynamicObject();
    o->setProperty("id", "design:" + squarePass->document);
    o->setProperty("owner", squarePass->owner);
    o->setProperty("pass", squarePass->id);
    o->setProperty("playGeneration", (juce::int64)squarePass->generation);
    o->setProperty("graphEpoch", (juce::int64)squarePass->epoch);
    o->setProperty("phase", phase);
    o->setProperty("x", point.x);
    o->setProperty("y", point.y);
    services.squareTouchCommand(std::move(command));
}
bool DesignSession::beginSquareTouch(const juce::String &owner, juce::Point<double> point)
{
    if (squarePass || gesture || !services.squareTouchCommand || replacing || takeBusy() || midiBusy() ||
        inputBusy() || document.activeTake.isNotEmpty() || !automationFrame())
        return false;
    const auto state = services.status();
    auto *t = findTrack(document.activeMix(), owner);
    if (!t || !t->surroundXY || !(bool)state["playing"] ||
        (uint64_t)(int64_t)state["playGeneration"] != expectedGeneration ||
        state["id"].toString() != "design:" + document.id)
        return false;
    squarePass = SquarePass{juce::Uuid().toString(),
                            owner,
                            document.id,
                            document.activeVariation,
                            lifetime,
                            expectedGeneration,
                            (int64_t)state["graphEpoch"],
                            (int64_t)state["helperPid"]};
    sendSquareTouch("begin", point);
    return true;
}
bool DesignSession::moveSquareTouch(juce::Point<double> point)
{
    if (!squarePass || squarePass->ending)
        return false;
    sendSquareTouch("move", point);
    return true;
}
void DesignSession::endSquareTouch()
{
    if (!squarePass || squarePass->ending)
        return;
    squarePass->ending = true;
    squarePass->deadline = services.now() + 1800;
    sendSquareTouch("end");
}
void DesignSession::pollSquareTouch(const juce::var &state)
{
    if (!squarePass)
        return;
    const auto pass = *squarePass;
    const auto receipt = state["squareTouch"];
    const bool matched = receipt["pass"].toString() == pass.id && receipt["owner"].toString() == pass.owner &&
                         (uint64_t)(int64_t)receipt["playGeneration"] == pass.generation &&
                         (int64_t)receipt["graphEpoch"] == pass.epoch;
    const bool sameContext = pass.lifetime == lifetime && pass.document == document.id &&
                             pass.variation == document.activeVariation && document.activeTake.isEmpty();
    if (!matched && sameContext)
    {
        const bool lost = (uint64_t)(int64_t)state["playGeneration"] > pass.generation ||
                          (int64_t)state["helperPid"] != pass.helper ||
                          (int64_t)state["graphEpoch"] != pass.epoch || !(bool)state["playing"];
        if (lost && !pass.ending)
            endSquareTouch();
        if (!squarePass->ending || services.now() < squarePass->deadline)
            return;
    }
    if (matched)
        sendSquareTouch("ack");
    squarePass.reset();
    if (matched && sameContext && (int)receipt["pointCount"] > 0 && !replacing)
    {
        const auto revision = document.revision;
        edit("Square Surround Touch",
             [&](auto &d) { retainSquareTouch(d.activeMix(), pass.owner, receipt, d.sampleRate); });
        if (document.revision != revision)
            message = (bool)receipt["interrupted"] ? "Applied surround motion retained after interruption"
                                                   : "Surround motion recorded";
    }
    else if (matched && sameContext && !replacing)
        message = "No applied surround motion to retain";
    else
        message = "Surround Touch was interrupted without a matching playback receipt. Existing motion kept.";
    notify();
    if (auto next = std::exchange(afterSquareTouch, {}))
        services.post(std::move(next));
}

bool DesignSession::ownsPlayback() const
{
    return active || previewWaiting;
}
void DesignSession::saveSnapshot(const juce::String &name)
{
    if (flushLive(
            [safe = juce::Component::SafePointer<DesignSession>(this), name]
            {
                if (safe)
                    safe->saveSnapshot(name);
            }))
        return;
    endGesture();
    edit("Save Snapshot",
         [&](auto &d)
         {
             if (d.variations.size() >= 32)
                 throw std::runtime_error("Discard a candidate before saving another snapshot (32 maximum)");
             DesignVariation snapshot;
             snapshot.name =
                 name.trim().isEmpty() ? "Snapshot " + juce::String(d.variations.size() + 1) : name.trim();
             snapshot.snapshot = true;
             snapshot.kept = true;
             snapshot.mix = d.activeMix();
             auto id = snapshot.id;
             d.variations.push_back(std::move(snapshot));
             d.activeVariation = id;
         });
}
void DesignSession::schedulePreview(const juce::String &mode)
{
    if (performanceMix().layers.empty() && !hasMidi(performanceMix()))
        return;
    auto token = stamp(Operation::preview);
    auto serial = ++*previewSerial;
    auto snapshot = document;
    auto position = document.playhead;
    if (mode == "midi-monitor" || mode == "midi-record" || !monitoredMidi.empty())
        snapshot.activeMix().duration = (int64_t)std::llround(snapshot.sampleRate * 3600);
    if (mode == "play" && snapshot.activeTake.isEmpty())
    {
        const auto &mix = snapshot.activeMix();
        juce::StringArray silent;
        for (const auto &clip : mix.midiClips)
            if (!clip.mute && !clip.notes.empty())
                if (auto *track = findTrack(mix, clip.track); track && !track->instrument)
                    silent.addIfNotAlreadyThere(track->name);
        if (!silent.isEmpty())
            message = "Load a sample or instrument to hear " + silent.joinIntoString(", ");
        else if (message.startsWith("Load a sample or instrument to hear "))
            message.clear();
    }
    auditionContext = designPlaybackContext(snapshot);
    auto file =
        directory.getChildFile("designer-preview").getChildFile(juce::Uuid().toString() + ".soundplus");
    auto cancellation = previewSerial;
    previewWaiting = true;
    juce::Component::SafePointer<DesignSession> safe(this);
    enqueue(
        token,
        [safe, serial, cancellation, snapshot, position, file, mode, resolve = services.resolve]() mutable
        {
            if (serial != *cancellation)
                throw QueryCancelled();
            resolve(snapshot);
            saveDesignAtomic(file, snapshot, [=] { return serial != *cancellation; });
            return [safe, snapshot, position, file, mode]
            {
                if (!safe || designPlaybackContext(snapshot) != designPlaybackContext(safe->document))
                    return;
                auto initial = mode == "play" ? safe->prepareArmedWrite(position) : juce::var();
                if (initial.isObject())
                {
                    safe->expectedGeneration =
                        safe->services.playArmed("design:" + snapshot.id, file, position, initial);
                    if (safe->expectedGeneration)
                    {
                        safe->writerPass->generation = safe->expectedGeneration;
                        safe->laneWriteSettings(safe->writerPass->owner).started = safe->expectedGeneration;
                    }
                    else
                        safe->writerPass.reset();
                }
                else
                    safe->expectedGeneration =
                        safe->services.play("design:" + snapshot.id, file, position, mode);
                if (!safe->expectedGeneration)
                {
                    safe->active = safe->previewWaiting = false;
                    safe->message = "Playback unavailable while another transport owns the device";
                    safe->notify();
                    return;
                }
                safe->publishedStructure = designStructure(snapshot);
                safe->previewWaiting = false;
                // Edits made while the snapshot/seek was preparing belong to
                // the newly requested generation, not the previous stream.
                if (snapshot.activeTake.isNotEmpty())
                    safe->previewDue = 0; // Immutable replay has no live catch-up path.
                else if (designPlaybackContext(snapshot) == designPlaybackContext(safe->document) &&
                         safe->publishedStructure == designStructure(safe->document))
                {
                    if (safe->document.revision != snapshot.revision)
                        safe->services.parameters(safe->document, safe->expectedGeneration, safe->lastEdit);
                    safe->previewDue = 0;
                }
                else
                    safe->previewDue = safe->services.now() + 25;
            };
        });
}
void DesignSession::play()
{
    if (midiBusy())
    {
        stopMidiRecording();
        return;
    }
    if (inputBusy())
    {
        stopInputRecording();
        return;
    }
    if (takeBusy())
    {
        stopTake();
        return;
    }
    if (ownsPlayback())
    {
        stop();
        if (document.activeTake.isEmpty() && document.playhead < designPreviewEnd(document))
        {
            pausedDesign = document.id;
            pausedFrame = document.playhead;
            notify();
        }
        return;
    }
    if ((performanceMix().layers.empty() && !hasMidi(performanceMix())) || replacing)
        return;
    if (!isPaused() || document.playhead >= designPreviewEnd(document))
        document.playhead = designPlayStart(document, document.playhead);
    pausedFrame = -1;
    if (onBeforePlay)
        onBeforePlay();
    active = true;
    schedulePreview();
    notify();
}
bool DesignSession::canTriggerSource() const
{
    if (!services.squareTouchCommand || previewWaiting || replacing || document.activeTake.isNotEmpty() ||
        midiBusy() || inputBusy())
        return false;
    auto state = services.status();
    return (bool)state["playing"] && state["id"].toString() == "design:" + document.id &&
           (uint64_t)(int64_t)state["playGeneration"] == expectedGeneration && pendingSourceEvent.isEmpty();
}
void DesignSession::triggerSource(int pad, int corner, const juce::String &entry, bool switchSource,
                                  int fadeMs, double db)
{
    auto &mix = document.activeMix();
    if (!canTriggerSource() || pad < 0 || pad > int(mix.performancePads.size()) || corner < 0 || corner >= 4)
        return;
    auto &assignment = padState(mix, pad).assignments[(size_t)corner];
    auto state = services.status();
    auto command = sp::message("source_voice");
    auto *o = command.getDynamicObject();
    pendingSourceEvent = juce::Uuid().toString();
    sourceEventDeadline = services.now() + 2000;
    o->setProperty("eventId", pendingSourceEvent);
    o->setProperty("id", "design:" + document.id);
    o->setProperty("graphEpoch", state["graphEpoch"]);
    o->setProperty("playGeneration", (juce::int64)expectedGeneration);
    o->setProperty("pad", padIdentity(mix, pad));
    o->setProperty("corner", corner);
    o->setProperty("layer", assignment.layer);
    o->setProperty("entry", entry);
    o->setProperty("action", switchSource ? "switch" : "trigger");
    o->setProperty("levelDb", db);
    o->setProperty("overlap",
                   switchSource ? int(std::llround(document.sampleRate * std::clamp(fadeMs, 0, 2000) / 1000.))
                                : 0);
    services.squareTouchCommand(std::move(command));
}
void DesignSession::prepareSourcePool(const juce::String &layer, bool enabled)
{
    if (ownsPlayback() || takeBusy() || document.activeTake.isNotEmpty())
        return;
    edit("Prepare source pool",
         [&](auto &d)
         {
             for (auto &l : d.activeMix().layers)
                 if (l.id == layer && l.pool)
                     l.pool->live = enabled;
         });
}
void DesignSession::playAccurate()
{
    if (takeBusy() || inputBusy() || midiBusy())
        return;
    if ((performanceMix().layers.empty() && !hasMidi(performanceMix())) || replacing)
        return;
    auto parked = document.playhead;
    stop();
    document.playhead = designPlayStart(document, parked);
    if (onBeforePlay)
        onBeforePlay();
    active = true;
    schedulePreview("accurate");
    message = "Accurate audition: full effect history. Stop cancels preparation.";
    notify();
}
void DesignSession::stop()
{
    if (midiBusy())
    {
        stopMidiRecording();
        return;
    }
    if (inputBusy())
    {
        stopInputRecording();
        return;
    }
    if (takeBusy())
    {
        message = "Recording owns transport; use Stop or Cancel Take";
        return;
    }
    endAutomationWrite();
    endSquareTouch();
    auto state = services.status();
    // While a seek or a new preview is preparing, the helper can still be reporting
    // the previous stream. The requested timeline position wins until adoption.
    const bool superseded = state.hasProperty("intentGeneration") &&
                            (uint64_t)(int64_t)state["intentGeneration"] > expectedGeneration;
    if (active && !seekGesture && !previewWaiting && !superseded && !(bool)state["pendingPlayback"] &&
        (uint64_t)(int64_t)state["playGeneration"] == expectedGeneration &&
        state["id"].toString() == "design:" + document.id)
        document.playhead = (int64_t)state["sourceSample"];
    if (ownsPlayback())
        pausedFrame = -1;
    ++*previewSerial;
    stamp(Operation::preview);
    if (!superseded && (active || previewWaiting || state["id"].toString() == "design:" + document.id))
        services.stop();
    active = previewWaiting = seekGesture = seekWasPlaying = false;
    auditionContext.clear();
    previewDue = 0;
    notify();
}
void DesignSession::seek(int64_t frame)
{
    if (midiBusy())
    {
        message = "Stop MIDI recording before seeking";
        notify();
        return;
    }
    if (inputBusy())
    {
        message = "Stop input recording before seeking";
        notify();
        return;
    }
    if (takeBusy() || document.activeTake.isNotEmpty())
    {
        message = "Take playback starts at frame zero with full history";
        return;
    }
    endAutomationWrite();
    endSquareTouch();
    pausedFrame = -1;
    // An empty design has no last frame; clamp(x, 0, -1) would be undefined behaviour.
    document.playhead = std::clamp<int64_t>(
        frame, 0, std::max<int64_t>(0, mixDuration(document.activeMix(), document.sampleRate) - 1));
    if (active)
        schedulePreview("seek");
    notify();
}
void DesignSession::beginSeekGesture(bool audible)
{
    if (takeBusy() || inputBusy() || midiBusy() || document.activeTake.isNotEmpty())
        return;
    endAutomationWrite();
    endSquareTouch();
    seekWasPlaying = active;
    seekGesture = true;
    audibleSeek = audible;
}
void DesignSession::dragSeek(int64_t frame)
{
    if (!seekGesture)
        return;
    document.playhead =
        std::clamp<int64_t>(frame, 0, std::max<int64_t>(0, mixDuration(document.activeMix(), document.sampleRate) - 1));
    if ((seekWasPlaying || audibleSeek) && services.now() - lastAudioUpdate >= 30)
    {
        lastAudioUpdate = services.now();
        active = true;
        schedulePreview(audibleSeek ? "scrub" : "seek");
    }
    notify();
}
void DesignSession::endSeekGesture()
{
    if (!seekGesture)
        return;
    bool resume = seekWasPlaying;
    auto parked = document.playhead;
    stop();
    document.playhead = parked;
    if (resume)
    {
        active = true;
        schedulePreview("seek");
    }
    notify();
}
void DesignSession::poll()
{
    timerCallback();
}
void DesignSession::timerCallback()
{
    if (liveInserts && services.now() - lastLiveSync >= 50)
    {
        lastLiveSync = services.now();
        syncLive();
    }
    auto state = services.status();
    auto now = services.now();
    if (pendingSourceEvent.isNotEmpty())
    {
        auto r = state["sourceVoice"];
        if (r["id"].toString() == pendingSourceEvent)
        {
            pendingSourceEvent.clear();
            message = (bool)r["accepted"] ? "Source played" : r["error"].toString();
            notify();
        }
        else if (now >= sourceEventDeadline)
        {
            pendingSourceEvent.clear();
            message = "Source request was not acknowledged";
            notify();
        }
    }
    pollMidi(state);
    pollInput(state);
    pollTake(state);
    pollSquareTouch(state);
    pollAutomationWrite(state);
    pollAutomationMidi(state);
    pollSourceInputs();
    pollArmedWrites(state);
    bool owned = state["id"].toString() == "design:" + document.id &&
                 (uint64_t)(int64_t)state["playGeneration"] == expectedGeneration;
    if (active && !previewWaiting && (uint64_t)(int64_t)state["intentGeneration"] > expectedGeneration)
        active = false;
    if (active && !previewWaiting && owned && !(bool)state["pendingPlayback"])
    {
        if (!seekGesture)
            document.playhead = (int64_t)state["sourceSample"];
        if (!(bool)state["playing"])
            active = false;
    }
    if (active && !previewWaiting && !(bool)state["pendingPlayback"] &&
        state["error"].toString().isNotEmpty())
    {
        active = false;
        message = state["error"].toString();
        notify();
    }
    if (previewDue > 0 && now >= previewDue)
    {
        previewDue = 0;
        lastAudioUpdate = now;
        if (active && document.activeTake.isEmpty())
        {
            auto controls = document;
            if (inputBusy() || midiBusy() || !monitoredMidi.empty())
                controls.activeMix().duration = (int64_t)std::llround(document.sampleRate * 3600);
            if (publishedStructure == designStructure(controls))
                services.parameters(controls, expectedGeneration, lastEdit);
            else if (midiBusy())
            {
                stopMidiRecording(true);
                message = "MIDI topology changed; acknowledged journal retained";
            }
            else if (inputBusy())
            {
                stopInputRecording(true);
                message =
                    "Playback topology changed during input recording; source prefix retained for recovery";
            }
            else
                schedulePreview("update");
        }
    }
    if (!replacing && dirty && !autoPending && now >= autosaveRetry && now - lastEdit >= 500 &&
        (autoDocument != document.id || autoRevision != document.revision))
    {
        auto token = stamp(Operation::autosave);
        auto snapshot = document;
        auto path = savedFile;
        autoPending = true;
        juce::Component::SafePointer<DesignSession> safe(this);
        enqueue(token,
                [safe, snapshot, path, retain = services.retain, store = recovery, gate = lifetimeGate,
                 epoch = lifetime]
                {
                    retain(snapshot, path, true);
                    if (gate->load() == epoch)
                        store->activate(snapshot.id);
                    auto entries = store->entries();
                    return [safe, snapshot, entries = std::move(entries)]() mutable
                    {
                        if (!safe)
                            return;
                        safe->autoPending = false;
                        safe->autoDocument = snapshot.id;
                        safe->autoRevision = snapshot.revision;
                        safe->recoveries = std::move(entries);
                    };
                });
    }
}

void DesignSession::cancelRender()
{
    renderCancelled = true;
}
void DesignSession::startOutput(DesignDocument snapshot, bool copy, const juce::File &folder,
                                juce::String kind, juce::StringArray stems)
{
    if (rendering || replacing)
    {
        message = (copy ? "Copy Original" : "Render") + juce::String(" request cancelled: ") +
                  (rendering ? "another output is still running" : "design context is changing");
        notify();
        return;
    }
    if (renderWorker.joinable())
        renderWorker.join();
    auto token = stamp(Operation::output);
    renderCancelled = false;
    rendering = true;
    renderProgress = 0;
    juce::Component::SafePointer<DesignSession> safe(this);
    auto resolve = services.resolve;
    auto post = services.post;
    // Capture the editable mix before performance resolution and later edits. Hash it on the render worker.
    auto original = kind == "design-render" ? std::make_shared<DesignDocument>(document) : nullptr;
    renderWorker = std::thread(
        [this, safe, token, snapshot = std::move(snapshot), copy, folder, kind, stems, resolve, post, original]() mutable
        {
            try
            {
                auto fingerprint = original ? renderFingerprint(*original) : juce::String();
                resolve(snapshot);
                std::vector<DesignOutput> outputs;
                auto cancelled = [&] { return quitting || renderCancelled; };
                auto progress = [&](double value) { renderProgress = value; };
                if (copy)
                {
                    auto *layer = layerById(snapshot, snapshot.selectedLayer);
                    if (!layer)
                        throw std::runtime_error("Select a layer");
                    outputs.push_back(copyDesignOriginal(*layer, folder, snapshot.revision, cancelled));
                }
                else if (!stems.isEmpty())
                    outputs = renderMixerStems(snapshot, folder, stems, cancelled, progress);
                else
                {
                    auto output = renderDesign(snapshot, folder, snapshot.renderSettings, cancelled, progress);
                    output.kind = kind;
                    output.mixFingerprint = fingerprint;
                    outputs.push_back(std::move(output));
                }
                post(
                    [safe, token, outputs = std::move(outputs)]
                    {
                        if (!safe || !safe->accepts(token))
                            return;
                        safe->rendering = false;
                        safe->edit(
                            "Record completed output",
                            [&](auto &d) { d.outputs.insert(d.outputs.end(), outputs.begin(), outputs.end()); },
                            ChangeImpact::metadata);
                        safe->selectContextOutput();
                        safe->message = outputs.size() == 1 ? "Rendered: " + juce::File(outputs.front().path).getFileName()
                            : "Rendered " + juce::String((int)outputs.size()) + " aligned stems";
                        safe->notify();
                    });
            }
            catch (const std::exception &error)
            {
                auto message = juce::String(error.what());
                post(
                    [safe, token, message]
                    {
                        if (safe && safe->accepts(token))
                        {
                            safe->rendering = false;
                            safe->message = message;
                            safe->notify();
                        }
                    });
            }
        });
}
void DesignSession::captureTransferSnapshot(std::function<void(DesignDocument)> ready,
                                            std::function<void(juce::String)> failed)
{
    auto current = document;
    auto epoch = lifetime;
    auto bind = [safe = juce::Component::SafePointer<DesignSession>(this), current = std::move(current),
                 epoch, ready = std::move(ready), failed]
    {
        if (!safe || safe->lifetime != epoch || safe->replacing || safe->inputBusy() || safe->midiBusy() ||
            safe->takeBusy() || safe->rendering)
        {
            failed("Transfer unavailable while recording, rendering or replacing the design");
            return;
        }
        const auto &d = safe->document;
        if (d.id != current.id || d.activeVariation != current.activeVariation || d.activeTake != current.activeTake ||
            d.selectedTrack != current.selectedTrack || d.selectedLayer != current.selectedLayer ||
            d.performPad != current.performPad)
        {
            failed("Transfer selection changed before capture");
            return;
        }
        ready(d);
    };
    if (replacing || inputBusy() || midiBusy() || takeBusy() || rendering)
    {
        failed("Transfer unavailable while recording, rendering or replacing the design");
        return;
    }
    if (!flushLive(bind, false, [failed] { failed("Live insert state could not be captured"); }))
        bind();
}
void DesignSession::renderStems(juce::StringArray owners)
{
    if (owners.isEmpty() || document.activeTake.isNotEmpty() || takeBusy() || rendering || replacing)
        return;
    const auto incarnation = lifetime;
    const auto id = document.id, variation = document.activeVariation;
    juce::Component::SafePointer<DesignSession> safe(this);
    auto start = [safe, incarnation, id, variation, owners = std::move(owners)]
    {
        if (safe && safe->lifetime == incarnation && safe->document.id == id &&
            safe->document.activeVariation == variation && safe->document.activeTake.isEmpty())
            safe->startOutput(safe->document, false, safe->outputFolder(), "track-stem-pre-master", owners);
    };
    if (!flushLive(start))
        start();
}
void DesignSession::render(bool selection, int pad)
{
    const auto incarnation = lifetime;
    const auto id = document.id, variation = document.activeVariation, take = document.activeTake,
               layer = document.selectedLayer;
    auto perform = [safe = juce::Component::SafePointer<DesignSession>(this), selection, incarnation, id,
                    variation, take, layer, pad]
    {
        if (!safe)
            return;
        if (safe->lifetime != incarnation || safe->document.id != id ||
            safe->document.activeVariation != variation || safe->document.activeTake != take ||
            (selection && !layerById(safe->document, layer)))
        {
            safe->message = "Render cancelled: requested owner changed or was removed";
            safe->notify();
            return;
        }
        safe->renderReady(selection, layer, pad);
    };
    if (!flushLive(perform))
        perform();
}
void DesignSession::renderReady(bool selection, const juce::String &requestedLayer, int pad)
{
    if (takeBusy())
        return;
    if (document.activeTake.isNotEmpty() && selection)
    {
        message = "Render Take exports the complete performance";
        return;
    }
    auto snapshot = document;
    if (pad >= 0)
    {
        try
        {
            snapshot = padRenderDocument(document, pad);
        }
        catch (const std::exception &e)
        {
            message = e.what();
            notify();
            return;
        }
    }
    else if (document.activeTake.isEmpty() && hasMultiPad(document.activeMix()) && selection)
    {
        auto *selected = layerById(document, requestedLayer);
        if (!selected)
            return;
        snapshot = padRenderDocument(document, padLayerOwner(document.activeMix(), selected->id));
    }
    else if (document.activeTake.isEmpty() && !hasMultiPad(document.activeMix()))
        snapshot = resolvePerformance(document);
    if (document.activeTake.isNotEmpty())
    {
        snapshot.renderSettings.first = 0;
        snapshot.renderSettings.last = -1;
    }
    const bool hostedStem = selection && hasHostedInserts(snapshot.activeMix());
    if (selection)
    {
        auto *layer = layerById(snapshot, requestedLayer);
        if (!layer)
            return;
        auto chosen = *layer;
        rebaseAutomation(snapshot.activeMix(), chosen.placement);
        chosen.placement = 0;
        chosen.mute = chosen.solo = false;
        if (hasMultiPad(snapshot.activeMix()))
        {
            for (auto &l : snapshot.activeMix().layers)
            {
                l.mute = l.id != chosen.id;
                if (l.id == chosen.id)
                    l = chosen;
            }
            snapshot.activeMix().duration = layerDuration(chosen, snapshot.sampleRate);
        }
        else
        {
            snapshot.activeMix().layers = {chosen};
            snapshot.activeMix().duration = 0;
        }
        if (hostedStem)
        {
            snapshot.activeMix().inserts.stock.clear();
            snapshot.activeMix().inserts.hosted.slots.clear();
            snapshot.activeMix().inserts.order.clear();
            snapshot.activeMix().inserts.bypass = false;
            snapshot.activeMix().masterDb = 0;
            if (hasMultiPad(snapshot.activeMix()))
                std::erase_if(snapshot.activeMix().masterAutomation.curves,
                              [](auto &c) { return !c.target.instance.startsWith("perform:"); });
            else
                snapshot.activeMix().masterAutomation = {};
        }
        snapshot.renderSettings.first = 0;
        snapshot.renderSettings.last = -1;
    }
    startOutput(std::move(snapshot), false, outputFolder(),
                pad >= 0                           ? "pad-render"
                : document.activeTake.isNotEmpty() ? "take-render"
                : hostedStem                       ? "track-stem-pre-master"
                : selection                        ? "layer-render"
                                                   : "design-render");
}
void DesignSession::copyOriginal(const juce::File &folder)
{
    if (selectedLayer())
        startOutput(document, true, folder, "original-copy");
}
void DesignSession::transferInsert(const juce::String &sourceOwner, InsertRef requested,
                                   const juce::String &targetOwner, bool move)
{
    const auto doc = document.id, var = document.activeVariation;
    const auto epoch = lifetime;
    juce::Component::SafePointer<DesignSession> safe(this);
    withLiveState(
        [safe, doc, var, epoch, sourceOwner, targetOwner, requested, move]
        {
            if (!safe)
                return;
            auto owner = [&](const juce::String &id) -> InsertChain *
            {
                if (id.isEmpty())
                    return &safe->document.activeMix().inserts;
                return ownerInserts(safe->document.activeMix(), id);
            };
            auto *from = owner(sourceOwner), *to = owner(targetOwner);
            auto reject = [&](const juce::String &why)
            {
                safe->message = "Insert transfer cancelled: " + why;
                safe->notify();
            };
            if (safe->lifetime != epoch || safe->document.id != doc ||
                safe->document.activeVariation != var || !from || !to)
            {
                reject("owner changed");
                return;
            }
            if (safe->takeBusy() || safe->document.activeTake.isNotEmpty())
            {
                reject("take context is read-only");
                return;
            }
            if (from == to)
            {
                reject("choose another owner");
                return;
            }
            auto order = resolvedInsertOrder(*from);
            if (std::find(order.begin(), order.end(), requested) == order.end())
            {
                reject("slot was removed");
                return;
            }
            if ((requested.kind == InsertKind::stock ? to->stock.size() : to->hosted.slots.size()) >= 8)
            {
                reject("destination is full");
                return;
            }
            safe->edit(move ? "Move insert" : "Copy insert",
                       [&](auto &d)
                       {
                           if (requested.kind == InsertKind::stock)
                           {
                               auto at = std::find_if(from->stock.begin(), from->stock.end(),
                                                      [&](auto &s) { return s.id == requested.id; });
                               auto copied = *at;
                               if (!move)
                                   copied.id = juce::Uuid().toString();
                               to->stock.push_back(copied);
                               if (move)
                                   from->stock.erase(at);
                           }
                           else
                           {
                               auto at = std::find_if(from->hosted.slots.begin(), from->hosted.slots.end(),
                                                      [&](auto &s) { return s.id == requested.id; });
                               auto copied = *at;
                               if (!move)
                                   copied.id = juce::Uuid().toString();
                               to->hosted.slots.push_back(copied);
                               if (move)
                                   from->hosted.slots.erase(at);
                           }
                           if (move && requested.kind == InsertKind::stock)
                               for (auto &macro : d.activeMix().performance.macros)
                                   for (auto &m : macro.mappings)
                                       if (m.target.layer == sourceOwner && m.target.effect == requested.id)
                                           m.target.layer = targetOwner;
                       });
        });
}
} // namespace sp
