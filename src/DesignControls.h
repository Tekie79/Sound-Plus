#pragma once
#include "DesignModel.h"
#include "UIComponents.h"
#include <optional>
namespace sp::ui
{
// Keep the full name available to assistive technology even on narrow inspectors.
class SingleLineLabel final : public juce::Label
{
  public:
    void paint(juce::Graphics &g) override
    {
        g.setFont(getFont());
        g.setColour(findColour(textColourId));
        g.drawText(getText(), getLocalBounds().reduced(4, 0), getJustificationType(), true);
    }
};
class ListSearch final : public juce::TextEditor, private juce::TextEditor::Listener
{
  public:
    ListSearch()
    {
        setIndents(31, 0);
        setJustification(juce::Justification::centredLeft);
        setFont(juce::FontOptions(14.f));
        addListener(this);
    }
    ~ListSearch() override
    {
        removeListener(this);
    }
    void textEditorTextChanged(juce::TextEditor &) override
    {
        // JUCE invalidates just the edited lines. The focus hint spans the entire field.
        repaint();
    }
    void paintOverChildren(juce::Graphics &g) override
    {
        TextEditor::paintOverChildren(g);
        icons::draw(g, ActionIcon::similar, juce::Rectangle<float>(9, getHeight() * .5f - 7.5f, 15, 15),
                    icons::Tone::normal);
        // JUCE normally hides the hint immediately when the picker takes focus.
        if (hasKeyboardFocus(false) && getTotalNumChars() == 0)
        {
            g.setColour(muted);
            g.setFont(getFont());
            g.drawText(getTextToShowWhenEmpty(), getLocalBounds().withTrimmedLeft(getLeftIndent() + 4),
                       juce::Justification::centredLeft, true);
        }
    }
    std::function<void(int)> move;
    bool keyPressed(const juce::KeyPress &k) override
    {
        if (move && (k == juce::KeyPress::upKey || k == juce::KeyPress::downKey))
        {
            move(k == juce::KeyPress::upKey ? -1 : 1);
            return true;
        }
        return TextEditor::keyPressed(k);
    }
};
// Compare against the committed value. An unchanged model refresh must preserve inline typing.
inline void syncName(juce::Label &label, const juce::String &value)
{
    if (label.getText() != value)
        label.setText(value, juce::dontSendNotification);
}
inline const auto &fadeInAccent = fadeCurve, &fadeOutAccent = fadeCurve;
class TextActionButton final : public juce::TextButton
{
  public:
    explicit TextActionButton(const juce::String &name, bool toggleable = false) : TextButton(name)
    {
        setToggleable(toggleable);
        setTitle(name);
        setTooltip(name);
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
    }
    void setButtonText(const juce::String &name)
    {
        if (getTooltip() == getButtonText())
            setTooltip(name);
        juce::TextButton::setButtonText(name);
        setTitle(name);
    }
    void setWorkspaceIcon(ActionIcon icon)
    {
        icons::preload();
        workspaceIcon = icon;
        repaint();
    }
    void setMenuStyle()
    {
        menu = true;
        repaint();
    }
    void paintButton(juce::Graphics &g, bool over, bool down) override
    {
        const bool active = getToggleState();
        const bool focused = keyboardFocus && hasKeyboardFocus(false);
        auto bounds = getLocalBounds().toFloat().reduced(.5f);
        auto state = button::style(isEnabled(), over, down, active, focused, false, !menu && !workspaceIcon);
        if (!active && !over && !down && !menu && !workspaceIcon)
            state.fill = raised.withAlpha(isEnabled() ? .78f : .36f);
        if (workspaceIcon && active && isEnabled())
            state.fill = raised.interpolatedWith(accent, down ? .26f : over ? .2f : .135f);
        button::paintBackground(g, bounds, state);
        auto label = getLocalBounds().reduced(3, 0).translated(0, down && isEnabled() ? 1 : 0);
        const juce::Font font(juce::FontOptions(13.f, juce::Font::bold));
        g.setFont(font);
        if (workspaceIcon)
        {
            const int width = juce::roundToInt(juce::GlyphArrangement::getStringWidth(font, getButtonText()));
            if (width + 23 <= label.getWidth())
            {
                label = label.withSizeKeepingCentre(width + 23, label.getHeight());
                auto icon = label.removeFromLeft(17).withSizeKeepingCentre(17, 17);
                label.removeFromLeft(6);
                icons::draw(g, *workspaceIcon, icon.toFloat(),
                            !isEnabled() ? icons::Tone::disabled : active ? icons::Tone::selected
                            : over || down ? icons::Tone::hover : icons::Tone::normal);
            }
        }
        g.setColour(state.ink);
        g.drawFittedText(getButtonText(), label, juce::Justification::centred, 1, .83f);
    }
    void focusGained(FocusChangeType cause) override
    {
        keyboardFocus = cause == focusChangedByTabKey;
        juce::TextButton::focusGained(cause);
        repaint();
    }
    void mouseDown(const juce::MouseEvent &e) override
    {
        keyboardFocus = false;
        juce::TextButton::mouseDown(e);
    }
    bool keyPressed(const juce::KeyPress &key) override
    {
        keyboardFocus = true;
        repaint();
        return juce::TextButton::keyPressed(key);
    }

