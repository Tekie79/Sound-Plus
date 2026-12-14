#pragma once
#include "TrackModel.h"
#include "DesignSession.h"
#include "PluginProcessing.h"
#include "UIComponents.h"
#include "DesignControls.h"
namespace sp
{
class HostedRackView final : public juce::Component
{
  public:
    struct Owner
    {
        juce::String document, variation, layer;
        uint64_t generation = 0;
    };
    friend struct LiveCorrectionTestAccess;
    using PresetChooser = std::function<void(bool, std::function<void(juce::File)>)>;
    using EditorInvoker = std::function<juce::var(juce::var, const juce::File &, const juce::File &,
                                                  const std::function<bool()> &)>;
    HostedRackView(DesignSession &s, bool master, juce::File registry, bool embeddedView = false,
                   EditorInvoker invokeEditor = {}, std::vector<juce::File> discoveryRoots = {},
                   bool discoverAudioUnits = true)
        : session(s), isMaster(master), storage(std::move(registry)), embedded(embeddedView),
          editorInvoker(std::move(invokeEditor)), scanRoots(std::move(discoveryRoots)),
          scanAudioUnits(discoverAudioUnits)
    {
        for (auto *c : std::initializer_list<juce::Component *>{&title, &slots, &add, &remove, &up, &down,
                                                                &bypass, &rackBypass, &transfer, &savePreset,
                                                                &openPreset, &editor, &parameters, &feedback})
            addAndMakeVisible(c);
        title.setText("Inserts", juce::dontSendNotification);
        title.setFont(juce::FontOptions(12.f));
        title.setColour(juce::Label::textColourId, ui::muted);
        feedback.setFont(juce::FontOptions(11.f));
        feedback.setColour(juce::Label::textColourId, ui::muted);
        slots.setTitle(master ? "Master external insert slots" : "Track external insert slots");
        slots.setTextWhenNothingSelected("No external inserts");
        slots.onChange = [this]
        {
            selected = slotId();
            refresh();
        };
        add.onClick = [this] { showChooser(owner); };
        remove.onClick = [this]
        {
            ++*epoch;
            editSlot("Remove external insert",
                     [](auto &rack, size_t at) { rack.slots.erase(rack.slots.begin() + (int)at); });
        };
        up.onClick = [this] { move(-1); };
        down.onClick = [this] { move(1); };
        bypass.setToggleable(true);
        rackBypass.setToggleable(true);
        bypass.onClick = [this]
        {
            editSlot("Bypass external insert",
                     [](auto &rack, size_t at) { rack.slots[at].bypass = !rack.slots[at].bypass; });
        };
        rackBypass.onClick = [this]
        { change(owner, "Bypass external rack", [](auto &rack) { rack.bypass = !rack.bypass; }); };
        transfer.onClick = [this] { showTransfer(owner, selected); };
        editor.onClick = [this] { editNative(); };
        parameters.setToggleable(true);
        parameters.onClick = [this]
        {
            expanded = !expanded;
            refresh();
            if (onHeightChange)
                onHeightChange();
        };
        savePreset.onClick = [this] { preset(true); };
        openPreset.onClick = [this] { preset(false); };
        parameterViewport.setViewedComponent(&parameterContent, false);
        parameterViewport.setScrollBarsShown(true, false);
        addAndMakeVisible(parameterViewport);
    }
    ~HostedRackView() override
    {
        finishSliderGestures();
        for (auto &edit : editors)
            *edit->cancel = true;
        editors.clear();
        ++*epoch;
        ++*availabilityEpoch;
        worker.finish({});
        parameterViewport.setViewedComponent(nullptr, false);
    }
    HostedRack *currentRack()
    {
        return find(owner);
    }
    juce::String slotDescription(int index) const
    {
        return slots.getItemText(index);
    }
    juce::String effectTooltip()
    {
        return slots.getTooltip();
    }
    void selectSlot(const juce::String &id)
    {
        if (selected != id)
        {
            selected = id;
            refresh();
        }
    }
    void chooseEffectFor(const Owner &target, juce::Rectangle<int> anchor)
    {
        showChooser(target, anchor);
    }
    std::function<void()> onHeightChange;
    std::function<void(const Owner &, const juce::String &, int)> onReorder;
    std::function<std::pair<int, int>(const Owner &, const juce::String &)> chainPosition;
    void performEditorAction(const juce::String &layer, const juce::String &id, InsertEditorAction action)
    {
        Owner source{session.document.id, session.document.activeVariation, isMaster ? juce::String() : layer,
                     session.documentGeneration()};
        auto *rack = find(source);
        if ((layer == "master") != isMaster || session.takeBusy() ||
            session.document.activeTake.isNotEmpty() || !rack ||
            std::none_of(rack->slots.begin(), rack->slots.end(), [&](auto &slot) { return slot.id == id; }))
            return;
        if (action == InsertEditorAction::save || action == InsertEditorAction::load)
        {
            juce::Process::makeForegroundProcess();
            preset(action == InsertEditorAction::save, source, id);
        }
        else if (!layer.startsWith("instrument:"))
        {
            if (action == InsertEditorAction::transfer)
            {
                juce::Process::makeForegroundProcess();
                showTransfer(source, id);
            }
            else if (onReorder &&
                     (action == InsertEditorAction::earlier || action == InsertEditorAction::later))
                onReorder(source, id, action == InsertEditorAction::earlier ? -1 : 1);
        }
    }
    void openSelectedEditor()
    {
        editNative();
    }
    void bind(const juce::String &layer)
    {
        Owner next{session.document.id, session.document.activeVariation, isMaster ? juce::String() : layer,
                   session.documentGeneration()};
        if (next.document != owner.document || next.variation != owner.variation ||
            next.generation != owner.generation)
            ++*epoch;
        if (next.document != owner.document || next.variation != owner.variation ||
            next.layer != owner.layer || next.generation != owner.generation)
        {
            selected.clear();
            parameterKey.clear();
            parsed.clear();
            feedback.setText({}, juce::dontSendNotification);
        }
        owner = next;
        refresh();
    }
    void refresh()
    {
        reconcileEditors();
        auto *rack = find(owner);
        probeAvailability(rack);
        bool editable = rack && !session.takeBusy() && session.document.activeTake.isEmpty();
        slots.clear(juce::dontSendNotification);
        int index = 0;
        juce::Array<juce::var> identities;
        if (rack)
            for (auto &slot : rack->slots)
                identities.add(parsedSettings(slot)["plugin"]);
        auto names = pluginDisplayNames(identities);
        if (rack)
            for (size_t i = 0; i < rack->slots.size(); ++i)
            {
                auto &slot = rack->slots[i];
                auto settings = parsedSettings(slot);
                auto p = settings["plugin"];
                slots.addItem(
                    names[(int)i] + (slot.bypass ? juce::String::fromUTF8(" · bypassed") : "") +
                        (availability[slot.id].isNotEmpty() ? juce::String::fromUTF8(" · unavailable") : ""),
                    (int)i + 1);
                if (slot.id == selected)
                    index = (int)i + 1;
            }
        if (!index && rack && !rack->slots.empty())
            index = 1;
        slots.setSelectedId(index, juce::dontSendNotification);
        selected = slotId();
        std::set<juce::String> retained;
        if (rack)
            for (auto &slot : rack->slots)
                retained.insert(slot.id);
        for (auto i = parsed.begin(); i != parsed.end();)
            if (!retained.contains(i->first))
                i = parsed.erase(i);
            else
                ++i;
        bool has = index > 0;
        add.setEnabled(editable && rack->slots.size() < 8);
        remove.setEnabled(editable && has);
        up.setEnabled(editable && index > 1);
        down.setEnabled(editable && has && index < (int)rack->slots.size());
        if (chainPosition)
        {
            auto [position, count] = chainPosition(owner, selected);
            up.setEnabled(editable && position > 0);
            down.setEnabled(editable && position >= 0 && position + 1 < count);
        }
        for (auto *b : {&bypass, &transfer, &savePreset, &openPreset, &editor, &parameters})
            b->setEnabled(editable && has);
        rackBypass.setEnabled(editable && rack && !rack->slots.empty());
        rackBypass.setToggleState(rack && rack->bypass, juce::dontSendNotification);
        bypass.setToggleState(has && !rack->slots[(size_t)index - 1].bypass, juce::dontSendNotification);
        bypass.setTooltip(has && rack->slots[(size_t)index - 1].bypass ? "Enable effect" : "Bypass effect");
        if (has && availability[selected].isNotEmpty())
        {
            editor.setEnabled(false);
            feedback.setText(availability[selected], juce::dontSendNotification);
        }
        else if (feedback.getText().startsWith("Missing plug-in") ||
                 feedback.getText().startsWith("Unsupported architecture"))
            feedback.setText({}, juce::dontSendNotification);
        auto settings = has ? parsedSettings(rack->slots[(size_t)index - 1]) : juce::var();
        auto p = settings["plugin"];
        slots.setTooltip(p["vendor"].toString() + juce::String::fromUTF8(" · ") + pluginFormatLabel(p) +
                         "\n" + p["path"].toString() +
                         (has && availability[selected].isNotEmpty() ? "\n" + availability[selected] : "") +
                         (has && rack->slots[(size_t)index - 1].bypass ? "\nBypassed" : ""));
        auto params = settings["parameters"];
        auto key = owner.document + owner.variation + owner.layer +
                   juce::String((juce::int64)owner.generation) + selected +
                   settings["plugin"]["id"].toString() + settings["plugin"]["fingerprint"].toString() + ":" +
                   pluginParameterSchemaSignature(params);
        if (key != parameterKey)
        {
            finishSliderGestures();
            sliders.clear();
            labels.clear();
            parameterKey = key;
            if (auto *list = params.getArray())
                for (auto &p : *list)
                {
                    if (sliders.size() >= 512)
                        break;
                    auto target = owner;
                    auto id = selected;
                    int parameter = (int)p["index"];
                    auto *label = labels.add(new juce::Label());
                    label->setText(p["name"].toString(), juce::dontSendNotification);
                    label->setColour(juce::Label::textColourId, ui::muted);
                    label->setFont(juce::FontOptions(11.f));
                    parameterContent.addAndMakeVisible(label);
                    auto *v = sliders.add(new juce::Slider());
                    v->setSliderStyle(juce::Slider::LinearHorizontal);
                    v->setTextBoxStyle(juce::Slider::TextBoxRight, false, 65, 22);
                    v->setRange(0, 1, .0001);
                    v->setScrollWheelEnabled(false);
                    v->setTitle("External insert / " + p["name"].toString() + " (normalized)");
                    parameterContent.addAndMakeVisible(v);
                    auto recording = std::make_shared<bool>(false);
                    auto manual = std::make_shared<bool>(false);
                    auto native = p["stableId"].toString();
                    v->onDragStart = [this, target, id, native, recording, manual]
                    {
                        *recording = session.hostedTouch(id, native, target.generation, 0);
                        if (!*recording)
                        {
                            *manual = true;
                            session.beginGesture();
                        }
                    };
                    v->onDragEnd = [this, target, id, native, recording, manual]
                    {
                        if (*recording)
                            session.hostedTouch(id, native, target.generation, 2);
                        else if (*manual)
                            session.endGesture();
                        *recording = *manual = false;
                    };
                    sliderEnds.push_back(v->onDragEnd);
                    v->onValueChange = [this, slider = juce::Component::SafePointer<juce::Slider>(v), target,
                                        id, parameter, native, recording,
                                        schema = pluginParameterSchemaSignature(params)]
                    {
                        if (updating || !slider)
                            return;
                        double value = slider->getValue();
                        if (*recording)
                        {
                            session.hostedTouch(id, native, target.generation, 1, (float)value);
                            return;
                        }
                        if (session.hostedTouch(id, native, target.generation, 0))
                        {
                            session.hostedTouch(id, native, target.generation, 1, (float)value);
                            session.hostedTouch(id, native, target.generation, 2);
                            return;
                        }
                        change(target, "Adjust external insert",
                               [&](auto &rack)
                               {
                                   for (auto &slot : rack.slots)
                                       if (slot.id == id)
                                       {
                                           auto s = juce::JSON::parse(slot.settings);
                                           if (pluginParameterSchemaSignature(s["parameters"]) != schema)
                                               return;
                                           if (auto *a = s["parameters"].getArray())
                                               for (auto &p : *a)
                                                   if ((int)p["index"] == parameter)
                                                       p.getDynamicObject()->setProperty("value", value);
                                           slot.settings = juce::JSON::toString(s, true);
                                       }
                               });
                    };
                }
        }
        updating = true;
        for (int i = 0; i < sliders.size(); ++i)
        {
            auto p = params[i];
            auto *v = sliders[i];
            if (!v->isMouseButtonDown())
                v->setValue((double)p["value"], juce::dontSendNotification);
            v->setEnabled(editable);
            v->setTooltip("Normalized host value. Plugin-reported text at preparation: " +
                          p["text"].toString());
        }
        title.setVisible(!embedded);
        slots.setVisible(!embedded && has);
        add.setVisible(!embedded);
        const bool instrument = owner.layer.startsWith("instrument:");
        for (auto *b : {&remove, &bypass, &editor})
            b->setVisible(has && !embedded);
        for (auto *b : {&up, &down, &transfer})
            b->setVisible(has && expanded && !instrument);
        rackBypass.setVisible(has && expanded && !instrument &&
                              (rack->bypass || (!onReorder && rack->slots.size() > 1)));
        savePreset.setVisible(has && expanded);
        openPreset.setVisible(has && expanded);
        parameters.setVisible(has);
        parameters.setEnabled(has);
        parameters.setToggleState(expanded, juce::dontSendNotification);
        parameters.setButtonText("Plug-in controls");
        parameters.setTooltip(expanded ? "Hide plug-in controls" : "Show plug-in controls");
        parameters.setLabelVisible(!expanded);
        parameterViewport.setVisible(expanded && !sliders.isEmpty());
        if (session.liveInsertProblem(selected).isNotEmpty())
            feedback.setText(juce::String::fromUTF8("Unavailable · use editor to reconnect"), juce::dontSendNotification);
        else if (feedback.getText() == juce::String::fromUTF8("Unavailable · use editor to reconnect"))
            feedback.setText("Live", juce::dontSendNotification);
        updating = false;
        title.setText("Inserts", juce::dontSendNotification);
        feedback.setTooltip("Effects run in the displayed insert order; Track and Master remain separate. "
                            "Read/Touch uses the owning track lane. Perform takes freeze existing curves; "
                            "native-editor gestures during take recording are not added to that take.");
        resized();
        reportHeight();
    }
    int preferredHeight() const
    {
        return (embedded ? 0 : 50) + (selected.isNotEmpty() ? 32 : 0) +
               (selected.isNotEmpty() && expanded && !embedded ? 32 : 0) +
               (feedback.getText().isNotEmpty() && (expanded || selected.isEmpty()) ? 24 : 0) +
               (selected.isNotEmpty() && expanded && !sliders.isEmpty() ? 132 : 0);
    }
    void resized() override
    {
        auto r = getLocalBounds();
        if (!embedded)
        {
            title.setBounds(r.removeFromTop(22));
            auto row = r.removeFromTop(28);
            slots.setBounds(row.removeFromLeft(std::max(70, row.getWidth() - 30)));
            add.setBounds(row);
        }
        if (selected.isNotEmpty())
        {
            auto row = r.removeFromTop(32);
            if (!embedded)
            {
                bypass.setBounds(row.removeFromLeft(32).reduced(2));
                remove.setBounds(row.removeFromRight(32).reduced(2));
                editor.setBounds(row.removeFromRight(32).reduced(2));
            }
            parameters.setBounds(row.removeFromLeft(expanded ? 32 : 144).reduced(2));
            if (expanded)
            {
                if (!embedded)
                    row = r.removeFromTop(32);
                for (auto *b : {&down, &up, &transfer, &rackBypass, &openPreset, &savePreset})
                    if (b->isVisible())
                        b->setBounds(row.removeFromRight(32).reduced(2));
            }
            else
                feedback.setBounds(row);
        }
        if (selected.isEmpty() || expanded)
            feedback.setBounds(r.removeFromTop(feedback.getText().isNotEmpty() ? 24 : 0));
        parameterViewport.setBounds(r);
        int width = std::max(80, r.getWidth() - 14);
        parameterContent.setSize(width, sliders.size() * 46);
        for (int i = 0; i < sliders.size(); ++i)
        {
            labels[i]->setBounds(0, i * 46, width, 17);
            sliders[i]->setBounds(0, i * 46 + 17, width, 28);
        }
    }

