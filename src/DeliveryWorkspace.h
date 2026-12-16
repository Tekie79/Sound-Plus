#pragma once
#include "DesignerView.h"
#include "OutputVerification.h"

namespace sp
{
class DeliveryWorkspace final : public juce::Component, private juce::Timer
{
  public:
    explicit DeliveryWorkspace(DesignerView &view) : designer(view)
    {
        setTitle("Deliver workspace");
        addAndMakeVisible(settingsViewport);
        settingsViewport.setScrollBarsShown(true, false);
        history.setTitle("Finalized exports");
        for (auto *c : std::initializer_list<juce::Component *>{&history, &render, &selection, &stems,
                                                                 &folder, &reveal, &drag, &preview, &cancel, &status})
            addAndMakeVisible(c);
        render.onClick = [this] { designer.session.render(); };
        selection.onClick = [this] { designer.session.render(true); };
        stems.onClick = [this] { designer.exportStems(stems); };
        folder.onClick = [this] { designer.exportFolderFromShell(); };
        preview.onClick = [this] { designer.session.play(); };
        cancel.onClick = [this] { designer.session.cancelRender(); };
        history.onChange = [this]
        {
            auto index = history.getSelectedId() - 1;
            auto &outputs = designer.session.document.outputs;
            if (juce::isPositiveAndBelow(index, (int)outputs.size()))
                designer.session.chooseOutput(outputs[(size_t)index].path);
            timerCallback();
        };
        reveal.onClick = [this] { designer.session.lastOutput.revealToUser(); };
        drag.setIcon(ActionIcon::outputDisc);
        drag.resolveFile = [this] { return verified ? designer.session.lastOutput : juce::File(); };
        drag.resolveFiles = [this]
        {
            for (const auto &output : designer.session.document.outputs)
                if (verified && output.path == designer.session.lastOutput.getFullPathName() &&
                    stamp.isNotEmpty() && stamp == receiptStamp(output))
                    return outputFiles(output);
            return juce::StringArray{};
        };
        status.setTitle("Export status");
        render.setPrimary();
        render.setIconSize(18);
        addAndMakeVisible(comparison);
        comparison.setTitle("Saved export comparison");
        comparison.setFont(juce::FontOptions(14.f));
        addAndMakeVisible(verification);
        verification.setTitle("File verification");
    }

