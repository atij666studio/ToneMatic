#pragma once

#include <JuceHeader.h>

// Which toolbar controls are shown -- Reaper's "only what you use" next to
// Pro Tools' full set. Right-click an empty part of the toolbar (or View >
// Customize Toolbar) to tick groups on and off, pick the Minimal or Full
// preset, or put the edit tools and the transport on one row. Play, stop,
// record and the counter always stay. The choice is saved with the app's
// settings (MainComponent loads and saves it) and applies to the floating
// transport too.
namespace ToolbarLayout
{
    struct Item
    {
        const char* id;
        const char* name;
        bool inMinimal;
    };

    inline const Item items[] =
    {
        { "editModes",  "Edit Modes (Shuffle / Spot / Slip / Grid)",       true  },
        { "editTools",  "Edit Tools (Zoom / Trim / Select / Grab / Scrub)", true  },
        { "grid",       "Grid Value",                                       true  },
        { "nudge",      "Nudge Value",                                      false },
        { "locate",     "Return to Start / Rewind / Forward",               false },
        { "tempoMeter", "Tempo and Meter",                                  true  },
        { "loop",       "Loop",                                             true  },
        { "click",      "Click",                                            true  },
        { "count",      "Count-in",                                         false },
        { "punch",      "Punch",                                            false },
        { "prePost",    "Pre/Post-roll",                                    false },
        { "speed",      "Varispeed (playback speed)",                       true  },
        { "loudness",   "Loudness readout (LUFS)",                          true  },
        { "cpu",        "CPU meter (and dropouts)",                         true  },
    };

    struct State
    {
        juce::StringArray hidden;      // item ids
        bool oneRow = false;           // edit tools and transport side by side
        std::function<void()> onChanged;
    };

    inline State& state()
    {
        static State s;
        return s;
    }

    inline bool isShown (const char* id)    { return ! state().hidden.contains (id); }

    inline void changed()
    {
        if (state().onChanged)
            state().onChanged();
    }

    inline void applyPreset (bool minimal)
    {
        auto& s = state();
        s.hidden.clear();

        if (minimal)
            for (auto& item : items)
                if (! item.inMinimal)
                    s.hidden.add (item.id);

        s.oneRow = minimal;
        changed();
    }

    inline void showMenu()
    {
        juce::PopupMenu menu;
        menu.addSectionHeader ("Toolbar");

        for (int i = 0; i < (int) std::size (items); ++i)
            menu.addItem (i + 1, items[i].name, true, isShown (items[i].id));

        menu.addSeparator();
        menu.addItem (100, "Edit Tools and Transport on One Row", true, state().oneRow);
        menu.addSeparator();
        menu.addItem (101, "Minimal (Reaper style: the essentials, one row)");
        menu.addItem (102, "Full (Pro Tools style: everything, two rows)");

        menu.showMenuAsync (juce::PopupMenu::Options(), [] (int result)
        {
            auto& s = state();

            if (result >= 1 && result <= (int) std::size (items))
            {
                const auto* id = items[result - 1].id;

                if (s.hidden.contains (id))
                    s.hidden.removeString (id);
                else
                    s.hidden.add (id);

                changed();
            }
            else if (result == 100)
            {
                s.oneRow = ! s.oneRow;
                changed();
            }
            else if (result == 101 || result == 102)
            {
                applyPreset (result == 101);
            }
        });
    }
}
