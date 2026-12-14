#pragma once
#include "DesignSession.h"
#include "PictureCues.h"
#include "PictureReference.h"
#include "ResolveLinkController.h"
#include "ResolveSpots.h"
#include "SerialWorker.h"
#include "Theme.h"
#include <juce_events/juce_events.h>
namespace sp
{
// M12: picture window + transport slaving + spotting. Message-thread façade; decoding, analysis and
// Resolve renders run on one serial worker. Never touches the audio thread.
class PictureController final : private juce::Timer
{
  public:
    using Done = std::function<void(const juce::String &, bool)>;
    PictureController(DesignSession &s, ResolveLinkController &r, juce::File cacheFolder)
        : session(s), resolve(r), cache(std::move(cacheFolder))
    {
    }
    ~PictureController() override
    {
        stopTimer();
        *alive = false;
        worker.finish({});
        window.reset();
    }
    bool visible() const { return window && window->isVisible(); }
    void show(bool on)
    {
        if (on && !window)
            window = std::make_unique<Window>(*this);
        if (window)
            window->setVisible(on);
        if (on)
        {
            reopenIfNeeded();
            startTimerHz(60);
        }
        else
            stopTimer();
    }
    // Attaches a video file. With a Resolve link and a matching frame rate, the file's start
    // timecode aligns it automatically; otherwise video t=0 is design sample 0 (nudge to adjust).
    // `stillValid` (optional) is checked on the message thread before anything is recorded, so a slow
    // inspection never writes into a design that replaced the requesting one; `extra` adds fields to
    // the same edit.
    void attach(const juce::File &file, Done done, juce::String origin = "file", std::function<bool()> stillValid = {},
                std::function<void(PictureLink &)> extra = {})
    {
        const auto generation = session.documentGeneration(), request = ++attachment;
        auto flag = alive;
        worker.submit(
            [this, flag, file, origin, done, stillValid, extra, generation, request]
            {
                auto info = inspectPicture(file);
                juce::MessageManager::callAsync(
                    [this, flag, file, origin, done, info, stillValid, extra, generation, request]
                    {
                        if (!*flag)
                            return;
                        if (request != attachment || generation != session.documentGeneration() ||
                            session.transitionPending() || (stillValid && !stillValid()))
                            return done("The design or its Resolve link changed while preparing the picture; "
                                        "nothing was attached",
                                        false);
                        if (!info.valid)
                            return done(info.error, false);
                        PictureLink p;
                        p.path = file.getFullPathName();
                        p.origin = origin;
                        p.fileSize = file.getSize();
                        p.fileModified = file.getLastModificationTime().toMilliseconds();
                        p.fpsNum = info.fpsNum;
                        p.fpsDen = info.fpsDen;
                        p.firstFrame = info.firstFrame;
                        p.timecode = pictureTimecode(info.firstFrame, info.fpsNum, info.fpsDen, info.dropFrame);
                        juce::String alignment = "video start = design start";
                        if (const auto &link = session.document.resolveLink;
                            link && info.hasTimecode && link->rateNum * info.fpsDen == info.fpsNum * link->rateDen)
                        {
                            p.offsetSample = resolveFrameToSample(*link, info.firstFrame, session.document.sampleRate);
                            alignment = "aligned by timecode " + p.timecode;
                        }
                        if (extra)
                            extra(p);
                        session.editMetadata("Attach picture", [&](auto &d) { d.picture = p; });
                        if (session.document.picture != p)
                            return done(session.message, false);
                        clearProposals();
                        show(true);
                        done("Picture " + file.getFileName() + " (" + juce::String(info.width) + "x" +
                                 juce::String(info.height) + ", " +
                                 juce::String((double)info.fpsNum / info.fpsDen, 3) + " fps), " + alignment,
                             true);
                    });
            });
    }
    // Renders the linked Resolve range as a cached proxy, then attaches it.
    void renderProxy(Done done)
    {
        const auto &d = session.document;
        if (!d.resolveLink)
            return done("Link this design to a Resolve timeline first", false);
        const auto link = *d.resolveLink;
        const auto rate = (int64_t)d.sampleRate;
        const auto length = std::max<int64_t>(mixDuration(d.activeMix(), d.sampleRate), rate * 10);
        const auto first = link.anchorFrame, last = sampleToResolveFrame(link, length, d.sampleRate);
        // Keyed by the linked project AND timeline IDs (review SP-04): an identically named timeline in
        // another project never shares a cached proxy.
        const auto folder = cache.getChildFile(juce::File::createLegalFileName(link.project + "-" + link.timeline));
        folder.createDirectory();
        const auto document = d.id;
        auto flag = alive;
        worker.submit(
            [this, flag, link, first, last, folder, done, document]
            {
                juce::var r;
                juce::String error, signature;
                const auto range = "proxy-" + juce::String(first) + "-" + juce::String(last);
                juce::String name = range;
                juce::File file;
                try
                {
                    // The cache key includes the edit signature: a changed edit renders a new proxy. The signature
                    // is refused unless the linked project and timeline are active, so a cache hit is never
                    // attached for another timeline.
                    auto sig = resolve.bridgeSession().request(signatureRequest(link, first, last), 15000);
                    if (!(bool)sig["ok"])
                        throw std::runtime_error(sig["error"].toString().toStdString());
                    signature = sig["signature"].toString();
                    name = range + "-" + signature.substring(0, 12);
                    file = folder.getChildFile(name + ".mov");
                    if (file.existsAsFile())
                    {
                        juce::MessageManager::callAsync([this, flag, file, done, first, last, signature, document, link]
                        {
                            if (*flag)
                                attachProxy(file, first, last, signature, document, link, done);
                        });
                        return;
                    }
                    auto request = juce::var(new juce::DynamicObject());
                    auto *o = request.getDynamicObject();
                    auto target = juce::var(new juce::DynamicObject());
                    target.getDynamicObject()->setProperty("project", link.project);
                    target.getDynamicObject()->setProperty("timeline", link.timeline);
                    o->setProperty("operation", "render.proxy");
                    o->setProperty("target", target);
                    o->setProperty("markIn", (juce::int64)first);
                    o->setProperty("markOut", (juce::int64)last);
                    o->setProperty("folder", folder.getFullPathName());
                    o->setProperty("name", name);
                    r = resolve.bridgeSession().request(request, 30 * 60 * 1000);
                    if (!(bool)r["ok"])
                        error = r["error"].toString();
                }
                catch (const std::exception &e)
                {
                    error = juce::String::fromUTF8(e.what());
                }
                juce::MessageManager::callAsync(
                    [this, flag, file, error, done, r, first, last, signature, document, link]
                    {
                        if (!*flag)
                            return;
                        if (error.isNotEmpty())
                            return done("Proxy render failed: " + error +
                                            (!(bool)r["renderAttempted"] || (bool)r["settingsRestored"]
                                                 ? ""
                                                 : " (check Resolve render settings)"),
                                        false);
                        attachProxy(file, first, last, signature, document, link, done);
                    });
            });
    }
    void detect(Done done)
    {
        if (!session.document.picture)
            return done("Attach a picture first", false);
        const auto picture = *session.document.picture;
        auto flag = alive;
        clearProposals();
        const auto generation = session.documentGeneration(), request = detection;
        done("Analysing picture…", true);
        worker.submit(
            [this, flag, picture, done, generation, request]
            {
                PictureAnalysis analysis;
                juce::String error;
                try
                {
                    if (!currentPictureFile(picture))
                        throw std::runtime_error("Picture changed. Reopen the movie to analyse it.");
                    analysis = analysePicture(juce::File(picture.path), [flag] { return !*flag; });
                    if (!currentPictureFile(picture))
                        throw std::runtime_error("Movie changed during analysis. Reopen it and try again.");
                }
                catch (const std::exception &e)
                {
                    error = juce::String::fromUTF8(e.what());
                }
                juce::MessageManager::callAsync(
                    [this, flag, picture, analysis, error, done, generation, request]
                    {
                        if (!*flag)
                            return;
                        if (request != detection || generation != session.documentGeneration() ||
                            session.transitionPending() || !session.document.picture ||
                            !samePicture(picture, *session.document.picture))
                            return;
                        if (error.isNotEmpty())
                            return done(error, false);
                        session.proposalGeneration = generation;
                        session.proposalSource = session.document.picture;
                        const auto rate = (int64_t)session.document.sampleRate;
                        session.spotProposals.clear();
                        int cuts = 0, hits = 0;
                        for (const auto &e : analysis.events)
                        {
                            session.spotProposals.push_back(proposedCue(*session.proposalSource, rate, e.kind,
                                                                        e.frame, e.score));
                            (e.kind == "cut" ? cuts : hits)++;
                        }
                        if (session.onChange) session.onChange();
                        done(juce::String(cuts) + " cuts and " + juce::String(hits) +
                                 " hits proposed. Accept proposals to make them spots.",
                             true);
                    });
            });
    }
    void acceptProposals(Done done, int index = -1)
    {
        auto &pending = session.spotProposals;
        auto &doc = session.document;
        if (pending.empty() || index >= (int)pending.size())
            return done("No proposals to accept", false);
        if (session.proposalGeneration != session.documentGeneration() || session.transitionPending() ||
            !session.proposalSource || !doc.picture || !samePicture(*session.proposalSource, *doc.picture) ||
            !currentPictureFile(*doc.picture))
        {
            clearProposals();
            return done("Picture changed. Run detection again.", false);
        }
        auto additions = newPictureSpots(doc, index < 0 ? pending : std::vector<SpotProposal>{pending[(size_t)index]});
        const auto before = doc.spots.size();
        if (before + additions.size() > maxDesignSpots)
            return done("Spot limit reached. Accept individual cues or remove unused spots.", false);
        if (!additions.empty())
        {
            session.editMetadata("Accept picture proposals", [&](auto &d)
            {
                for (auto &spot : additions)
                {
                    if (d.resolveLink)
                        spot.resolveFrame = sampleToResolveFrame(*d.resolveLink, spot.frame, d.sampleRate);
                    d.spots.push_back(spot);
                }
            });
            if (doc.spots.size() != before + additions.size())
                return done(session.message, false);
        }
        if (index < 0)
            pending.clear();
        else
            pending.erase(pending.begin() + index);
        if (session.onChange) session.onChange();
        done(additions.empty() ? "No new cues within the timeline" :
             juce::String((int)additions.size()) + " new spots added", true);
    }
    void clearProposals()
    {
        ++detection;
        session.spotProposals.clear();
        session.proposalSource.reset();
        if (session.onChange) session.onChange();
    }
    // Slips picture against sound by whole picture frames.
    void nudge(int frames, Done done)
    {
        if (!session.document.picture)
            return done("Attach a picture first", false);
        const auto p = *session.document.picture;
        const auto rate = (int64_t)session.document.sampleRate;
        const auto delta = pictureFrameToSample(p, std::abs(frames), rate) - p.offsetSample;
        session.editMetadata("Nudge picture sync",
                             [&](auto &d) { d.picture->offsetSample += frames < 0 ? -delta : delta; });
        lastSeekSample = -1;
        done("Picture slipped " + juce::String(frames > 0 ? "+" : "") + juce::String(frames) + " frame", true);
    }
    juce::String readout() const { return lastReadout; }
    // SoundPlus output latency in samples; the picture is delayed by it so sight matches sound.
    std::function<int64_t()> outputLatency;
    // Compares the attached Resolve proxy's edit signature with the current Resolve edit.
    void checkProxy(Done done)
    {
        const auto &d = session.document;
        if (!d.picture || d.picture->origin != "resolve-proxy" || !d.resolveLink)
            return done("The attached picture is not a Resolve proxy", false);
        const auto p = *d.picture;
        const auto link = *d.resolveLink;
        auto flag = alive;
        worker.submit(
            [this, flag, p, link, done]
            {
                juce::var r;
                try
                {
                    r = resolve.bridgeSession().request(signatureRequest(link, p.rangeFirst, p.rangeLast), 15000);
                }
                catch (const std::exception &e)
                {
                    r = juce::var(new juce::DynamicObject());
                    r.getDynamicObject()->setProperty("error", juce::String::fromUTF8(e.what()));
                }
                juce::MessageManager::callAsync(
                    [flag, p, r, done]
                    {
                        if (!*flag)
                            return;
                        if (!(bool)r["ok"])
                            return done("Could not check the linked Resolve timeline: " + r["error"].toString(), false);
                        juce::StringArray misses;
                        if (auto *m = r["misses"].getArray())
                            for (auto &v : *m)
                                misses.add(v.toString());
                        const auto limits = misses.isEmpty() ? juce::String()
                                                             : " Not detectable: " + misses.joinIntoString(", ") + ".";
                        const bool same = r["signature"].toString() == p.signature;
                        done((same ? juce::String("Proxy matches the linked Resolve edit.")
                                   : juce::String("Proxy is stale: the linked Resolve edit or picture settings changed in "
                                                  "this range. Run \"Render proxy from linked Resolve range\" to refresh "
                                                  "it.")) +
                                 limits,
                             same);
                    });
            });
    }