  private:
    DesignSession &session;
    bool isMaster, embedded;
    juce::File storage;
    Owner owner;
    int reportedHeight = -1;
    void reportHeight()
    {
        auto height = preferredHeight();
        if (height != reportedHeight)
        {
            reportedHeight = height;
            if (onHeightChange)
                onHeightChange();
        }
    }

    EditorInvoker editorInvoker;
    struct EditorTask
    {
        Owner owner;
        juce::String slot;
        std::shared_ptr<std::atomic<bool>> cancel = std::make_shared<std::atomic<bool>>(false);
        std::shared_ptr<std::atomic<bool>> done = std::make_shared<std::atomic<bool>>(false);
        SerialWorker worker;
    };
    std::vector<std::unique_ptr<EditorTask>> editors;
    void reconcileEditors()
    {
        for (auto &edit : editors)
        {
            auto *rack = find(edit->owner);
            if (!rack || std::none_of(rack->slots.begin(), rack->slots.end(),
                                      [&](auto &slot) { return slot.id == edit->slot; }))
                *edit->cancel = true;
        }
        std::erase_if(editors, [](auto &edit) { return edit->done->load(); });
    }
    SerialWorker worker;
    std::vector<juce::File> scanRoots;
    bool scanAudioUnits = true;
    std::shared_ptr<std::atomic<uint64_t>> epoch = std::make_shared<std::atomic<uint64_t>>(0);
    juce::Label title, feedback;
    void showFeedback(const Owner &target, const juce::String &message)
    {
        if (target.document == owner.document && target.variation == owner.variation &&
            target.layer == owner.layer && target.generation == owner.generation)
        {
            feedback.setText(message, juce::dontSendNotification);
            feedback.setTooltip(message);
            resized();
            reportHeight();
        }
    }
    juce::ComboBox slots;
    IconButton add{"Add external insert", ActionIcon::addEffect},
        remove{"Remove external insert", ActionIcon::trash}, up{"Move external insert up", ActionIcon::up},
        down{"Move external insert down", ActionIcon::down},
        bypass{"Effect enabled", ActionIcon::effectEnabled},
        rackBypass{"Bypass external rack", ActionIcon::processing},
        transfer{"Copy or move external insert", ActionIcon::duplicate},
        savePreset{"Save insert preset", ActionIcon::save},
        openPreset{"Open insert preset", ActionIcon::open},
        editor{"Open or focus live editor", ActionIcon::openPlugin},
        parameters{"Show external insert parameters", ActionIcon::chevron};
    juce::Viewport parameterViewport;
    juce::Component parameterContent;
    std::vector<std::function<void()>> sliderEnds;
    void finishSliderGestures()
    {
        auto ends = std::move(sliderEnds);
        sliderEnds.clear();
        for (auto &end : ends)
            end();
    }
    juce::OwnedArray<juce::Slider> sliders;
    juce::OwnedArray<juce::Label> labels;
    std::map<juce::String, std::pair<juce::String, juce::var>> parsed;
    juce::var parsedSettings(const HostedSlot &slot)
    {
        auto &cache = parsed[slot.id];
        if (cache.first != slot.settings)
        {
            cache.first = slot.settings;
            cache.second = juce::JSON::parse(slot.settings);
        }
        return cache.second;
    }
    std::map<juce::String, juce::String> availability;
    std::shared_ptr<std::atomic<uint64_t>> availabilityEpoch = std::make_shared<std::atomic<uint64_t>>(0);
    juce::String availabilityKey;
    double availabilityChecked = 0;
    bool availabilityPending = false;
    void probeAvailability(HostedRack *rack)
    {
        struct Probe
        {
            juce::String id, path, architecture;
        };
        std::vector<Probe> probes;
        juce::String key =
            owner.document + owner.variation + owner.layer + juce::String((juce::int64)owner.generation);
        if (rack)
            for (auto &slot : rack->slots)
            {
                auto plugin = parsedSettings(slot)["plugin"];
                auto path = plugin["format"].toString() == "AudioUnit" ? plugin["bundle"].toString()
                                                                       : plugin["path"].toString();
                probes.push_back({slot.id, path, plugin["architecture"].toString()});
                key += slot.id + path + plugin["fingerprint"].toString();
            }
        auto now = juce::Time::getMillisecondCounterHiRes();
        if (key != availabilityKey)
        {
            availabilityKey = key;
            availability.clear();
            availabilityPending = false;
            ++*availabilityEpoch;
            availabilityChecked = 0;
        }
        if (availabilityPending || now - availabilityChecked < 2000 || probes.empty())
            return;
        availabilityChecked = now;
        availabilityPending = true;
        auto gate = availabilityEpoch;
        auto serial = ++*gate;
        juce::Component::SafePointer<HostedRackView> safe(this);
        if (!worker.submit(
                [safe, probes, gate, serial]
                {
                    std::map<juce::String, juce::String> result;
                    for (auto &p : probes)
                    {
                        if (gate->load() != serial)
                            return;
                        if (p.path.isEmpty() || !juce::File(p.path).exists())
                            result[p.id] = "Missing plug-in / saved state retained";
                        else if (p.architecture.isNotEmpty() && !p.architecture.contains("arm64"))
                            result[p.id] = "Unsupported architecture / no bridge";
                    }
                    juce::MessageManager::callAsync(
                        [safe, result, gate, serial]
                        {
                            if (!safe || gate->load() != serial)
                                return;
                            safe->availabilityPending = false;
                            safe->availability = result;
                            safe->refresh();
                        });
                }))
            availabilityPending = false;
    }
    juce::String selected, parameterKey;
    bool updating = false, expanded = false;
    std::unique_ptr<juce::FileChooser> fileChooser;
    HostedRack *find(const Owner &o)
    {
        if (o.generation != session.documentGeneration() || o.document != session.document.id ||
            o.variation != session.document.activeVariation)
            return nullptr;
        if (o.layer.isEmpty())
            return isMaster ? &session.document.activeMix().inserts.hosted : nullptr;
        if (auto *c = ownerInserts(session.document.activeMix(), o.layer))
            return &c->hosted;
        return nullptr;
    }
    ChannelLayout bus(const Owner &o)
    {
        auto &mix = session.document.activeMix();
        if (o.layer.startsWith("instrument:"))
            if (auto *t = findTrack(mix, o.layer.substring(11)))
                return t->layout;
        if (auto *t = findTrack(mix, o.layer))
            return t->layout;
        if (mix.layout.id.isEmpty())
            return channelLayout("stereo-v1");
        if (o.layer.isEmpty())
            return mix.layout;
        for (auto &l : mix.layers)
            if (l.id == o.layer)
                return l.routing.interpretation;
        return {};
    }
    juce::String slotId()
    {
        auto *r = find(owner);
        int i = slots.getSelectedId() - 1;
        return r && juce::isPositiveAndBelow(i, (int)r->slots.size()) ? r->slots[(size_t)i].id
                                                                      : juce::String();
    }
    void change(const Owner &o, const juce::String &label, std::function<void(HostedRack &)> fn)
    {
        if (!find(o) || session.takeBusy() || session.document.activeTake.isNotEmpty())
            return;
        session.edit(label,
                     [&](auto &)
                     {
                         if (auto *rack = find(o))
                         {
                             fn(*rack);
                             if (o.layer.startsWith("instrument:") && rack->slots.empty())
                             {
                                 if (auto *t = findTrack(session.document.activeMix(), o.layer.substring(11));
                                     t && t->instrument)
                                 {
                                     t->instrument->format = "none";
                                     t->instrument->identifier = "none";
                                     rack->instrument = false;
                                 }
                             }
                             if (o.layer.startsWith("instrument:"))
                                 if (auto *t = findTrack(session.document.activeMix(), o.layer.substring(11));
                                     t && t->instrument && !rack->slots.empty())
                                 {
                                     auto identity = juce::JSON::parse(rack->slots[0].settings)["plugin"];
                                     t->instrument->format = identity["format"].toString();
                                     t->instrument->identifier = identity["id"].toString();
                                     t->instrument->samples.clear();
                                     rack->instrument = true;
                                 }
                         }
                     });
        refresh();
    }
    void editSlot(const juce::String &name, std::function<void(HostedRack &, size_t)> fn)
    {
        auto id = selected;
        change(owner, name,
               [&](auto &r)
               {
                   for (size_t i = 0; i < r.slots.size(); ++i)
                       if (r.slots[i].id == id)
                       {
                           fn(r, i);
                           break;
                       }
               });
    }
    void move(int step)
    {
        if (onReorder)
        {
            onReorder(owner, selected, step);
            return;
        }
        editSlot("Reorder external insert",
                 [=](auto &r, size_t i)
                 {
                     auto j = std::clamp((int)i + step, 0, (int)r.slots.size() - 1);
                     std::swap(r.slots[i], r.slots[(size_t)j]);
                 });
    }
    juce::File helper()
    {
        auto override = juce::SystemStats::getEnvironmentVariable("SOUNDPLUS_PLUGIN_HELPER", {});
        if (override.isNotEmpty())
            return juce::File(override);
        auto exe = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
        auto file = exe.getSiblingFile("SoundPlusPlugin");
        if (!file.existsAsFile())
            file = exe.getParentDirectory().getParentDirectory().getChildFile("Helpers/SoundPlusPlugin");
        return file;
    }
    DesignTrack *instrumentTarget(const Owner &target)
    {
        if (!target.layer.startsWith("instrument:") || target.generation != session.documentGeneration() ||
            target.document != session.document.id || target.variation != session.document.activeVariation)
            return nullptr;
        auto *track = findTrack(session.document.activeMix(), target.layer.substring(11));
        return track && track->kind == TrackKind::midiInstrument ? track : nullptr;
    }
    void load(Owner target, juce::var plugin)
    {
        auto *instrument = instrumentTarget(target);
        if (!instrument && !find(target))
            return;
        const auto previous =
            instrument && instrument->instrument ? instrument->instrument->id : juce::String();
        auto layout = bus(target);
        auto rate = session.document.sampleRate;
        auto exe = helper();
        auto folder = storage.getParentDirectory().getChildFile("insert-work");
        auto serial = ++*epoch;
        auto gate = epoch;
        juce::Component::SafePointer<HostedRackView> safe(this);
        feedback.setText("Loading effect...", juce::dontSendNotification);
        worker.submit(
            [safe, target, plugin, layout, rate, exe, folder, serial, gate, previous]
            {
                juce::var settings;
                juce::String failure;
                try
                {
                    auto *o = new juce::DynamicObject();
                    o->setProperty("mode", "describe");
                    if (target.layer.startsWith("instrument:"))
                        o->setProperty("instrument", true);
                    o->setProperty("plugin", plugin);
                    o->setProperty("rate", rate);
                    o->setProperty("block", 512);
                    o->setProperty("layout", layoutJson(layout));
                    settings = juce::var(o);
                    auto result = PluginWorker(exe).call(settings, folder, 20000,
                                                         [=] { return gate->load() != serial; });
                    for (auto key :
                         {"state", "stateHash", "parameters", "parameterBaseline", "program", "programName"})
                        o->setProperty(key, result[key]);
                }
                catch (const std::exception &e)
                {
                    failure = e.what();
                }
                juce::MessageManager::callAsync(
                    [safe, target, settings, failure, gate, serial, previous, layout, rate]
                    {
                        if (!safe || gate->load() != serial)
                            return;
                        auto *track = safe->instrumentTarget(target);
                        auto *rack = safe->find(target);
                        if ((!track && !rack) || safe->bus(target) != layout ||
                            safe->session.document.sampleRate != rate)
                            return;
                        if (track && (track->instrument ? track->instrument->id : juce::String()) != previous)
                            return;
                        if (failure.isNotEmpty())
                        {
                            safe->showFeedback(target, failure);
                            if (track)
                            {
                                safe->session.message = "Instrument unchanged. " + failure;
                                if (safe->session.onChange)
                                    safe->session.onChange();
                            }
                            return;
                        }
                        HostedSlot slot{juce::Uuid().toString(), juce::JSON::toString(settings, true), false};
                        if (track)
                        {
                            safe->session.edit("Load MIDI instrument",
                                               [&](auto &d)
                                               {
                                                   InstrumentSlot replacement;
                                                   replacement.version = 1;
                                                   replacement.format =
                                                       settings["plugin"]["format"].toString();
                                                   replacement.identifier =
                                                       settings["plugin"]["id"].toString();
                                                   auto &hosted = replacement.hostedInstrument.hosted;
                                                   hosted.instrument = true;
                                                   hosted.slots.push_back(slot);
                                                   track->instrument = std::move(replacement);
                                                   d.activeMix().midiEnabled = true;
                                               });
                            safe->refresh();
                        }
                        else
                            safe->change(target, "Add external insert",
                                         [&](auto &chain)
                                         {
                                             if (chain.slots.size() < 8)
                                                 chain.slots.push_back(slot);
                                         });
                        if (auto *updated = safe->find(target);
                            updated && std::any_of(updated->slots.begin(), updated->slots.end(),
                                                   [&](auto &s) { return s.id == slot.id; }))
                        {
                            bool live = safe->session.openLiveEditor(slot.id);
                            safe->showFeedback(target, live ? "Live" : "Loaded · editor unavailable");
                        }
                    });
            });
    }

