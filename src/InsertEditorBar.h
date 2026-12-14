#pragma once
#include "HostedRack.h"
#include "IconButton.h"
namespace sp
{
class InsertEditorBar final : public juce::Component
{
  public:
    using Dispatch = std::function<void(InsertEditorAction)>;
    InsertEditorBar(bool instrument, Dispatch send)
    {
        auto connect = [&](IconButton &button, InsertEditorAction action)
        {
            button.onClick = [send, action] { send(action); };
            addAndMakeVisible(button);
        };
        connect(save, InsertEditorAction::save);
        connect(load, InsertEditorAction::load);
        if (!instrument)
        {
            connect(transfer, InsertEditorAction::transfer);
            connect(earlier, InsertEditorAction::earlier);
            connect(later, InsertEditorAction::later);
        }
    }
    void paint(juce::Graphics &g) override
    {
        g.fillAll(ui::surface);
    }
    void resized() override
    {
        auto row = getLocalBounds().reduced(2, 0);
        const auto width = std::min(32, row.getWidth() / getNumChildComponents());
        const bool labels = row.getWidth() >= (transfer.isVisible() ? 418 : 232);
        if (later.isVisible())
        {
            later.setBounds(row.removeFromRight(width));
            earlier.setBounds(row.removeFromRight(width));
        }
        for (auto *b : {&save, &load, &transfer})
            if (b->isVisible())
            {
                b->setLabelVisible(labels);
                b->setBounds(row.removeFromLeft(labels ? 116 : width).reduced(1, 0));
            }
    }

  private:
    IconButton save{"Save preset", ActionIcon::save}, load{"Load preset", ActionIcon::open},
        transfer{"Copy / move", ActionIcon::duplicate}, earlier{"Move earlier", ActionIcon::up},
        later{"Move later", ActionIcon::down};
    juce::TooltipWindow tooltips{nullptr, 500};
};
} // namespace sp
