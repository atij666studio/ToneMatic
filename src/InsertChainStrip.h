#pragma once

#include <JuceHeader.h>
#include "PluginHosting.h"
#include "TimelineMetrics.h"
#include "pt/PTColours.h"

namespace te = tracktion;

// The Edit window's Inserts column for one track (or Track Stack): its
// insert chain as chips, left to right in signal order, wrapping onto more
// lines on taller tracks. Click a chip to open the plugin, click its dot to
// bypass, drag it to reorder, right-click for options; "+" opens the Plugin
// Browser (right-click "+" or the empty space for the full insert menu
// with sends and busses). Chips that don't fit become "+N".
class InsertChainStrip : public juce::Component
{
public:
    explicit InsertChainStrip (te::Track& t) : track (t) {}

    std::function<void()> onClicked;    // any click (the row selects its track)
    std::function<void()> onMoreClicked;

    // Call regularly: relayouts and repaints only when the chain changed.
    void refresh()
    {
        juce::String signature;

        for (auto* p : PluginHosting::getInserts (track))
            signature << p->itemID.toString() << (p->isEnabled() ? "+" : "-") << p->getName() << "|";

        if (signature != lastSignature)
        {
            lastSignature = signature;
            layoutChips();
            repaint();
        }
    }

    void resized() override   { layoutChips(); }

    void paint (juce::Graphics& g) override
    {
        auto area = getLocalBounds();

        if (area.getWidth() < 40)
            return;

        g.setColour (PT::recessedBg.withAlpha (0.55f));
        g.fillRect (area.withTrimmedLeft (2));
        g.setColour (PT::windowBg);
        g.fillRect (0, 0, 1, getHeight());

        auto inserts = PluginHosting::getInserts (track);

        // The signal line the chips sit on, one per line of chips.
        g.setColour (PT::textDimmed.withAlpha (0.45f));

        for (size_t c = 0; c < chips.size(); ++c)
            if (c == 0 || chips[c].bounds.getY() != chips[c - 1].bounds.getY())
                g.fillRect (2, chips[c].bounds.getCentreY(), getWidth() - 4, 1);

        for (auto& chip : chips)
        {
            auto r = chip.bounds.toFloat();

            if (chip.index == addChip)
            {
                g.setColour (PT::headerBg);
                g.fillRoundedRectangle (r, 3.0f);
                g.setColour (PT::buttonFace.brighter (0.2f));
                g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);
                g.setColour (PT::textSecondary);
                g.setFont (juce::FontOptions (inserts.isEmpty() ? 11.0f : 14.0f));
                g.drawText (inserts.isEmpty() ? "+ Add FX" : "+", chip.bounds, juce::Justification::centred);
                continue;
            }

            if (chip.index == moreChip)
            {
                g.setColour (PT::buttonFace);
                g.fillRoundedRectangle (r, 3.0f);
                g.setColour (PT::textPrimary);
                g.setFont (juce::FontOptions (11.0f));
                auto shown = (int) std::count_if (chips.begin(), chips.end(), [] (auto& c) { return c.index >= 0; });
                g.drawText ("+" + juce::String (inserts.size() - shown), chip.bounds, juce::Justification::centred);
                continue;
            }

            auto* p = inserts[chip.index];

            if (p == nullptr)
                continue;

            const bool on = p->isEnabled();
            const bool dragging = chip.index == draggedInsert && dropPosition >= 0;

            g.setColour ((on ? PT::insertActive : PT::insertBypassed).withAlpha (dragging ? 0.5f : 1.0f));
            g.fillRoundedRectangle (r, 3.0f);

            // The bypass dot: lit while the plugin is on.
            g.setColour (on ? PT::fxLit : PT::textDimmed);
            g.fillEllipse (r.getX() + 5.0f, r.getCentreY() - 3.5f, 7.0f, 7.0f);

            g.setColour (on ? PT::textPrimary : PT::textSecondary);
            g.setFont (juce::FontOptions (11.0f));
            g.drawText (PluginHosting::getShortName (*p), chip.bounds.withTrimmedLeft (16).withTrimmedRight (4), juce::Justification::centredLeft, true);
        }