  public:
    struct Chooser final : juce::Component, juce::ListBoxModel
    {
        ui::ListSearch search;
        juce::TextEditor details;
        juce::ListBox available{"Installed effects", this};
        ui::TextActionButton retry{"Retry selected"}, attention{"Needs attention"}, diagnostics{"Details"};
        IconButton scan{"Rescan", ActionIcon::refresh, true},
            insert{"Add effect", ActionIcon::addEffect, true},
            location{"Add VST3 folder", ActionIcon::folder}, close{"Close browser", ActionIcon::cancel};
        juce::Label heading, status, empty;
        ui::SingleLineLabel requested;
        juce::Array<juce::var> choices;
        juce::var snapshot;
        juce::String wantedSelection, wantedFormat, wantedCanonical;
        bool refreshingRows = false, wantedBundleOnly = false;
        bool instruments = false;
        ChannelLayout expected;
        std::function<void(juce::var)> choose;
        ui::LookAndFeel look;
        ~Chooser() override
        {
            available.setModel(nullptr);
            setLookAndFeel(nullptr);
        }
        Chooser(ChannelLayout layout, const juce::String &ownerName, bool instrumentMode = false)
            : instruments(instrumentMode), expected(layout)
        {
            setLookAndFeel(&look);
            setFocusContainerType(FocusContainerType::keyboardFocusContainer);
            for (auto *c : std::initializer_list<juce::Component *>{
                     &heading, &search, &available, &scan, &retry, &insert, &attention, &location, &status,
                     &requested, &details, &close, &empty, &diagnostics})
                addAndMakeVisible(c);
            setTitle(instruments ? "Instrument browser" : "Plug-in browser");
            heading.setFont(juce::FontOptions(18.f, juce::Font::bold));
            heading.setText(getTitle(), juce::dontSendNotification);
            requested.setText(layoutName(expected) + "   /   " + ownerName, juce::dontSendNotification);
            requested.setTooltip(requested.getText());
            requested.setColour(juce::Label::textColourId, ui::muted);
            requested.setFont(juce::FontOptions(12.5f));
            close.onClick = search.onEscapeKey = [this] { dismiss(); };
            search.setTextToShowWhenEmpty("Search name, vendor, format or reason", ui::muted);
            search.setTitle(instruments ? "Search installed instruments" : "Search installed effects");
            search.setExplicitFocusOrder(1);
            search.onTextChange = [this] { populate(true); };
            search.onReturnKey = [this] { loadSelected(); };
            search.move = [this](int delta)
            {
                if (!choices.isEmpty())
                    available.selectRow(
                        juce::jlimit(0, choices.size() - 1, available.getSelectedRow() + delta));
            };
            attention.setClickingTogglesState(true);
            attention.onClick = [this] { populate(true); };
            diagnostics.setClickingTogglesState(true);
            diagnostics.onClick = [this] { resized(); };
            details.setMultiLine(true);
            details.setReadOnly(true);
            details.setTitle("Selected plug-in diagnostics");
            available.setTitle(instruments ? "Installed instruments" : "Installed effects");
            available.setRowHeight(46);
            available.setColour(juce::ListBox::backgroundColourId, ui::background);
            empty.setJustificationType(juce::Justification::centred);
            empty.setColour(juce::Label::textColourId, ui::muted);
            empty.setText(juce::String::fromUTF8("Checking installed plug-ins…"), juce::dontSendNotification);
            status.setFont(juce::FontOptions(12.f));
            status.setColour(juce::Label::textColourId, ui::muted);
            if (instruments)
            {
                insert.setButtonText("Load instrument");
                insert.setIcon(ActionIcon::instrument);
            }
            scan.setIconSize(15);
            insert.setIconSize(16);
            insert.setPrimary();
            insert.onClick = [this] { loadSelected(); };
            insert.setEnabled(false);
            retry.setEnabled(false);
            diagnostics.setEnabled(false);
            setSize(552, 462);
        }
        void dismiss()
        {
            if (auto *box = findParentComponentOfClass<juce::CallOutBox>())
                box->dismiss();
        }
        bool keyPressed(const juce::KeyPress &key) override
        {
            if (key != juce::KeyPress::escapeKey)
                return false;
            dismiss();
            return true;
        }
        void paint(juce::Graphics &g) override
        {
            g.fillAll(ui::surface);
        }
        int getNumRows() override
        {
            return choices.size();
        }
        juce::String getNameForRow(int row) override
        {
            if (!juce::isPositiveAndBelow(row, choices.size()))
                return {};
            auto p = choices[row];
            return p["displayName"].toString() + ", " + p["vendor"].toString() + ", " +
                   p["format"].toString() + ", " + p["status"].toString();
        }
        void paintListBoxItem(int row, juce::Graphics &g, int width, int height, bool selected) override
        {
            if (!juce::isPositiveAndBelow(row, choices.size()))
                return;
            const auto &p = choices.getReference(row);
            auto r = juce::Rectangle<int>(0, 0, width, height).reduced(3, 1);
            if (selected)
            {
                g.setColour(ui::accent.withAlpha(.15f));
                g.fillRoundedRectangle(r.toFloat(), 6);
                g.setColour(ui::accent);
                g.fillRoundedRectangle(r.removeFromLeft(3).reduced(0, 9).toFloat(), 1.5f);
            }
            r = r.reduced(10, 2);
            auto tag = r.removeFromRight(64).withSizeKeepingCentre(56, 22);
            g.setColour(selected ? ui::accent.withAlpha(.14f) : ui::raised);
            g.fillRoundedRectangle(tag.toFloat(), 5);
            g.setColour(selected ? ui::accent : ui::muted);
            g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
            g.drawText(p["format"].toString(), tag, juce::Justification::centred);
            g.setColour(ui::text);
            g.setFont(juce::FontOptions(13.5f, juce::Font::bold));
            g.drawText(p["displayName"].toString(), r.removeFromTop(22), juce::Justification::centredLeft,
                       true);
            const auto subtitle = (bool)p["canInsert"]
                                      ? p["vendor"].toString()
                                      : p["status"].toString() + "   /   " + p["vendor"].toString();
            g.setColour(ui::muted);
            g.setFont(juce::FontOptions(12.f));
            g.drawText(subtitle, r, juce::Justification::centredLeft, true);
        }
        void selectedRowsChanged(int row) override
        {
            diagnostics.setEnabled(juce::isPositiveAndBelow(row, choices.size()));
            if (!juce::isPositiveAndBelow(row, choices.size()))
            {
                insert.setEnabled(false);
                retry.setEnabled(false);
                details.clear();
                return;
            }
            auto p = choices[row];
            if (!refreshingRows)
            {
                wantedSelection = pluginCandidateSelectionKey(p);
                wantedFormat = p["plugin"]["format"].toString();
                wantedCanonical = p["canonicalIdentity"].toString();
                wantedBundleOnly = p["plugin"]["id"].toString().isEmpty();
            }
            insert.setEnabled((bool)p["canInsert"]);
            retry.setEnabled(!(bool)p["canInsert"]);
            juce::StringArray layouts;
            if (auto *a = p["layouts"].getArray())
                for (auto &l : *a)
                    layouts.add(l.toString());
            auto text = p["vendor"].toString() + juce::String::fromUTF8(" · ") + p["format"].toString() +
                        juce::String::fromUTF8(" · ") + p["architecture"].toString() + "\n" +
                        p["status"].toString() + " / stage: " + p["stage"].toString() + "\n" +
                        p["reason"].toString() + "\nRequested: " + layoutName(expected) +
                        juce::String::fromUTF8(" · Supported: ") +
                        (layouts.isEmpty() ? "not established" : layouts.joinIntoString(", ")) +
                        "\nLast attempt: " + p["lastAttempt"].toString() + "\n" + p["path"].toString();
            if (p["diagnostics"]["stderr"].toString().isNotEmpty())
                text += "\nLog: " + p["diagnostics"]["stderr"].toString();
            details.setText(text, false);
        }
        void listBoxItemDoubleClicked(int, const juce::MouseEvent &) override
        {
            loadSelected();
        }
        void returnKeyPressed(int) override
        {
            loadSelected();
        }
        void loadSelected()
        {
            int row = available.getSelectedRow();
            if (juce::isPositiveAndBelow(row, choices.size()) && (bool)choices[row]["canInsert"] &&
                pluginCandidateSelectionKey(choices[row]) == wantedSelection && choose)
                choose(choices[row]["plugin"]);
        }
        juce::String selectedPath() const
        {
            int row = available.getSelectedRow();
            return juce::isPositiveAndBelow(row, choices.size()) ? choices[row]["path"].toString()
                                                                 : juce::String();
        }
        void resized() override
        {
            auto r = getLocalBounds().reduced(15, 12);
            auto top = r.removeFromTop(26);
            close.setBounds(top.removeFromRight(28));
            heading.setBounds(top);
            requested.setBounds(r.removeFromTop(22));
            r.removeFromTop(8);
            auto filters = r.removeFromTop(34);
            attention.setBounds(filters.removeFromRight(148));
            search.setBounds(filters.withTrimmedRight(8));
            r.removeFromTop(10);
            auto actions = r.removeFromBottom(32);
            insert.setBounds(actions.removeFromRight(158));
            scan.setBounds(actions.removeFromLeft(96));
            actions.removeFromLeft(6);
            location.setBounds(actions.removeFromLeft(34));
            actions.removeFromLeft(6);
            diagnostics.setBounds(actions.removeFromLeft(78));
            actions.removeFromLeft(6);
            retry.setBounds(actions.removeFromLeft(124));
            retry.setVisible(attention.getToggleState());
            status.setBounds(r.removeFromBottom(38));
            details.setVisible(diagnostics.getToggleState());
            if (details.isVisible())
                details.setBounds(r.removeFromBottom(96).withTrimmedTop(6));
            available.setBounds(r);
            empty.setBounds(r);
        }
        void populate(bool userFiltered = false)
        {
            refreshingRows = true;
            choices = pluginCandidateRows(snapshot, expected, search.getText(), attention.getToggleState(),
                                          instruments);
            if (!attention.getToggleState())
                for (int i = choices.size(); --i >= 0;)
                    if (!(bool)choices[i]["canInsert"])
                        choices.remove(i);
            empty.setVisible(choices.isEmpty());
            empty.setText(search.getText().trim().isNotEmpty() ? "No matches. Try a different search."
                          : attention.getToggleState()         ? "No plug-ins need attention."
                          : instruments ? "No compatible instruments. Rescan or add a VST3 folder."
                                        : "No compatible effects. Rescan or add a VST3 folder.",
                          juce::dontSendNotification);
            resized();
            available.updateContent();
            int selected = -1;
            for (int i = 0; i < choices.size(); ++i)
                if (pluginCandidateSelectionKey(choices[i]) == wantedSelection)
                    selected = i;
            if (selected < 0 && wantedBundleOnly)
                for (int i = 0; i < choices.size(); ++i)
                    if (choices[i]["canonicalIdentity"].toString() == wantedCanonical &&
                        choices[i]["plugin"]["format"].toString() == wantedFormat)
                    {
                        selected = i;
                        break;
                    }
            // Only a deliberate filter change may move the cursor to a different class.
            // A background rescan must leave a disappeared class unselected.
            if (selected < 0 && (wantedSelection.isEmpty() || userFiltered) && !choices.isEmpty())
                selected = 0;
            if (selected >= 0)
                available.selectRow(selected);
            else
                available.deselectAllRows();
            refreshingRows = false;
            selectedRowsChanged(selected);
            available.repaint();
        }
    };
    Chooser *openChooser() const
    {
        return chooser.getComponent();
    }

