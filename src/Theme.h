#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
namespace sp::ui
{
// Only the message thread changes appearance. Audio and catalog services never read these tokens.
// The 11 base tokens, in order: background, surface, raised, line, text, muted, accent, then the
// button inks normal, hover, disabled, focus. Every value within one palette must be distinct,
// because live components are re-themed by matching the previous palette's values.
using Palette = std::array<juce::uint32, 11>;
// Status and drawing colours that previously were hard-coded literals (light-theme contrast bug).
struct SemanticPalette
{
    juce::uint32 warning, danger, meterClip, clipIndicator, separator, selectedTrackFill, selectedTrackHeader,
        clipError, clipSelection, playButton;
};
struct ThemeDefinition
{
    const char *id, *name;
    bool light;
    Palette base;
    SemanticPalette semantic;
};
inline constexpr Palette darkPalette{
    0xff0a0c10, 0xff12151b, 0xff1c212a, 0xff303744, 0xfff2f5f9, 0xffa3aebb,
    0xff83aee0, 0xffc0cad5, 0xfff8fbfe, 0xff697482, 0xffbed3eb};
inline constexpr Palette lightPalette{
    0xffbccad4, 0xffcad6df, 0xffd7e1e8, 0xff8a9eb0, 0xff14243a, 0xff405366,
    0xff204a75, 0xff344b60, 0xff1c3750, 0xff607386, 0xff326798};
// Midnight retains the original cool blue. Explicit accent overrides take precedence.
inline constexpr std::array<ThemeDefinition, 4> themes{{
    {"midnight", "Midnight", false, darkPalette,
     {0xffffc384, 0xffef7274, 0xffff8866, 0xffdfab63, 0xff272d37, 0xff1d2b39, 0xff263d54, 0xff724a35,
      0xffa1d2ff, 0xff334c61}},
    {"daylight", "Daylight", true, lightPalette,
     {0xff7a4a00, 0xffa01f2a, 0xffa8321a, 0xff7a4f00, 0xff9aabba, 0xffb3c4d2, 0xffa6bacb, 0xffd8a690,
      0xff0d6152, 0xffadc0d0}},
    {"contrast", "High Contrast", false,
     {0xff000000, 0xff0a0a0a, 0xff1a1a1a, 0xff8c8c8c, 0xffffffff, 0xffd6d6d6, 0xff5cb8ff, 0xffebebeb,
      0xfff5f5f5, 0xff9e9e9e, 0xffffd400},
     {0xffffd000, 0xffff6b6b, 0xffff6b6c, 0xffffcc00, 0xff8c8c8d, 0xff15314d, 0xff1f4a73, 0xff5c1f00,
      0xffffd800, 0xff1f4a74}},
    // Neutral grey with a desaturated accent, for grading rooms where tinted UI skews judgement.
    {"graphite", "Graphite", false,
     {0xff1c1c1c, 0xff242424, 0xff2d2d2d, 0xff444444, 0xffe8e8e8, 0xffa8a8a8, 0xffa3b6c8, 0xffbfbfbf,
      0xfff4f4f4, 0xff747474, 0xffd2dae2},
     {0xffe3b97a, 0xffe57f7f, 0xffff8866, 0xffdfab63, 0xff3a3a3a, 0xff32373c, 0xff3c434a, 0xff6a4a3a,
      0xffb9d6c9, 0xff3f474f}},
}};
// Optional accent overrides (0 = the theme's own accent).
struct AccentChoice
{
    const char *name;
    juce::uint32 dark, light;
};
inline constexpr std::array<AccentChoice, 6> accentChoices{{{"Theme default", 0, 0},
                                                            {"Blue", 0xff83aee0, 0xff204a75},
                                                            {"Teal", 0xff6cc4b4, 0xff0d5c50},
                                                            {"Violet", 0xffb4a0e4, 0xff4b3584},
                                                            {"Amber", 0xffe8b46c, 0xff7a4a00},
                                                            {"Rose", 0xffe892a8, 0xff8a2846}}};
inline juce::Colour background{darkPalette[0]}, surface{darkPalette[1]}, raised{darkPalette[2]},
    line{darkPalette[3]}, text{darkPalette[4]}, muted{darkPalette[5]}, accent{darkPalette[6]};
inline juce::Colour warning{themes[0].semantic.warning}, danger{themes[0].semantic.danger},
    meterClip{themes[0].semantic.meterClip}, clipIndicator{themes[0].semantic.clipIndicator},
    separator{themes[0].semantic.separator}, selectedTrackFill{themes[0].semantic.selectedTrackFill},
    selectedTrackHeader{themes[0].semantic.selectedTrackHeader}, clipError{themes[0].semantic.clipError},
    clipSelection{themes[0].semantic.clipSelection}, playButton{themes[0].semantic.playButton};
inline bool lightAppearance = false;
inline int themeIndex = 0, accentIndex = 0;
inline constexpr int gap = 8, control = 32, radius = 8;
inline const auto &playhead = accent;
inline auto fadeCurve = accent.interpolatedWith(text, .35f);
inline const auto &gainLine = text;
inline auto gainLineOutline = background.withAlpha(.65f);
namespace button
{
inline juce::Colour normal{darkPalette[7]}, hover{darkPalette[8]}, disabled{darkPalette[9]}, focus{darkPalette[10]};
inline auto hoverBackground = text.withAlpha(.055f), pressedBackground = text.withAlpha(.10f),
                  selectedBackground = accent.withAlpha(.13f);
inline constexpr float toolbarIcon = 18, compactIcon = 16, disclosureIcon = 13, transportIcon = 24;
struct Style
{
    juce::Colour ink, fill;
    bool selectedMark = false, focusOutline = false;
};
inline Style style(bool enabled, bool over, bool down, bool selected, bool focused, bool primary,
                   bool labelled)
{
    if (!enabled)
        return {disabled, primary || labelled ? raised.withAlpha(.45f) : juce::Colours::transparentBlack};
    auto fill = primary    ? (down   ? accent.darker(.12f)
                              : over ? accent.brighter(.12f)
                                     : accent)
                : down     ? pressedBackground
                : selected ? selectedBackground
                : over     ? hoverBackground
                : labelled ? surface
                           : juce::Colours::transparentBlack;
    return {primary        ? (lightAppearance ? surface : background)
            : selected     ? accent
            : over || down ? hover
                           : normal,
            fill, selected && !primary, focused};
}
inline void paintBackground(juce::Graphics &g, juce::Rectangle<float> bounds, const Style &state,
                            bool primary = false)
{
    const bool round = primary && std::abs(bounds.getWidth() - bounds.getHeight()) < 2.f;
    const float corner = round ? bounds.getHeight() * .5f
                               : std::min(bounds.getHeight() * .25f, primary ? 10.f : (float)radius);
    if (!state.fill.isTransparent())
    {
        // A shallow bevel for raised controls. Keep transparent toolbar targets quiet at rest.
        const auto lift = primary ? .095f : .035f;
        auto top = state.fill.interpolatedWith(juce::Colours::white.withAlpha(state.fill.getFloatAlpha()), lift);
        g.setGradientFill(juce::ColourGradient::vertical(top, bounds.getY(), state.fill, bounds.getBottom()));
        g.fillRoundedRectangle(bounds, corner);
        g.setColour(state.selectedMark ? state.ink.withAlpha(.38f)
                                       : primary ? juce::Colours::white.withAlpha(.17f) : text.withAlpha(.085f));
        g.drawRoundedRectangle(bounds, corner, 1.f);
    }
    // A shape cue survives grayscale/color-vision changes; it is not keyboard focus.
    if (state.selectedMark)
    {
        g.setColour(state.ink);
        g.fillRoundedRectangle(bounds.getCentreX() - 3, bounds.getBottom() - 3, 6, 2, 1);
    }
    if (state.focusOutline)
    {
        g.setColour(focus);
        g.drawRoundedRectangle(bounds.reduced(1), corner, 1);
    }
}
} // namespace button
inline juce::Colour contrastingInk() { return lightAppearance ? surface : background; }
inline const ThemeDefinition &currentTheme() { return themes[(size_t)themeIndex]; }
inline int themeIndexFor(const juce::String &id)
{
    for (size_t i = 0; i < themes.size(); ++i)
        if (id == themes[i].id)
            return (int)i;
    return 0;
}
inline std::array<juce::uint32, 10> semanticValues(const SemanticPalette &s)
{
    return {s.warning, s.danger, s.meterClip, s.clipIndicator, s.separator, s.selectedTrackFill,
            s.selectedTrackHeader, s.clipError, s.clipSelection, s.playButton};
}
// Every token value in effect (11 base, then 10 semantic), with any accent override applied.
// Live re-theming maps a component's colour to the same index in the next theme, so an accent that
// would duplicate another token of the theme is ignored.
inline std::array<juce::uint32, 21> effectiveColours(int theme, int accentChoice)
{
    const auto &definition = themes[(size_t)juce::jlimit(0, (int)themes.size() - 1, theme)];
    std::array<juce::uint32, 21> all{};
    std::copy(definition.base.begin(), definition.base.end(), all.begin());
    auto semantic = semanticValues(definition.semantic);
    std::copy(semantic.begin(), semantic.end(), all.begin() + 11);
    const auto &choice = accentChoices[(size_t)juce::jlimit(0, (int)accentChoices.size() - 1, accentChoice)];
    if (auto colour = definition.light ? choice.light : choice.dark)
        if (std::find(all.begin(), all.end(), colour) == all.end())
            all[6] = colour;
    return all;
}
inline Palette effectivePalette(int theme, int accentChoice)
{
    auto all = effectiveColours(theme, accentChoice);
    Palette palette{};
    std::copy(all.begin(), all.begin() + 11, palette.begin());
    return palette;
}
inline void setTheme(int theme, int accentChoice = 0)
{
    themeIndex = juce::jlimit(0, (int)themes.size() - 1, theme);
    accentIndex = juce::jlimit(0, (int)accentChoices.size() - 1, accentChoice);
    const auto &definition = themes[(size_t)themeIndex];
    lightAppearance = definition.light;
    auto palette = effectivePalette(themeIndex, accentIndex);
    juce::Colour *tokens[]{&background, &surface, &raised, &line, &text, &muted, &accent,
                           &button::normal, &button::hover, &button::disabled, &button::focus};
    for (size_t i = 0; i < palette.size(); ++i)
        *tokens[i] = juce::Colour(palette[i]);
    const auto &s = definition.semantic;
    warning = juce::Colour(s.warning);
    danger = juce::Colour(s.danger);
    meterClip = juce::Colour(s.meterClip);
    clipIndicator = juce::Colour(s.clipIndicator);
    separator = juce::Colour(s.separator);
    selectedTrackFill = juce::Colour(s.selectedTrackFill);
    selectedTrackHeader = juce::Colour(s.selectedTrackHeader);
    clipError = juce::Colour(s.clipError);
    clipSelection = juce::Colour(s.clipSelection);
    playButton = juce::Colour(s.playButton);
    fadeCurve = accent.interpolatedWith(text, .35f);
    gainLineOutline = background.withAlpha(.65f);
    button::hoverBackground = text.withAlpha(.055f);
    button::pressedBackground = text.withAlpha(.10f);
    button::selectedBackground = accent.withAlpha(.13f);
}
// Legacy two-way switch (Dark/Light) kept for callers and saved preferences.
inline void setAppearance(bool light) { setTheme(light ? 1 : 0, accentIndex); }
} // namespace sp::ui