  private:
    struct Window final : juce::DocumentWindow
    {
        explicit Window(PictureController &c)
            : DocumentWindow("SoundPlus Picture", juce::Colours::black, DocumentWindow::closeButton), owner(c)
        {
            auto *content = new Content();
            setContentOwned(content, false);
            setUsingNativeTitleBar(true);
            setResizable(true, true);
            centreWithSize(640, 400);
            setAlwaysOnTop(true);
        }
        void closeButtonPressed() override { owner.show(false); }
        struct Content final : juce::Component
        {
            Content()
            {
                addAndMakeVisible(view);
                addAndMakeVisible(timecode);
                timecode.setTitle("Picture timecode");
                timecode.setJustificationType(juce::Justification::centredLeft);
                timecode.setColour(juce::Label::textColourId, juce::Colours::white);
                timecode.setColour(juce::Label::backgroundColourId, juce::Colours::black);
                timecode.setFont(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), 14.f, juce::Font::plain));
            }
            void resized() override
            {
                auto area = getLocalBounds();
                timecode.setBounds(area.removeFromBottom(24));
                view.setBounds(area);
            }
            PictureView view;
            juce::Label timecode;
        };
        Content &content() { return *static_cast<Content *>(getContentComponent()); }
        PictureController &owner;
    };
    // Attaches only to the design (and Resolve link) that requested the proxy; range and signature are
    // recorded in the same edit as the picture.
    void attachProxy(const juce::File &file, int64_t first, int64_t last, const juce::String &signature,
                     const juce::String &document, const ResolveLink &link, Done done)
    {
        attach(file, done, "resolve-proxy",
               [this, document, link]
               {
                   return session.document.id == document && session.document.resolveLink &&
                          *session.document.resolveLink == link;
               },
               [first, last, signature](PictureLink &p)
               {
                   p.rangeFirst = first;
                   p.rangeLast = last;
                   p.signature = signature;
               });
    }
    static juce::var signatureRequest(const ResolveLink &link, int64_t first, int64_t last)
    {
        auto request = juce::var(new juce::DynamicObject());
        auto target = juce::var(new juce::DynamicObject());
        target.getDynamicObject()->setProperty("project", link.project);
        target.getDynamicObject()->setProperty("timeline", link.timeline);
        request.getDynamicObject()->setProperty("target", target);
        request.getDynamicObject()->setProperty("operation", "timeline.signature");
        request.getDynamicObject()->setProperty("markIn", (juce::int64)first);
        request.getDynamicObject()->setProperty("markOut", (juce::int64)last);
        return request;
    }
    void reopenIfNeeded()
    {
        if (!window)
            return;
        const auto path = session.document.picture ? session.document.picture->path : juce::String();
        if (path != openPath)
        {
            openPath = path;
            lastSeekSample = -1;
            if (path.isEmpty())
                window->content().view.close();
            else
                window->content().view.open(juce::File(path));
        }
    }
    void timerCallback() override
    {
        reopenIfNeeded();
        if (!window || !session.document.picture)
            return;
        auto &view = window->content().view;
        if (!view.ready())
            return;
        const auto &p = *session.document.picture;
        const auto rate = (int64_t)session.document.sampleRate;
        const bool playing = session.ownsPlayback();
        const auto position = playing ? session.automationFrame().value_or(session.document.playhead)
                                      : session.document.playhead;
        // While playing, what is heard lags the engine position by the output latency: show that frame.
        const auto latency = playing && outputLatency ? std::max<int64_t>(0, outputLatency()) : 0;
        const double target = sampleToPictureSeconds(p, position - latency, rate);
        const double frame = (double)p.fpsDen / (double)p.fpsNum;
        double drift = 0;
        if (!playing)
        {
            view.setRate(0);
            if (position != lastSeekSample)
            {
                view.seek(target, true); // Frame-exact when parked.
                lastSeekSample = position;
            }
        }
        else
        {
            lastSeekSample = -1;
            drift = view.currentSeconds() - target;
            if (std::abs(drift) > 2 * frame)
            {
                view.seek(target, true);
                view.setRate(1);
            }
            else // Small drift: trim the rate instead of visible jumps.
                view.setRate((float)juce::jlimit(0.95, 1.05, 1.0 - drift / (4 * frame) * 0.05));
        }
        const auto pictureFrame = sampleToPictureFrame(p, position, rate);
        const bool drop = p.timecode.containsChar(';');
        lastReadout = "TC " + pictureTimecode(p.firstFrame + std::max<int64_t>(0, pictureFrame), p.fpsNum, p.fpsDen, drop) +
                      "  frame " + juce::String(pictureFrame) +
                      (playing ? "  drift " + juce::String(drift / frame, 2) + " fr" : juce::String());
        window->content().timecode.setText(lastReadout, juce::dontSendNotification);
    }
    uint64_t detection = 0, attachment = 0;
    DesignSession &session;
    ResolveLinkController &resolve;
    juce::File cache;
    SerialWorker worker;
    std::unique_ptr<Window> window;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    juce::String openPath, lastReadout;
    int64_t lastSeekSample = -1;
};
} // namespace sp