  private:
    juce::Component::SafePointer<Chooser> chooser;

  public:
    std::unique_ptr<Chooser> createChooserFor(const Owner &target)
    {
        juce::String ownerName = isMaster ? "Master" : "Track";
        if (!isMaster)
        {
            auto &mix = session.document.activeMix();
            auto id = target.layer.startsWith("instrument:") ? target.layer.substring(11) : target.layer;
            if (auto *track = findTrack(mix, id))
                ownerName = track->name;
            else
                for (auto &l : mix.layers)
                    if (l.id == id)
                        ownerName = l.name;
        }
        auto content =
            std::make_unique<Chooser>(bus(target), ownerName, target.layer.startsWith("instrument:"));
        chooser = content.get();
        juce::Component::SafePointer<HostedRackView> safe(this);
        auto view = chooser;
        content->choose = [safe, target, view](auto p)
        {
            if (safe)
                safe->load(target, p);
            if (view)
                if (auto *box = view->template findParentComponentOfClass<juce::CallOutBox>())
                    box->dismiss();
        };
        content->scan.onClick = [safe, view]
        {
            if (safe && view)
                safe->scanChooser(false);
        };
        content->retry.onClick = [safe, view]
        {
            if (safe && view)
                safe->scanChooser(true, {}, view->selectedPath());
        };
        content->location.onClick = [safe, view]
        {
            if (!safe || !view)
                return;
            safe->fileChooser = std::make_unique<juce::FileChooser>(
                "Add VST3 location", juce::File::getSpecialLocation(juce::File::userHomeDirectory), "*");
            safe->fileChooser->launchAsync(juce::FileBrowserComponent::openMode |
                                               juce::FileBrowserComponent::canSelectDirectories,
                                           [safe, view](const auto &fc)
                                           {
                                               if (safe && view && fc.getResult() != juce::File())
                                                   safe->scanChooser(false, {fc.getResult()});
                                           });
        };
        scanChooser(false);
        return content;
    }

