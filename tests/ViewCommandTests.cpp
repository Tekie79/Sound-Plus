#include "ViewCommandTests.h"
#include "DesignerView.h"
#include "DesignerCanvas.h"
#include "PerformanceState.h"
#include <iostream>
#include <set>
namespace
{
int checks = 0;
void check(bool ok, const char *why)
{
    ++checks;
    if (!ok)
        throw std::runtime_error(why);
}
void tone(const juce::File &file, double hz)
{
    juce::WavAudioFormat wav;
    auto stream = file.createOutputStream();
    std::unique_ptr<juce::AudioFormatWriter> writer(
        wav.createWriterFor(stream.release(), 48000, 2, 24, {}, 0));
    juce::AudioBuffer<float> pcm(2, 96000);
    for (int ch = 0; ch < 2; ++ch)
        for (int n = 0; n < 96000; ++n)
        {
            auto ramp = std::min({1., n / 480., (95999 - n) / 480.});
            pcm.setSample(
                ch, n,
                (float)(.2 * ramp *
                        std::sin(juce::MathConstants<double>::twoPi * (hz + ch * 220) * n / 48000.)));
        }
    check(writer && writer->writeFromAudioSampleBuffer(pcm, 0, 96000),
          "Generated stereo QA source finalized");
}
} // namespace
namespace sp
{
struct DesignerViewTestAccess
{
    static void run(DesignerView &view, DesignDocument d, const juce::File &saved)
    {
        {
            const auto longName = juce::String::repeatedString("Long cue name ", 40);
            ui::ChoiceBrowser picker(
                "Add effect", longName, "Find a sound",
                {{"Radio", "Narrow band", "filter", [] {}}, {"Canyon", "Echo", "delay", [] {}, true}});
            check(picker.getWidth() <= 370 && picker.getNumRows() == 2,
                  "A long track name cannot expand the effect list");
            picker.setQuery("DELAY canyon");
            check(picker.getNumRows() == 1 && picker.getNameForRow(0).contains("active"),
                  "Picker combines keywords and labels without losing the active target");
            picker.setQuery("not a match");
            check(picker.getNumRows() == 0 && picker.getNameForRow(0).isEmpty(),
                  "Empty search cannot return a stale choice");
            picker.setQuery({});
            check(picker.getNumRows() == 2, "Clearing the search restores all choices");
            ui::LookAndFeel look;
            int width, height;
            look.getIdealPopupMenuItemSize(longName, false, 0, width, height);
            check(width <= 420 && height >= 28, "Bound long labels and retain easy pointer targets");
        }
        view.session.protectStartupEdits();
        view.session.document = d;
        view.session.selectedIds = {d.selectedLayer};
        view.refresh();
        {
            auto *canvas = dynamic_cast<DesignerCanvas *>(view.canvasViewport.getViewedComponent());
            auto &stretch = view.stretchControl;
            check(stretch.isEnabled() && stretch.getValue() == 100., "Initial pitch-preserving duration");
            view.showStretch();
            stretch.onDragStart();
            stretch.setValue(150., juce::sendNotificationSync);
            const auto frames = stretchFramesForRatio(*view.session.selectedLayer(), d.sampleRate, 1.5);
            check(canvas && canvas->inspectorPreview.frames == frames &&
                      view.tracks->inspectorPreview.frames == frames &&
                      view.session.pendingStretch(d.selectedLayer) == 0 &&
                      view.session.selectedLayer()->rate == 1.,
                  "Inspector previews both timelines without committing or changing linked pitch");
            stretch.setValue(100., juce::sendNotificationSync);
            stretch.onDragEnd();
            check(canvas && canvas->inspectorPreview.frames == 0 &&
                      view.tracks->inspectorPreview.frames == 0 &&
                      view.session.pendingStretch(d.selectedLayer) == 0,
                  "Returning to the original value clears both outlines without rendering");
        }
        check(!view.snapOptions.isToggleable() && !view.compare.isToggleable(),
              "Popup and comparison are momentary actions");
        for (auto *b : {&view.snap, &view.scrub, &view.inspect, &view.keep})
            check(b->isToggleable() && !b->getClickingTogglesState(),
                  "Model-owned toggles are explicit and never auto-toggle");
        auto &group = view.groups.front();
        auto expanded = group.open;
        group.header->onClick();
        check(group.header->isToggleable() && group.open != expanded &&
                  group.header->getToggleState() == group.open,
              "Disclosure reports its real expanded state");
        group.header->onClick();
        auto select = [&](int id) { view.candidates.setSelectedId(id, juce::sendNotificationSync); };
        select(2);
        auto first = d.variations[0].id;
        check(view.session.document.activeVariation == first &&
                  view.compare.getTitle() == "Switch to Original",
              "Selector sets actual mix and next comparison action");
        view.compare.onClick();
        check(view.session.document.activeVariation.isEmpty() && view.candidates.getSelectedId() == 1 &&
                  view.compare.getTitle() == "Switch back to Candidate A",
              "Compare switches to Original and names the return candidate");
        view.compare.onClick();
        check(view.session.document.activeVariation == first && view.candidates.getSelectedId() == 2,
              "Compare switches back and synchronizes selector");
        select(3);
        view.compare.onClick();
        check(view.compare.getTooltip() == "Switch back to Candidate B",
              "Choosing a different candidate replaces the return target");
        select(3);
        view.discard.onClick();
        check(view.session.document.activeVariation.isEmpty() && view.candidates.getSelectedId() == 1 &&
                  !view.compare.isEnabled(),
              "Removing the comparison candidate invalidates return state");
        select(2);
        view.compare.onClick();
        auto other = d;
        other.id = juce::Uuid().toString();
        other.activeVariation.clear();
        view.session.document = other;
        view.refresh();
        check(!view.compare.isEnabled() && view.candidates.getSelectedId() == 1,
              "Installing another document clears comparison state even with reused candidate IDs");
        select(2);
        view.compare.onClick();
        view.session.edit("Remove inactive candidate",
                          [](auto &doc) { doc.variations.erase(doc.variations.begin()); });
        check(!view.compare.isEnabled(),
              "Removing the cached candidate while Original is active invalidates comparison");
        view.session.document = d;
        view.session.selectedIds = {d.selectedLayer};
        view.refresh();
        auto layerId = view.session.document.selectedLayer;
        addMacroMapping(view.session.document.activeMix(), 0,
                        {{layerId, {}, "gain"}, -20, 0, "linear", false});
        view.session.document.activeMix().performance.macros[0].enabled = true;
        view.refresh();
        juce::Slider *gain = nullptr;
        for (auto *c : view.controls)
            if (auto *v = dynamic_cast<juce::Slider *>(c); v && v->getTitle() == "Layer gain (dB)")
                gain = v;
        check(gain && std::abs(gain->getValue() + 10) < 1e-8,
              "Inspector shows the effective macro-controlled value");
        auto base = view.session.selectedLayer()->gainDb;
        gain->setValue(base, juce::sendNotificationSync);
        check(!performanceOwns(view.session.document.activeMix(), {layerId, {}, "gain"}),
              "Editing back to the unchanged base value explicitly unlinks the macro target");
        view.session.undo();
        check(performanceOwns(view.session.document.activeMix(), {layerId, {}, "gain"}),
              "Undo restores inspector mapping ownership");
        view.session.document = d;
        view.refresh();
        view.inspectorOpen = true;
        std::set<ActionIcon> symbols{view.snapOptions.renderedIcon(), view.inputOptions.renderedIcon(),
                                     view.variationSettings.renderedIcon(), view.dragOriginal.renderedIcon(),
                                     view.dragOutput.renderedIcon(), view.takeOptions.renderedIcon(),
                                     view.addPrint.renderedIcon(), view.addTrackButton.renderedIcon(),
                                     ActionIcon::settings};
        check(symbols.size() == 9, "Edit tools, files, track creation and settings are distinguishable");
        for (int width : {688, 774})
        {
            view.setSize(width, 648);
            auto inside = view.getLocalBounds();
            for (auto *b : std::initializer_list<IconButton *>{&view.newButton,
                                                               &view.openButton,
                                                               &view.saveButton,
                                                               &view.recover,
                                                               &view.undoButton,
                                                               &view.redoButton,
                                                               &view.add,
                                                               &view.duplicate,
                                                               &view.remove,
                                                               &view.up,
                                                               &view.down,
                                                               &view.inspect,
                                                               &view.zoomIn,
                                                               &view.zoomOut,
                                                               &view.verticalIn,
                                                               &view.verticalOut,
                                                               &view.fitAll,
                                                               &view.fitSelected,
                                                               &view.snap,
                                                               &view.snapOptions,
                                                               &view.scrub,
                                                               &view.generate,
                                                               &view.variationSettings,
                                                               &view.compare,
                                                               &view.keep,
                                                               &view.rename,
                                                               &view.discard,
                                                               &view.dragOriginal,
                                                               &view.dragOutput})
                check(inside.contains(b->getBounds()),
                      "Minimum-size toolbar/output targets remain inside the Designer");
            check(view.canvasViewport.getRight() < view.inspectorViewport.getX(),
                  "Minimum layout keeps Browser-side canvas separate from Inspector");
        }
        auto legacyDocument = view.session.document;
        view.session.edit("Materialize QA tracks",
                          [](auto &document)
                          {
                              enableTrackSchema(document.activeMix());
                              document.selectedLayer.clear();
                              document.selectedTrack = addTrack(document.activeMix(), TrackKind::audio);
                          });
        view.refresh();
        for (auto &g : view.groups)
        {
            if (g.name == "LAYER" || g.name == "SOURCE & TIMING" || g.name == "MIX" || g.name == "FADES")
                check(!g.header->isVisible(), "Empty Track hides clip-only Inspector groups");
            if (g.name == "TRACK INSERTS")
                check(g.header->isVisible(), "Empty Track exposes real insert owner immediately");
        }
        auto audioId = view.session.document.selectedTrack;
        auto currentName = [&] { return findTrack(view.session.document.activeMix(), audioId)->name; };
        const auto originalName = currentName();
        juce::Label *name = nullptr;
        for (auto *header : view.tracks->getChildren())
            for (auto *part : header->getChildren())
                if (auto *label = dynamic_cast<juce::Label *>(part);
                    label && label->isEditable() && label->getText() == originalName)
                    name = label;
        check(name != nullptr, "Visible audio header has an editable name");
        check(view.tracks->keyPressed(juce::KeyPress(juce::KeyPress::F2Key)) &&
                  name->getCurrentTextEditor() != nullptr,
              "F2 opens the selected track name editor");
        name->getCurrentTextEditor()->setText("  Hall Foley  ", false);
        for (int tick = 0; tick < 15; ++tick)
            view.tracks->transportTick();
        view.refresh();
        check(name->isBeingEdited() && name->getText(true) == "  Hall Foley  " && currentName() == originalName,
              "Transport ticks and inspector refresh keep the uncommitted track name in focus");
        view.commitNames();
        check(!name->isBeingEdited() && currentName() == "Hall Foley" && name->getText() == currentName(),
              "Save commits and trims the track name");
        view.session.undo();
        check(currentName() == originalName, "Track rename takes one Undo");
        view.session.redo();
        check(currentName() == "Hall Foley", "Redo restores the track name");
        auto revision = view.session.document.revision;
        name->showEditor();
        name->getCurrentTextEditor()->setText("   ", false);
        name->hideEditor(false);
        check(name->getText() == "Hall Foley" && currentName() == "Hall Foley" &&
                  view.session.document.revision == revision,
              "Whitespace-only names restore the original with no history entry");
        name->showEditor();
        name->getCurrentTextEditor()->setText("Rejected", false);
        name->hideEditor(true);
        check(name->getText() == "Hall Foley" && currentName() == "Hall Foley",
              "Cancel discards the proposed name");
        auto midiDocument = view.session.document;
        auto midiOwner = addTrack(midiDocument.activeMix(), TrackKind::midiInstrument);
        auto midiId = createMidiClip(midiDocument, midiOwner, 0);
        view.session.document = midiDocument;
        view.refresh();
        auto rows = visibleTracks(view.session.document.activeMix());
        auto at = std::find(rows.begin(), rows.end(), midiOwner);
        auto point = juce::Point<float>(view.tracks->viewport.x(24000, 48000),
                                        28.f + (float)(at - rows.begin()) * 86 + 35);
        auto event = juce::MouseEvent(
            juce::Desktop::getInstance().getMainMouseSource(), point, {}, 1, 0, 0, 0, 0, view.tracks.get(),
            view.tracks.get(), juce::Time::getCurrentTime(), point, juce::Time::getCurrentTime(), 1, false);
        view.session.document.selectedMidiClip.clear();
        view.tracks->mouseDown(event);
        view.tracks->mouseUp(event);
        check(view.session.document.selectedMidiClip == midiId,
              "Actual MIDI canvas pointer selects clip independently of Track selection");
        view.tracks->mouseDoubleClick(event);
        check(view.midiEditorOpen && view.midiEditor->isVisible(),
              "Actual MIDI canvas double-click opens visible contextual piano roll");
        auto onlyMidi = midiDocument;
        onlyMidi.activeMix().layers.clear();
        view.session.document = onlyMidi;
        view.refresh();
        check(view.render.isEnabled() && view.recordTake.isEnabled(),
              "Final view reconciliation allows MIDI-only Render and frozen Perform recording");
        view.midiEditorOpen = false;
        view.session.document = midiDocument;
        view.setPerformMode(false);
        view.setSize(688, 680);
        view.mixerButton.onClick();
        check(view.mixer->isVisible() && view.mixer->getBottom() <= view.getHeight() - 204,
              "Docked mixer fits the native Edit layout");
        std::function<juce::Slider *(juce::Component &)> findFader = [&](juce::Component &part) -> juce::Slider *
        {
            if (auto *slider = dynamic_cast<juce::Slider *>(&part);
                slider && slider->getTitle() == "Volume for Master")
                return slider;
            for (auto *child : part.getChildren())
                if (auto *found = findFader(*child))
                    return found;
            return nullptr;
        };
        auto *mixFader = findFader(*view.mixer);
        const auto oldGain = view.session.document.activeMix().masterDb;
        check(mixFader != nullptr && std::abs(mixFader->getValue() - oldGain) < 1e-8, "Mixer reads canonical Master fader");
        mixFader->setValue(-14, juce::sendNotificationSync);
        check(std::abs(view.session.document.activeMix().masterDb + 14.) < 1e-8, "Mixer edits canonical Master fader");
        view.session.undo();
        check(view.session.document.activeMix().masterDb == oldGain && std::abs(mixFader->getValue() - oldGain) < 1e-8,
              "Undo updates mixer from canonical model");
        view.session.redo();
        check(std::abs(mixFader->getValue() + 14.) < 1e-8, "Redo updates mixer fader");
        view.mixerButton.onClick();
        view.session.document = legacyDocument;
        view.refresh();
        select(2);
        view.compare.onClick();
        view.useWorkspaceShell();
        view.setSize(1040, 680);
        check(!view.saveButton.isVisible() && view.saveButton.getBounds().isEmpty() &&
                  view.undoButton.isVisible() && view.redoButton.isVisible(),
              "Workspace header owns Save while Edit retains the local history actions");
        view.session.open(saved);
        check(view.session.transitionPending() && view.lastComparison.isEmpty() && !view.compare.isEnabled(),
              "Same-ID document reopening clears return state during the transition");
    }
};
} // namespace sp
void runViewCommandTests(const juce::File &parent, const juce::File &application)
{
    juce::ScopedJuceInitialiser_GUI gui;
    auto directory = parent.getChildFile(juce::Uuid().toString());
    directory.createDirectory();
    auto sources = directory.getChildFile("Sources");
    sources.createDirectory();
    auto first = sources.getChildFile("QA-original-48k-stereo.wav"),
         second = sources.getChildFile("QA-layer-48k-stereo.wav");
    tone(first, 330);
    tone(second, 880);
    sp::DesignDocument doc;
    doc.name = "SoundPlus Resolve Delivery QA";
    doc.outputFolder = directory.getChildFile("Renders").getFullPathName();
    auto a = sp::makeDesignLayer(sp::inspectDesignSource(first), 0, 96000, true),
         b = sp::makeDesignLayer(sp::inspectDesignSource(second), 0, 96000, true);
    a.gainDb = -6;
    b.gainDb = -9;
    b.placement = 24000;
    a.fadeIn = a.fadeOut = b.fadeIn = b.fadeOut = 480;
    doc.original.layers = {a, b};
    doc.selectedLayer = b.id;
    doc.renderSettings.tailSeconds = .5;
    doc.renderSettings.bits = 24;
    sp::DesignVariation va, vb;
    va.name = "Candidate A";
    vb.name = "Candidate B";
    va.mix = vb.mix = doc.original;
    va.mix.layers[0].gainDb = -12;
    vb.mix.layers[1].gainDb = -15;
    doc.variations = {va, vb};
    auto saved = directory.getChildFile("delivery-qa.soundplus");
    sp::saveDesignAtomic(saved, doc);
    auto alternate = doc;
    alternate.id = juce::Uuid().toString();
    alternate.name = "SoundPlus Alternate Comparison QA";
    auto alternateFile = directory.getChildFile("comparison-other.soundplus");
    sp::saveDesignAtomic(alternateFile, alternate);
    {
        sp::AudioClient audio(application);
        juce::PropertiesFile prefs(directory.getChildFile("interface.settings"), sp::ui::preferenceOptions());
        sp::DesignerView view(directory.getChildFile("library.sqlite"), audio, prefs);
        sp::DesignerViewTestAccess::run(view, doc, saved);
    }
    auto info = juce::var(new juce::DynamicObject());
    info.getDynamicObject()->setProperty("design", saved.getFullPathName());
    info.getDynamicObject()->setProperty("alternateDesign", alternateFile.getFullPathName());
    info.getDynamicObject()->setProperty("sources", sources.getFullPathName());
    info.getDynamicObject()->setProperty("checks", checks);
    parent.getChildFile("latest.json").replaceWithText(juce::JSON::toString(info));
    std::cout << "PASS actual view comparison, model toggles and minimum geometry: " << checks << " checks\n";
}
