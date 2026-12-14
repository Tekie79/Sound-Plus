#pragma once
#include "DesignSession.h"
#include "Theme.h"
#include <map>
namespace sp
{
template <typename View>
void paintCueRuler(juce::Graphics &graphics, juce::Rectangle<int> timeline, const View &viewport,
                   double rate, const DesignSession &session, int height)
{
    const auto &d = session.document;
    // M10 spots: diamonds in Resolve's marker colour with a faint guide line. Hollow = removed in
    // Resolve (kept, flagged); a dot = changed in Resolve since the last import.
    for (auto &spot : d.spots)
    {
        auto x = viewport.x(spot.frame, rate);
        if (x < timeline.getX() - 8 || x > timeline.getRight() + 8)
            continue;
        static const std::map<juce::String, juce::uint32> colours{
            {"Blue", 0xff4a90e2}, {"Cyan", 0xff3fc8d8}, {"Green", 0xff52c46b}, {"Yellow", 0xffe6c84a},
            {"Red", 0xffe0504d}, {"Pink", 0xffe07ab8}, {"Purple", 0xff9a6ae0}, {"Fuchsia", 0xffd04ad8},
            {"Rose", 0xffe08a9a}, {"Lavender", 0xffb3a6e6}, {"Sky", 0xff8cc8f0}, {"Mint", 0xff8ee0bc},
            {"Lemon", 0xfff0e68c}, {"Sand", 0xffd8c08c}, {"Cocoa", 0xff9c7a5c}, {"Cream", 0xfff0e6d0}};
        auto found = colours.find(spot.color);
        auto colour = found != colours.end() ? juce::Colour(found->second) : ui::accent;
        juce::Path diamond;
        diamond.startNewSubPath(x, 24);
        diamond.lineTo(x + 4.5f, 28.5f);
        diamond.lineTo(x, 33);
        diamond.lineTo(x - 4.5f, 28.5f);
        diamond.closeSubPath();
        graphics.setColour(colour.withAlpha(spot.removedInResolve ? .5f : .95f));
        if (spot.removedInResolve)
            graphics.strokePath(diamond, juce::PathStrokeType(1.f));
        else
            graphics.fillPath(diamond);
        if (spot.changedInResolve)
            graphics.fillEllipse(x + 4, 22, 3, 3);
        graphics.setColour(colour.withAlpha(.18f));
        graphics.fillRect(x - .5f, 33.f, 1.f, height - 33.f);
    }
    // M12 proposals: open outlines until accepted (cut = tall, hit = short).
    for (auto &proposal : session.spotProposals)
    {
        auto x = viewport.x(proposal.frame, rate);
        if (x < timeline.getX() - 8 || x > timeline.getRight() + 8)
            continue;
        const bool cut = proposal.kind == "cut";
        graphics.setColour((cut ? ui::accent : ui::warning).withAlpha(.9f));
        juce::Path mark;
        mark.addTriangle(x - 4, 24, x + 4, 24, x, cut ? 34.f : 30.f);
        graphics.strokePath(mark, juce::PathStrokeType(1.f));
        const float dashes[]{3.f, 3.f};
        graphics.drawDashedLine({x, 34.f, x, (float)height}, dashes, 2, 1.f);
    }
}
} // namespace sp