  private:
    void showChooser(const Owner &target, juce::Rectangle<int> anchor = {})
    {
        auto &box = juce::CallOutBox::launchAsynchronously(
            createChooserFor(target), anchor.isEmpty() ? add.getScreenBounds() : anchor, nullptr);
        box.setDismissalMouseClicksAreAlwaysConsumed(true);
        if (chooser)
            chooser->search.grabKeyboardFocus();
    }
    void scanChooser(bool retryQuarantine, std::vector<juce::File> extraRoots = {},
                     const juce::String &targetPath = {})
    {
        auto *panel = chooser.getComponent();
        if (!panel)
            return;
        auto registry = storage;
        auto exe = helper();
        auto folder = storage.getParentDirectory().getChildFile("insert-work");
        auto serial = ++*epoch;
        auto gate = epoch;
        auto configuredRoots = scanRoots;
        bool includeAU = scanAudioUnits;
        juce::Component::SafePointer<HostedRackView> safe(this);
        juce::Component::SafePointer<Chooser> view(panel);
        panel->status.setText(retryQuarantine ? juce::String::fromUTF8("Retrying failed plug-ins…")
                                              : juce::String::fromUTF8("Checking installed plug-ins…"),
                              juce::dontSendNotification);
        worker.submit(
            [safe, view, registry, exe, folder, retryQuarantine, extraRoots, targetPath, serial, gate,
             configuredRoots, includeAU]
            {
                juce::var snapshot;
                juce::String failure;
                try
                {
                    PluginCatalog catalog(registry);
                    snapshot = catalog.snapshot();
                    if (snapshot["entries"].isArray())
                        juce::MessageManager::callAsync(
                            [view, snapshot, gate, serial]
                            {
                                if (view && gate->load() == serial)
                                {
                                    view->snapshot = snapshot;
                                    view->populate();
                                    view->status.setText(
                                        juce::String::fromUTF8(
                                            "Showing cached results while checking installed plug-ins…"),
                                        juce::dontSendNotification);
                                }
                            });
                    {
                        auto roots = configuredRoots.empty() ? defaultVst3Locations() : configuredRoots;
                        if (auto *saved = snapshot["roots"].getArray())
                            for (auto &v : *saved)
                            {
                                juce::File f(v.toString());
                                if (std::find(roots.begin(), roots.end(), f) == roots.end())
                                    roots.push_back(f);
                            }
                        for (auto &root : extraRoots)
                            if (std::find(roots.begin(), roots.end(), root) == roots.end())
                                roots.push_back(root);
                        PluginWorker worker(exe);
                        snapshot = catalog.scan(
                            worker, roots, retryQuarantine, [=] { return gate->load() != serial; }, {},
                            includeAU, targetPath);
                    }
                }
                catch (const std::exception &e)
                {
                    failure = e.what();
                }
                juce::MessageManager::callAsync(
                    [safe, view, snapshot, failure, gate, serial]
                    {
                        if (!safe || !view || gate->load() != serial)
                            return;
                        view->snapshot = snapshot;
                        view->populate();
                        view->status.setText(
                            failure.isEmpty() ? "Scan complete. Select a plug-in to view details." : failure,
                            juce::dontSendNotification);
                    });
            });
    }
    void showTransfer(Owner source, juce::String id)
    {
        juce::PopupMenu menu;
        std::vector<juce::String> ids{juce::String()};
        juce::StringArray names{"Master"};
        if (session.document.activeMix().trackSchema)
            for (auto &t : session.document.activeMix().tracks)
                if (t.kind != TrackKind::folder)
                {
                    ids.push_back(t.id);
                    names.add(t.name);
                }
        for (auto &l : session.document.activeMix().layers)
        {
            ids.push_back(l.id);
            names.add(session.document.activeMix().trackSchema ? "Clip / " + l.name : l.name);
        }
        for (int i = 0; i < names.size(); ++i)
        {
            menu.addItem(i * 2 + 1, "Copy to " + names[i]);
            menu.addItem(i * 2 + 2, "Move to " + names[i]);
        }
        juce::Component::SafePointer<HostedRackView> safe(this);
        menu.showMenuAsync(
            juce::PopupMenu::Options().withTargetComponent(
                transfer.isShowing() ? static_cast<juce::Component *>(&transfer) : this),
            [safe, source, id, ids](int choice)
            {
                if (!safe || !safe->find(source) || choice <= 0 || (size_t)((choice - 1) / 2) >= ids.size())
                    return;
                auto layer = ids[(size_t)((choice - 1) / 2)];
                bool move = choice % 2 == 0;
                safe->session.transferInsert(source.layer, {InsertKind::hosted, id}, layer, move);
                safe->refresh();
            });
    }
    PresetChooser presetChooser;
    void editNative()
    {
        if (!editorInvoker)
        {
            if (session.openLiveEditor(selected))
                showFeedback(owner, "Live");
            else
                showFeedback(owner, "Live editor unavailable");
            return;
        }
        auto target = owner;
        auto id = selected;
        auto *r = find(target);
        if (!r)
            return;
        juce::String original;
        for (auto &slot : r->slots)
            if (slot.id == id)
                original = slot.settings;
        if (original.isEmpty())
            return;
        auto settings = juce::JSON::parse(original);
        auto layout = bus(target);
        settings.getDynamicObject()->setProperty("mode", "editor");
        settings.getDynamicObject()->setProperty("layout", layoutJson(layout));
        settings.getDynamicObject()->setProperty("rate", session.document.sampleRate);
        settings.getDynamicObject()->setProperty("block", 512);
        auto exe = helper().getSiblingFile("SoundPlusPluginEditor.app/Contents/MacOS/SoundPlusPluginEditor");
        auto folder = storage.getParentDirectory().getChildFile("insert-work");
        reconcileEditors();
        if (editors.size() >= 8)
        {
            showFeedback(target, "Close an editor first (maximum eight)");
            return;
        }
        for (auto &edit : editors)
            if (edit->owner.document == target.document && edit->owner.variation == target.variation &&
                edit->owner.layer == target.layer && edit->owner.generation == target.generation &&
                edit->slot == id)
            {
                showFeedback(target, "This effect's editor is already open");
                return;
            }
        auto task = std::make_unique<EditorTask>();
        task->owner = target;
        task->slot = id;
        auto cancel = task->cancel, done = task->done;
        auto invoke = editorInvoker;
        juce::Component::SafePointer<HostedRackView> safe(this);
        showFeedback(target, "Editor open / apply on close");
        task->worker.submit(
            [safe, target, id, original, settings, exe, folder, cancel, done, invoke]
            {
                juce::var edited;
                juce::String failure, recovery;
                PluginWorker child(exe);
                try
                {
                    auto cancelled = [cancel] { return cancel->load(); };
                    edited = invoke ? invoke(settings, exe, folder, cancelled)
                                    : child.call(settings, folder, 0, cancelled);
                    recovery = edited["editorCheckpoint"].toString();
                }
                catch (const std::exception &e)
                {
                    failure = e.what();
                    recovery = child.lastDiagnostics["editorCheckpoint"].toString();
                }
                *done = true;
                juce::MessageManager::callAsync(
                    [safe, target, id, original, edited, failure, recovery, cancel]
                    {
                        if (!safe)
                            return;
                        auto report = [&](const juce::String &text)
                        {
                            auto message = text + (recovery.isNotEmpty() ? " / recovery preset: " + recovery
                                                                         : juce::String());
                            safe->session.message = message;
                            safe->showFeedback(target, message);
                            if (safe->session.onChange)
                                safe->session.onChange();
                        };
                        if (cancel->load() || !safe->find(target))
                        {
                            report("Editor owner was removed or changed; completion not applied");
                            return;
                        }
                        if (failure.isNotEmpty())
                        {
                            report(failure);
                            return;
                        }
                        juce::Process::makeForegroundProcess();
                        if (auto *window = safe->getTopLevelComponent())
                            window->toFront(true);
                        bool applied = false;
                        safe->change(target, "Apply isolated plugin editor",
                                     [&](auto &rack)
                                     {
                                         for (auto &slot : rack.slots)
                                             if (slot.id == id && slot.settings == original)
                                             {
                                                 auto s = juce::JSON::parse(original);
                                                 for (auto key :
                                                      {"state", "stateHash", "parameters",
                                                       "parameterBaseline", "program", "programName"})
                                                     s.getDynamicObject()->setProperty(key, edited[key]);
                                                 slot.settings = juce::JSON::toString(s, true);
                                                 applied = true;
                                             }
                                     });
                        if (applied)
                            safe->showFeedback(target, "Editor state applied");
                        else
                            report("Insert state changed; editor state retained in insert-work");
                    });
            });
        editors.push_back(std::move(task));
    }
    void preset(bool writing)
    {
        preset(writing, owner, selected);
    }
    void preset(bool writing, Owner target, juce::String id)
    {
        auto *rack = find(target);
        if (!rack)
            return;
        juce::Component::SafePointer<HostedRackView> safe(this);
        auto chosen = [safe, target, id, writing](const juce::File &result)
        {
            if (!safe || result == juce::File())
                return;
            auto file = writing ? result.withFileExtension("soundplus-insert") : result;
            auto persist = [safe, target, id, writing, file]
            {
                if (!safe)
                    return;
                if (!safe->find(target))
                {
                    safe->session.message = "Preset cancelled: owner changed or removed";
                    safe->refresh();
                    return;
                }
                juce::String settings;
                for (auto &slot : safe->find(target)->slots)
                    if (slot.id == id)
                        settings = slot.settings;
                if (settings.isEmpty())
                {
                    safe->showFeedback(target, "Preset cancelled: insert removed");
                    return;
                }
                auto gate = safe->epoch;
                auto serial = ++*gate;
                safe->worker.submit(
                    [safe, target, id, settings, writing, file, gate, serial]
                    {
                        juce::String value, error;
                        try
                        {
                            if (writing)
                            {
                                auto v = juce::var(new juce::DynamicObject());
                                v.getDynamicObject()->setProperty("version", 1);
                                v.getDynamicObject()->setProperty("settings", juce::JSON::parse(settings));
                                saveProcessingJson(file, v);
                            }
                            else
                            {
                                auto v = loadProcessingJson(file);
                                if ((int)v["version"] != 1 || !v["settings"].isObject())
                                    throw std::runtime_error("Invalid insert preset");
                                auto old = juce::JSON::parse(settings);
                                if (v["settings"]["plugin"]["id"] != old["plugin"]["id"] ||
                                    v["settings"]["plugin"]["format"] != old["plugin"]["format"])
                                    throw std::runtime_error("Preset belongs to another processor/format");
                                value = juce::JSON::toString(v["settings"], true);
                            }
                        }
                        catch (const std::exception &e)
                        {
                            error = e.what();
                        }
                        juce::MessageManager::callAsync(
                            [safe, target, id, value, error, writing, gate, serial]
                            {
                                if (!safe || gate->load() != serial || !safe->find(target))
                                    return;
                                if (error.isNotEmpty())
                                {
                                    safe->showFeedback(target, error);
                                    return;
                                }
                                if (!writing)
                                    safe->change(target, "Load insert preset",
                                                 [&](auto &r)
                                                 {
                                                     for (auto &s : r.slots)
                                                         if (s.id == id)
                                                             s.settings = value;
                                                 });
                                safe->showFeedback(target, writing ? "Preset saved" : "Preset restored");
                            });
                    });
            };
            if (writing)
                safe->session.withLiveState(std::move(persist));
            else
                persist();
        };
        if (presetChooser)
            presetChooser(writing, std::move(chosen));
        else
        {
            fileChooser =
                std::make_unique<juce::FileChooser>(writing ? "Save insert preset" : "Open insert preset",
                                                    storage.getParentDirectory(), "*.soundplus-insert");
            fileChooser->launchAsync(
                juce::FileBrowserComponent::canSelectFiles |
                    (writing ? juce::FileBrowserComponent::saveMode : juce::FileBrowserComponent::openMode),
                [chosen = std::move(chosen)](const auto &fc) { chosen(fc.getResult()); });
        }
    }
};
} // namespace sp