        // Where a dragged chip will land.
        if (draggedInsert >= 0 && dropPosition >= 0)
        {
            juce::Rectangle<int> marker;

            for (auto& chip : chips)
            {
                if (chip.index == dropPosition)
                    marker = { chip.bounds.getX() - 3, chip.bounds.getY() - 2, 2, chip.bounds.getHeight() + 4 };
                else if (chip.index == dropPosition - 1 && marker.isEmpty())
                    marker = { chip.bounds.getRight() + 1, chip.bounds.getY() - 2, 2, chip.bounds.getHeight() + 4 };
            }

            g.setColour (PT::fxLit);
            g.fillRect (marker);
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        draggedInsert = dropPosition = -1;

        if (onClicked)
            onClicked();

        auto pos = e.getPosition();
        auto screen = [this] (juce::Rectangle<int> r) { return localAreaToGlobal (r); };

        for (auto& chip : chips)
        {
            if (! chip.bounds.contains (pos))
                continue;

            if (chip.index == addChip)
            {
                if (e.mods.isPopupMenu())
                    PluginHosting::showInsertMenu (track, *this, screen (chip.bounds));
                else
                    PluginHosting::browseForInsert (track);
            }
            else if (chip.index == moreChip)
            {
                if (onMoreClicked)
                    onMoreClicked();
            }
            else if (auto* p = PluginHosting::getInserts (track)[chip.index])
            {
                if (e.mods.isPopupMenu())
                {
                    PluginHosting::showInsertOptionsMenu (*p, *this, screen (chip.bounds));
                }
                else if (pos.x < chip.bounds.getX() + 14)
                {
                    track.edit.getUndoManager().beginNewTransaction (p->isEnabled() ? "Bypass " + p->getName() : "Enable " + p->getName());
                    p->setEnabled (! p->isEnabled());
                    refresh();
                }
                else
                {
                    draggedInsert = chip.index;
                    dragStartX = e.x;
                }
            }

            return;
        }

        // Right-click the column's empty space: the full insert menu.
        if (e.mods.isPopupMenu())
            PluginHosting::showInsertMenu (track, *this, screen ({ pos.x, pos.y, 1, 1 }));
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (draggedInsert < 0 || (dropPosition < 0 && std::abs (e.x - dragStartX) <= 4))
            return;

        // How many chips' centres lie left of the mouse: the gap it goes in.
        int position = 0;

        for (auto& chip : chips)
            if (chip.index >= 0 && chip.bounds.getCentreX() < e.x)
                position = chip.index + 1;

        dropPosition = position;
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (draggedInsert < 0)
            return;

        if (auto* plugin = PluginHosting::getInserts (track)[draggedInsert])
        {
            if (dropPosition < 0)
                PluginHosting::openWindow (*plugin); // a click, not a drag: open it (or bring it to the front)
            else
                PluginHosting::moveInsert (track, *plugin, dropPosition > draggedInsert ? dropPosition - 1 : dropPosition);
        }

        draggedInsert = dropPosition = -1;
        refresh();
        repaint();
    }

private:
    te::Track& track;

    struct Chip { juce::Rectangle<int> bounds; int index; }; // index into getInserts; addChip / moreChip
    static constexpr int addChip = -1, moreChip = -2;
    std::vector<Chip> chips;
    juce::String lastSignature;
    int draggedInsert = -1, dropPosition = -1, dragStartX = 0;

    void layoutChips()
    {
        chips.clear();

        if (getWidth() < 40)
            return;

        auto inserts = PluginHosting::getInserts (track);
        auto area = getLocalBounds().reduced (6, 0);

        const int chipHeight = 20, gap = 4, lineGap = 4;
        const int maxLines = juce::jlimit (1, 4, (area.getHeight() - 8 + lineGap) / (chipHeight + lineGap));
        const int addWidth = inserts.isEmpty() ? 74 : 22;

        int x = area.getX(), line = 0;
        auto lineY = [&] (int l) { return area.getY() + (maxLines == 1 ? (TimelineMetrics::trackRowHeight - chipHeight) / 2 : 6)
                                          + l * (chipHeight + lineGap); };

        for (int i = 0; i < inserts.size(); ++i)
        {
            auto w = juce::jlimit (48, 116, PluginHosting::getShortName (*inserts[i]).length() * 6 + 24);

            // Always leave room at the end of the line for "+" (or "+N").
            if (x + w + gap + 26 > area.getRight())
            {
                if (line + 1 < maxLines)
                {
                    ++line;
                    x = area.getX();
                }
                else
                {
                    chips.push_back ({ { x, lineY (line), 26, chipHeight }, moreChip });
                    return;
                }
            }

            w = juce::jmin (w, area.getRight() - x - gap - 26);
            chips.push_back ({ { x, lineY (line), w, chipHeight }, i });
            x += w + gap;
        }

        chips.push_back ({ { x, lineY (line), juce::jmin (addWidth, area.getRight() - x), chipHeight }, addChip });
    }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (InsertChainStrip)
};
