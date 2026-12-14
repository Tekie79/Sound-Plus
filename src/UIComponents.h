#pragma once
#include "IconButton.h"
namespace sp::ui
{
class LookAndFeel : public juce::LookAndFeel_V4
{
  public:
    LookAndFeel()
    {
        icons::preload();
        refreshPalette();
    }
    void refreshPalette()
    {
        setColour(juce::ResizableWindow::backgroundColourId, background);
        setColour(juce::TextEditor::backgroundColourId, surface);
        setColour(juce::TextEditor::textColourId, text);
        setColour(juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
        setColour(juce::TextEditor::focusedOutlineColourId, accent);
        setColour(juce::ComboBox::backgroundColourId, surface);
        setColour(juce::ComboBox::textColourId, text);
        setColour(juce::ComboBox::outlineColourId, line);
        setColour(juce::Slider::thumbColourId, accent);
        setColour(juce::Slider::trackColourId, accent);
        setColour(juce::Slider::backgroundColourId, raised);
        setColour(juce::PopupMenu::backgroundColourId, surface);
        setColour(juce::PopupMenu::textColourId, text);
        setColour(juce::PopupMenu::highlightedBackgroundColourId, raised);
        setColour(juce::ListBox::backgroundColourId, surface);
        setColour(juce::ListBox::textColourId, text);
        setColour(juce::Label::textColourId, text);
        setColour(juce::ToggleButton::textColourId, text);
        setColour(juce::ToggleButton::tickColourId, accent);
        setColour(juce::ToggleButton::tickDisabledColourId, muted);
        setColour(juce::ComboBox::arrowColourId, muted);
        setColour(juce::Slider::textBoxTextColourId, text);
        setColour(juce::Slider::textBoxBackgroundColourId, surface);
        setColour(juce::Slider::textBoxOutlineColourId, line);
        setColour(juce::TextEditor::highlightColourId, accent.withAlpha(.3f));
        setColour(juce::TextEditor::highlightedTextColourId, text);
        setColour(juce::CaretComponent::caretColourId, accent);
        setColour(juce::TextButton::textColourOffId, text);
        setColour(juce::TextButton::textColourOnId, accent);
        setColour(juce::TextButton::buttonColourId, raised);
        setColour(juce::TextButton::buttonOnColourId, button::selectedBackground);
        setColour(juce::AlertWindow::backgroundColourId, surface);
        setColour(juce::AlertWindow::textColourId, text);
        setColour(juce::AlertWindow::outlineColourId, line);
        setColour(juce::ScrollBar::thumbColourId, muted.withAlpha(.48f));
        setColour(juce::PopupMenu::headerTextColourId, accent);
        setColour(juce::Slider::rotarySliderFillColourId, accent);
        setColour(juce::Slider::rotarySliderOutlineColourId, line);
        setColour(juce::TooltipWindow::backgroundColourId, raised);
        setColour(juce::TooltipWindow::textColourId, text);
        setColour(juce::PopupMenu::highlightedTextColourId, text);
        setColour(juce::TableHeaderComponent::textColourId, muted);
        setColour(juce::TableHeaderComponent::backgroundColourId, raised);
    }
    void drawButtonBackground(juce::Graphics &g, juce::Button &b, const juce::Colour &colour,
                              bool hover, bool down) override
    {
        auto state = button::style(b.isEnabled(), hover, down, b.getToggleState(), b.hasKeyboardFocus(false),
                                   false, true);
        if (!down && !hover && b.isEnabled()) state.fill = colour;
        button::paintBackground(g, b.getLocalBounds().toFloat().reduced(.75f), state);
    }
    void fillTextEditorBackground(juce::Graphics &g, int w, int h, juce::TextEditor &e) override
    {
        auto box = juce::Rectangle<float>(0, 0, (float)w, (float)h).reduced(.5f);
        auto fill = e.findColour(juce::TextEditor::backgroundColourId);
        if (fill.isTransparent()) return;
        g.setColour(fill == surface ? background : fill);
        g.fillRoundedRectangle(box, 6.f);
        g.setColour(line);
        g.drawRoundedRectangle(box, 6.f, 1);
    }
    void drawTextEditorOutline(juce::Graphics &g, int w, int h, juce::TextEditor &e) override
    {
        if (e.hasKeyboardFocus(true))
        {
            g.setColour(accent);
            g.drawRoundedRectangle(.75f, .75f, w - 1.5f, h - 1.5f, 6.f, 1.5f);
        }
    }
    int getPopupMenuBorderSize() override
    {
        return 5;
    }
    juce::Font getPopupMenuFont() override
    {
        return juce::Font(juce::FontOptions(13.5f));
    }
    void getIdealPopupMenuItemSize(const juce::String &label, bool separator, int standard, int &width,
                                   int &height) override
    {
        width = separator ? 56
                          : std::clamp(juce::roundToInt(juce::GlyphArrangement::getStringWidth(
                                           getPopupMenuFont(), label)) +
                                           60,
                                       176, 420);
        height = separator ? 9 : std::max(29, standard);
    }
    void getIdealPopupMenuSectionHeaderSizeWithOptions(const juce::String &, int, int &width, int &height,
                                                       const juce::PopupMenu::Options &) override
    {
        // A long project or track name must not size the entire menu.
        width = 202;
        height = 28;
    }
    void drawPopupMenuBackground(juce::Graphics &g, int w, int h) override
    {
        auto area = juce::Rectangle<float>(0, 0, (float)w, (float)h).reduced(.5f);
        g.setColour(surface);
        g.fillRoundedRectangle(area, 9);
        g.setColour(line);
        g.drawRoundedRectangle(area, 9, 1);
    }
    void drawPopupMenuSectionHeader(juce::Graphics &g, const juce::Rectangle<int> &area,
                                    const juce::String &label) override
    {
        g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
        g.setColour(muted);
        g.drawText(label, area.reduced(10, 0), juce::Justification::centredLeft, true);
    }
    void drawPopupMenuItem(juce::Graphics &g, const juce::Rectangle<int> &area, bool separator, bool enabled,
                           bool highlighted, bool ticked, bool submenu, const juce::String &label,
                           const juce::String &shortcut, const juce::Drawable *icon,
                           const juce::Colour *custom) override
    {
        if (separator)
        {
            g.setColour(line);
            g.drawHorizontalLine(area.getCentreY(), area.getX() + 9.f, area.getRight() - 9.f);
            return;
        }
        if (highlighted && enabled)
        {
            g.setColour(accent.withAlpha(.17f));
            g.fillRoundedRectangle(area.toFloat().reduced(1, .5f), 5);
        }
        auto row = area.reduced(6, 0);
        auto leading = row.removeFromLeft(22).withSizeKeepingCentre(15, 15).toFloat();
        auto tone = !enabled                ? icons::Tone::disabled
                    : ticked || highlighted ? icons::Tone::selected
                                            : icons::Tone::normal;
        if (ticked)
            icons::draw(g, ActionIcon::check, leading, tone);
        else if (icon)
            icon->drawWithin(g, leading, juce::RectanglePlacement::centred, enabled ? 1.f : .5f);
        if (submenu)
            icons::draw(g, ActionIcon::chevron,
                        row.removeFromRight(17).withSizeKeepingCentre(13, 13).toFloat(), tone);
        if (shortcut.isNotEmpty())
        {
            juce::Font font(juce::FontOptions(11.5f));
            g.setFont(font);
            g.setColour(enabled ? muted : button::disabled);
            int w = juce::roundToInt(juce::GlyphArrangement::getStringWidth(font, shortcut)) + 12;
            g.drawText(shortcut, row.removeFromRight(std::min(row.getWidth() / 2, w)),
                       juce::Justification::centredRight, true);
        }
        g.setFont(getPopupMenuFont());
        g.setColour(!enabled ? button::disabled : custom ? *custom : ticked ? accent : text);
        g.drawText(label, row.reduced(2, 0), juce::Justification::centredLeft, true);
    }
    void drawCallOutBoxBackground(juce::CallOutBox &, juce::Graphics &g, const juce::Path &path,
                                  juce::Image &) override
    {
        g.setColour(surface);
        g.fillPath(path);
        g.setColour(line);
        g.strokePath(path, juce::PathStrokeType(1.f));
    }
    juce::Font getComboBoxFont(juce::ComboBox &box) override
    {
        return juce::Font(juce::FontOptions(box.getHeight() < 25 ? 12.f : 13.f));
    }
    void positionComboBoxText(juce::ComboBox &box, juce::Label &label) override
    {
        label.setFont(getComboBoxFont(box));
        label.setMinimumHorizontalScale(.92f);
        label.setBounds(5, 1, std::max(0, box.getWidth() - 29), std::max(0, box.getHeight() - 2));
    }
    juce::PopupMenu::Options getOptionsForComboBoxPopupMenu(juce::ComboBox &box, juce::Label &label) override
    {
        return LookAndFeel_V4::getOptionsForComboBoxPopupMenu(box, label)
            .withMinimumWidth(std::clamp(box.getWidth(), 176, 420))
            .withStandardItemHeight(30);
    }
    void drawComboBox(juce::Graphics &g, int width, int height, bool down, int, int, int, int,
                      juce::ComboBox &box) override
    {
        auto bounds = juce::Rectangle<float>(0, 0, (float)width, (float)height).reduced(.5f);
        const bool open = box.isPopupActive() || down;
        const bool over = box.isEnabled() && box.isMouseOver(true);
        g.setColour((open || over ? raised : background).withAlpha(box.isEnabled() ? 1.f : .5f));
        g.fillRoundedRectangle(bounds, 6);
        g.setColour(open ? accent : box.hasKeyboardFocus(true) ? button::focus : over ? muted : line);
        g.drawRoundedRectangle(bounds, 6, open ? 1.5f : 1.f);
        const float arrowX = width <= 32 ? (width - 14.f) * .5f : width - 21.f;
        const juce::Rectangle<float> arrow{arrowX, (height - 14.f) * .5f, 14, 14};
        if (open)
            g.addTransform(juce::AffineTransform::rotation(juce::MathConstants<float>::pi, arrow.getCentreX(),
                                                           arrow.getCentreY()));
        icons::draw(g, ActionIcon::chevronDown, arrow,
                    !box.isEnabled() ? icons::Tone::disabled
                    : open           ? icons::Tone::selected
                                     : icons::Tone::normal);
    }
    juce::Label *createSliderTextBox(juce::Slider &slider) override
    {
        auto *label = juce::LookAndFeel_V4::createSliderTextBox(slider);
        label->setColour(juce::Label::textColourId, text);
        label->setColour(juce::Label::textWhenEditingColourId, text);
        return label;
    }
    void drawLinearSlider(juce::Graphics &g, int x, int y, int width, int height, float pos, float minPos,
                          float maxPos, const juce::Slider::SliderStyle style, juce::Slider &s) override
    {
        if (style != juce::Slider::LinearHorizontal)
        {
            LookAndFeel_V4::drawLinearSlider(g, x, y, width, height, pos, minPos, maxPos, style, s);
            return;
        }
        float middle = y + height * .5f;
        g.setColour(raised);
        g.fillRoundedRectangle((float)x, middle - 2, (float)width, 4, 2);
        g.setColour(accent.withMultipliedAlpha(s.isEnabled() ? 1.f : .25f));
        g.fillRoundedRectangle((float)x, middle - 2, std::max(1.f, pos - x), 4, 2);
        g.fillEllipse(pos - 6, middle - 6, 12, 12);
        g.setColour(background);
        g.fillEllipse(pos - 2.5f, middle - 2.5f, 5, 5);
    }
};
class FileDragButton : public IconButton
{
  public:
    explicit FileDragButton(const juce::String &name) : IconButton(name, ActionIcon::drag)
    {
        auto path = juce::SystemStats::getEnvironmentVariable("SOUNDPLUS_QA_DRAG_LOG", {});
        if (path.isNotEmpty())
            traceFile = juce::File(path);
    }
    juce::File file;
    std::function<juce::File()> resolveFile;
    std::function<juce::StringArray()> resolveFiles;
    juce::StringArray files;
    void mouseDown(const juce::MouseEvent &e) override
    {
        if (resolveFile)
            file = resolveFile();
        files = resolveFiles ? resolveFiles() : juce::StringArray{file.getFullPathName()};
        started = false;
        tracedDrag = false;
        trace("mouse-down", e.getDistanceFromDragStart());
        IconButton::mouseDown(e);
    }
    void mouseDrag(const juce::MouseEvent &e) override
    {
        if (!tracedDrag && e.getDistanceFromDragStart() > 5)
        {
            trace("mouse-drag", e.getDistanceFromDragStart());
            tracedDrag = true;
        }
        if (!started && isEnabled() && !files.isEmpty() && file != juce::File() && file.existsAsFile() &&
            std::all_of(files.begin(), files.end(), [](auto &p) { return juce::File(p).existsAsFile(); }) &&
            e.getDistanceFromDragStart() > 5)
        {
            std::function<void()> ended;
            if (traceFile != juce::File())
            {
                juce::Component::SafePointer<FileDragButton> safe(this);
                ended = [safe]
                {
                    if (safe)
                        safe->trace("native-ended", 0);
                };
            }
            started = juce::DragAndDropContainer::performExternalDragDropOfFiles(files, false, this,
                                                                                 std::move(ended));
            trace(started ? "native-started" : "native-start-failed", e.getDistanceFromDragStart());
        }
    }

  private:
    bool started = false;
    bool tracedDrag = false;
    juce::File traceFile;
    void trace(const char *event, int distance)
    {
        if (traceFile == juce::File())
            return;
        auto row = juce::var(new juce::DynamicObject());
        auto *o = row.getDynamicObject();
        o->setProperty("event", event);
        o->setProperty("time", juce::Time::getCurrentTime().toISO8601(true));
        o->setProperty("control", getButtonText());
        o->setProperty("file", file.getFullPathName());
        o->setProperty("exists", file.existsAsFile());
        o->setProperty("enabled", isEnabled());
        o->setProperty("distance", distance);
        o->setProperty("bounds", getScreenBounds().toString());
        auto p = juce::Desktop::getInstance().getMainMouseSource().getScreenPosition();
        o->setProperty("screenX", p.x);
        o->setProperty("screenY", p.y);
        traceFile.appendText(juce::JSON::toString(row, true) + "\n");
    }
};
inline juce::PropertiesFile::Options preferenceOptions()
{
    juce::PropertiesFile::Options o;
    o.applicationName = "SoundPlus";
    o.filenameSuffix = "settings";
    o.millisecondsBeforeSaving = 1000;
    return o;
}
} // namespace sp::ui