    void enter()
    {
        resetSettings();
        signature.clear();
        comparisonKey.clear();
        stamp.clear();
        verified = false;
        timerCallback();
        startTimerHz(5);
    }
    void leave() { stopTimer(); }
    void paint(juce::Graphics &g) override
    {
        g.fillAll(ui::background);
        for (auto r : {settingsCard, outputCard, savedCard})
        {
            g.setColour(ui::surface);
            g.fillRoundedRectangle(r.toFloat(), 12);
            g.setColour(ui::line);
            g.drawRoundedRectangle(r.toFloat().reduced(.5f), 12, 1);
        }
        auto line = [&](auto r, int top, const juce::String &content, float size, juce::Colour ink)
        {
            g.setColour(ink);
            g.setFont(juce::FontOptions(size, size > 16 ? juce::Font::bold : juce::Font::plain));
            g.drawText(content, r.reduced(18, 0).withTrimmedTop(top).withHeight(34),
                       juce::Justification::centredLeft, true);
        };
        line(settingsCard, 10, "Export settings", 18, ui::text);
        auto &d = designer.session.document;
        auto &s = d.renderSettings;
        auto *take = selectedTake(d);
        const auto end = s.last < 0 ? mixDuration(d.activeMix(), d.sampleRate) : s.last;
        double duration = take ? take->outputFrames / take->captureRate : std::max(0., (end - s.first) / d.sampleRate);
        auto format = juce::String(s.sampleRate / 1000., 1) + " kHz    /    " +
                      juce::String(s.bits) + (s.bits == 32 ? " float" : " bit") + "    /    ";
        format += s.layout == "same" ? layoutName(d.activeMix().layout) :
                  s.layout.isNotEmpty() ? s.layout : juce::String(s.channels) + " ch";
        format += s.splitMono ? "    /    Split mono" : s.aiffCopy ? "    /    WAV + AIFF" : "    /    WAV";
        line(outputCard, 12, take ? "CURRENT TAKE" : "CURRENT MIX", 14, ui::accent);
        line(outputCard, 54, juce::String(duration + s.tailSeconds, 3) + " s", 30, ui::text);
        line(outputCard, 88, juce::String(duration, 3) + " s audio   +   " +
             juce::String(s.tailSeconds, 3) + " s tail", 14, ui::muted);
        line(outputCard, 119, format, 15, ui::text);
        line(outputCard, 157, designer.session.outputFolder().getFullPathName(), 13, ui::muted);
        line(savedCard, 11, "SAVED EXPORTS", 14, ui::accent);
        line(savedCard, 151, "Drag sends the selected file or split set. Play previews the current mix.", 13, ui::muted);
    }
    void resized() override
    {
        auto area = getLocalBounds().reduced(20);
        settingsCard = area.removeFromLeft(std::min(416, area.getWidth() / 2)).withTrimmedRight(12);
        outputCard = area.removeFromTop(292);
        area.removeFromTop(14);
        savedCard = area.removeFromTop(204);
        settingsViewport.setBounds(settingsCard.reduced(12, 0).withTrimmedTop(50).withTrimmedBottom(12));
        auto files = savedCard.reduced(18, 0).withTrimmedTop(55).withHeight(36);
        drag.setBounds(files.removeFromRight(40));
        reveal.setBounds(files.removeFromRight(40));
        history.setBounds(files.withTrimmedRight(7));
        comparison.setBounds(savedCard.reduced(14, 0).withTrimmedTop(97).withHeight(26));
        verification.setBounds(savedCard.reduced(14, 0).withTrimmedTop(123).withHeight(26));
        auto actions = outputCard.reduced(18, 0).withTrimmedTop(200).withHeight(38);
        render.setBounds(actions.removeFromLeft(160));
        actions.removeFromLeft(8);
        selection.setBounds(actions.removeFromLeft(100));
        actions.removeFromLeft(8);
        stems.setBounds(actions.removeFromLeft(80));
        actions.removeFromLeft(8);
        folder.setBounds(actions.removeFromLeft(38));
        preview.setBounds(actions.removeFromLeft(38));
        cancel.setBounds(actions.removeFromLeft(38));
        status.setBounds(outputCard.reduced(14, 0).withTrimmedTop(248).withHeight(30));
    }

  private:
    DesignerView &designer;
    juce::Viewport settingsViewport;
    juce::ComboBox history;
    juce::Label status, comparison, verification;
    IconButton render{"Render design", ActionIcon::render, true};
    ui::TextActionButton selection{"Selection"}, stems{"Stems"};
    IconButton folder{"Choose output folder", ActionIcon::folder};
    IconButton reveal{"Reveal in Finder", ActionIcon::open};
    IconButton preview{"Play design", ActionIcon::play};
    IconButton cancel{"Cancel render", ActionIcon::cancel};
    ui::FileDragButton drag{"Drag verified export"};
    juce::Rectangle<int> settingsCard, outputCard, savedCard;
    juce::String stamp, comparisonKey, fingerprint;
    bool verified = false;
    SerialWorker checks;