  private:
    std::optional<ActionIcon> workspaceIcon;
    bool menu = false, keyboardFocus = false;
};
inline juce::Colour trackColour(uint32_t value)
{
    return value ? juce::Colour(value) : accent;
}

class ColourSwatchButton final : public juce::Button
{
  public:
    uint32_t value = 0;
    ColourSwatchButton(const juce::String &name, uint32_t colour = 0) : Button(name), value(colour)
    {
        icons::preload();
        setTitle(name);
        setTooltip(name);
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
    }
    void paintButton(juce::Graphics &g, bool over, bool down) override
    {
        auto bounds = getLocalBounds().toFloat();
        auto diameter = std::min(18.f, std::min(bounds.getWidth(), bounds.getHeight()) - 8);
        auto circle = bounds.withSizeKeepingCentre(diameter, diameter);
        if (over || down)
        {
            g.setColour(trackColour(value).withAlpha(down ? .3f : .14f));
            g.fillEllipse(circle.expanded(4));
        }
        g.setColour(trackColour(value).withMultipliedAlpha(isEnabled() ? 1.f : .3f));
        g.fillEllipse(circle);
        if (value == 0)
        {
            g.setColour(background.withAlpha(.65f));
            g.drawEllipse(circle.reduced(4), 1.2f);
        }
        if (getToggleState())
        {
            icons::draw(g, ActionIcon::check, circle.expanded(1), icons::Tone::primary);
        }
        if (hasKeyboardFocus(false))
        {
            g.setColour(sp::ui::text);
            g.fillRoundedRectangle(bounds.getCentreX() - 2, bounds.getBottom() - 2, 4, 1, .5f);
        }
    }
};

inline juce::Path fadeCurvePath(FadeShape shape, bool in, juce::Rectangle<float> bounds, double fraction = 1,
                                const std::vector<FadePoint> &points = {})
{
    juce::Path path;
    PreparedFade curve(shape, points);
    int segments = std::clamp((int)std::ceil(bounds.getWidth() / 3), 16, 256);
    for (int i = 0; i <= segments; ++i)
    {
        auto t = (double)i / segments;
        auto gain = curve.value((in ? t : 1 - t) * fraction);
        auto x = bounds.getX() + (float)t * bounds.getWidth();
        auto y = bounds.getBottom() - (float)gain * bounds.getHeight();
        if (i == 0)
            path.startNewSubPath(x, y);
        else
            path.lineTo(x, y);
    }
    return path;
}

class FadeShapeButton final : public juce::Button
{
  public:
    FadeShape shape = FadeShape::linear;
    std::vector<FadePoint> points;
    bool fadeIn;
    FadeShapeButton(const juce::String &name, bool in) : Button(name), fadeIn(in)
    {
        setTitle(name);
        setTooltip(name);
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
    }
    void paintButton(juce::Graphics &g, bool over, bool down) override
    {
        auto bounds = getLocalBounds().toFloat().reduced(2);
        auto colour = fadeIn ? fadeInAccent : fadeOutAccent;
        if (getToggleState() || over || down)
        {
            g.setColour(colour.withAlpha(getToggleState() ? .16f : .08f));
            g.fillRoundedRectangle(bounds, 4);
        }
        auto graph = bounds.reduced(4, 3);
        g.setColour((hasKeyboardFocus(false) && !getToggleState() ? sp::ui::text : colour)
                        .withMultipliedAlpha(isEnabled() ? 1.f : .3f));
        g.strokePath(fadeCurvePath(shape, fadeIn, graph, 1, points),
                     juce::PathStrokeType(getToggleState() ? 2.f : 1.6f, juce::PathStrokeType::curved,
                                          juce::PathStrokeType::rounded));
        if (shape == FadeShape::custom)
        {
            PreparedFade curve(shape, points);
            auto x = graph.getCentreX(), y = graph.getBottom() - (float)curve.value(.5) * graph.getHeight();
            g.fillEllipse(x - 1.5f, y - 1.5f, 3, 3);
        }
    }
};

namespace detail
{
class ChoiceLook final : public sp::ui::LookAndFeel
{
    void drawCallOutBoxBackground(juce::CallOutBox &, juce::Graphics &g, const juce::Path &outline,
                                  juce::Image &) override
    {
        g.setColour(surface);
        g.fillPath(outline);
        g.setColour(line);
        g.strokePath(outline, juce::PathStrokeType(1));
    }
};
class ColourChoices final : public juce::Component
{
    juce::OwnedArray<ColourSwatchButton> buttons;

