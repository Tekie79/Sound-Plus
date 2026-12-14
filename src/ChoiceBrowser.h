#pragma once
#include "DesignControls.h"

namespace sp::ui
{
// Bounded, searchable choices. Rows own callbacks bound to stable targets, never live list indexes.
class ChoiceBrowser final : public juce::Component, private juce::ListBoxModel
{
  public:
    struct Entry
    {
        juce::String name, group, keywords;
        std::function<void()> invoke;
        bool current = false;
    };
    ChoiceBrowser(const juce::String &heading, const juce::String &target, const juce::String &hint,
                  std::vector<Entry> entries, int width = 362)
        : choices(std::move(entries)), list(heading, this)
    {
        setTitle(heading);
        setFocusContainerType(FocusContainerType::keyboardFocusContainer);
        for (auto *item :
             std::initializer_list<juce::Component *>{&title, &context, &search, &close, &list, &empty})
            addAndMakeVisible(item);
        title.setFont(juce::FontOptions(17.f, juce::Font::bold));
        title.setText(heading, juce::dontSendNotification);
        context.setColour(juce::Label::textColourId, muted);
        context.setMinimumHorizontalScale(1);
        context.setFont(juce::FontOptions(12.f));
        context.setText(target, juce::dontSendNotification);
        context.setTooltip(target);
        search.setTitle(hint);
        search.setTextToShowWhenEmpty(hint, muted);
        search.setExplicitFocusOrder(1);
        search.onTextChange = [this] { filter(); };
        search.onReturnKey = [this] { activate(list.getSelectedRow()); };
        search.onEscapeKey = close.onClick = [this] { dismiss(); };
        search.move = [this](int delta)
        {
            if (!matches.empty())
                list.selectRow(juce::jlimit(0, getNumRows() - 1, list.getSelectedRow() + delta));
        };
        list.setColour(juce::ListBox::backgroundColourId, surface);
        list.setRowHeight(33);
        list.setTitle(heading + " options");
        if (choices.empty())
        {
            search.setEnabled(false);
            empty.setText("All built-in effect slots are in use.", juce::dontSendNotification);
        }
        else
            empty.setText("No matches. Try a shorter search.", juce::dontSendNotification);
        empty.setJustificationType(juce::Justification::centred);
        empty.setColour(juce::Label::textColourId, muted);
        setSize(width, 112 + 33 * std::clamp((int)choices.size(), 3, 9));
        filter();
    }
    ~ChoiceBrowser() override
    {
        list.setModel(nullptr);
    }
    static void show(std::unique_ptr<ChoiceBrowser> content, juce::Component &anchor)
    {
        auto *view = content.get();
        auto &popup =
            juce::CallOutBox::launchAsynchronously(std::move(content), anchor.getScreenBounds(), nullptr);
        popup.setDismissalMouseClicksAreAlwaysConsumed(true);
        if (view->search.isEnabled())
            view->search.grabKeyboardFocus();
        else if (view->shortcut)
            view->shortcut->grabKeyboardFocus();
    }
    void setShortcut(const juce::String &label, ActionIcon symbol, std::function<void()> action)
    {
        shortcut = std::make_unique<IconButton>(label, symbol, true);
        shortcut->onClick = [this, action = std::move(action)] { complete(action); };
        addAndMakeVisible(*shortcut);
        setSize(getWidth(), getHeight() + 40);
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced(12, 9);
        auto top = r.removeFromTop(26);
        close.setBounds(top.removeFromRight(26));
        title.setBounds(top);
        context.setBounds(r.removeFromTop(20));
        r.removeFromTop(6);
        search.setBounds(r.removeFromTop(34));
        r.removeFromTop(8);
        if (shortcut)
            shortcut->setBounds(r.removeFromBottom(40).withTrimmedTop(6));
        list.setBounds(r);
        empty.setBounds(r);
    }
    bool keyPressed(const juce::KeyPress &k) override
    {
        if (k != juce::KeyPress::escapeKey)
            return false;
        dismiss();
        return true;
    }
    void paint(juce::Graphics &g) override
    {
        g.fillAll(surface);
    }
    void setQuery(const juce::String &query)
    {
        search.setText(query, false);
        filter();
    }
    int getNumRows() override
    {
        return (int)matches.size();
    }
    juce::String getNameForRow(int index) override
    {
        auto *e = entry(index);
        return e ? e->name + ", " + e->group + (e->current ? ", active" : "") : juce::String();
    }

  private:
    ListSearch search;
    std::vector<Entry> choices;
    std::vector<size_t> matches;
    juce::Label title, empty;
    SingleLineLabel context;
    IconButton close{"Close choices", ActionIcon::cancel};
    std::unique_ptr<IconButton> shortcut;
    juce::ListBox list;
    bool done = false;

    const Entry *entry(int i) const
    {
        return juce::isPositiveAndBelow(i, (int)matches.size()) ? &choices[matches[(size_t)i]] : nullptr;
    }
    void filter()
    {
        const auto terms = juce::StringArray::fromTokens(search.getText().trim(), " ", "");
        matches.clear();
        int initial = -1;
        for (size_t i = 0; i < choices.size(); ++i)
        {
            const auto &e = choices[i];
            auto haystack = e.name + " " + e.group + " " + e.keywords;
            if (!std::all_of(terms.begin(), terms.end(),
                             [&](auto &s) { return haystack.containsIgnoreCase(s); }))
                continue;
            if (initial < 0 && e.invoke)
                initial = getNumRows();
            matches.push_back(i);
        }
        list.updateContent();
        empty.setVisible(matches.empty());
        list.selectRow(initial);
        list.repaint();
    }
    void dismiss()
    {
        if (auto *popup = findParentComponentOfClass<juce::CallOutBox>())
            popup->dismiss();
    }
    void complete(std::function<void()> action)
    {
        if (!action || done)
            return;
        done = true;
        dismiss();
        juce::MessageManager::callAsync(std::move(action));
    }
    void activate(int row)
    {
        if (const auto *e = entry(row))
            complete(e->invoke);
    }
    void listBoxItemClicked(int row, const juce::MouseEvent &) override
    {
        activate(row);
    }
    void returnKeyPressed(int row) override
    {
        activate(row);
    }
    void paintListBoxItem(int i, juce::Graphics &g, int w, int h, bool selected) override
    {
        auto *e = entry(i);
        if (!e)
            return;
        auto bounds = juce::Rectangle<int>(0, 0, w, h).reduced(0, 1);
        if (selected && e->invoke)
        {
            g.setColour(accent.withAlpha(.15f));
            g.fillRoundedRectangle(bounds.toFloat(), 6);
        }
        auto row = bounds.reduced(9, 0);
        if (e->current)
            icons::draw(g, ActionIcon::check, row.removeFromLeft(21).withSizeKeepingCentre(15, 15).toFloat(),
                        icons::Tone::selected);
        juce::Font font(juce::FontOptions(11.5f));
        g.setFont(font);
        g.setColour(e->invoke ? muted : button::disabled);
        auto tag = row.removeFromRight(
            std::min(w / 3, juce::roundToInt(juce::GlyphArrangement::getStringWidth(font, e->group)) + 8));
        g.drawText(e->group, tag, juce::Justification::centredRight, true);
        g.setFont(juce::FontOptions(13.5f));
        g.setColour(!e->invoke ? button::disabled : e->current ? accent : text);
        g.drawText(e->name, row, juce::Justification::centredLeft, true);
    }
};
} // namespace sp::ui
