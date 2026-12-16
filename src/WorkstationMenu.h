#pragma once
#include "Workstation.h"

// JUCE asks for fresh items when a native menu opens. Keep actions lifetime-safe
// because macOS can dispatch them after the menu (or the window) has closed.
class WorkstationMenu final : public juce::MenuBarModel
{
    using Workspace = Workstation::Workspace;
    Workstation &app;

  public:
    explicit WorkstationMenu(Workstation &w) : app(w) {}
    juce::StringArray getMenuBarNames() override
    {
        return {"File", "Edit", "View", "Track", "Transport", "Effects", "Picture"};
    }
    void menuItemSelected(int, int) override {} // Each item carries its action.

    juce::PopupMenu getMenuForIndex(int, const juce::String &name) override
    {
        juce::PopupMenu menu;
        auto &s = app.designer.session;
        const bool idle = !s.inputBusy() && !s.midiBusy() && !s.takeBusy();
        const bool hasClip = s.selectedLayer() != nullptr;
        juce::Component::SafePointer<Workstation> safe(&app);
        auto add = [&](juce::String title, auto fn, bool enabled = true, bool tick = false)
        {
            menu.addItem(title, enabled, tick,
                         [safe, fn]
                         {
                             if (safe)
                                 fn(*safe);
                         });
        };
        auto actions = app.commandActions();
        auto command = [&](const juce::String &title, bool enabled = true)
        {
            for (const auto &cmd : actions)
                if (cmd.name == title)
                {
                    menu.addItem(title.fromLastOccurrenceOf(": ", false, false), enabled, false, cmd.run);
                    break;
                }
        };
        if (name == "File")
        {
            add(
                "New Design",
                [](auto &w)
                {
                    w.chooseWorkspace(Workspace::edit);
                    w.designer.session.newDesign();
                },
                idle);
            add(
                juce::String::fromUTF8("Open Design…"),
                [](auto &w)
                {
                    w.chooseWorkspace(Workspace::edit);
                    w.designer.openDesign();
                },
                idle);
            command("Save design", idle);
            menu.addSeparator();
            command(juce::String::fromUTF8("Tools: Open sound…"), idle);
            command(juce::String::fromUTF8("Tools: Import MIDI file…"), idle);
            command(juce::String::fromUTF8("Import CUE markers…"), idle);
            menu.addSeparator();
            add("Render Design", [](auto &w) { w.designer.session.render(); }, idle);
            add("Delivery Options", [](auto &w) { w.chooseWorkspace(Workspace::deliver); }, idle);
            menu.addSeparator();
            command("Settings");
            command(juce::String::fromUTF8("Restore catalog backup…"), idle);
        }
        else if (name == "Edit")
        {
            juce::Component::SafePointer<juce::TextEditor> text(
                dynamic_cast<juce::TextEditor *>(juce::Component::getCurrentlyFocusedComponent()));
            if (text)
            {
                const bool edit = !text->isReadOnly();
                const bool selection = !text->getHighlightedRegion().isEmpty();
                add(
                    "Undo",
                    [text](auto &)
                    {
                        if (text)
                            text->undo();
                    },
                    edit);
                add(
                    "Redo",
                    [text](auto &)
                    {
                        if (text)
                            text->redo();
                    },
                    edit);
                menu.addSeparator();
                add(
                    "Cut",
                    [text](auto &)
                    {
                        if (text)
                            text->cut();
                    },
                    edit && selection);
                add(
                    "Copy",
                    [text](auto &)
                    {
                        if (text)
                            text->copy();
                    },
                    selection);
                add(
                    "Paste",
                    [text](auto &)
                    {
                        if (text)
                            text->paste();
                    },
                    edit);
                add("Select All",
                    [text](auto &)
                    {
                        if (text)
                            text->selectAll();
                    });
            }
            else
            {
                add("Undo", [](auto &w) { w.designer.session.undo(); }, idle && s.canUndo());
                add("Redo", [](auto &w) { w.designer.session.redo(); }, idle && s.canRedo());
            }
            menu.addSeparator();
            command("Tools: Split at playhead", idle);
            command("Tools: Duplicate selection", idle);
            add(
                "Stretch Clip",
                [](auto &w)
                {
                    w.chooseWorkspace(Workspace::edit);
                    w.designer.showStretch();
                },
                idle && hasClip && !s.selectedLayer()->locked && !s.selectedLayer()->pool &&
                    s.document.activeTake.isEmpty());
            command("Tools: Reverse selected audio clip", idle && hasClip);
            command("Tools: Move clip earlier one frame", idle && hasClip);
            command("Tools: Move clip later one frame", idle && hasClip);
        }
        else if (name == "View")
        {
            for (size_t i = 0; i < app.shell.tabs.size(); ++i)
                add(
                    app.shell.tabs[i]->getButtonText(), [i](auto &w) { w.chooseWorkspace((Workspace)i); },
                    true, (Workspace)i == app.workspace);
            menu.addSeparator();
            command("Find sounds");
            add(juce::String::fromUTF8("Search Commands…"), [](auto &w) { w.showCommands(); });
        }
        else if (name == "Track")
        {
            command("Tools: New audio track", idle);
            command("Tools: New MIDI instrument and piano roll", idle);
            command("Tools: Open selected MIDI piano roll", idle);
            menu.addSeparator();
            command("Tools: Blend two free clips on empty pad", idle);
        }
        else if (name == "Transport")
        {
            if (app.workspace == Workspace::library && idle)
                add("Play / Pause Preview", [](auto &w) { w.library.toggle(); });
            else
            {
                add(idle ? "Play / Pause" : "Stop Recording", [](auto &w) { w.designer.session.play(); });
                add("Return to Start", [](auto &w) { w.designer.session.seek(0); }, idle);
                add("Add Marker", [](auto &w) { w.designer.session.addMarker(); });
                command("Picture: Previous cue or marker", idle);
                command("Picture: Next cue or marker", idle);
            }
        }
        else if (name == "Effects")
        {
            command("Tools: Effects and plug-ins");
            command("Generate SFX", idle);
            command("Transform Audio", idle);
            menu.addSeparator();
            for (const auto &cmd : actions)
                if (cmd.name.startsWith("Design: "))
                    menu.addItem(cmd.name.substring(8), idle && hasClip, false, cmd.run);
        }
        else if (name == "Picture")
        {
            juce::PopupMenu resolve;
            for (const auto &cmd : actions)
                if (cmd.name.startsWith("Picture: "))
                    menu.addItem(cmd.name.substring(9), idle, false, cmd.run);
                else if (cmd.name.startsWith("Resolve: "))
                    resolve.addItem(cmd.name.substring(9), idle, false, cmd.run);
            menu.addSeparator();
            menu.addSubMenu("Resolve", resolve, idle);
        }
        return menu;
    }
};
