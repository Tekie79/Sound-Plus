#pragma once
#include "LibraryView.h"
#include "DesignerView.h"
#include "PluginProcessPanel.h"
#include "WorkspaceSizing.h"
#include "DeliveryWorkspace.h"
#include "WorkspaceCommands.h"
#include "TransferControls.h"
#include "PerformanceState.h"
#include "TrackModel.h"
#include "SfxPanel.h"
#include "CacheQuota.h"
#include "ResolveLinkController.h"
#include "PictureController.h"
#include "VoiceQuery.h"
#include "DesignToolController.h"
class Workstation final : public juce::Component,public juce::DragAndDropContainer,private juce::Timer,
                          private juce::DarkModeSettingListener
{
  public:
    juce::File catalogFile;
    juce::PropertiesFile preferences;
    std::unique_ptr<sp::ResolveLinkController> resolveLink; // Created after the designer session.
    std::unique_ptr<sp::PictureController> picture;         // M12; destroyed before resolveLink.
    std::unique_ptr<sp::DesignToolController> designTools;  // M16 offline design tools.
    sp::LibraryView library;
    sp::DesignerView designer;
    Workstation(const juce::File &db,bool enableAI,const juce::File &modelDirectory,bool benchmark)
        : catalogFile(db), preferences(db.getParentDirectory().getChildFile("interface.settings"),sp::ui::preferenceOptions()),
          library(db,juce::File::getSpecialLocation(juce::File::currentExecutableFile),enableAI,modelDirectory),
          designer(db,library.audioClient(),preferences,library.waveformProvider()),delivery(designer),
          transfers(db), transferCatalog(db), divider(*this)
    {
        library.onProcess=[this,db](const sp::Asset &a,int64_t first,int64_t last) { sp::PluginInput input; input.source=a;input.first=first;input.last=last;input.layout=a.layoutOverride.id.isNotEmpty()?a.layoutOverride:a.detectedChannels; if(a.channels<=16)for(int c=0;c<a.channels;++c)input.inputs.push_back(c); showProcessing(input,db); };
        designer.onProcessOutput=[this,db](const juce::File &file) { try { sp::PluginInput input;input.source=sp::inspectDesignSource(file);input.last=input.source.samples;input.layout=input.source.detectedChannels;input.scope="Finalized design/take output";for(int c=0;c<input.source.channels;++c)input.inputs.push_back(c);showProcessing(input,db); } catch(const std::exception &e) { designer.session.message=e.what(); } };
        library.bindPreferences(preferences);
        browserOpen=preferences.getBoolValue("browserOpen",true);
        addAndMakeVisible(library);
        addChildComponent(designer);
        addChildComponent(delivery);
        addChildComponent(divider);
        addAndMakeVisible(shell);
        shell.setLookAndFeel(&shellLook);
        setLookAndFeel(&shellLook);
        designer.useWorkspaceShell();
        designer.onWorkspaceChanged = [this]
        {
            if (workspace == Workspace::edit || workspace == Workspace::perform)
            {
                workspace = designer.inPerform() ? Workspace::perform : Workspace::edit;
                syncWorkspace();
            }
        };
        setupShell();
        restoreAppearance();
        // Detached JUCE menus, dialogs and callouts do not inherit the launching control's style.
        juce::LookAndFeel::setDefaultLookAndFeel(&shellLook);
        trimWaveformCache();
        resolveLink = std::make_unique<sp::ResolveLinkController>(designer.session);
        resolveLink->outputLatency = [this] { return (int64_t)(juce::int64)library.audioClient().status()["outputLatencySamples"]; };
        resolveLink->onSyncMessage = [this](const juce::String &m) { designer.session.message = m; designer.repaint(); };
        picture = std::make_unique<sp::PictureController>(designer.session, *resolveLink,
                                                          catalogFile.getParentDirectory().getChildFile("picture"));
        picture->outputLatency = resolveLink->outputLatency;
        designTools = std::make_unique<sp::DesignToolController>(designer.session);
        juce::Desktop::getInstance().addDarkModeSettingListener(this);
        library.onShowDesigner=[this]{showDesigner(true);};library.onBeforeAudition=[this]{designer.session.stop();};
        library.onOpenSound = [this] { chooseWorkspace(Workspace::edit); designer.openSound(); };
        library.onOpenMovie = [this]
        {
            openPictureFile([safe = juce::Component::SafePointer<Workstation>(this)](auto message, bool)
            {
                if (safe) { safe->designer.session.message = message; safe->designer.repaint(); }
            });
        };
        library.onAddToDesigner = [this](const sp::Asset &a, int64_t first, int64_t last, bool external, int pair)
        {
            chooseWorkspace(Workspace::edit);
            designer.addSource(a, first, last, external, pair);
        };
        designer.onLibrary=[this]{showDesigner(false);};
        designer.onToggleBrowser=[this]{browserOpen=!browserOpen;preferences.setValue("browserOpen",browserOpen);resized();};
        designer.onSearch=[this]{browserOpen=true;resized();library.focusSearch();};
        designer.session.onBeforePlay=[this]{library.parkPlayback();};
        library.audioClient().gain((float)preferences.getDoubleValue("monitorVolume",.7));
        const auto saved = preferences.getIntValue("workspace", preferences.getBoolValue("designerActive")
                                                                     ? (designer.inPerform() ? 2 : 1) : 0);
        chooseWorkspace(benchmark ? Workspace::library : (Workspace)std::clamp(saved, 0, 3));
        startTimerHz(12);
    }
    ~Workstation() override
    {
        juce::Desktop::getInstance().removeDarkModeSettingListener(this);
        designTools.reset();
        picture.reset();     // Uses the Resolve bridge, so it goes first.
        resolveLink.reset(); // Stops follow polling and the bridge before the session goes away.
        stopTimer();
        if (prepareToken) prepareToken->store(true);
        transformWindow.reset();
        transformer.reset();
        generatorWindow.reset();
        generation.reset();
        preferences.setValue("monitorVolume", library.audioClient().monitorGain());
        preferences.saveIfNeeded();
        juce::PopupMenu::dismissAllActiveMenus();
        juce::LookAndFeel::setDefaultLookAndFeel(nullptr);
        shell.setLookAndFeel(nullptr);
        setLookAndFeel(nullptr);
    }
    void paint(juce::Graphics &g) override { g.fillAll(sp::ui::background); }
    void resized() override
    {
        constexpr int shelf = 44;
        shell.setBounds(0, 0, getWidth(), shelf);
        auto content = getLocalBounds().withTrimmedTop(shelf);
        const bool editing = workspace == Workspace::edit || workspace == Workspace::perform;
        const bool both = editing && browserOpen;
        library.setCompact(editing);
        designer.setBrowserVisible(both);
        library.setVisible(workspace == Workspace::library || both);
        designer.setVisible(editing);
        delivery.setVisible(workspace == Workspace::deliver);
        divider.setVisible(both);
        const int width = both ? sp::ui::workspace::sidebarWidth : 0;
        library.setBounds(both ? content.withWidth(width) : content);
        divider.setBounds(width, shelf, 6, content.getHeight());
        designer.setBounds(getLocalBounds().withTrimmedLeft(both ? width + 6 : 0));
        delivery.setBounds(content);
        shell.toFront(false);
    }
    void showDesigner(bool yes)
    {
        chooseWorkspace(yes ? (designer.inPerform() ? Workspace::perform : Workspace::edit) : Workspace::library);
    }
    bool keyPressed(const juce::KeyPress &key) override
    {
        if (key.getModifiers().isCommandDown())
        {
            auto command = juce::CharacterFunctions::toUpperCase((juce::juce_wchar)key.getKeyCode());
            if (command == 'K')
            {
                showCommands();
                return true;
            }
            if (command == 'S')
            {
                designer.saveFromShell();
                return true;
            }
            if (workspace != Workspace::library && !library.hasKeyboardFocus(true) &&
                (command == 'R' || command == 'Z' || command == 'D' || command == 'O' || command == 'N'))
                return designer.commandKey(key);
        }
        if (workspace == Workspace::deliver && key == juce::KeyPress::spaceKey &&
            !dynamic_cast<juce::TextEditor *>(getCurrentlyFocusedComponent()))
            return designer.commandKey(key);
        return false;
    }
    bool shouldDropFilesWhenDraggedExternally(const juce::DragAndDropTarget::SourceDetails &details,juce::StringArray &files,bool &canMove) override
    {
        try{auto d=sp::designFromJson(juce::JSON::parse(details.description.toString()));if(d.original.layers.size()!=1)return false;auto &l=d.original.layers.front();if(l.region.startSample!=0 || l.region.endSample!=l.source.samples || l.source.error.isNotEmpty() || !juce::File(l.source.path).existsAsFile())return false;files.add(l.source.path);canMove=false;return true;}catch(...){return false;}
    }
  private:
    friend class WorkstationMenu;
    struct ProcessWindow final : juce::DocumentWindow
    {
        std::function<void()> onClose;
        ProcessWindow():DocumentWindow("Process with Plug-in",sp::ui::background,juce::DocumentWindow::closeButton){setUsingNativeTitleBar(true);}
        void closeButtonPressed() override {if(onClose)onClose();}
    };
    std::unique_ptr<ProcessWindow> processWindow;
    void showProcessing(sp::PluginInput input,const juce::File &db)
    {
        if(designer.session.takeBusy())return;
        processWindow.reset();auto panel=std::make_unique<sp::PluginProcessPanel>(input,db.getParentDirectory().getChildFile("plugin-processing/"+juce::Uuid().toString()),library.audioClient(),library.waveformProvider());
        auto id=designer.session.document.id,variation=designer.session.document.activeVariation,take=designer.session.document.activeTake;auto revision=designer.session.document.revision;
        juce::Component::SafePointer<Workstation> safe(this);
        panel->session.contextValid=[safe,id,variation,take,revision] {return safe&&safe->designer.session.document.id==id&&safe->designer.session.document.activeVariation==variation&&safe->designer.session.document.activeTake==take&&safe->designer.session.document.revision==revision&&!safe->designer.session.takeBusy()&&!safe->designer.session.transitionPending();};
        panel->beforeAudition=[safe]{if(safe){safe->designer.session.stop();safe->library.parkPlayback();}};
        panel->onPrint=[safe](auto &file){if(safe&&!safe->designer.session.takeBusy()){if(safe->designer.session.document.activeTake.isNotEmpty())safe->designer.session.selectTake({});safe->designer.session.addExternal(file);safe->showDesigner(true);}};
        panel->onIndex=[safe](auto &folder){if(safe)safe->library.addFolder(folder);};
        processWindow=std::make_unique<ProcessWindow>();processWindow->onClose=[safe]{juce::MessageManager::callAsync([safe]{if(safe)safe->processWindow.reset();});};
        processWindow->setContentOwned(panel.release(),true);processWindow->centreWithSize(700,650);processWindow->setVisible(true);processWindow->toFront(true);
    }
    std::unique_ptr<sp::sfx::Generation> generation;
    struct GeneratorWindow final : juce::DocumentWindow
    {
        GeneratorWindow() : DocumentWindow("Generate SFX", sp::ui::surface, closeButton) { setUsingNativeTitleBar(true); }
        void closeButtonPressed() override { setVisible(false); clearContentComponent(); }
    };
    std::unique_ptr<GeneratorWindow> generatorWindow;
    void openGenerator()
    {
        if (!generation)
            generation = std::make_unique<sp::sfx::Generation>(transferCatalog.getSiblingFile("Generation"));
        if (!generatorWindow)
            generatorWindow = std::make_unique<GeneratorWindow>();
        if (!generatorWindow->getContentComponent())
        {
            auto *panel = new sp::sfx::Panel(*generation, library, designer, [this](int tab)
            {
                chooseWorkspace(static_cast<Workspace>(tab));
                juce::Component::SafePointer<Workstation> safe(this);
                juce::MessageManager::callAsync([safe]{ if (safe && safe->generatorWindow) safe->generatorWindow->closeButtonPressed(); });
            });
            generatorWindow->setLookAndFeel(&shellLook);
            generatorWindow->setContentOwned(panel,true);
            generatorWindow->centreAroundComponent(this,panel->getWidth(),panel->getHeight());
        }
        generatorWindow->setVisible(true);
        generatorWindow->toFront(true);
    }
    std::unique_ptr<sp::sfx::Generation> transformer;
    std::unique_ptr<GeneratorWindow> transformWindow;
    std::shared_ptr<std::atomic<bool>> prepareToken;
    juce::ThreadPool transformWorker{1};
    sp::sfx::Panel *transformPanel()
    {
        if (!transformer)
            transformer=std::make_unique<sp::sfx::Generation>(transferCatalog.getSiblingFile("Audio Transforms"),
                sp::sfx::stability(),sp::sfx::keychain("default",true));
        if (!transformWindow) transformWindow=std::make_unique<GeneratorWindow>();
        transformWindow->setName("Transform Audio");
        if (!transformWindow->getContentComponent())
        {
            auto *p=new sp::sfx::Panel(*transformer,library,designer,[this](int tab)
            {
                chooseWorkspace(static_cast<Workspace>(tab));
                juce::Component::SafePointer<Workstation> safe(this);
                juce::MessageManager::callAsync([safe]{ if (safe && safe->transformWindow) safe->transformWindow->closeButtonPressed(); });
            });
            transformWindow->setLookAndFeel(&shellLook);
            transformWindow->setContentOwned(p,true);
            transformWindow->centreAroundComponent(this,p->getWidth(),p->getHeight());
        }
        transformWindow->setVisible(true); transformWindow->toFront(true);
        return static_cast<sp::sfx::Panel*>(transformWindow->getContentComponent());
    }
    void chooseTransform()
    {
        using S=sp::TransferScope;
        std::vector<S> choices=workspace==Workspace::library ? std::vector<S>{S::sourceRange,S::original}
            : workspace==Workspace::edit ? std::vector<S>{S::clip,S::track,S::trackRange,S::mixRange,S::mix}
            : std::vector<S>{S::pad,S::padRange,S::allPads,S::take};
        juce::PopupMenu menu;
        for (auto scope:choices) menu.addItem((int)scope,sp::transferScopeName(scope),availableForTransfer(workspace,scope));
        menu.addSeparator(); menu.addItem(100,"Transform history");
        juce::Component::SafePointer<Workstation> safe(this);
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&shell.generate),[safe,from=workspace](int choice)
        {
            if(!safe || !choice || safe->workspace!=from) return;
            if(choice==100) {safe->transformPanel();return;}
            safe->startTransform(static_cast<S>(choice));
        });
    }
    void startTransform(sp::TransferScope scope)
    {
        if(!availableForTransfer(workspace,scope)) return;
        if(prepareToken) prepareToken->store(true);
        auto token=prepareToken=std::make_shared<std::atomic<bool>>(false);
        juce::Component::SafePointer<sp::sfx::Panel> panel(transformPanel());
        panel->setPreparationStatus("Preparing local input");
        sp::TransferRequest r;
        r.catalog=transferCatalog; r.scope=scope;
        r.durableFolder=transferCatalog.getSiblingFile("Audio Transforms").getChildFile("Inputs");
        if(sp::TransferPanel::projectRange(scope)) std::tie(r.first,r.last)=transferInterval();
        juce::Component::SafePointer<Workstation> safe(this);
        auto prepare=[safe,panel,token](sp::TransferRequest request,int channels)
        {
            auto execute=[safe,panel,token,request=std::move(request),channels](int confirmed)
            {
                if (!safe || !panel || token->load()) return;
                if (!confirmed) { panel->setPreparationStatus("Input preparation cancelled"); return; }
                safe->transformWorker.addJob([panel,token,r=request,channels]
                {
                    try
                    {
                        auto input=sp::sfx::freezeTransform(r,channels>2,r.durableFolder,[&]{return token->load();});
                        juce::MessageManager::callAsync([panel,token,input]{ if(panel && !token->load()) panel->setInput(input); });
                    }
                    catch (const std::exception &e)
                    {
                        auto reason=juce::String::fromUTF8(e.what());
                        juce::MessageManager::callAsync([panel,token,reason]{ if(panel && !token->load()) panel->setPreparationStatus(reason); });
                    }
                });
            };
            if (channels>2)
                juce::AlertWindow::showOkCancelBox(juce::MessageBoxIconType::QuestionIcon,"Prepare stereo downmix?",
                    "This provider accepts mono or stereo audio. Prepare a local stereo derivative with the project downmix matrix?",
                    "Downmix","Cancel",panel,juce::ModalCallbackFunction::create(execute));
            else execute(1);
        };
        if(workspace==Workspace::library)
        {
            auto selection=library.transferSelection();
            if(!selection) { panel->setPreparationStatus("Select an online source"); return; }
            r.source=selection->asset;
            if(scope==sp::TransferScope::sourceRange) {r.first=selection->first;r.last=selection->last;}
            prepare(std::move(r),selection->asset.channels);
        }
        else designer.session.captureTransferSnapshot(
            [prepare,r](auto doc) mutable {
                const int channels=sp::designLayout(doc).size();
                r.design=std::move(doc); prepare(std::move(r),channels);
            },
            [panel,token](auto reason){ if(panel && !token->load()) panel->setPreparationStatus(reason); });
    }
    enum class Workspace { library, edit, perform, deliver };
    Workspace workspace = Workspace::library;
    bool browserOpen = true;
    sp::DeliveryWorkspace delivery;
    sp::TransferController transfers;
    juce::File transferCatalog;
    sp::ui::LookAndFeel shellLook;
    struct Shell final : juce::Component
    {
        sp::ui::TextActionButton library{"Library", true}, edit{"Edit", true}, perform{"Perform", true},
            deliver{"Deliver", true};
        sp::ui::TextActionButton generate{"Create"}, transform{"Picture"}, tools{"Tools"};
        sp::IconButton search{"Search commands", sp::ActionIcon::commands};
        sp::IconButton settings{"Settings", sp::ActionIcon::settings};
        sp::IconButton save{"Save design", sp::ActionIcon::save};
        sp::ui::FileDragButton transfer{"Prepare audio to drag"};
        sp::IconButton resolveTransfer{"Send to DaVinci Resolve", sp::ActionIcon::resolve};
        sp::IconButton transferOptions{"Transfer options", sp::ActionIcon::transferOptions};
        sp::IconButton transferReceipts{"Transfer receipts", sp::ActionIcon::history};
        juce::Label transferStatus;
        std::array<sp::ui::TextActionButton *, 4> tabs{&library, &edit, &perform, &deliver};

        Shell()
        {
            setTitle("Workspaces");
            library.setWorkspaceIcon(sp::ActionIcon::libraryMode);
            edit.setWorkspaceIcon(sp::ActionIcon::editMode);
            perform.setWorkspaceIcon(sp::ActionIcon::performMode);
            deliver.setWorkspaceIcon(sp::ActionIcon::deliverMode);
            for (auto *action : {&generate, &transform, &tools})
                action->setMenuStyle();
            for (auto *tab : tabs)
                addAndMakeVisible(*tab);
            for (auto *button : {&save, &search, &settings})
                addAndMakeVisible(*button);
            addAndMakeVisible(generate);
            addAndMakeVisible(transform);
            addAndMakeVisible(tools);
            generate.setTooltip("Generate sound effects or transform audio");
            transform.setTooltip("Video, cut detection, cues and Resolve");
            tools.setTooltip("Edit clips, add tracks, build instruments and apply effects");
            addChildComponent(transfer);
            addChildComponent(resolveTransfer);
            resolveTransfer.setIconSize(24.f);
            transfer.setIconSize(23.f);
            addChildComponent(transferOptions);
            addChildComponent(transferReceipts);
            addAndMakeVisible(transferStatus);
            transferStatus.setFont(juce::FontOptions(12.f));
            transferStatus.setJustificationType(juce::Justification::centredRight);
            transferStatus.setInterceptsMouseClicks(true, false);
        }
        void resized() override
        {
            auto row = getLocalBounds().reduced(12, 6);
            generate.setBounds(115, 6, 62, row.getHeight());
            transform.setBounds(181, 6, 66, row.getHeight());
            tools.setBounds(251, 6, 56, row.getHeight());
            auto tools = row.removeFromRight(106);
            save.setBounds(tools.removeFromLeft(34));
            search.setBounds(tools.removeFromLeft(34));
            settings.setBounds(tools.removeFromLeft(34));
            auto nav = getLocalBounds().withSizeKeepingCentre(396, row.getHeight());
            const auto statusStart = nav.getRight() + 8;
            for (auto *tab : tabs)
            {
                tab->setBounds(nav.removeFromLeft(99).reduced(1, 0));
            }
            auto send = row.removeFromRight(106);
            transferOptions.setBounds(send.removeFromRight(34));
            resolveTransfer.setBounds(send.removeFromLeft(36));
            transfer.setBounds(send);
            transferReceipts.setBounds(transferOptions.getBounds());
            transferStatus.setBounds(row.withLeft(std::min(statusStart, row.getRight())).reduced(6, 0));
        }
        void paint(juce::Graphics &g) override
        {
            g.fillAll(sp::ui::surface);
            auto rail = library.getBounds().getUnion(deliver.getBounds()).toFloat().expanded(3.f);
            g.setColour(sp::ui::background);
            g.fillRoundedRectangle(rail, 10.f);
            g.setColour(sp::ui::line);
            g.drawRoundedRectangle(rail, 10.f, 1.f);
            g.setColour(sp::ui::accent);
            for (int i = 0; i < 5; ++i)
            {
                float h = std::array<float, 5>{7, 16, 24, 12, 6}[(size_t)i];
                g.fillRoundedRectangle(12.f + i * 4, (getHeight() - h) * .5f, 2.6f, h, 1.3f);
            }
            g.setColour(sp::ui::line);
            g.drawHorizontalLine(getHeight() - 1, 0, (float)getWidth());
            g.setColour(sp::ui::text);
            g.setFont(juce::FontOptions(15.f, juce::Font::bold));
            g.drawText("SoundPlus", 36, 0, 78, getHeight(), juce::Justification::centredLeft);
        }
    } shell;

    void setupShell()
    {
        for (int i = 0; i < (int)shell.tabs.size(); ++i)
            shell.tabs[(size_t)i]->onClick = [this, i] { chooseWorkspace((Workspace)i); };
        shell.settings.onClick = [this] { showSettings(); };
        shell.transform.onClick = [this] { actionMenu(shell.transform, "Picture"); };
        shell.generate.onClick = [this] { actionMenu(shell.generate, "Create"); };
        shell.tools.onClick = [this] { actionMenu(shell.tools, "Tools"); };
        shell.search.onClick = [this] { showCommands(); };
        shell.save.onClick = [this] { designer.saveFromShell(); };
        shell.transfer.onClick = [this] { runQuickTransfer(workspace, sp::TransferAction::drag); };
        shell.resolveTransfer.onClick = [this] { runQuickTransfer(workspace, sp::TransferAction::resolve); };
        shell.transferOptions.onClick = [this] { showTransfer(workspace, shell.transferOptions); };
        shell.transferReceipts.onClick = [this] { showTransfer(workspace, shell.transferReceipts); };
        shell.transfer.resolveFile = [this] { return readyQuickDrag(workspace); };
        library.dragTransferButton().resolveFile = [this] { return readyQuickDrag(Workspace::library); };
        library.dragTransferButton().onClick = [this] { runQuickTransfer(Workspace::library, sp::TransferAction::drag); };
        library.sendTransferButton().onClick = [this] { runQuickTransfer(Workspace::library, sp::TransferAction::resolve); };
        library.transferSettingsButton().onClick = [this] { showTransfer(Workspace::library, library.transferSettingsButton()); };
    }
    void chooseWorkspace(Workspace target)
    {
        if (workspace == Workspace::deliver && target != workspace)
            delivery.leave();
        const bool entry = target == Workspace::deliver && target != workspace;
        workspace = target;
        if (target == Workspace::edit || target == Workspace::perform)
            designer.showPerform(target == Workspace::perform);
        if (entry)
            delivery.enter();
        syncWorkspace();
        if (isShowing())
        {
            if (target == Workspace::library) library.grabKeyboardFocus();
            else if (target != Workspace::deliver) designer.grabKeyboardFocus();
        }
    }
    void syncWorkspace()
    {
        const auto index = (int)workspace;
        preferences.setValue("workspace", index);
        preferences.setValue("designerActive", workspace != Workspace::library);
        const bool designing = workspace == Workspace::edit || workspace == Workspace::perform;

        shell.transfer.setVisible(designing);
        shell.resolveTransfer.setVisible(designing);
        shell.transferOptions.setVisible(designing);
        shell.transferReceipts.setVisible(workspace == Workspace::deliver);
        timerCallback();
        for (int i = 0; i < (int)shell.tabs.size(); ++i)
            shell.tabs[(size_t)i]->setToggleState(i == index, juce::dontSendNotification);
        resized();
    }
    bool availableForTransfer(Workspace from, sp::TransferScope scope) const
    {
        using S = sp::TransferScope;
        if (from == Workspace::library)
        {
            const auto pick = library.transferSelection();
            return pick && (scope == S::original || (scope == S::sourceRange && pick->last > pick->first));
        }
        if (from == Workspace::deliver)
            return false;
        const auto &session = designer.session;
        if (session.inputBusy() || session.midiBusy() || session.takeBusy() || session.transitionPending() ||
            session.rendering)
            return false;
        const auto &d = session.document;
        if (const auto *take = sp::selectedTake(d))
            return take->complete && (scope == S::take || scope == S::allPads);
        const auto &mix = d.activeMix();
        if (scope == S::take || d.activeTake.isNotEmpty())
            return false;
        if (scope == S::clip)
            return std::any_of(mix.layers.begin(), mix.layers.end(),
                               [&](const auto &layer) { return layer.id == d.selectedLayer; });
        if (scope == S::track || scope == S::trackRange)
        {
            const auto *owner = sp::findTrack(mix, d.selectedTrack);
            return owner && (owner->kind == sp::TrackKind::audio || owner->kind == sp::TrackKind::midiInstrument ||
                             owner->kind == sp::TrackKind::groupBus);
        }
        if (scope == S::pad || scope == S::padRange)
            return std::any_of(mix.layers.begin(), mix.layers.end(),
                [&](const auto &layer) { return sp::padLayerOwner(mix, layer.id) == d.performPad; });
        return !mix.layers.empty() || sp::hasMidi(mix);
    }
    void beginTransfer(Workspace from, sp::TransferScope scope, sp::TransferAction action, bool copy,
                       int64_t first, int64_t last, int track, juce::String replaceItem = {},
                       juce::String replacesReceipt = {}, int64_t atFrame = -1)
    {
        if (!transfers.reserve((int)from, transferKey(from, scope, copy, first, last)))
            return;
        if (!availableForTransfer(from, scope))
        {
            transfers.fail("Transfer selection is unavailable");
            return;
        }
        sp::TransferRequest r;
        r.scope = scope;
        r.action = action;
        r.saveCopy = copy;
        r.copyBookmark = preferences.getValue("transfer.copyBookmark");
        r.resolveTrack = track;
        r.replaceItem = replaceItem;
        r.replacesReceipt = replacesReceipt;
        r.atFrame = atFrame;
        r.first = first;
        r.last = last;
        r.catalog = transferCatalog;
        r.durableFolder = from == Workspace::library ? transferCatalog.getSiblingFile("Transfer Media")
                                                     : designer.session.outputFolder().getChildFile("Transfers");
        if (from == Workspace::library)
        {
            auto pick = library.transferSelection();
            if (!pick)
            {
                transfers.fail("Select an available Library source");
                return;
            }
            r.source = pick->asset;
            r.first = scope == sp::TransferScope::sourceRange ? pick->first : 0;
            r.last = scope == sp::TransferScope::sourceRange ? pick->last : pick->asset.samples;
            transfers.start(std::move(r));
            return;
        }
        if (!sp::TransferPanel::projectRange(scope))
        {
            r.first = 0;
            r.last = -1;
        }
        juce::Component::SafePointer<Workstation> safe(this);
        designer.session.captureTransferSnapshot(
            [safe, r = std::move(r)](auto document) mutable
            {
                if (safe)
                {
                    r.design = std::move(document);
                    safe->transfers.start(std::move(r));
                }
            },
            [safe](auto message) { if (safe) safe->transfers.fail(message); });
    }
    sp::TransferScope quickScope(Workspace from) const
    {
        const auto scope = sp::TransferPanel::preferredScope(preferences, (int)from);
        return from == Workspace::library && scope == sp::TransferScope::sourceRange &&
            !availableForTransfer(from, scope) ? sp::TransferScope::original : scope;
    }
    std::pair<int64_t, int64_t> transferInterval() const
    {
        const auto &d = designer.session.document;
        return {std::max<int64_t>(0, d.renderSettings.first),
                d.renderSettings.last >= 0 ? d.renderSettings.last : sp::mixDuration(d.activeMix(), d.sampleRate)};
    }
    juce::String transferKey(Workspace from, sp::TransferScope scope, bool copy,
                             int64_t first, int64_t last) const
    {
        juce::StringArray parts{juce::String((int)from), juce::String((int)scope),
                               juce::String((int)copy),
                               copy ? preferences.getValue("transfer.copyBookmark") : juce::String()};
        if (from == Workspace::library)
        {
            if (const auto selected = library.transferSelection())
            {
                parts.add(selected->asset.id);
                parts.add(juce::String((juce::int64)selected->asset.revision));
                if (scope == sp::TransferScope::sourceRange)
                {
                    parts.add(juce::String(selected->first));
                    parts.add(juce::String(selected->last));
                }
            }
        }
        else
        {
            const auto &d = designer.session.document;
            parts.addArray({d.id, d.activeVariation, d.activeTake, d.selectedTrack, d.selectedLayer,
                            juce::String((juce::int64)d.revision), juce::String(d.performPad),
                            designer.session.outputFolder().getFullPathName()});
            if (sp::TransferPanel::projectRange(scope))
                parts.addArray({juce::String(first), juce::String(last)});
        }
        juce::Array<juce::var> key;
        for (const auto &part : parts)
            key.add(part);
        return juce::JSON::toString(juce::var(std::move(key)), true);
    }
    bool currentDrag(const sp::TransferController::State &state, Workspace from) const
    {
        if (state.running || state.workspace != (int)from || state.artifact.file == juce::File() ||
            state.status == "Cancelled")
            return false;
        const auto scope = quickScope(from);
        const auto [first, last] = transferInterval();
        return availableForTransfer(from, scope) && state.selectionKey ==
            transferKey(from, scope, preferences.getBoolValue("transfer.saveCopy"), first, last);
    }
    juce::File readyQuickDrag(Workspace from) const
    {
        const auto state = transfers.snapshot();
        return currentDrag(state, from) && sp::transferArtifactUnchanged(state.artifact)
            ? state.artifact.file : juce::File();
    }
    void runQuickTransfer(Workspace from, sp::TransferAction action)
    {
        if (action == sp::TransferAction::drag && readyQuickDrag(from) != juce::File())
            return;
        const auto [first, last] = transferInterval();
        beginTransfer(from, quickScope(from), action, preferences.getBoolValue("transfer.saveCopy"),
                      first, last, preferences.getIntValue("transfer.track"));
        timerCallback();
    }
    void timerCallback() override
    {
        const auto state = transfers.snapshot();
        auto refresh = [&](sp::IconButton &drag, sp::IconButton &send, Workspace from)
        {
            const juce::String name = currentDrag(state, from) ? "Drag prepared audio" : "Prepare audio to drag";
            if (name != drag.getButtonText())
            {
                drag.setButtonText(name);
                drag.setTooltip(name);
            }
            const auto enabled = !state.running && availableForTransfer(from, quickScope(from));
            drag.setEnabled(enabled);
            send.setEnabled(enabled);
            const auto track = preferences.getIntValue("transfer.track");
            send.setTooltip(track > 0 ? "Send to Resolve A" + juce::String(track) : "Send to DaVinci Resolve");
        };
        refresh(library.dragTransferButton(), library.sendTransferButton(), Workspace::library);
        if (workspace == Workspace::edit || workspace == Workspace::perform)
            refresh(shell.transfer, shell.resolveTransfer, workspace);
        const bool show = state.workspace == (int)workspace &&
            (state.status != "Ready to drag" || currentDrag(state, workspace));
        const auto status = state.error.isNotEmpty() ? state.error
            : state.placedTrack > 0 ? "Placed on A" + juce::String(state.placedTrack) : state.status;
        shell.transferStatus.setText(show ? status : juce::String(), juce::dontSendNotification);
        shell.transferStatus.setTooltip(show ? status : juce::String());
    }
    void showTransfer(Workspace from, juce::Component &anchor)
    {
        auto &d = designer.session.document;
        const auto &mix = d.activeMix();
        const auto [first, last] = transferInterval();
        auto context = d.name;
        if (from == Workspace::library)
        {
            auto selected = library.transferSelection();
            context = selected ? selected->asset.name : "Select a Library recording";
            if (selected && selected->last > selected->first)
                context += "  |  " + juce::String(selected->first) + " - " + juce::String(selected->last) + " samples";
        }
        else if (from == Workspace::perform)
            context += "  |  Pad " + juce::String::charToString((juce::juce_wchar)('A' + d.performPad));
        else if (auto *track = sp::findTrack(mix, d.selectedTrack); track && from == Workspace::edit)
            context += "  |  " + track->name;
        juce::Component::SafePointer<Workstation> safe(this);
        auto panel = std::make_unique<sp::TransferPanel>(preferences, transfers, (int)from, context,
            [this, from](auto candidate) { return availableForTransfer(from, candidate); }, first, last,
            [safe, from](auto selected, auto target, bool copy, int64_t begin, int64_t end, int track)
            {
                if (safe) safe->beginTransfer(from, selected, target, copy, begin, end, track);
            });
        juce::CallOutBox::launchAsynchronously(std::move(panel), getLocalArea(&anchor, anchor.getLocalBounds()), this);
    }
    // Appearance preferences: "theme" is a theme id or "system" (Match macOS); "accent" indexes
    // sp::ui::accentChoices; "interfaceScale" is a percentage. Theme state is UI-only and never
    // stored in designs, takes, packages or receipts.
    juce::String themePreference() const
    {
        // Migrate the original Dark/Light switch on first run of this build.
        if (!preferences.containsKey("theme"))
            return preferences.getBoolValue("lightAppearance") ? "daylight" : "midnight";
        return preferences.getValue("theme");
    }
    static int resolvedTheme(const juce::String &preference)
    {
        if (preference == "system")
            return juce::Desktop::getInstance().isDarkModeActive() ? 0 : 1;
        return sp::ui::themeIndexFor(preference);
    }
    void restoreAppearance()
    {
        applyTheme(resolvedTheme(themePreference()), preferences.getIntValue("accent", 0));
        applyInterfaceScale(preferences.getIntValue("interfaceScale", 100));
    }
    void darkModeSettingChanged() override
    {
        if (themePreference() == "system")
            applyTheme(resolvedTheme("system"), sp::ui::accentIndex);
    }
    void selectTheme(const juce::String &preference)
    {
        preferences.setValue("theme", preference);
        applyTheme(resolvedTheme(preference), sp::ui::accentIndex);
    }
    void selectAccent(int choice)
    {
        preferences.setValue("accent", choice);
        applyTheme(sp::ui::themeIndex, choice);
    }
    void applyInterfaceScale(int percent)
    {
        percent = percent == 115 || percent == 130 ? percent : 100;
        preferences.setValue("interfaceScale", percent);
        juce::Desktop::getInstance().setGlobalScaleFactor((float)percent / 100.f);
    }
    void applyAppearance(bool light) { selectTheme(light ? "daylight" : "midnight"); }
    // Waveform cache limit in MB (0 = unlimited, the default). Trimming runs off the message thread.
    void trimWaveformCache()
    {
        const auto limit = (int64_t)preferences.getIntValue("waveformCacheMB", 0) * 1024 * 1024;
        if (limit <= 0)
            return;
        auto folder = catalogFile.getParentDirectory().getChildFile("waveforms");
        juce::Thread::launch([folder, limit] { sp::trimDerivedCache(folder, limit); });
    }
    void applyTheme(int theme, int accentChoice)
    {
        using namespace sp::ui;
        static bool applied = false;
        if (applied && themeIndex == theme && accentIndex == accentChoice)
            return;
        const auto before = effectiveColours(applied ? themeIndex : 0, applied ? accentIndex : 0);
        const auto after = effectiveColours(theme, accentChoice);
        applied = true;
        setTheme(theme, accentChoice);
        sp::icons::preload();
        std::set<LookAndFeel *> looks;
        auto visit = [&](auto &self, juce::Component &component) -> void
        {
            if (auto *look = dynamic_cast<LookAndFeel *>(&component.getLookAndFeel()))
                looks.insert(look);
            for (int id : {int(juce::Label::textColourId), int(juce::TextEditor::textColourId),
                           int(juce::Label::backgroundColourId), int(juce::TextEditor::backgroundColourId),
                           int(juce::TextEditor::outlineColourId), int(juce::TextButton::buttonColourId),
                           int(juce::Slider::textBoxTextColourId), int(juce::Slider::trackColourId),
                           int(juce::ListBox::backgroundColourId), int(juce::ComboBox::textColourId)})
            {
                if (!component.isColourSpecified(id))
                    continue;
                auto colour = component.findColour(id);
                auto rgb = colour.withAlpha(1.f).getARGB();
                auto match = std::find(before.begin(), before.end(), rgb);
                if (match != before.end())
                {
                    auto themed = juce::Colour(after[(size_t)(match - before.begin())])
                                      .withAlpha(colour.getFloatAlpha());
                    if (auto *editor = dynamic_cast<juce::TextEditor *>(&component);
                        editor && id == juce::TextEditor::textColourId)
                        editor->applyColourToAllText(themed);
                    else
                        component.setColour(id, themed);
                }
            }
            for (auto *child : component.getChildren())
                self(self, *child);
        };
        visit(visit, *this);
        for (auto *look : looks)
            look->refreshPalette();
        sendLookAndFeelChange();
        repaint();
        // Keep the legacy key current so an older build reopens with the nearest appearance.
        preferences.setValue("lightAppearance", lightAppearance);
    }
    void moveToCue(int64_t frame, int nudge)
    {
        chooseWorkspace(Workspace::edit);
        auto &s = designer.session;
        auto &d = s.document;
        auto *clip = s.selectedLayer();
        if (!clip || (nudge && !d.picture))
        {
            s.message = !clip ? "Select an audio clip first" : "Open a video to nudge by picture frames";
            return designer.repaint();
        }
        int64_t delta = frame - sp::layerSyncFrame(*clip, d.sampleRate);
        if (nudge)
            delta = nudge * (sp::pictureFrameToSample(*d.picture, 1, (int64_t)d.sampleRate) -
                             d.picture->offsetSample);
        if (clip->placement + delta < 0)
        {
            s.message = "This sync point would place the clip before zero";
            return designer.repaint();
        }
        if (delta != 0)
            s.edit(nudge ? "Nudge clip" : "Place sync on cue", [delta, id = clip->id](auto &doc)
            {
                if (auto *layer = sp::findClip(doc.activeMix(), id)) layer->placement += delta;
            });
    }
    std::vector<sp::ui::WorkspaceCommands::Command> commandActions()
    {
        using Command = sp::ui::WorkspaceCommands::Command;
        juce::Component::SafePointer<Workstation> safe(this);
        std::vector<Command> commands;
        for (int i = 0; i < (int)shell.tabs.size(); ++i)
            commands.push_back({shell.tabs[(size_t)i]->getButtonText(),
                                [safe, i] { if (safe) safe->chooseWorkspace((Workspace)i); }});
        if (workspace!=Workspace::deliver) commands.push_back({"Transform Audio",[safe]{ if(safe) safe->chooseTransform(); }});
        commands.push_back({"Generate SFX", [safe] { if (safe) safe->openGenerator(); }});
        commands.push_back({"Find sounds", [safe]
            { if (safe) { safe->chooseWorkspace(Workspace::library); safe->library.focusSearch(); } }});
        commands.push_back({"Save design", [safe] { if (safe) safe->designer.saveFromShell(); }});
        commands.push_back({"Settings", [safe] { if (safe) safe->showSettings(); }});
        commands.push_back({juce::String::fromUTF8("Restore catalog backup…"), [safe] { if (safe) safe->chooseCatalogBackup(); }});
        commands.push_back({juce::String::fromUTF8("Import CUE markers…"), [safe] { if (safe) safe->importCue(); }});
        commands.push_back({juce::String::fromUTF8("Tools: Open sound…"), [safe] { if (safe) safe->library.onOpenSound(); }});
        auto editAction = [&](const juce::String &name, auto fn)
        {
            commands.push_back({"Tools: " + name, [safe, fn]
            {
                if (safe) { safe->chooseWorkspace(Workspace::edit); fn(safe->designer); }
            }});
        };
        editAction("New audio track", [](auto &v) { v.newAudioTrack(); });
        editAction(juce::String::fromUTF8("Import MIDI file…"), [](auto &v) { v.importMidiFile(); });
        editAction("New MIDI instrument and piano roll", [](auto &v) { v.scoringClip(true); });
        editAction("Open selected MIDI piano roll", [](auto &v) { v.scoringClip(false); });
        editAction("Effects and plug-ins", [](auto &v) { v.showEffects(); });
        editAction("Split at playhead", [](auto &v) { v.splitAtPlayhead(); });
        editAction("Duplicate selection", [](auto &v) { v.duplicateSelection(); });
        editAction("Reverse selected audio clip", [](auto &v)
        {
            if (!v.session.selectedLayer()) { v.session.message = "Select an audio clip first"; v.repaint(); return; }
            v.session.edit("Reverse clip", [](auto &doc)
            {
                if (auto *clip = sp::findClip(doc.activeMix(), doc.selectedLayer)) clip->reverse = !clip->reverse;
            });
        });
        commands.push_back({"Tools: Blend two free clips on empty pad", [safe]
        {
            if (safe) { safe->chooseWorkspace(Workspace::perform); safe->designer.quickBlend(); }
        }});
        for (int dir : {-1, 1})
        {
            commands.push_back({dir < 0 ? "Tools: Move clip earlier one frame" : "Tools: Move clip later one frame",
                                [safe, dir] { if (safe) safe->moveToCue(0, dir); }});
            commands.push_back({dir < 0 ? "Picture: Previous cue or marker" : "Picture: Next cue or marker",
                [safe, dir]
                {
                    if (safe) { safe->chooseWorkspace(Workspace::edit); safe->designer.session.navigateMarker(dir); }
                }});
        }
        // M10 Resolve link commands.
        auto report = [safe](const juce::String &message, bool)
        {
            if (safe)
            {
                safe->designer.session.message = message;
                safe->designer.repaint();
            }
        };
        commands.push_back({"Resolve: Link design to timeline start", [safe, report]
            { if (safe) { safe->chooseWorkspace(Workspace::edit); safe->resolveLink->link(false, report); } }});
        commands.push_back({"Resolve: Link design at Resolve playhead", [safe, report]
            { if (safe) { safe->chooseWorkspace(Workspace::edit); safe->resolveLink->link(true, report); } }});
        commands.push_back({"Resolve: Import markers as spots", [safe, report]
            { if (safe) safe->resolveLink->importMarkers(report); }});
        commands.push_back({resolveLink->following() ? "Resolve: Stop following playhead" : "Resolve: Follow playhead",
            [safe, report]
            {
                if (!safe)
                    return;
                const bool on = !safe->resolveLink->following();
                safe->resolveLink->setFollow(on);
                report(on ? "Following the Resolve playhead while stopped" : "Stopped following Resolve", true);
            }});
        commands.push_back({"Resolve: Send playhead to Resolve", [safe, report]
            { if (safe) safe->resolveLink->sendPlayhead(report); }});
        for (bool otio : {false, true})
            commands.push_back({otio ? juce::String::fromUTF8("Resolve: Export timeline (OTIO, keeps tracks + spots)…")
                                     : juce::String::fromUTF8("Resolve: Export timeline (FCPXML, single track)…"),
                [safe, report, otio] { if (safe) safe->exportResolveTimeline(otio, report); }});
        commands.push_back({"Resolve: Replace last placement with new version", [safe]
            { if (safe) safe->replaceLastPlacement(); }});
        // Sync modes (M10 improvement): chase follows Resolve locates and locks to its playback.
        for (auto [label, m] : {std::pair{"Resolve: Sync off", sp::ResolveLinkController::SyncMode::off},
                                {"Resolve: Follow Resolve (locates and stop position)", sp::ResolveLinkController::SyncMode::chase},
                                {"Resolve: Two-way sync (follow + push SoundPlus locates/stops)", sp::ResolveLinkController::SyncMode::twoWay}})
            commands.push_back({juce::String(label) + (resolveLink->syncMode() == m ? juce::String::fromUTF8("  ✓") : ""),
                [safe, report, m, label]
                {
                    if (!safe)
                        return;
                    safe->resolveLink->setSyncMode(m);
                    report(juce::String(label).fromFirstOccurrenceOf(": ", false, false) + " active", true);
                }});
        commands.push_back({resolveLink->markerSyncing() ? "Resolve: Stop live marker sync" : "Resolve: Live marker sync",
            [safe, report]
            {
                if (!safe)
                    return;
                const bool on = !safe->resolveLink->markerSyncing();
                safe->resolveLink->setMarkerSync(on);
                report(on ? "Live marker sync on (editor markers in, SoundPlus spots out)" : "Live marker sync off", true);
            }});
        commands.push_back({"Resolve: Push SoundPlus spots as markers", [safe, report]
            { if (safe) safe->resolveLink->pushSpots(report); }});
        commands.push_back({"Resolve: Send design at its linked position", [safe, report]
            {
                if (!safe)
                    return;
                const auto &d = safe->designer.session.document;
                if (!d.resolveLink)
                    return report("Link this design to a Resolve timeline first", false);
                const auto [first, last] = safe->transferInterval();
                const auto frame = sp::sampleToResolveFrame(*d.resolveLink, first, d.sampleRate);
                safe->beginTransfer(Workspace::edit, sp::TransferScope::mixRange, sp::TransferAction::resolve, false,
                                    first, last, 0, {}, {}, frame);
            }});
        // M13 search by voice (needs the local AI model for sound similarity).
        commands.push_back({"Library: Search by voice (record 4 s)", [safe, report]
            {
                if (!safe)
                    return;
                safe->chooseWorkspace(Workspace::library);
                auto take = safe->catalogFile.getSiblingFile("voice-query.wav");
                safe->library.setStatusNote("Recording 4 s voice sketch…");
                sp::recordVoiceQuery(take, 4.0, [safe, take](bool ok, juce::String error)
                {
                    if (!safe)
                        return;
                    if (!ok)
                    {
                        safe->library.setStatusNote(error);
                        return;
                    }
                    safe->library.setStatusNote("Searching sounds like your voice sketch");
                    safe->library.searchByExampleFile(take);
                });
            }});
        // M16 design tools (non-destructive renders of the selected clip).
        for (const auto &tool : sp::DesignToolController::tools())
            commands.push_back({"Design: " + tool.name + (tool.params.empty() ? juce::String() : juce::String::fromUTF8("…")),
                [safe, report, tool]
                {
                    if (!safe)
                        return;
                    safe->chooseWorkspace(Workspace::edit);
                    safe->designTools->choose(tool, report);
                }});
        // M12 picture reference and spotting.
        commands.push_back({juce::String::fromUTF8("Picture: Open video file…"), [safe, report]
            { if (safe) safe->openPictureFile(report); }});
        commands.push_back({"Picture: Render proxy from linked Resolve range", [safe, report]
            { if (safe) { safe->chooseWorkspace(Workspace::edit); safe->picture->renderProxy(report); } }});
        commands.push_back({picture->visible() ? "Picture: Hide window" : "Picture: Show window", [safe]
            { if (safe) safe->picture->show(!safe->picture->visible()); }});
        commands.push_back({"Picture: Check proxy matches the Resolve edit", [safe, report]
            { if (safe) safe->picture->checkProxy(report); }});
        commands.push_back({"Picture: Detect cuts and hits", [safe, report]
            { if (safe) { safe->chooseWorkspace(Workspace::edit); safe->picture->detect(report); } }});
        commands.push_back({"Picture: Accept proposals as spots", [safe, report]
            { if (safe) safe->picture->acceptProposals(report); }});
        commands.push_back({"Picture: Clear proposals", [safe, report]
            { if (safe) { safe->picture->clearProposals(); report("Proposals cleared", true); } }});
        for (int frames : {1, -1})
            commands.push_back({frames > 0 ? "Picture: Slip picture later 1 frame" : "Picture: Slip picture earlier 1 frame",
                [safe, report, frames] { if (safe) safe->picture->nudge(frames, report); }});
        return commands;
    }
    void actionMenu(juce::Component &anchor, const juce::String &section)
    {
        juce::PopupMenu menu, secondary, cues, proposals;
        for (auto &cmd : commandActions())
        {
            if (cmd.name.startsWith(section + ": "))
                menu.addItem(cmd.name.fromFirstOccurrenceOf(": ", false, false), cmd.run);
            else if (section == "Create" && (cmd.name == "Generate SFX" || cmd.name == "Transform Audio"))
                menu.addItem(cmd.name, cmd.run);
            else if ((section == "Picture" && cmd.name.startsWith("Resolve: ")) ||
                     (section == "Tools" && cmd.name.startsWith("Design: ")))
                secondary.addItem(cmd.name.fromFirstOccurrenceOf(": ", false, false), cmd.run);
        }
        if (section == "Picture")
        {
            auto &s = designer.session;
            auto generation = s.documentGeneration();
            juce::Component::SafePointer<Workstation> safe(this);
            auto label = [&](const auto &name, int64_t sample)
            { return name + "    /    " + juce::String(sample / s.document.sampleRate, 3) + " s"; };
            for (const auto &spot : s.document.spots)
                if (!spot.removedInResolve)
                    cues.addItem(label(spot.name, spot.frame), [safe, generation, spot, clip = s.document.selectedLayer]
                    {
                        if (!safe) return;
                        auto &current = safe->designer.session;
                        if (current.documentGeneration() == generation && current.document.selectedLayer == clip &&
                            std::find(current.document.spots.begin(), current.document.spots.end(), spot) != current.document.spots.end())
                            safe->moveToCue(spot.frame, 0);
                    });
            for (auto &cue : s.spotProposals)
                proposals.addItem(label(cue.kind, cue.frame), [safe, generation, cue]
                {
                    if (!safe) return;
                    auto &session = safe->designer.session;
                    auto &list = session.spotProposals;
                    auto i = std::find(list.begin(), list.end(), cue);
                    if (generation != session.documentGeneration() || i == list.end()) return;
                    safe->picture->acceptProposals([safe](auto msg, bool)
                    {
                        if (safe) { safe->designer.session.message = msg; safe->designer.repaint(); }
                    }, (int)std::distance(list.begin(), i));
                });
            menu.addSeparator();
            menu.addSubMenu("Accept a single cue", proposals, !s.spotProposals.empty());
            menu.addSubMenu("Place clip sync on cue", cues, s.selectedLayer() != nullptr);
            menu.addSubMenu("Resolve", secondary);
        }
        if (section == "Tools")
        {
            menu.addSeparator();
            menu.addSubMenu("Print effects to new clips", secondary);
        }
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&anchor));
    }
    void showCommands()
    {
        auto commands = commandActions();
        auto panel = std::make_unique<sp::ui::WorkspaceCommands>(std::move(commands), getCurrentlyFocusedComponent());
        auto *focus = panel.get();
        juce::CallOutBox::launchAsynchronously(std::move(panel), shell.getLocalArea(&shell.search, shell.search.getLocalBounds()), this);
        focus->focusSearch();
    }
    std::unique_ptr<juce::FileChooser> pictureChooser;
    void openPictureFile(sp::PictureController::Done report)
    {
        pictureChooser = std::make_unique<juce::FileChooser>("Choose picture reference", juce::File(),
                                                             "*.mov;*.mp4;*.m4v");
        juce::Component::SafePointer<Workstation> safe(this);
        pictureChooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safe, report](const juce::FileChooser &c)
            {
                if (safe && c.getResult() != juce::File())
                {
                    safe->chooseWorkspace(Workspace::edit);
                    safe->picture->attach(c.getResult(), report);
                }
            });
    }
    std::unique_ptr<juce::FileChooser> timelineChooser;
    void exportResolveTimeline(bool otio, sp::ResolveLinkController::Done report)
    {
        const auto extension = otio ? juce::String(".otio") : juce::String(".fcpxml");
        timelineChooser = std::make_unique<juce::FileChooser>(
            "Export a timeline file for Resolve",
            designer.session.outputFolder().getChildFile(
                juce::File::createLegalFileName(designer.session.document.name) + extension),
            "*" + extension);
        juce::Component::SafePointer<Workstation> safe(this);
        timelineChooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles |
                                         juce::FileBrowserComponent::warnAboutOverwriting,
            [safe, otio, report, extension](const juce::FileChooser &c)
            {
                if (safe && c.getResult() != juce::File())
                    safe->resolveLink->exportTimeline(c.getResult().withFileExtension(extension), otio, report);
            });
    }
    // M10.4: re-render the last placed design scope and repoint its Resolve item at the new version.
    void replaceLastPlacement()
    {
        const auto &d = designer.session.document;
        juce::var latest;
        juce::File latestFile;
        for (auto &f : transfers.receiptDirectory().findChildFiles(juce::File::findFiles, false, "*.json"))
        {
            auto v = juce::JSON::parse(f);
            const auto status = v["status"].toString();
            if (v["document"].toString() != d.id || (status != "Placed" && status != "Replaced") ||
                v["receiver"]["item"].toString().isEmpty())
                continue;
            if (!latest.isObject() || v["date"].toString() > latest["date"].toString())
            {
                latest = v;
                latestFile = f;
            }
        }
        if (!latest.isObject())
        {
            designer.session.message = "No verified Resolve placement of this design to replace";
            designer.repaint();
            return;
        }
        std::optional<sp::TransferScope> scope;
        for (int i = (int)sp::TransferScope::original; i <= (int)sp::TransferScope::take; ++i)
            if (sp::transferScopeName((sp::TransferScope)i) == latest["scope"].toString())
                scope = (sp::TransferScope)i;
        if (!scope || *scope == sp::TransferScope::original || *scope == sp::TransferScope::sourceRange)
        {
            designer.session.message = "The last placement was not a design output";
            designer.repaint();
            return;
        }
        const auto from = *scope == sp::TransferScope::pad || *scope == sp::TransferScope::padRange ||
                                  *scope == sp::TransferScope::allPads || *scope == sp::TransferScope::take
                              ? Workspace::perform
                              : Workspace::edit;
        const auto [first, last] = transferInterval();
        beginTransfer(from, *scope, sp::TransferAction::resolve, false, first, last, 0,
                      latest["receiver"]["item"].toString(), latest["id"].toString());
    }
    std::unique_ptr<juce::FileChooser> cueChooser;
    void importCue()
    {
        cueChooser = std::make_unique<juce::FileChooser>("Import CUE markers into this design", juce::File(), "*.cue");
        juce::Component::SafePointer<Workstation> safe(this);
        cueChooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safe](const juce::FileChooser &c)
            {
                if (!safe || c.getResult() == juce::File())
                    return;
                try
                {
                    auto file = c.getResult();
                    if (file.getSize() > 1024 * 1024)
                        throw std::runtime_error("CUE sheet is too large");
                    auto count = safe->designer.session.importCueMarkers(sp::parseCueSheet(file.loadFileAsString()));
                    safe->chooseWorkspace(Workspace::edit);
                    safe->designer.session.message = "Imported " + juce::String(count) + " CUE markers";
                }
                catch (const std::exception &e)
                {
                    juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                        "CUE import failed", juce::String::fromUTF8(e.what()) + ". No markers were added.");
                }
            });
    }
    void chooseCatalogBackup()
    {
        auto backups = sp::catalogBackups(catalogFile);
        if (backups.isEmpty())
        {
            juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::InfoIcon, "No catalog backups",
                "SoundPlus backs up the catalog automatically before each upgrade. None exist yet.");
            return;
        }
        juce::PopupMenu menu;
        for (int i = 0; i < backups.size(); ++i)
            menu.addItem(i + 1, backups[i].getFileName() + "  ·  " +
                                    backups[i].getLastModificationTime().toString(true, true, false));
        juce::Component::SafePointer<Workstation> safe(this);
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&shell.search),
            [safe, backups](int chosen)
            {
                if (!safe || chosen <= 0)
                    return;
                auto backup = backups[chosen - 1];
                juce::AlertWindow::showOkCancelBox(juce::MessageBoxIconType::WarningIcon, "Restore catalog backup?",
                    "SoundPlus will quit. On the next launch it replaces the catalog with " + backup.getFileName() +
                        ". The current catalog is kept beside it, and no audio files are changed.",
                    "Restore and Quit", "Cancel", nullptr,
                    juce::ModalCallbackFunction::create([safe, backup](int ok)
                    {
                        if (!safe || !ok)
                            return;
                        auto marker = safe->catalogFile.getSiblingFile("restore-pending.json");
                        auto *o = new juce::DynamicObject();
                        o->setProperty("backup", backup.getFileName());
                        if (!marker.replaceWithText(juce::JSON::toString(juce::var(o))))
                        {
                            juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                                "Restore not scheduled", "SoundPlus could not record the restore request.");
                            return;
                        }
                        juce::JUCEApplication::getInstance()->systemRequestedQuit();
                    }));
            });
    }
    void showSettings()
    {
        // A theme card previews its own palette (background, surface row, accent bar, text) so the
        // choice is visible before it is applied; selection adds an outline and a shape mark.
        struct ThemeCard final : juce::Button
        {
            int theme = -1; // -1 = Match macOS
            explicit ThemeCard(int index, const juce::String &name) : Button(name), theme(index)
            {
                setTitle(name + " theme");
                setTooltip(name);
                setClickingTogglesState(false);
                setWantsKeyboardFocus(true);
            }
            void paintButton(juce::Graphics &g, bool over, bool) override
            {
                using namespace sp::ui;
                auto area = getLocalBounds().toFloat().reduced(2);
                auto swatch = area.removeFromTop(area.getHeight() - 18);
                auto draw = [&](juce::Rectangle<float> r, int index)
                {
                    const auto &t = themes[(size_t)index];
                    g.setColour(juce::Colour(t.base[0]));
                    g.fillRoundedRectangle(r, 5);
                    auto row = r.reduced(5).removeFromTop(r.getHeight() * .42f);
                    g.setColour(juce::Colour(t.base[1]));
                    g.fillRoundedRectangle(row, 3);
                    g.setColour(juce::Colour(t.base[4]));
                    g.fillRect(row.reduced(4, row.getHeight() * .35f).removeFromLeft(row.getWidth() * .45f));
                    g.setColour(juce::Colour(t.base[6]));
                    g.fillRoundedRectangle(r.reduced(5).removeFromBottom(5).removeFromLeft(r.getWidth() * .55f), 2);
                    g.setColour(juce::Colour(t.semantic.danger));
                    g.fillEllipse(r.getRight() - 12, r.getBottom() - 11, 6, 6);
                };
                if (theme >= 0)
                    draw(swatch, theme);
                else
                {
                    draw(swatch.withWidth(swatch.getWidth() / 2), 0);
                    draw(swatch.withTrimmedLeft(swatch.getWidth() / 2), 1);
                }
                g.setColour(getToggleState() ? accent : over ? button::hover.withAlpha(.6f) : line);
                g.drawRoundedRectangle(swatch.expanded(1), 6, getToggleState() ? 2.f : 1.f);
                if (hasKeyboardFocus(false))
                {
                    g.setColour(button::focus);
                    g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(.5f), 7, 1);
                }
                g.setColour(getToggleState() ? sp::ui::text : sp::ui::muted);
                g.setFont(juce::FontOptions(11.f, getToggleState() ? juce::Font::bold : juce::Font::plain));
                g.drawText((getToggleState() ? juce::String::fromUTF8("✓ ") : juce::String()) + getName(),
                           area.toNearestInt(), juce::Justification::centred);
            }
        };
        struct Settings final : juce::Component
        {
            sp::ui::LookAndFeel look;
            juce::Label appearance, accentLabel, sizeLabel, devices, shortcuts, version;
            juce::OwnedArray<ThemeCard> cards;
            juce::ComboBox accentChoice, interfaceSize, cacheLimit;
            juce::Label cacheLabel;
            juce::ComboBox device;
            sp::ui::TextActionButton monitor{"Output mapping"};
            Settings()
            {
                setLookAndFeel(&look);
                setTitle("SoundPlus settings");
                for (size_t i = 0; i < sp::ui::themes.size(); ++i)
                    addAndMakeVisible(cards.add(new ThemeCard((int)i, sp::ui::themes[i].name)));
                addAndMakeVisible(cards.add(new ThemeCard(-1, "Match macOS")));
                for (auto *c : std::initializer_list<juce::Component *>{&appearance, &accentLabel, &accentChoice,
                                                                       &sizeLabel, &interfaceSize, &cacheLabel,
                                                                       &cacheLimit, &devices,
                                                                       &device, &monitor, &shortcuts, &version})
                    addAndMakeVisible(c);
                appearance.setText("Appearance", juce::dontSendNotification);
                accentLabel.setText("Accent", juce::dontSendNotification);
                sizeLabel.setText("Interface size", juce::dontSendNotification);
                for (size_t i = 0; i < sp::ui::accentChoices.size(); ++i)
                    accentChoice.addItem(sp::ui::accentChoices[i].name, (int)i + 1);
                accentChoice.setTitle("Accent colour");
                for (int percent : {100, 115, 130})
                    interfaceSize.addItem(juce::String(percent) + "%", percent);
                interfaceSize.setTitle("Interface size");
                cacheLabel.setText("Waveform cache", juce::dontSendNotification);
                cacheLimit.addItem("Unlimited", 1);
                for (int mb : {256, 1024, 4096})
                    cacheLimit.addItem(mb < 1024 ? juce::String(mb) + " MB" : juce::String(mb / 1024) + " GB",
                                       mb + 1);
                cacheLimit.setTitle("Waveform cache limit");
                cacheLimit.setTooltip("Oldest waveform previews are removed first. They are rebuilt on demand; "
                                      "recordings are never touched.");
                devices.setText("Audio output", juce::dontSendNotification);
                shortcuts.setText(juce::String::fromUTF8("⌘K Commands    ⌘S Save    Space Play / Stop"),
                                  juce::dontSendNotification);
                version.setText(juce::String::fromUTF8("SoundPlus · ") + juce::JUCEApplication::getInstance()->getApplicationVersion(),
                                juce::dontSendNotification);
                device.setTitle("Audio output");
                setSize(420, 364);
            }
            ~Settings() override { setLookAndFeel(nullptr); }
            void paint(juce::Graphics &g) override { g.fillAll(sp::ui::surface); }
            void resized() override
            {
                auto area = getLocalBounds().reduced(12);
                appearance.setBounds(area.removeFromTop(22));
                auto row = area.removeFromTop(74);
                const int cardWidth = row.getWidth() / cards.size();
                for (auto *card : cards)
                    card->setBounds(row.removeFromLeft(cardWidth).reduced(3, 0));
                area.removeFromTop(8);
                auto accentRow = area.removeFromTop(30);
                accentLabel.setBounds(accentRow.removeFromLeft(110));
                accentChoice.setBounds(accentRow.removeFromLeft(170));
                area.removeFromTop(4);
                auto sizeRow = area.removeFromTop(30);
                sizeLabel.setBounds(sizeRow.removeFromLeft(110));
                interfaceSize.setBounds(sizeRow.removeFromLeft(100));
                area.removeFromTop(4);
                auto cacheRow = area.removeFromTop(30);
                cacheLabel.setBounds(cacheRow.removeFromLeft(110));
                cacheLimit.setBounds(cacheRow.removeFromLeft(120));
                area.removeFromTop(6);
                devices.setBounds(area.removeFromTop(25));
                auto output = area.removeFromTop(32);
                monitor.setBounds(output.removeFromRight(112));
                device.setBounds(output.withTrimmedRight(6));
                shortcuts.setBounds(area.removeFromTop(37));
                version.setBounds(area.removeFromTop(26));
            }
        };
        auto panel = std::make_unique<Settings>();
        auto *options = panel.get();
        auto refresh = [this, options]
        {
            const auto preference = themePreference();
            for (auto *card : options->cards)
                card->setToggleState(card->theme < 0 ? preference == "system"
                                                     : preference != "system" && card->theme == sp::ui::themeIndex,
                                     juce::dontSendNotification);
            options->accentChoice.setSelectedId(sp::ui::accentIndex + 1, juce::dontSendNotification);
            options->interfaceSize.setSelectedId(preferences.getIntValue("interfaceScale", 100),
                                                 juce::dontSendNotification);
            options->look.refreshPalette();
            options->sendLookAndFeelChange();
            options->repaint();
        };
        refresh();
        for (auto *card : options->cards)
            card->onClick = [this, card, refresh]
            {
                selectTheme(card->theme < 0 ? juce::String("system")
                                            : juce::String(sp::ui::themes[(size_t)card->theme].id));
                refresh();
            };
        options->accentChoice.onChange = [this, options, refresh]
        {
            selectAccent(options->accentChoice.getSelectedId() - 1);
            refresh();
        };
        options->interfaceSize.onChange = [this, options]
        { applyInterfaceScale(options->interfaceSize.getSelectedId()); };
        options->cacheLimit.setSelectedId(preferences.getIntValue("waveformCacheMB", 0) + 1, juce::dontSendNotification);
        options->cacheLimit.onChange = [this, options]
        {
            preferences.setValue("waveformCacheMB", options->cacheLimit.getSelectedId() - 1);
            trimWaveformCache();
        };
        auto state = library.audioClient().status();
        if (auto *outputs = state["outputs"].getArray())
            for (const auto &value : *outputs)
                options->device.addItem(value.toString(), options->device.getNumItems() + 1);
        options->device.setTextWhenNothingSelected("Audio service starting");
        options->device.setText(state["device"].toString(), juce::dontSendNotification);
        options->device.onChange = [this, options] { library.audioClient().device(options->device.getText()); };
        options->monitor.onClick = [this, options]
        {
            if (auto *box = options->findParentComponentOfClass<juce::CallOutBox>())
                box->dismiss();
            chooseWorkspace(Workspace::edit);
            designer.monitorFromShell();
        };
        juce::CallOutBox::launchAsynchronously(std::move(panel), shell.settings.getBounds(), this);
    }
    struct Divider : juce::Component
    {
        explicit Divider(Workstation &){setTitle("Library sidebar divider");}
        void paint(juce::Graphics &g) override{g.fillAll(sp::ui::background);g.setColour(sp::ui::line);g.drawVerticalLine(2,12,(float)getHeight()-12);}
    } divider;
    juce::TooltipWindow tooltips{this,600};
};