    void inspect(const DesignDocument &d, const DesignOutput *o)
    {
        auto key = d.id + "/" + juce::String(d.revision) + "/" + d.activeVariation + "/" + d.activeTake;
        if (comparisonKey != key)
        {
            comparisonKey = key;
            fingerprint = d.activeTake.isEmpty() ? renderFingerprint(d) : juce::String();
        }
        bool known = o && o->mixFingerprint.isNotEmpty();
        bool match = known && o->mixFingerprint == fingerprint;
        comparison.setColour(juce::Label::textColourId, known && !match ? ui::warning : ui::text);
        comparison.setText(!o ? "Render the mix or select a saved export." :
            !known ? "Saved file   /   Full mix comparison unavailable" :
            match ? "Mix and export settings match" : "Different mix or settings. Render again for the current version.",
            juce::dontSendNotification);
        auto next = o ? receiptStamp(*o) : juce::String();
        if (next == stamp && next.isNotEmpty()) return;
        stamp = next;
        verified = false;
        verification.setColour(juce::Label::textColourId, ui::muted);
        verification.setText(!o ? "" : next.isEmpty() ? "Missing file or incomplete receipt" : "Checking saved audio...",
                             juce::dontSendNotification);
        if (stamp.isEmpty()) return;
        auto safe = juce::Component::SafePointer<DeliveryWorkspace>(this);
        if (!checks.submit([safe, next, output = *o]
        {
            auto ok = verifyOutputReceipt(output, next);
            juce::MessageManager::callAsync([safe, next, ok]
            {
                if (!safe || safe->stamp != next) return;
                safe->verified = ok;
                safe->verification.setColour(juce::Label::textColourId, ok ? ui::accent : ui::danger);
                safe->verification.setText(ok ? "Verified against saved checksum" : "File changed or unreadable. Drag disabled.",
                                           juce::dontSendNotification);
            });
        })) stamp.clear();
    }
    juce::String signature, settingsContext;

    void resetSettings()
    {
        settingsViewport.setViewedComponent(designer.exportSettings().release(), true);
        settingsContext = designer.session.document.id + "/" + designer.session.document.activeTake;
    }
    void timerCallback() override
    {
        auto &session = designer.session;
        auto &d = session.document;
        if (settingsContext != d.id + "/" + d.activeTake)
            resetSettings();
        auto key = d.id;
        int selected = 0;
        for (int i = 0; i < (int)d.outputs.size(); ++i)
        {
            auto &o = d.outputs[(size_t)i];
            key += "\n" + o.path + (outputFiles(o).isEmpty() ? "missing" : "ready");
            if (session.lastOutput.getFullPathName() == o.path)
                selected = i + 1;
        }
        if (signature != key)
        {
            signature = key;
            history.clear(juce::dontSendNotification);
            for (int i = (int)d.outputs.size() - 1; i >= 0; --i)
            {
                auto &o = d.outputs[(size_t)i];
                bool available = !outputFiles(o).isEmpty();
                history.addItem(juce::File(o.path).getFileName() + (available ? "" : " (missing)"), i + 1);
                history.setItemEnabled(i + 1, available);
            }
        }
        history.setTextWhenNothingSelected(d.outputs.empty() ? "No finalized exports" : "Choose an export");
        history.setSelectedId(selected, juce::dontSendNotification);
        const bool available = selected > 0 && !outputFiles(d.outputs[(size_t)selected - 1]).isEmpty();
        reveal.setEnabled(available);
        inspect(d, selected > 0 ? &d.outputs[(size_t)selected - 1] : nullptr);
        drag.setEnabled(available && verified);
        const auto &mix = d.activeMix();
        const bool ready = !session.rendering && !session.transitionPending() && !session.takeBusy();
        render.setButtonText(d.activeTake.isEmpty() ? "Render Design" : "Render Take");
        render.setEnabled(ready && (d.activeTake.isNotEmpty() || !mix.layers.empty() || hasMidi(mix)));
        preview.setEnabled(!session.transitionPending() && (render.isEnabled() || session.ownsPlayback()));
        const bool stopOnly = d.activeTake.isNotEmpty() || session.inputBusy() || session.midiBusy();
        preview.setIcon(session.ownsPlayback() ? (stopOnly ? ActionIcon::stop : ActionIcon::pause)
                                               : ActionIcon::play);
        preview.setButtonText(session.ownsPlayback() ? (stopOnly ? "Stop playback" : "Pause design")
                              : session.isPaused()   ? "Resume design"
                                                     : "Play design");
        selection.setEnabled(ready && d.activeTake.isEmpty() && session.selectedLayer() != nullptr);
        stems.setEnabled(ready && d.activeTake.isEmpty() && mix.trackSchema);
        cancel.setVisible(session.rendering);
        status.setText(session.rendering ? juce::String("Rendering") : session.message,
                       juce::dontSendNotification);
        repaint(outputCard);
    }
};
} // namespace sp