  public:
    ColourChoices(uint32_t current, std::function<void(uint32_t)> choose)
    {
        setTitle("Track colour swatches");
        constexpr uint32_t colours[]{0,          0xff79b6d2, 0xff72b8a2, 0xffb4a0d4,
                                     0xffd4a27c, 0xffd38393, 0xffd0bc79};
        const char *names[]{"Default", "Blue", "Sage", "Lavender", "Amber", "Rose", "Sand"};
        for (int i = 0; i < 7; ++i)
        {
            auto *button =
                buttons.add(new ColourSwatchButton(juce::String(names[i]) + " track colour", colours[i]));
            addAndMakeVisible(button);
            button->setToggleState(current == colours[i], juce::dontSendNotification);
            button->setBounds(8 + (i % 4) * 36, 8 + (i / 4) * 36, 32, 32);
            button->onClick = [this, choose, colour = colours[i]]
            {
                if (auto *box = findParentComponentOfClass<juce::CallOutBox>())
                    box->dismiss();
                choose(colour);
            };
        }
        setSize(156, 84);
    }
};
class FadeChoices final : public juce::Component
{
    juce::OwnedArray<FadeShapeButton> buttons;

  public:
    FadeChoices(bool in, FadeShape current, const std::vector<FadePoint> &points,
                std::function<void(FadeShape)> choose)
    {
        setTitle(in ? "Fade-in shape choices" : "Fade-out shape choices");
        for (int i = 0; i <= (int)fadeShapes.size(); ++i)
        {
            auto shape = i < (int)fadeShapes.size() ? fadeShapes[(size_t)i] : FadeShape::custom;
            auto *button = buttons.add(new FadeShapeButton(
                juce::String(in ? "Fade in: " : "Fade out: ") + fadeShapeName(shape), in));
            addAndMakeVisible(button);
            button->shape = shape;
            if (shape == FadeShape::custom)
                button->points = points.empty() ? seedFadePoints(current) : points;
            button->setToggleState(current == shape, juce::dontSendNotification);
            button->setBounds(8 + i * 44, 8, 40, 36);
            button->onClick = [this, choose, shape]
            {
                if (auto *box = findParentComponentOfClass<juce::CallOutBox>())
                    box->dismiss();
                choose(shape);
            };
        }
        setSize(276, 52);
    }
};
inline void showChoices(std::unique_ptr<juce::Component> choices, juce::Component &anchor,
                        juce::Rectangle<int> area)
{
    auto *host = anchor.getTopLevelComponent();
    auto &box =
        juce::CallOutBox::launchAsynchronously(std::move(choices), host->getLocalArea(&anchor, area), host);
    static ChoiceLook look;
    box.setLookAndFeel(&look);
    juce::Component::SafePointer<juce::Component> focus(&anchor);
    juce::ModalComponentManager::getInstance()->attachCallback(
        &box, juce::ModalCallbackFunction::create(
                  [focus](int)
                  {
                      if (focus && focus->isShowing() && !focus->isCurrentlyBlockedByAnotherModalComponent())
                          focus->grabKeyboardFocus();
                  }));
}
} // namespace detail
inline void showColourChoices(juce::Component &anchor, uint32_t current, std::function<void(uint32_t)> choose)
{
    detail::showChoices(std::make_unique<detail::ColourChoices>(current, std::move(choose)), anchor,
                        anchor.getLocalBounds());
}
inline void showFadeChoices(juce::Component &anchor, juce::Rectangle<int> area, bool in, FadeShape current,
                            const std::vector<FadePoint> &points, std::function<void(FadeShape)> choose)
{
    detail::showChoices(std::make_unique<detail::FadeChoices>(in, current, points, std::move(choose)), anchor,
                        area);
}
} // namespace sp::ui
