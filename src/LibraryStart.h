#pragma once
#include "DesignControls.h"
namespace sp
{
// An empty catalog is optional. All three entry points reuse the regular file choosers.
struct LibraryStart final : juce::Component
{
    IconButton folder{"Add folder", ActionIcon::folder, true}, sound{"Open sound", ActionIcon::file, true},
        movie{"Open video", ActionIcon::video, true};
    ui::TextActionButton browse{"Browse empty library"};
    LibraryStart()
    {
        setTitle("Start a scene");
        setOpaque(true);
        folder.setPrimary();
        for (auto *b : {&folder, &sound, &movie})
        {
            addAndMakeVisible(b);
            b->setIconSize(18);
            b->setWantsKeyboardFocus(true);
        }
        addAndMakeVisible(browse);
        setFocusContainerType(FocusContainerType::keyboardFocusContainer);
    }
    void resized() override
    {
        auto buttons = getLocalBounds().withSizeKeepingCentre(504, 44).translated(0, 90);
        for (auto *b : {&folder, &sound, &movie})
            b->setBounds(buttons.removeFromLeft(168).reduced(5, 0));
        browse.setBounds(getWidth() / 2 - 89, getHeight() / 2 + 172, 178, 30);
    }
    void paint(juce::Graphics &g) override
    {
        using namespace ui;
        const auto cx = getWidth() / 2, cy = getHeight() / 2;
        g.fillAll(background);
        g.setGradientFill(juce::ColourGradient(accent.withAlpha(.085f), cx, cy - 115,
                                              accent.withAlpha(0.f), cx + 425, cy, true));
        g.fillAll();
        auto wave = getLocalBounds().withSizeKeepingCentre(std::min(760, getWidth() - 48), 162).translated(0, -118);
        for (int x = wave.getX(); x < wave.getRight(); x += 6)
        {
            float t = (x - cx) / (float)wave.getWidth();
            float env = std::exp(-50 * t * t);
            float h = 1.4f + env * (12 + 40 * std::abs(std::sin(t * 34 + .6f)) + 21 * std::cos(t * 122));
            h = std::max(1.5f, h);
            g.setColour(accent.interpolatedWith(text, t + .5f).withAlpha(.22f + .75f * env));
            g.fillRoundedRectangle((float)x, wave.getCentreY() - h, 2.7f, h * 2, 1.35f);
        }
        g.setFont(juce::FontOptions(36.f, juce::Font::bold));
        g.setColour(text);
        g.drawText("Sound for your scene", 0, cy - 29, getWidth(), 46, juce::Justification::centred);
        g.setColour(muted);
        g.setFont(juce::FontOptions(16.f));
        g.drawText("Drop a folder here, or start with a single sound or video.", 0, cy + 22,
                   getWidth(), 24, juce::Justification::centred);
        g.setFont(juce::FontOptions(13.f));
        g.drawText("Your files stay where they are.", 0, cy + 124, getWidth(), 22, juce::Justification::centred);
    }
};
} // namespace sp
