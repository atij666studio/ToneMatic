#include "PluginHosting.h"
#include "MonitorSection.h"
#include "ui/BuiltInPanels.h"
#include "Drummer.h"
#include "DrumKit.h"
#include "ConsolePlugin.h"
#include "TrackAlign.h"
#include "StereoPan.h"
#include "ChordTools.h"
#include "NoteExtras.h"
#include "Microtuning.h"
#include "HardwareInsertEditor.h"
#include "sandbox/SandboxedPlugin.h"
#include "ui/HardwareStyle.h"
#include "ui/PluginPanels.h"
#include "ui/PanelLook.h"
#include "ParamKnob.h"
#include <map>
#include "TrackStacks.h"
#include "Routing.h"
#include "AirwindowsPlugin.h"
#include "SessionFiles.h"
#include "PluginPresets.h"
#include "ParallelRack.h"
#include "AmpPlayer.h"
#include "Dialogs.h"
#include "pt/PTColours.h"
#include "PluginBrowser.h"
#include "MasteringPlugin.h"
#include "RepairPlugin.h"
#include "TunerPlugin.h"
#include "ScriptFX.h"
#include "SpatialPanner.h"
#include "AnalyzerPlugin.h"
#include "PitchCorrectPlugin.h"
#include "SamplerPlayer.h"
#include "InstrumentPlayer.h"
#include "VocalPlugins.h"
#include "MidiLearn.h"
#include "MidiFxPlugins.h"
#include "ConvolutionPlugin.h"
#include "ChannelStrip.h"

namespace
{
    const char* builtInCategory (const juce::String& xmlType);

    // Show a plugin that has its own GUI in ToneMatic's hardware panel instead
    // (the preset bar's "ToneMatic Panel" switch) -- kept with the plugin.
    const juce::Identifier tonematicPanelProp { "tonematicPanel" };
    // Plugins with a hand-made panel (ui/PluginPanels.h) show it unless the
    // user switched back to the plugin's own GUI.
    bool usesTonematicPanel (te::Plugin& p)
    {
        if (! p.state.hasProperty (tonematicPanelProp))
            return PluginPanels::has (p);

        return (bool) p.state[tonematicPanelProp];
    }

    //==============================================================================
    // The window for plugins that don't bring their own GUI -- all of
    // Tracktion's built-in effects -- in ToneMatic's hardware style
    // (ui/HardwareStyle.h): a nameplate in the category's accent colour,
    // then a knob per parameter (on/off ones as lit buttons). Every control
    // drives the plugin's real AutomatableParameter (with change gestures,
    // so each drag is one undoable step), and a timer pulls values back so
    // the controls follow undo/automation.
    class GenericPluginEditor : public te::Plugin::EditorComponent,
                                private juce::Timer
    {
    public:
        explicit GenericPluginEditor (te::Plugin& p) : plugin (p)
        {
            auto* external = dynamic_cast<te::ExternalPlugin*> (&p);
            const juce::String kind = p.isSynth() ? juce::String ("Instruments") : juce::String (builtInCategory (p.getPluginType()));
            category = external != nullptr ? external->getVendor() : "ToneMatic  /  " + kind;
            accent = HardwareStyle::accentFor (external != nullptr ? external->desc.category : kind);
            look = HardwareStyle::lookFor (p.getName(), external != nullptr ? external->desc.category : kind);

            // A hosted plugin's own parameters first; Tracktion's insert
            // dry/wet (every external plugin has them) last, named as such --
            // next to a reverb's own "Dry Level" the bare names confused.
            juce::Array<std::pair<te::AutomatableParameter*, juce::String>> params, insertMix;

            for (auto* param : p.getAutomatableParameters())
            {
                if (external != nullptr && (param->paramID == "dry level" || param->paramID == "wet level"))
                    insertMix.add ({ param, param->paramID == "dry level" ? "Insert Dry" : "Insert Wet" });
                else
                    params.add ({ param, param->getParameterName() });
            }

            // Placeholders plugins expose but nobody turns: BYOD's 500
            // "Blank" slots, the 2048 "MIDI CC" parameters JUCE's VST3s add,
            // the program list.
            params.removeIf ([] (const auto& item) { return isPlaceholder (item.second); });

            // Big plugins get pages, from their own naming where it groups
            // them ("OP1 ...", "OP2 ..." in Dexed), else 30 at a time; the
            // insert dry/wet goes on the first page.
            pageNames = makePages (params);
            params.addArray (insertMix);

            for (auto& [param, label] : params)
            {
                const int page = pageOf (label);

                if (isOnOff (*param))
                {
                    auto* b = switches.add (new Switch (*param, shortLabel (label, page), accent));
                    switchPages.add (page);
                    content.addChildComponent (b->button);
                }
                else
                {
                    content.addChildComponent (knobs.add (new ParamKnob (*param, shortLabel (label, page), accent, look)));
                    knobPages.add (page);
                }
            }

            for (int i = 0; i < pageNames.size() && pageNames.size() > 1; ++i)
            {
                auto* tab = tabs.add (new juce::TextButton (pageNames[i]));
                HardwareStyle::styleButton (*tab, accent);
                tab->setClickingTogglesState (true);
                tab->setRadioGroupId (0x7ab5);
                tab->onClick = [this, i] { showPage (i); };
                addAndMakeVisible (tab);
            }

            addAndMakeVisible (viewport);
            viewport.setViewedComponent (&content, false);
            viewport.setScrollBarsShown (true, false);

            // Sized for the biggest page.
            int mostKnobs = 0, mostSwitches = 0;

            for (int pg = 0; pg < juce::jmax (1, pageNames.size()); ++pg)
            {
                mostKnobs = juce::jmax (mostKnobs, (int) std::count (knobPages.begin(), knobPages.end(), pg));
                mostSwitches = juce::jmax (mostSwitches, (int) std::count (switchPages.begin(), switchPages.end(), pg));
            }

            const int cols = columnsFor (mostKnobs);
            const int width = juce::jmax (tabs.isEmpty() ? 380 : juce::jmin (900, tabs.size() * 74 + 48), cols * knobWidth + 32);
            const int perRow = juce::jmax (1, (width - 32) / switchWidth);
            const int body = (mostKnobs + cols - 1) / juce::jmax (1, cols) * knobHeight
                             + (mostSwitches == 0 ? 0 : (mostSwitches + perRow - 1) / perRow * 34 + 8) + 16;
            setSize (width, headerHeight + tabBarHeight() + juce::jmin (juce::jmax (60, body), maxBodyHeight));
            showPage (0);
            startTimerHz (15);
        }

        bool allowWindowResizing() override                           { return false; }
        juce::ComponentBoundsConstrainer* getBoundsConstrainer() override { return nullptr; }

        void paint (juce::Graphics& g) override
        {
            HardwareStyle::drawFaceplate (g, getLocalBounds(), look);
            HardwareStyle::drawNameplate (g, getLocalBounds().removeFromTop (headerHeight), plugin.getName(), category, accent, look);

            if (knobs.isEmpty() && switches.isEmpty())
            {
                g.setColour (look.ink.withAlpha (0.75f));
                g.drawText ("This plugin has no adjustable parameters.", getLocalBounds().withTrimmedTop (headerHeight),
                            juce::Justification::centred);
            }
        }

        void resized() override
        {
            auto area = getLocalBounds().withTrimmedTop (headerHeight);

            if (! tabs.isEmpty())
            {
                auto bar = area.removeFromTop (tabBarHeight()).reduced (16, 4);
                const int w = juce::jmin (90, bar.getWidth() / tabs.size());

                for (auto* t : tabs)
                    t->setBounds (bar.removeFromLeft (w).reduced (2, 0));
            }

            viewport.setBounds (area.reduced (8, 4));

            // This page's controls: the on/off switches in rows along the top, then the knobs.
            juce::Array<ParamKnob*> pageKnobs;
            juce::Array<Switch*> pageSwitches;

            for (int i = 0; i < knobs.size(); ++i)
                if (knobPages[i] == currentPage)
                    pageKnobs.add (knobs[i]);

            for (int i = 0; i < switches.size(); ++i)
                if (switchPages[i] == currentPage)
                    pageSwitches.add (switches[i]);

            const int cols = columnsFor (pageKnobs.size());
            const int width = viewport.getWidth() - (viewport.canScrollVertically() ? viewport.getScrollBarThickness() : 0);
            const int perRow = juce::jmax (1, (width - 16) / switchWidth);
            const int switchRowsHere = (pageSwitches.size() + perRow - 1) / perRow;
            const int height = (pageKnobs.size() + cols - 1) / juce::jmax (1, cols) * knobHeight
                               + (pageSwitches.isEmpty() ? 0 : switchRowsHere * 34 + 8) + 8;
            content.setSize (width, height);

            auto r = content.getLocalBounds().reduced (8, 4);

            for (int i = 0; i < pageSwitches.size(); ++i)
                pageSwitches[i]->button.setBounds (r.getX() + (i % perRow) * switchWidth, r.getY() + (i / perRow) * 34, switchWidth - 8, 26);

            r.removeFromTop (pageSwitches.isEmpty() ? 0 : switchRowsHere * 34 + 8);
            const int left = r.getX() + (r.getWidth() - cols * knobWidth) / 2;

            for (int i = 0; i < pageKnobs.size(); ++i)
                pageKnobs[i]->setBounds (left + (i % cols) * knobWidth, r.getY() + (i / cols) * knobHeight, knobWidth, knobHeight);
        }

    private:
        static constexpr int headerHeight = 46, knobWidth = 96, knobHeight = 118, switchWidth = 130, maxBodyHeight = 560;

        struct Switch
        {
            Switch (te::AutomatableParameter& p, const juce::String& label, juce::Colour accent) : param (&p)
            {
                button.setButtonText (label);
                button.setClickingTogglesState (true);
                HardwareStyle::styleButton (button, accent);
                button.onClick = [this]
                {
                    const auto range = param->getValueRange();
                    param->setParameter (button.getToggleState() ? range.getEnd() : range.getStart(), juce::sendNotification);
                };
                refresh();
            }

            void refresh()
            {
                const auto range = param->getValueRange();
                button.setToggleState (param->getCurrentValue() > range.getStart() + range.getLength() * 0.5f, juce::dontSendNotification);
            }

            te::AutomatableParameter::Ptr param;
            juce::TextButton button;
        };

        te::Plugin& plugin;
        juce::String category;
        juce::Colour accent;
        HardwareStyle::Look look;   // its box: finish, knobs (from its name and category)
        juce::Viewport viewport;
        juce::Component content;
        juce::OwnedArray<ParamKnob> knobs;
        juce::OwnedArray<Switch> switches;

        juce::StringArray pageNames;        // empty or one: no tabs
        juce::StringArray pagePrefixes;     // per page: the name prefix it holds ("" = by count)
        juce::Array<int> knobPages, switchPages;
        juce::OwnedArray<juce::TextButton> tabs;
        int currentPage = 0, pageSize = 30;
        std::map<juce::String, int> pageByLabel;

        int tabBarHeight() const   { return tabs.isEmpty() ? 0 : 32; }

        static int columnsFor (int n)
        {
            return n <= 4 ? juce::jmax (1, n) : n <= 6 ? 3 : n <= 8 ? 4 : n <= 15 ? 5 : 6;
        }

        static bool isPlaceholder (const juce::String& name)
        {
            const auto n = name.trim();

            if (n.isEmpty() || n.startsWithIgnoreCase ("MIDI CC") || n.startsWithIgnoreCase ("MIDI Controller"))
                return true;

            // The plugin's program list: the preset bar above already has it.
            if (n.equalsIgnoreCase ("Program") || n.equalsIgnoreCase ("Programs"))
                return true;

            // "Blank", "Blank (2)", "Unused 3", "Reserved"...
            for (auto* word : { "Blank", "Unused", "Reserved", "Dummy" })
                if (n.equalsIgnoreCase (word) || (n.startsWithIgnoreCase (juce::String (word) + " ")
                                                  && n.fromFirstOccurrenceOf (" ", false, false).removeCharacters ("()# ").containsOnly ("0123456789")))
                    return true;

            return false;
        }

        // Two-state parameters, and ones that print Off / On at their ends
        // (LV2's toggles aren't marked discrete): lit buttons, not knobs.
        static bool isOnOff (te::AutomatableParameter& p)
        {
            if (p.isDiscrete() && p.getNumberOfStates() == 2)
                return true;

            try
            {
                const auto range = p.getValueRange();
                const auto lo = p.valueToString (range.getStart()).trim(), hi = p.valueToString (range.getEnd()).trim();
                return (lo.equalsIgnoreCase ("off") && hi.equalsIgnoreCase ("on"))
                    || (lo.equalsIgnoreCase ("no") && hi.equalsIgnoreCase ("yes"))
                    || (lo.equalsIgnoreCase ("disabled") && hi.equalsIgnoreCase ("enabled"));
            }
            catch (...)   // (a parameter without a text function)
            {
                return false;
            }
        }

        static juce::String prefixOf (const juce::String& name)
        {
            return name.trim().upToFirstOccurrenceOf (" ", false, false).upToFirstOccurrenceOf (":", false, false)
                       .upToFirstOccurrenceOf ("_", false, false);
        }

        juce::StringArray makePages (const juce::Array<std::pair<te::AutomatableParameter*, juce::String>>& params)
        {
            if (params.size() <= 36)
                return {};

            // Prefixes shared by at least 3 parameters, in order of appearance.
            std::map<juce::String, int> counts;

            for (auto& item : params)
                ++counts[prefixOf (item.second)];

            juce::StringArray groups;

            for (auto& item : params)
                if (auto pre = prefixOf (item.second); counts[pre] >= 3 && ! groups.contains (pre))
                    groups.add (pre);

            juce::StringArray names;

            if (groups.size() >= 2 && groups.size() <= 16)
            {
                names.add ("Main");         // whatever isn't in a group
                pagePrefixes.add ({});

                for (auto& gname : groups)
                {
                    names.add (gname);
                    pagePrefixes.add (gname);
                }

                for (auto& item : params)
                {
                    const auto idx = pagePrefixes.indexOf (prefixOf (item.second));
                    pageByLabel[item.second] = juce::jmax (0, idx);
                }

                // An empty "Main" page: drop it.
                bool mainUsed = false;

                for (auto& [label, page] : pageByLabel)
                    mainUsed = mainUsed || page == 0;

                if (! mainUsed)
                {
                    names.remove (0);
                    pagePrefixes.remove (0);

                    for (auto& [label, page] : pageByLabel)
                        --page;
                }

                return names;
            }

            // No usable grouping: pages of 30, in order.
            for (int i = 0; i < params.size(); ++i)
                pageByLabel[params[i].second] = i / pageSize;

            for (int start = 0; start < params.size(); start += pageSize)
                names.add (juce::String (start + 1) + "-" + juce::String (juce::jmin (params.size(), start + pageSize)));

            return names;
        }

        int pageOf (const juce::String& label) const
        {
            auto it = pageByLabel.find (label);
            return it != pageByLabel.end() ? it->second : 0;   // (the insert dry/wet: the first page)
        }

        // On a page named after a prefix, the knobs drop it ("OP1 EG Rate 1" -> "EG Rate 1").
        juce::String shortLabel (const juce::String& label, int page) const
        {
            if (juce::isPositiveAndBelow (page, pagePrefixes.size()) && pagePrefixes[page].isNotEmpty()
                 && prefixOf (label) == pagePrefixes[page])
                if (auto rest = label.trim().substring (pagePrefixes[page].length()).trimStart().trimCharactersAtStart (":_- "); rest.isNotEmpty())
                    return rest;

            return label;
        }

        void showPage (int page)
        {
            currentPage = juce::jlimit (0, juce::jmax (0, pageNames.size() - 1), page);

            for (int i = 0; i < knobs.size(); ++i)
                knobs[i]->setVisible (knobPages[i] == currentPage);

            for (int i = 0; i < switches.size(); ++i)
                switches[i]->button.setVisible (switchPages[i] == currentPage);

            if (juce::isPositiveAndBelow (currentPage, tabs.size()))
                tabs[currentPage]->setToggleState (true, juce::dontSendNotification);

            viewport.setViewPosition (0, 0);
            resized();
        }

        void timerCallback() override
        {
            for (auto* k : knobs)
                if (k->isVisible())
                    k->refresh();

            for (auto* s : switches)
                if (s->button.isVisible())
                    s->refresh();
        }

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GenericPluginEditor)
    };

    //==============================================================================
    // Floats above the main window like PT's plugin windows do, but only
    // while this app is in front -- plain always-on-top would also cover
    // every other app on screen.
    // A slim bar over every plugin's editor with its presets (PluginPresets.h):
    // Save Preset..., the saved ones, the plugin's own factory programs,
    // Open Preset File...; it keeps the editor's size plus the bar.
    // Copied (or cut) plugins, for pasting into any track's chain.
    juce::Array<juce::ValueTree>& pluginClipboard()
    {
        static juce::Array<juce::ValueTree> states;
        return states;
    }

    // A menu-bar title: flat until hovered, like a window's menu bar.
    struct MenuTitle : public juce::Button
    {
        explicit MenuTitle (const juce::String& name) : juce::Button (name)   {}

        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            if (over || down)
            {
                g.setColour (juce::Colours::white.withAlpha (down ? 0.16f : 0.09f));
                g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (0.0f, 2.0f), 3.0f);
            }

            g.setColour (PT::textPrimary);
            g.setFont (juce::FontOptions (13.0f));
            g.drawText (getName(), getLocalBounds(), juce::Justification::centred, false);
        }
    };

    //==============================================================================
    // The track's insert chain down the left of a plugin's window (Reaper's FX chain). Tick-boxes
    // switch plugins on or bypass them; click a name to show that plugin here (Ctrl+click and
    // Shift+click pick several), drag to reorder (the picked ones together), A to audition one alone
    // (the others bypassed). FX / Edit / Options menus over it, as Reaper's; Add / Replace / Remove /
    // Clear under it. As many plugins as you like: the list scrolls.
    class ChainList : public juce::Component,
                      private juce::Timer,
                      private juce::ScrollBar::Listener
    {
    public:
        static constexpr int width = 240, rowHeight = 24, headerHeight = 50, footerHeight = 34;

        std::function<void (te::Plugin&)> onOpen;
        std::function<void()> onHeightChanged, onClose;

        ChainList (te::Track& t, te::Plugin& p) : track (t), current (p)
        {
            selected.add (p.itemID);
            anchor = p.itemID;
            setRepaintsOnMouseActivity (true);
            setWantsKeyboardFocus (true);

            for (auto* b : { &addButton, &replaceButton, &removeButton, &clearButton })
                addAndMakeVisible (b);

            for (auto* m : { &fxMenu, &editMenu, &optionsMenu })
                addAndMakeVisible (m);

            addAndMakeVisible (scrollBar);
            scrollBar.addListener (this);
            scrollBar.setAutoHide (false);

            addButton.setTooltip ("Add plugins after the picked one (Insert, A)");
            replaceButton.setTooltip ("Replace the picked plugins with another (Ctrl+R)");
            removeButton.setTooltip ("Remove the picked plugins (Delete)");
            clearButton.setTooltip ("Remove every plugin in this chain (Shift+Delete)");
            addButton.onClick     = [this] { run (addId); };
            replaceButton.onClick = [this] { run (replaceId); };
            removeButton.onClick  = [this] { run (removeId); };
            clearButton.onClick   = [this] { run (clearId); };
            fxMenu.onClick        = [this] { showMenu (fxMenu, fxMenuItems()); };
            editMenu.onClick      = [this] { showMenu (editMenu, editMenuItems()); };
            optionsMenu.onClick   = [this] { showMenu (optionsMenu, optionsMenuItems()); };
            startTimerHz (6);
        }

        ~ChainList() override   { scrollBar.removeListener (this); }

        int getPreferredHeight() const   { return headerHeight + juce::jmax (4, PluginHosting::getInserts (track).size()) * rowHeight + footerHeight + 8; }

        void resized() override
        {
            auto bar = getLocalBounds().removeFromTop (24).reduced (4, 0);
            fxMenu.setBounds (bar.removeFromLeft (34));
            editMenu.setBounds (bar.removeFromLeft (40));
            optionsMenu.setBounds (bar.removeFromLeft (64));

            auto footer = getLocalBounds().removeFromBottom (footerHeight).reduced (6, 5).withTrimmedRight (1);
            const int w = footer.getWidth() / 4;

            for (auto* b : { &addButton, &replaceButton, &removeButton })
                b->setBounds (footer.removeFromLeft (w).reduced (1, 0));

            clearButton.setBounds (footer.reduced (1, 0));
            scrollBar.setBounds (listArea().removeFromRight (10));
            updateScroll();
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (PT::recessedBg);
            g.setColour (PT::headerBg);
            g.fillRect (0, 0, getWidth(), 24);
            g.setColour (PT::windowBg);
            g.fillRect (getWidth() - 1, 0, 1, getHeight());
            g.fillRect (0, getHeight() - footerHeight, getWidth(), 1);

            auto inserts = PluginHosting::getInserts (track);
            auto* auditioned = PluginHosting::getAuditioned (track);
            auto header = juce::Rectangle<int> (0, 24, getWidth(), headerHeight - 24).reduced (8, 0);
            g.setColour (PT::textSecondary);
            g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)).withExtraKerningFactor (0.1f));
            g.drawText ("CHAIN  (" + juce::String (inserts.size()) + ")", header, juce::Justification::centredLeft, false);

            if (auditioned != nullptr)
            {
                g.setColour (auditionColour);
                g.drawText ("AUDITION", header, juce::Justification::centredRight, false);
            }

            const auto mouse = getMouseXYRelative();
            juce::Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (listArea());

            for (int i = 0; i < inserts.size(); ++i)
            {
                auto* p = inserts[i];
                auto row = rowBounds (i);

                if (! row.intersects (listArea()))
                    continue;

                const bool isCurrent = p == &current, on = p->isEnabled(), isPicked = selected.contains (p->itemID);

                if (isPicked)
                {
                    g.setColour (PT::toolSelected.withAlpha (isCurrent ? 0.45f : 0.25f));
                    g.fillRect (row);
                }
                else if (isMouseOver() && row.contains (mouse) && ! dragging)
                {
                    g.setColour (juce::Colours::white.withAlpha (0.05f));
                    g.fillRect (row);
                }

                if (isCurrent)
                {
                    g.setColour (PT::toolSelected);
                    g.fillRect (row.removeFromLeft (3));
                }

                auto box = tickBounds (i).toFloat();
                g.setColour (juce::Colour (0xff0b0c0d));
                g.fillRoundedRectangle (box, 2.0f);
                g.setColour (PT::textDimmed);
                g.drawRoundedRectangle (box, 2.0f, 1.0f);

                if (on)
                {
                    juce::Path tick;
                    tick.startNewSubPath (box.getX() + 3.0f, box.getCentreY());
                    tick.lineTo (box.getX() + box.getWidth() * 0.42f, box.getBottom() - 3.5f);
                    tick.lineTo (box.getRight() - 3.0f, box.getY() + 3.0f);
                    g.setColour (PT::fxLit);
                    g.strokePath (tick, juce::PathStrokeType (1.8f));
                }

                auto a = auditionBounds (i).toFloat();
                const bool soloed = p == auditioned;
                g.setColour (soloed ? auditionColour : juce::Colour (0xff2a2c30));
                g.fillRoundedRectangle (a, 3.0f);
                g.setColour (soloed ? juce::Colours::black : PT::textDimmed);
                g.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)));
                g.drawText ("A", a, juce::Justification::centred, false);

                g.setColour (on ? (isCurrent ? PT::textPrimary : PT::textSecondary) : PT::textDimmed.withAlpha (0.7f));
                g.setFont (juce::Font (juce::FontOptions (12.5f, isCurrent ? juce::Font::bold : juce::Font::plain)));
                g.drawText (PluginHosting::getShortName (*p), rowBounds (i).withTrimmedLeft (28).withTrimmedRight (30), juce::Justification::centredLeft, true);
            }

            if (inserts.isEmpty())
            {
                g.setColour (PT::textDimmed);
                g.setFont (juce::FontOptions (12.0f));
                g.drawText ("(no plugins: Add)", rowBounds (0), juce::Justification::centred, false);
            }

            if (dragging)
            {
                g.setColour (PT::toolSelected);
                g.fillRect (4, headerHeight + dropIndex * rowHeight - scrollY - 1, getWidth() - 8, 2);
            }
        }

        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w) override
        {
            scrollTo (scrollY - juce::roundToInt (w.deltaY * rowHeight * 6.0f));
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            pressedRow = rowAt (e.y);
            dragging = false;
            grabKeyboardFocus();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (pressedRow < 0 || tickBounds (pressedRow).contains (e.getMouseDownPosition()) || auditionBounds (pressedRow).contains (e.getMouseDownPosition()))
                return;

            if (! dragging && e.getDistanceFromDragStart() > 4)
            {
                dragging = true;

                // Dragging a plugin that isn't picked drags just that one.
                if (auto* p = PluginHosting::getInserts (track)[pressedRow]; p != nullptr && ! selected.contains (p->itemID))
                    pickOnly (*p);
            }

            if (dragging)
            {
                // (Near the top or bottom, the list scrolls.)
                if (e.y < listArea().getY() + 10)          scrollTo (scrollY - rowHeight / 2);
                else if (e.y > listArea().getBottom() - 10) scrollTo (scrollY + rowHeight / 2);

                dropIndex = juce::jlimit (0, PluginHosting::getInserts (track).size(), juce::roundToInt ((float) (e.y - headerHeight + scrollY) / (float) rowHeight));
                repaint();
            }
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            auto inserts = PluginHosting::getInserts (track);
            auto* p = inserts[pressedRow];

            if (dragging)
            {
                dragging = false;
                movePickedTo (dropIndex);
                repaint();
                return;
            }

            if (p == nullptr || rowAt (e.y) != pressedRow)
                return;

            if (e.mods.isPopupMenu())
            {
                if (! selected.contains (p->itemID))
                    pickOnly (*p);

                juce::PopupMenu m;
                addItems (m, { addId, replaceId, removeId, 0, cutId, copyId, pasteId, 0, bypassId, renameId, floatId, 0, saveSelectedId });
                showMenu (*this, m);
            }
            else if (tickBounds (pressedRow).contains (e.getPosition()))
            {
                track.edit.getUndoManager().beginNewTransaction (p->isEnabled() ? "Bypass " + PluginHosting::getDisplayName (*p)
                                                                                : "Enable " + PluginHosting::getDisplayName (*p));
                p->setEnabled (! p->isEnabled());
            }
            else if (auditionBounds (pressedRow).contains (e.getPosition()))
            {
                PluginHosting::toggleAudition (track, *p);

                // The window follows: it shows the plugin being heard.
                if (PluginHosting::getAuditioned (track) == p && p != &current && onOpen)
                    onOpen (*p);
            }
            else if (e.mods.isCommandDown())
            {
                if (selected.contains (p->itemID)) selected.removeFirstMatchingValue (p->itemID);
                else                               selected.add (p->itemID);
                anchor = p->itemID;
            }
            else if (e.mods.isShiftDown())
            {
                const int from = indexOf (anchor) >= 0 ? indexOf (anchor) : pressedRow;
                selected.clearQuick();

                for (int i = juce::jmin (from, pressedRow); i <= juce::jmax (from, pressedRow); ++i)
                    selected.add (inserts[i]->itemID);
            }
            else
            {
                pickOnly (*p);

                if (p != &current && onOpen)
                    onOpen (*p);
            }

            repaint();
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            // On a name: rename that instance (as Reaper's F2).
            const int row = rowAt (e.y);

            if (row >= 0 && ! tickBounds (row).contains (e.getPosition()) && ! auditionBounds (row).contains (e.getPosition()))
                run (renameId);
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            for (auto& [id, k] : shortcuts())
                if (key == k)
                {
                    run (id);
                    return true;
                }

            if (key == juce::KeyPress ('a', juce::ModifierKeys::commandModifier, 0))
            {
                selected.clearQuick();

                for (auto* p : PluginHosting::getInserts (track))
                    selected.add (p->itemID);

                repaint();
                return true;
            }

            if (key == juce::KeyPress::upKey || key == juce::KeyPress::downKey)
            {
                auto inserts = PluginHosting::getInserts (track);
                const int at = juce::jlimit (0, inserts.size() - 1, indexOf (anchor) + (key == juce::KeyPress::upKey ? -1 : 1));

                if (auto* p = inserts[at])
                {
                    pickOnly (*p);
                    ensureVisible (at);

                    if (p != &current && onOpen)
                        onOpen (*p);
                }

                return true;
            }

            return false;
        }

    private:
        enum Command
        {
            addId = 1, replaceId, addChainId, saveChainId, saveSelectedId, showChainsFolderId, saveDefaultId, loadDefaultId, floatId, closeId,
            copyAllId, copyId, cutId, pasteId, removeAllId, removeId, clearId, bypassId, bypassAllId, enableAllId, endAuditionId, renameId,
            autoFloatId, pluginSettingsId, chainBase = 1000
        };

        te::Track& track;
        te::Plugin& current;
        const juce::Colour auditionColour { 0xfff2b13a };
        juce::Array<te::EditItemID> selected;
        te::EditItemID anchor;
        int pressedRow = -1, dropIndex = 0, scrollY = 0, lastCount = 0;
        bool dragging = false;
        juce::String lastSignature;
        juce::TextButton addButton { "Add" }, replaceButton { "Replace" }, removeButton { "Remove" }, clearButton { "Clear" };
        MenuTitle fxMenu { "FX" }, editMenu { "Edit" }, optionsMenu { "Options" };
        juce::ScrollBar scrollBar { true };
        std::shared_ptr<juce::FileChooser> chooser;

        juce::Rectangle<int> listArea() const              { return getLocalBounds().withTrimmedTop (headerHeight).withTrimmedBottom (footerHeight); }
        int rowWidth() const                               { return getWidth() - 1 - (scrollBar.isVisible() ? 10 : 0); }
        juce::Rectangle<int> rowBounds (int i) const       { return { 0, headerHeight + i * rowHeight - scrollY, rowWidth(), rowHeight }; }
        juce::Rectangle<int> tickBounds (int i) const      { return rowBounds (i).removeFromLeft (28).withSizeKeepingCentre (14, 14); }
        juce::Rectangle<int> auditionBounds (int i) const  { return rowBounds (i).removeFromRight (30).withSizeKeepingCentre (20, 16); }

        int rowAt (int y) const
        {
            if (! listArea().contains (2, y))
                return -1;

            const int i = (y - headerHeight + scrollY) / rowHeight;
            return i < PluginHosting::getInserts (track).size() ? i : -1;
        }

        void updateScroll()
        {
            const int total = PluginHosting::getInserts (track).size() * rowHeight, visible = listArea().getHeight();
            scrollBar.setRangeLimits (0.0, (double) juce::jmax (total, visible));
            scrollBar.setCurrentRange ((double) scrollY, (double) visible, juce::dontSendNotification);
            scrollBar.setVisible (total > visible);
            scrollTo (scrollY);
        }

        void scrollTo (int y)
        {
            const int total = PluginHosting::getInserts (track).size() * rowHeight;
            y = juce::jlimit (0, juce::jmax (0, total - listArea().getHeight()), y);

            if (y != scrollY)
            {
                scrollY = y;
                scrollBar.setCurrentRangeStart ((double) y, juce::dontSendNotification);
                repaint();
            }
        }

        void ensureVisible (int row)
        {
            const int top = row * rowHeight, visible = listArea().getHeight();

            if (top < scrollY)                       scrollTo (top);
            else if (top + rowHeight > scrollY + visible) scrollTo (top + rowHeight - visible);
        }

        void scrollBarMoved (juce::ScrollBar*, double start) override   { scrollTo ((int) start); }

        int indexOf (te::EditItemID id) const
        {
            auto inserts = PluginHosting::getInserts (track);

            for (int i = 0; i < inserts.size(); ++i)
                if (inserts[i]->itemID == id)
                    return i;

            return -1;
        }

        void pickOnly (te::Plugin& p)
        {
            selected.clearQuick();
            selected.add (p.itemID);
            anchor = p.itemID;
        }

        // The picked plugins, in chain order.
        juce::Array<te::Plugin*> pickedPlugins() const
        {
            juce::Array<te::Plugin*> picked;

            for (auto* p : PluginHosting::getInserts (track))
                if (selected.contains (p->itemID))
                    picked.add (p);

            return picked;
        }

        // Where new plugins go in the track's plugin list: after the last picked one, else after the last insert.
        int insertIndexAfterPicked() const
        {
            auto picked = pickedPlugins();
            auto inserts = PluginHosting::getInserts (track);
            auto* after = ! picked.isEmpty() ? picked.getLast() : inserts.getLast();
            return after != nullptr ? track.pluginList.indexOf (after) + 1 : -1;
        }

        //==============================================================================
        // The menus (Reaper's FX chain: FX, Edit, Options), their shortcuts, and what each does.
        juce::Array<int> fxMenuItems() const     { return { addId, replaceId, 0, addChainId, saveChainId, saveSelectedId, showChainsFolderId, 0,
                                                            saveDefaultId, loadDefaultId, 0, floatId, 0, closeId }; }
        juce::Array<int> editMenuItems() const   { return { copyAllId, copyId, cutId, pasteId, 0, removeAllId, removeId, 0,
                                                            bypassId, bypassAllId, enableAllId, endAuditionId, 0, renameId }; }
        juce::Array<int> optionsMenuItems() const { return { autoFloatId, pluginSettingsId }; }

        static std::vector<std::pair<int, juce::KeyPress>> shortcuts()
        {
            using KP = juce::KeyPress;
            const auto cmd = juce::ModifierKeys::commandModifier, shift = juce::ModifierKeys::shiftModifier, alt = juce::ModifierKeys::altModifier;
            juce::ignoreUnused (alt);
            return { { addId, KP (KP::insertKey) }, { addId, KP ('a') }, { replaceId, KP ('r', cmd, 0) },
                     { addChainId, KP (KP::insertKey, shift, 0) }, { addChainId, KP ('a', shift, 0) }, { saveChainId, KP ('s', cmd, 0) },
                     { closeId, KP (KP::escapeKey) }, { copyAllId, KP ('c', cmd | shift, 0) }, { copyId, KP ('c', cmd, 0) },
                     { cutId, KP ('x', cmd, 0) }, { pasteId, KP ('v', cmd, 0) }, { pasteId, KP (KP::insertKey, cmd, 0) },
                     { removeAllId, KP (KP::deleteKey, shift, 0) }, { removeId, KP (KP::deleteKey) }, { removeId, KP (KP::backspaceKey) },
                     { bypassId, KP ('b', cmd, 0) }, { renameId, KP (KP::F2Key) } };
        }

        juce::String nameOf (int id) const
        {
            switch (id)
            {
                case addId:              return "Add FX...";
                case replaceId:          return "Replace FX...";
                case addChainId:         return "Add FX Chain...";
                case saveChainId:        return "Save FX Chain...";
                case saveSelectedId:     return "Save Selected FX as Chain...";
                case showChainsFolderId: return "Show FX Chains Folder";
                case saveDefaultId:      return "Save Chain as Default for New Tracks";
                case loadDefaultId:      return "Load Default Track Chain";
                case floatId:            return "Window: Float Selected FX";
                case closeId:            return "Close Window";
                case copyAllId:          return "Copy All FX";
                case copyId:             return "Copy Selected FX";
                case cutId:              return "Cut Selected FX";
                case pasteId:            return "Paste FX" + juce::String (pluginClipboard().isEmpty() ? "" : "  (" + juce::String (pluginClipboard().size()) + ")");
                case removeAllId:        return "Remove All FX";
                case removeId:           return "Remove Selected FX";
                case clearId:            return "Clear Chain...";
                case bypassId:           return "FX Bypass (selected)";
                case bypassAllId:        return "Bypass All";
                case enableAllId:        return "Enable All";
                case endAuditionId:      return "End Audition";
                case renameId:           return "Rename FX Instance...";
                case autoFloatId:        return "Auto-float New FX Windows";
                case pluginSettingsId:   return "FX Plug-ins Settings (scan, rescan)...";
                default:                 return {};
            }
        }

        juce::String shortcutText (int id) const
        {
            juce::StringArray keys;

            for (auto& [cid, k] : shortcuts())
                if (cid == id)
                    keys.add (k.getTextDescriptionWithIcons());

            return keys.joinIntoString (", ");
        }

        bool isEnabledCommand (int id) const
        {
            const bool any = ! selected.isEmpty(), hasPlugins = ! PluginHosting::getInserts (track).isEmpty();

            switch (id)
            {
                case replaceId: case saveSelectedId: case floatId: case copyId: case cutId: case removeId: case bypassId: case renameId: return any;
                case saveChainId: case copyAllId: case removeAllId: case clearId: case bypassAllId: case enableAllId: case saveDefaultId: return hasPlugins;
                case pasteId:        return ! pluginClipboard().isEmpty();
                case loadDefaultId:  return PluginHosting::getDefaultChainFile (track.edit.engine).existsAsFile();
                case endAuditionId:  return PluginHosting::getAuditioned (track) != nullptr;
                default:             return true;
            }
        }

        void addItems (juce::PopupMenu& m, const juce::Array<int>& ids)
        {
            for (auto id : ids)
            {
                if (id == 0)
                {
                    m.addSeparator();
                    continue;
                }

                juce::PopupMenu::Item item (nameOf (id));
                item.itemID = id;
                item.isEnabled = isEnabledCommand (id);
                item.isTicked = id == autoFloatId && PluginHosting::getAutoFloatNewWindows (track.edit.engine);
                item.shortcutKeyDescription = shortcutText (id);

                // Add FX Chain: the saved chains, then Browse.
                if (id == addChainId)
                {
                    juce::PopupMenu chains;
                    savedChains = PluginHosting::getChainsFolder (track.edit.engine).findChildFiles (juce::File::findFiles, false, "*.tonechain");
                    savedChains.sort();

                    for (int i = 0; i < savedChains.size(); ++i)
                        chains.addItem (chainBase + i, savedChains[i].getFileNameWithoutExtension());

                    if (savedChains.isEmpty())
                        chains.addItem (-1, "(no saved chains yet)", false);

                    chains.addSeparator();
                    chains.addItem (addChainId, "Browse...");
                    m.addSubMenu ("Add FX Chain", chains);
                    continue;
                }

                m.addItem (item);
            }
        }

        juce::Array<juce::File> savedChains;

        void showMenu (juce::Component& target, const juce::Array<int>& ids)
        {
            juce::PopupMenu m;
            addItems (m, ids);
            showMenu (target, m);
        }

        void showMenu (juce::Component& target, juce::PopupMenu& m)
        {
            juce::Component::SafePointer<ChainList> sp (this);
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&target), [sp] (int r)
            {
                if (sp != nullptr && r != 0)
                    sp->run (r);
            });
        }

        void run (int id)
        {
            auto all = PluginHosting::getInserts (track);

            if (id >= chainBase && id < chainBase + savedChains.size())
                return loadChain (savedChains[id - chainBase]);

            if (! isEnabledCommand (id))
                return;

            switch (id)
            {
                case addId:              addPlugins(); break;
                case replaceId:          replacePlugins(); break;
                case addChainId:         browseForChain(); break;
                case saveChainId:        saveChain (all, track.getName()); break;
                case saveSelectedId:     saveChain (pickedPlugins(), track.getName() + " (part)"); break;
                case showChainsFolderId: { auto f = PluginHosting::getChainsFolder (track.edit.engine); f.createDirectory(); f.startAsProcess(); break; }
                case saveDefaultId:      writeChain (all, PluginHosting::getDefaultChainFile (track.edit.engine)); break;
                case loadDefaultId:      loadChain (PluginHosting::getDefaultChainFile (track.edit.engine)); break;
                case floatId:            for (auto* p : pickedPlugins()) if (p != &current) p->showWindowExplicitly(); break;
                case closeId:            if (onClose) onClose(); break;
                case copyAllId:          copy (all); break;
                case copyId:             copy (pickedPlugins()); break;
                case cutId:              copy (pickedPlugins()); removePlugins (pickedPlugins(), "Cut Plugins"); break;
                case pasteId:            insertStates (pluginClipboard(), "Paste Plugins"); break;
                case removeAllId:        removePlugins (all, "Remove All Plugins"); break;
                case removeId:           removePlugins (pickedPlugins(), {}); break;
                case clearId:            clearChain(); break;
                case bypassId:
                {
                    auto picked = pickedPlugins();
                    const bool anyOn = std::any_of (picked.begin(), picked.end(), [] (auto* p) { return p->isEnabled(); });
                    setAllEnabled (picked, ! anyOn);
                    break;
                }
                case bypassAllId:        setAllEnabled (all, false); break;
                case enableAllId:        setAllEnabled (all, true); break;
                case endAuditionId:      PluginHosting::endAudition (track); break;
                case renameId:           renamePicked(); break;
                case autoFloatId:        PluginHosting::setAutoFloatNewWindows (track.edit.engine, ! PluginHosting::getAutoFloatNewWindows (track.edit.engine)); break;
                case pluginSettingsId:   PluginHosting::showPluginScanner (track.edit.engine); break;
                default: break;
            }

            repaint();
        }

        //==============================================================================
        // The picked plugins together at a place in the chain (one undo step).
        void movePickedTo (int index)
        {
            auto inserts = PluginHosting::getInserts (track);
            auto picked = pickedPlugins();

            if (picked.isEmpty())
                return;

            juce::Array<te::Plugin*> order;
            int at = 0;

            for (int i = 0; i < inserts.size(); ++i)
            {
                if (i < index && ! picked.contains (inserts[i]))
                    ++at;

                if (! picked.contains (inserts[i]))
                    order.add (inserts[i]);
            }

            for (int i = 0; i < picked.size(); ++i)
                order.insert (at + i, picked[i]);

            if (order == inserts)
                return;

            auto& um = track.edit.getUndoManager();
            um.beginNewTransaction (picked.size() > 1 ? "Move Plugins" : "Move " + PluginHosting::getDisplayName (*picked[0]));

            for (int i = 0; i < order.size(); ++i)
            {
                auto now = PluginHosting::getInserts (track);

                if (now[i] != order[i])
                {
                    auto parent = order[i]->state.getParent();
                    parent.moveChild (parent.indexOf (order[i]->state), parent.indexOf (now[i]->state), &um);
                }
            }
        }

        // New plugins after the picked one, from the Plugin Browser; the window shows the last one added.
        void addPlugins()
        {
            te::Track::Ptr t (&track);
            auto index = std::make_shared<int> (insertIndexAfterPicked());
            juce::Component::SafePointer<ChainList> sp (this);

            PluginBrowser::show (track.edit, "Add to \"" + track.getName() + "\"", true, [t, index, sp] (te::Plugin::Ptr p)
            {
                if (p == nullptr)
                    return;

                if (*index < 0)
                {
                    t->pluginList.insertPlugin (p, insertIndexForPlugin (*t, *p), nullptr);   // (an empty chain: where inserts go)
                    *index = t->pluginList.indexOf (p.get()) + 1;
                }
                else
                {
                    t->pluginList.insertPlugin (p, (*index)++, nullptr);
                }

                if (sp != nullptr)
                {
                    sp->pickOnly (*p);

                    if (sp->onOpen)
                        sp->onOpen (*p);
                }
                else
                {
                    p->showWindowExplicitly();
                }
            });
        }

        // The picked plugins swapped for another (each picked one gets its own copy of it).
        void replacePlugins()
        {
            juce::Array<te::Plugin::Ptr> old;

            for (auto* p : pickedPlugins())
                old.add (p);

            if (old.isEmpty())
                return;

            te::Track::Ptr t (&track);
            juce::Component::SafePointer<ChainList> sp (this);
            auto* me = &current;

            PluginBrowser::show (track.edit, "Replace on \"" + track.getName() + "\"", true, [t, old, sp, me] (te::Plugin::Ptr p) mutable
            {
                if (p == nullptr || old.isEmpty())
                    return;

                auto& edit = t->edit;
                edit.getUndoManager().beginNewTransaction ("Replace Plugins");

                for (int i = 0; i < old.size(); ++i)
                {
                    auto replacement = i == 0 ? p : PluginHosting::pluginFromState (edit, p->state);
                    const int index = t->pluginList.indexOf (old[i].get());

                    if (replacement == nullptr || index < 0)
                        continue;

                    if (old[i].get() != me && old[i]->windowState != nullptr)
                        old[i]->windowState->closeWindowExplicitly();

                    t->pluginList.insertPlugin (replacement, index, nullptr);
                }

                // This window shows the first replacement; the replaced ones go after (this one last, as it closes the window).
                if (sp != nullptr && sp->onOpen)
                    sp->onOpen (*p);
                else
                    p->showWindowExplicitly();

                juce::MessageManager::callAsync ([old]
                {
                    for (auto& o : old)
                        o->deleteFromParent();
                });

                old.clear();   // (a second pick from a still-open browser replaces nothing more)
            });
        }

        // Removed after this call returns (removing this window's plugin closes the window): the window
        // moves to the plugin that's left nearest, if any.
        void removePlugins (juce::Array<te::Plugin*> plugins, juce::String undoName)
        {
            if (plugins.isEmpty())
                return;

            juce::Array<te::Plugin::Ptr> doomed;

            for (auto* p : plugins)
                doomed.add (p);

            te::Plugin::Ptr next;

            if (plugins.contains (&current))
            {
                auto inserts = PluginHosting::getInserts (track);
                const int at = inserts.indexOf (&current);

                for (int d = 1; d < inserts.size() && next == nullptr; ++d)
                    for (int i : { at + d, at - d })
                        if (next == nullptr && juce::isPositiveAndBelow (i, inserts.size()) && ! plugins.contains (inserts[i]))
                            next = inserts[i];
            }

            if (next != nullptr && onOpen)
                onOpen (*next);

            if (undoName.isEmpty())
                undoName = doomed.size() > 1 ? "Remove Plugins" : "Remove " + PluginHosting::getDisplayName (*doomed[0]);

            auto& edit = track.edit;
            juce::MessageManager::callAsync ([doomed, undoName, e = te::Edit::WeakRef (&edit), editPtr = &edit]
            {
                if (e == nullptr)
                    return;

                editPtr->getUndoManager().beginNewTransaction (undoName);

                for (auto& p : doomed)
                    PluginHosting::remove (*p);
            });
        }

        void clearChain()
        {
            auto inserts = PluginHosting::getInserts (track);

            if (inserts.isEmpty())
                return;

            juce::Component::SafePointer<ChainList> sp (this);
            juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Clear Chain",
                                                "Remove all " + juce::String (inserts.size()) + " plugins from \"" + track.getName() + "\"? (Undo brings them back.)",
                                                "Clear", "Cancel", nullptr,
                                                juce::ModalCallbackFunction::create ([sp] (int ok)
            {
                if (ok == 1 && sp != nullptr)
                    sp->removePlugins (PluginHosting::getInserts (sp->track), "Clear Chain");
            }));
        }

        void setAllEnabled (const juce::Array<te::Plugin*>& plugins, bool enabled)
        {
            track.edit.getUndoManager().beginNewTransaction (enabled ? "Enable Plugins" : "Bypass Plugins");

            for (auto* p : plugins)
                p->setEnabled (enabled);
        }

        void renamePicked()
        {
            auto picked = pickedPlugins();

            if (picked.isEmpty())
                return;

            te::Plugin::Ptr p (picked[0]);
            auto* w = new juce::AlertWindow ("Rename FX Instance", "A name for this " + p->getName() + " (empty: its own name):", juce::MessageBoxIconType::NoIcon);
            w->addTextEditor ("name", p->state[PluginHosting::customNameProperty].toString());
            w->addButton ("Rename", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            juce::Component::SafePointer<ChainList> sp (this);

            w->enterModalState (true, juce::ModalCallbackFunction::create ([w, p, sp] (int ok)
            {
                if (ok != 1)
                    return;

                auto name = w->getTextEditorContents ("name").trim();
                p->edit.getUndoManager().beginNewTransaction ("Rename " + p->getName());

                if (name.isEmpty())
                    p->state.removeProperty (PluginHosting::customNameProperty, &p->edit.getUndoManager());
                else
                    p->state.setProperty (PluginHosting::customNameProperty, name, &p->edit.getUndoManager());

                if (sp != nullptr)
                    sp->repaint();
            }), true);

            focusAlertTextField (*w, "name");
        }

        void copy (const juce::Array<te::Plugin*>& plugins)
        {
            auto& clipboard = pluginClipboard();
            clipboard.clearQuick();

            for (auto* p : plugins)
            {
                p->flushPluginStateToValueTree();
                clipboard.add (p->state.createCopy());
            }
        }

        void insertStates (const juce::Array<juce::ValueTree>& states, const juce::String& undoName)
        {
            if (states.isEmpty())
                return;

            track.edit.getUndoManager().beginNewTransaction (undoName);
            int index = insertIndexAfterPicked();
            te::Plugin::Ptr last;
            selected.clearQuick();

            for (auto& s : states)
                if (auto p = PluginHosting::pluginFromState (track.edit, s))
                {
                    if (index < 0)
                    {
                        track.pluginList.insertPlugin (p, insertIndexForPlugin (track, *p), nullptr);
                        index = track.pluginList.indexOf (p.get()) + 1;
                    }
                    else
                    {
                        track.pluginList.insertPlugin (p, index++, nullptr);
                    }

                    selected.add (p->itemID);
                    last = p;
                }

            repaint();

            if (last != nullptr && onOpen)
                onOpen (*last);
        }

        void writeChain (const juce::Array<te::Plugin*>& plugins, const juce::File& file)
        {
            juce::ValueTree chain ("TONEMATIC_FX_CHAIN");

            for (auto* p : plugins)
            {
                p->flushPluginStateToValueTree();
                chain.appendChild (p->state.createCopy(), nullptr);
            }

            file.getParentDirectory().createDirectory();

            if (auto xml = chain.createXml())
                xml->writeTo (file);
        }

        void saveChain (juce::Array<te::Plugin*> plugins, const juce::String& suggestedName)
        {
            if (plugins.isEmpty())
                return;

            auto folder = PluginHosting::getChainsFolder (track.edit.engine);
            folder.createDirectory();
            juce::Array<te::Plugin::Ptr> keep;

            for (auto* p : plugins)
                keep.add (p);

            juce::Component::SafePointer<ChainList> sp (this);
            chooser = std::make_shared<juce::FileChooser> ("Save FX Chain", folder.getChildFile (juce::File::createLegalFileName (suggestedName) + ".tonechain"), "*.tonechain");
            chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                                  [sp, keep] (const juce::FileChooser& fc)
            {
                auto f = fc.getResult();

                if (sp == nullptr || f == juce::File())
                    return;

                juce::Array<te::Plugin*> plugins;

                for (auto& p : keep)
                    plugins.add (p.get());

                sp->writeChain (plugins, f.withFileExtension ("tonechain"));
            });
        }

        void browseForChain()
        {
            juce::Component::SafePointer<ChainList> sp (this);
            chooser = std::make_shared<juce::FileChooser> ("Add FX Chain", PluginHosting::getChainsFolder (track.edit.engine), "*.tonechain");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [sp] (const juce::FileChooser& fc)
            {
                if (sp != nullptr && fc.getResult().existsAsFile())
                    sp->loadChain (fc.getResult());
            });
        }

        void loadChain (const juce::File& f)
        {
            insertStates (PluginHosting::readChain (f), "Add FX Chain");
        }

        void timerCallback() override
        {
            juce::String signature;
            auto inserts = PluginHosting::getInserts (track);

            for (auto* p : inserts)
                signature << p->itemID.toString() << (p->isEnabled() ? "+" : "-") << p->state[PluginHosting::customNameProperty].toString() << "|";

            if (auto* a = PluginHosting::getAuditioned (track))
                signature << "A" << a->itemID.toString();

            replaceButton.setEnabled (! selected.isEmpty());
            removeButton.setEnabled (! selected.isEmpty());
            clearButton.setEnabled (! inserts.isEmpty());

            if (signature != lastSignature)
            {
                const bool countChanged = lastSignature.isNotEmpty() && inserts.size() != lastCount;
                lastSignature = signature;
                lastCount = inserts.size();

                // (Picked plugins that are gone are dropped.)
                for (int i = selected.size(); --i >= 0;)
                    if (indexOf (selected[i]) < 0)
                        selected.remove (i);

                updateScroll();
                repaint();

                if (countChanged && onHeightChanged)
                    onHeightChanged();
            }
        }
    };

    // A plugin's key input from another track ("" for none) -- one undo step.
    void setSidechain (te::Plugin& plugin, const juce::String& sourceName)
    {
        plugin.edit.getUndoManager().beginNewTransaction ("Sidechain Input");
        plugin.setSidechainSourceByName (sourceName);

        // Tracktion's compressor only listens to its key input when told to.
        if (auto* comp = dynamic_cast<te::CompressorPlugin*> (&plugin))
            comp->useSidechainTrigger = sourceName.isNotEmpty();

        plugin.edit.restartPlayback();
    }

    // The plugin window's A/B compare (Logic's Compare, PT's and Studio One's
    // A/B): two settings per plugin, kept while the session's open.
    struct CompareSlots { juce::ValueTree a, b; bool onB = false; };

    CompareSlots& compareSlotsFor (te::Plugin& plugin)
    {
        static std::map<juce::String, CompareSlots> slots;
        return slots[plugin.itemID.toString() + "@" + juce::String::toHexString ((juce::pointer_sized_int) &plugin.edit)];
    }

    class PresetBarContent : public juce::Component,
                             private juce::ComponentListener,
                             private juce::Timer
    {
    public:
        static constexpr int barHeight = 28;

        std::function<void()> onPanelSwitched;   // the window rebuilds its editor

        PresetBarContent (te::Plugin& p, te::Plugin::EditorComponent& e) : plugin (p), editor (e)
        {
            addAndMakeVisible (presetButton);

            // A plugin with its own GUI can be shown in ToneMatic's panel instead.
            if (dynamic_cast<te::ExternalPlugin*> (&plugin) != nullptr)
            {
                addAndMakeVisible (panelButton);
                panelButton.setClickingTogglesState (true);
                panelButton.setToggleState (usesTonematicPanel (plugin), juce::dontSendNotification);
                panelButton.setColour (juce::TextButton::buttonOnColourId, PT::toolSelected);
                panelButton.setTooltip ("Show this plugin as ToneMatic knobs instead of its own window (click again for its own)");
                panelButton.onClick = [this]
                {
                    plugin.state.setProperty (tonematicPanelProp, panelButton.getToggleState(), nullptr);

                    if (onPanelSwitched)
                        juce::MessageManager::callAsync ([cb = onPanelSwitched] { cb(); });
                };
            }

            addAndMakeVisible (presetName);
            addAndMakeVisible (editor);
            presetButton.onClick = [this] { showMenu(); };

            // Previous / next preset (the saved ones, then the plugin's own).
            for (auto* b : { &prevButton, &nextButton })
                addAndMakeVisible (b);

            prevButton.setTooltip ("Previous preset");
            nextButton.setTooltip ("Next preset");
            prevButton.onClick = [this] { stepPreset (-1); };
            nextButton.onClick = [this] { stepPreset (1); };

            // A/B compare, and copying one setting to the other.
            for (auto* b : { &compareA, &compareB, &compareCopy })
                addAndMakeVisible (b);

            for (auto* b : { &compareA, &compareB })
                b->setColour (juce::TextButton::buttonOnColourId, PT::toolSelected);

            compareA.setTooltip ("Compare: setting A");
            compareB.setTooltip ("Compare: setting B (starts as a copy of A -- change it, then flip between them)");
            compareCopy.setTooltip ("Copy the setting you're hearing to the other one");
            compareA.onClick = [this] { switchCompare (false); };
            compareB.onClick = [this] { switchCompare (true); };
            compareCopy.onClick = [this] { copyCompare(); };
            updateCompareButtons();

            // Sidechain (key input), when the plugin takes one.
            if (plugin.canSidechain())
            {
                addAndMakeVisible (sidechainButton);
                sidechainButton.setTooltip ("Sidechain input: another track drives this plugin (a compressor ducking under the kick, say)");
                sidechainButton.onClick = [this] { showSidechainMenu(); };
            }

            // Its latency, when it has any (delay compensation makes up for it).
            addAndMakeVisible (latencyLabel);
            latencyLabel.setColour (juce::Label::textColourId, PT::textDimmed);
            latencyLabel.setFont (juce::Font (juce::FontOptions (11.0f)));
            latencyLabel.setJustificationType (juce::Justification::centredRight);
            latencyLabel.setTooltip ("This plugin's processing delay -- ToneMatic plays everything else that much later to keep it in time");
            presetButton.setTooltip ("Save, load and browse presets for this plugin");

            // The AtiNAMatiC Player: TONE3000's library, straight into this player.
            if (AmpPlayer::isAmp (plugin))
            {
                addAndMakeVisible (tone3000Button);
                tone3000Button.setTooltip ("Browse TONE3000 and load amps, pedals and cab IRs into this player");
                tone3000Button.setColour (juce::TextButton::buttonColourId, PT::toolSelected);
                tone3000Button.onClick = [this] { AmpPlayer::openBrowser (plugin.edit, &plugin, nullptr); };
            }
            presetName.setColour (juce::Label::textColourId, PT::textSecondary);
            presetName.setFont (juce::Font (juce::FontOptions (12.0f)));

            // Bypass, for every plugin (lit while bypassed).
            addAndMakeVisible (bypassButton);
            bypassButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffd9822b));
            bypassButton.setTooltip ("Bypass this plugin (lit while bypassed)");
            bypassButton.onClick = [this]
            {
                plugin.edit.getUndoManager().beginNewTransaction (plugin.isEnabled() ? "Bypass " + PluginHosting::getDisplayName (plugin)
                                                                                     : "Enable " + PluginHosting::getDisplayName (plugin));
                plugin.setEnabled (! plugin.isEnabled());
                bypassButton.setToggleState (! plugin.isEnabled(), juce::dontSendNotification);
            };
            bypassButton.setToggleState (! plugin.isEnabled(), juce::dontSendNotification);

            // The track's chain down the side (an insert on a track only).
            if (auto* track = plugin.getOwnerTrack(); track != nullptr && PluginHosting::getInserts (*track).contains (&plugin))
            {
                chain = std::make_unique<ChainList> (*track, plugin);
                addChildComponent (*chain);
                chain->setVisible (settings().getBoolValue (chainShownKey, true));
                chain->onHeightChanged = [this] { fitToEditor(); };
                chain->onClose = [this]
                {
                    juce::MessageManager::callAsync ([me = te::Plugin::Ptr (&plugin)]
                    {
                        if (me->windowState != nullptr)
                            me->windowState->closeWindowExplicitly();
                    });
                };
                chain->onOpen = [this] (te::Plugin& other)
                {
                    // The other plugin takes this window's place.
                    if (other.windowState != nullptr)
                        other.windowState->lastWindowBounds = getTopLevelComponent()->getBounds();

                    juce::MessageManager::callAsync ([me = te::Plugin::Ptr (&plugin), next = te::Plugin::Ptr (&other)]
                    {
                        next->showWindowExplicitly();

                        if (me->windowState != nullptr)
                            me->windowState->closeWindowExplicitly();
                    });
                };

                addAndMakeVisible (chainButton);
                chainButton.setClickingTogglesState (true);
                chainButton.setToggleState (chain->isVisible(), juce::dontSendNotification);
                chainButton.setColour (juce::TextButton::buttonOnColourId, PT::toolSelected);
                chainButton.setTooltip ("Show the track's insert chain beside the plugin: tick to switch on/off, drag to reorder, A to audition one alone");
                chainButton.onClick = [this]
                {
                    chain->setVisible (chainButton.getToggleState());
                    settings().setValue (chainShownKey, chainButton.getToggleState());
                    fitToEditor();
                };
            }

            editor.addComponentListener (this);
            fitToEditor();
            startTimerHz (5);
        }

        ~PresetBarContent() override   { editor.removeComponentListener (this); }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (PT::panelBg);
            g.setColour (PT::headerBg);
            g.fillRect (getLocalBounds().removeFromTop (barHeight));
        }

        void resized() override
        {
            auto r = getLocalBounds();
            auto bar = r.removeFromTop (barHeight).reduced (4, 3);
            presetButton.setBounds (bar.removeFromLeft (90));
            bar.removeFromLeft (2);
            prevButton.setBounds (bar.removeFromLeft (22));
            nextButton.setBounds (bar.removeFromLeft (22));
            bar.removeFromLeft (8);

            if (tone3000Button.isVisible())
            {
                tone3000Button.setBounds (bar.removeFromLeft (90));
                bar.removeFromLeft (8);
            }
            if (chainButton.isVisible())
            {
                chainButton.setBounds (bar.removeFromLeft (64));
                bar.removeFromLeft (8);
            }

            bypassButton.setBounds (bar.removeFromRight (72));
            bar.removeFromRight (8);
            compareCopy.setBounds (bar.removeFromRight (54));
            compareB.setBounds (bar.removeFromRight (26));
            compareA.setBounds (bar.removeFromRight (26));
            bar.removeFromRight (8);

            // The rest as room allows: the sidechain, the panel switch, the latency.
            auto place = [&bar] (juce::Component& c, int w)
            {
                const bool fits = bar.getWidth() >= w + 90;   // (the preset name keeps some room)
                c.setVisible (fits);

                if (fits)
                {
                    c.setBounds (bar.removeFromRight (w));
                    bar.removeFromRight (6);
                }
            };

            if (plugin.canSidechain())
                place (sidechainButton, 120);

            if (dynamic_cast<te::ExternalPlugin*> (&plugin) != nullptr)
                place (panelButton, 120);

            place (latencyLabel, 86);
            presetName.setBounds (bar);

            if (chainShown())
                chain->setBounds (r.removeFromLeft (ChainList::width));

            if (! fitting)
            {
                if (editor.allowWindowResizing())
                    editor.setBounds (r);
                else
                    editor.setTopLeftPosition (r.getPosition());
            }
        }

    private:
        te::Plugin& plugin;
        te::Plugin::EditorComponent& editor;
        juce::TextButton presetButton { "Presets" }, tone3000Button { "TONE3000" }, panelButton { "ToneMatic Panel" };
        juce::TextButton bypassButton { "Bypass" }, chainButton { "Chain" };
        juce::TextButton prevButton { "<" }, nextButton { ">" };
        juce::TextButton compareA { "A" }, compareB { "B" }, compareCopy { "Copy" };
        juce::TextButton sidechainButton { "SC: None" };
        juce::Label latencyLabel;
        std::unique_ptr<ChainList> chain;
        juce::Label presetName;
        std::shared_ptr<juce::FileChooser> chooser;
        bool fitting = false;
        static constexpr const char* chainShownKey = "pluginWindowChainShown";

        juce::PropertiesFile& settings()   { return plugin.edit.engine.getPropertyStorage().getPropertiesFile(); }
        bool chainShown() const            { return chain != nullptr && chain->isVisible(); }

        void fitToEditor()
        {
            fitting = true;
            const int side = chainShown() ? ChainList::width : 0;
            editor.setTopLeftPosition (side, barHeight);
            setSize (juce::jmax (chainShown() ? 480 : 420, editor.getWidth() + side),
                     juce::jmax (editor.getHeight(), chainShown() ? juce::jmin (chain->getPreferredHeight(), juce::jmax (editor.getHeight(), 420)) : 0) + barHeight);
            resized();
            fitting = false;
        }

        void timerCallback() override
        {
            if (bypassButton.getToggleState() == plugin.isEnabled())
                bypassButton.setToggleState (! plugin.isEnabled(), juce::dontSendNotification);

            if (plugin.canSidechain())
            {
                auto source = plugin.getSidechainSourceID().isValid() ? plugin.getSidechainSourceName() : juce::String ("None");

                if (sidechainButton.getButtonText() != "SC: " + source)
                    sidechainButton.setButtonText ("SC: " + source);
            }

            const double rate = plugin.edit.engine.getDeviceManager().getSampleRate();
            const double latency = plugin.getLatencySeconds();
            const auto text = latency > 0.0 ? juce::String (latency * 1000.0, latency < 0.01 ? 2 : 1) + " ms ("
                                                  + juce::String (juce::roundToInt (latency * (rate > 0.0 ? rate : 48000.0))) + " smp)"
                                            : juce::String();

            if (latencyLabel.getText() != text)
                latencyLabel.setText (text, juce::dontSendNotification);
        }

    public:
        // The presets the arrows step through: the saved ones, then the plugin's own programs.
        int numSteppablePresets()
        {
            auto* ext = dynamic_cast<te::ExternalPlugin*> (&plugin);
            return PluginPresets::getPresets (plugin).size() + (ext != nullptr && ext->getNumPrograms() > 1 ? juce::jmin (500, ext->getNumPrograms()) : 0);
        }

        void stepPreset (int delta)
        {
            auto saved = PluginPresets::getPresets (plugin);
            auto* ext = dynamic_cast<te::ExternalPlugin*> (&plugin);
            const int total = numSteppablePresets();

            if (total == 0)
                return;

            // Where we are: the shown preset's name, else nowhere (then the first / last).
            int current = -1;

            for (int i = 0; i < saved.size(); ++i)
                if (saved[i].getFileNameWithoutExtension() == presetName.getText())
                    current = i;

            if (current < 0 && ext != nullptr && ext->getNumPrograms() > 1 && presetName.getText() == ext->getProgramName (ext->getCurrentProgram()))
                current = saved.size() + ext->getCurrentProgram();

            const int next = current < 0 ? (delta > 0 ? 0 : total - 1) : (current + delta + total) % total;

            if (next < saved.size())
                loadFile (saved[next]);
            else if (ext != nullptr)
            {
                ext->setCurrentProgram (next - saved.size(), true);
                presetName.setText (ext->getProgramName (next - saved.size()), juce::dontSendNotification);
            }
        }

        void switchCompare (bool toB)
        {
            auto& slots = compareSlotsFor (plugin);

            if (toB != slots.onB)
            {
                // What's on now goes into its slot; the other comes back (B starts as A).
                auto now = PluginPresets::captureState (plugin);
                (slots.onB ? slots.b : slots.a) = now;
                auto& other = toB ? slots.b : slots.a;

                if (! other.isValid())
                    other = now.createCopy();
                else
                {
                    plugin.edit.getUndoManager().beginNewTransaction (toB ? "Compare B" : "Compare A");
                    PluginPresets::applyState (plugin, other);
                }

                slots.onB = toB;
            }

            updateCompareButtons();
        }

        void copyCompare()
        {
            auto& slots = compareSlotsFor (plugin);
            (slots.onB ? slots.a : slots.b) = PluginPresets::captureState (plugin);
            updateCompareButtons();
        }

        void showSidechainMenu()
        {
            auto sources = plugin.getSidechainSourceNames (true);
            juce::PopupMenu menu;
            menu.addSectionHeader ("Sidechain input");

            for (int i = 0; i < sources.size(); ++i)
                menu.addItem (i + 1, i == 0 ? juce::String ("None") : sources[i], true,
                              i == 0 ? ! plugin.getSidechainSourceID().isValid()
                                     : sources[i].fromFirstOccurrenceOf (". ", false, false) == plugin.getSidechainSourceName());

            juce::Component::SafePointer<PresetBarContent> sp (this);
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (sidechainButton), [sp, sources] (int r)
            {
                if (sp != nullptr && r > 0)
                    setSidechain (sp->plugin, r == 1 ? juce::String() : sources[r - 1]);
            });
        }

        juce::String getPresetName() const        { return presetName.getText(); }
        juce::String getLatencyText() const       { return latencyLabel.getText(); }
        juce::String getSidechainText() const     { return sidechainButton.getButtonText(); }
        void refreshNow()                         { timerCallback(); }

    private:
        void updateCompareButtons()
        {
            const bool onB = compareSlotsFor (plugin).onB;
            compareA.setToggleState (! onB, juce::dontSendNotification);
            compareB.setToggleState (onB, juce::dontSendNotification);
            compareCopy.setButtonText (onB ? "B > A" : "A > B");
        }

        void componentMovedOrResized (juce::Component&, bool, bool wasResized) override
        {
            if (wasResized && ! fitting)
                fitToEditor();
        }

        void loaded (const juce::Result& r, const juce::String& name)
        {
            if (r.failed())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Preset", r.getErrorMessage());
            else
                presetName.setText (name, juce::dontSendNotification);
        }

        void saveAs()
        {
            auto* w = new juce::AlertWindow ("Save Preset", "Name for this " + plugin.getName() + " preset:",
                                             juce::MessageBoxIconType::NoIcon);
            w->addTextEditor ("name", presetName.getText().isNotEmpty() ? presetName.getText() : juce::String ("My Preset"));
            w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

            juce::Component::SafePointer<PresetBarContent> sp (this);

            w->enterModalState (true, juce::ModalCallbackFunction::create ([w, sp] (int ok)
            {
                auto name = w->getTextEditorContents ("name").trim();

                if (ok != 1 || sp == nullptr || name.isEmpty())
                    return;

                auto result = PluginPresets::save (sp->plugin, name);

                if (result.failed())
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Preset", result.getErrorMessage());
                else
                    sp->presetName.setText (name, juce::dontSendNotification);
            }), true);

            focusAlertTextField (*w, "name");
        }

        void loadFile (const juce::File& f)
        {
            plugin.edit.getUndoManager().beginNewTransaction ("Load Preset");
            loaded (PluginPresets::load (plugin, f), f.getFileNameWithoutExtension());
        }

        void showMenu()
        {
            enum { saveId = 1, openId, folderId, userBase = 100, factoryBase = 1000 };
            auto presets = PluginPresets::getPresets (plugin);

            juce::PopupMenu menu;
            menu.addItem (saveId, "Save Preset...");
            menu.addSeparator();

            for (int i = 0; i < presets.size(); ++i)
                menu.addItem (userBase + i, presets[i].getFileNameWithoutExtension());

            if (presets.isEmpty())
                menu.addItem (-1, "(no saved presets yet)", false);

            auto* ext = dynamic_cast<te::ExternalPlugin*> (&plugin);

            if (ext != nullptr && ext->getNumPrograms() > 1)
            {
                juce::PopupMenu factory;

                for (int i = 0; i < juce::jmin (500, ext->getNumPrograms()); ++i)
                    factory.addItem (factoryBase + i, ext->getProgramName (i), true, i == ext->getCurrentProgram());

                menu.addSeparator();
                menu.addSubMenu ("Factory Presets", factory);
            }

            menu.addSeparator();
            menu.addItem (openId, "Open Preset File...");
            menu.addItem (folderId, "Show Presets Folder");

            juce::Component::SafePointer<PresetBarContent> sp (this);

            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&presetButton), [sp, presets, ext] (int r)
            {
                if (sp == nullptr || r == 0)
                    return;

                if (r == saveId)
                {
                    sp->saveAs();
                }
                else if (r >= userBase && r < userBase + presets.size())
                {
                    sp->loadFile (presets[r - userBase]);
                }
                else if (r >= factoryBase && ext != nullptr)
                {
                    ext->setCurrentProgram (r - factoryBase, true);
                    sp->presetName.setText (ext->getProgramName (r - factoryBase), juce::dontSendNotification);
                }
                else if (r == openId)
                {
                    sp->chooser = std::make_shared<juce::FileChooser> ("Open Preset", PluginPresets::getFolder (sp->plugin),
                                                                       "*" + PluginPresets::extension);
                    sp->chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                              [sp] (const juce::FileChooser& fc)
                    {
                        if (sp != nullptr && fc.getResult().existsAsFile())
                            sp->loadFile (fc.getResult());
                    });
                }
                else if (r == folderId)
                {
                    auto folder = PluginPresets::getFolder (sp->plugin);
                    folder.createDirectory();
                    folder.startAsProcess();
                }
            });
        }
    };

   #if JUCE_WINDOWS && JUCE_MSVC
    // Closing a plugin's window runs the plugin's own teardown code, which can
    // crash (Acustica's N4 did). Deleting the editor through a structured-
    // exception guard keeps ToneMatic alive: a crash leaves the half-deleted
    // editor alone (leaked) and the plugin is switched off.
    static void deleteEditor (void* e)   { delete static_cast<te::Plugin::EditorComponent*> (e); }

    static bool runGuarded (void (*fn) (void*), void* context)
    {
        __try
        {
            fn (context);
            return true;
        }
        __except (1 /* EXCEPTION_EXECUTE_HANDLER */)
        {
            return false;
        }
    }
   #endif

    static void destroyEditorSafely (std::unique_ptr<te::Plugin::EditorComponent> editor, te::Plugin& plugin)
    {
        if (editor == nullptr)
            return;

       #if JUCE_WINDOWS && JUCE_MSVC
        // Nothing may point at it if its teardown fails half way.
        if (editor->hasKeyboardFocus (true))
            juce::Component::unfocusAllComponents();

        editor->setVisible (false);

        if (auto* parent = editor->getParentComponent())
            parent->removeChildComponent (editor.get());

        if (! runGuarded (deleteEditor, editor.release()))
        {
            plugin.hasCrashed = true;
            juce::MessageManager::callAsync ([p = te::Plugin::Ptr (&plugin), edit = te::Edit::WeakRef (&plugin.edit)]
            {
                if (edit != nullptr)   // not if the session has closed meanwhile
                    if (auto& handler = te::Plugin::crashHandler())
                        handler (*p);
            });
        }
       #else
        juce::ignoreUnused (plugin);
        editor.reset();
       #endif
    }

    class PluginWindow : public juce::DocumentWindow,
                         private juce::Timer
    {
    public:
        explicit PluginWindow (te::Plugin& p)
            : DocumentWindow (windowTitle (p), PT::panelBg, DocumentWindow::closeButton),
              plugin (p)
        {
            setUsingNativeTitleBar (true);
            getConstrainer()->setMinimumOnscreenAmounts (0x10000, 50, 30, 50);
            recreateEditor();

            if (plugin.windowState->lastWindowBounds)
                setBoundsConstrained (plugin.windowState->lastWindowBounds->withSize (getWidth(), getHeight()));
            else
                setBoundsConstrained (getLocalBounds() + plugin.windowState->choosePositionForPluginWindow());

            updateStoredBounds = true;
            startTimerHz (4);
        }

        ~PluginWindow() override
        {
            updateStoredBounds = false;
            plugin.edit.flushPluginStateIfNeeded (plugin);
            setEditor (nullptr);
        }

        bool hasEditor() const noexcept  { return editor != nullptr; }

        void recreateEditor()
        {
            setEditor (nullptr);

            // Its own editor, the Hardware Insert's panel, or (no editor of its
            // own, or the ToneMatic panel chosen instead) ToneMatic's controls.
            setEditor (PluginHosting::createEditorFor (plugin));
        }

        void recreateEditorAsync()
        {
            setEditor (nullptr);

            juce::Timer::callAfterDelay (50, [sp = juce::Component::SafePointer<PluginWindow> (this)]
            {
                if (sp != nullptr)
                    sp->recreateEditor();
            });
        }

    private:
        te::Plugin& plugin;
        std::unique_ptr<te::Plugin::EditorComponent> editor;
        std::unique_ptr<PresetBarContent> content; // the preset bar + editor
        bool updateStoredBounds = false;

        static juce::String windowTitle (te::Plugin& p)
        {
            if (auto t = p.getOwnerTrack())
                return t->getName() + " - " + PluginHosting::getDisplayName (p);

            return PluginHosting::getDisplayName (p);
        }

        void setEditor (std::unique_ptr<te::Plugin::EditorComponent> newEditor)
        {
            setConstrainer (nullptr);
            clearContentComponent();
            content.reset();
            destroyEditorSafely (std::move (editor), plugin);
            editor = std::move (newEditor);

            if (editor != nullptr)
            {
                content = std::make_unique<PresetBarContent> (plugin, *editor);
                content->onPanelSwitched = [sp = juce::Component::SafePointer<PluginWindow> (this)]
                {
                    if (sp != nullptr)
                        sp->recreateEditorAsync();
                };
                setContentNonOwned (content.get(), true);
                setResizable (editor->allowWindowResizing(), false);
            }
        }

        void timerCallback() override
        {
            PluginHosting::useGdiForEmbeddedPluginWindows();
            auto shouldFloat = juce::Process::isForegroundProcess();

            if (shouldFloat != isAlwaysOnTop())
                setAlwaysOnTop (shouldFloat);
        }


        void moved() override
        {
            if (updateStoredBounds)
            {
                plugin.windowState->lastWindowBounds = getBounds();
                plugin.edit.pluginChanged (plugin);
            }
        }

        // Closing goes through the engine's window state so it knows the
        // window is gone (it owns this object and destroys it here).
        void closeButtonPressed() override  { plugin.windowState->closeWindowExplicitly(); }

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginWindow)
    };

    //==============================================================================
    // Tracktion's built-in effects worth offering as inserts. (The engine
    // has more -- patch bays, aux sends, MIDI utilities -- but those aren't
    // insert effects in the PT sense.)
    struct BuiltInEffect { const char* name; const char* xmlType; };

    const BuiltInEffect builtInEffects[] =
    {
        { "ToneMatic 4-Band EQ", te::EqualiserPlugin::xmlTypeName },
        { "ToneMatic Compressor/Limiter", te::CompressorPlugin::xmlTypeName },
        { "ToneMatic Reverb", te::ReverbPlugin::xmlTypeName },
        { "ToneMatic Delay", te::DelayPlugin::xmlTypeName },
        { "ToneMatic Chorus", te::ChorusPlugin::xmlTypeName },
        { "ToneMatic Phaser", te::PhaserPlugin::xmlTypeName },
        { "ToneMatic Pitch Shifter", te::PitchShiftPlugin::xmlTypeName },
        { PitchCorrectPlugin::getPluginName(),   PitchCorrectPlugin::xmlTypeName },
        { HarmonyPlugin::getPluginName(),        HarmonyPlugin::xmlTypeName },
        { DoublerPlugin::getPluginName(),        DoublerPlugin::xmlTypeName },
        { ArpeggiatorPlugin::getPluginName(),    ArpeggiatorPlugin::xmlTypeName },
        { RealTimePropsPlugin::getPluginName(),  RealTimePropsPlugin::xmlTypeName },
        { ChordTools::TriggerPlugin::getPluginName(), ChordTools::TriggerPlugin::xmlTypeName },
        { Microtuning::Plugin::getPluginName(),  Microtuning::Plugin::xmlTypeName },
        { "ToneMatic Low/High-Pass Filter", te::LowPassPlugin::xmlTypeName },
        { "AtiNAMatiC Player (NAM / AIDA-X amps)", AmpPlayer::getTypeName() },   // ("": none in this build)
        { MasteringPlugin::getPluginName(),      MasteringPlugin::xmlTypeName },
        { RepairPlugin::getPluginName(),         RepairPlugin::xmlTypeName },
        { ConvolutionPlugin::getPluginName(),    ConvolutionPlugin::xmlTypeName },
        { TunerPlugin::getPluginName(),          TunerPlugin::xmlTypeName },
        { SpatialPanner::getPluginName(),        SpatialPanner::xmlTypeName },
        { AnalyzerPlugin::getPluginName(),       AnalyzerPlugin::xmlTypeName },
        { "ToneMatic Script FX (write your own, in Lua)", ScriptFXPlugin::xmlTypeName },
        { "ToneMatic Hardware Insert (outboard gear, reamping)", te::InsertPlugin::xmlTypeName },
    };

    // Instruments (play a track's MIDI clips / MIDI input).
    const BuiltInEffect builtInInstruments[] =
    {
        { InstrumentPlayer::getPluginName(),     InstrumentPlayer::xmlTypeName },
        { "ToneMatic 4OSC (synth)", te::FourOscPlugin::xmlTypeName },
        { SamplerPlayer::getPluginName(),        SamplerPlayer::xmlTypeName },
    };
    constexpr int builtInInstrumentIdBase = 2000;

    // Sends / bus returns (PT's sends + aux inputs): 8 busses.
    constexpr int numBusses = 8;
    constexpr int sendIdBase = 3000;
    constexpr int trackSendPostIdBase = 4000; // + index into the menu's list of destination tracks
    constexpr int trackSendPreIdBase = 5000;
    constexpr int returnIdBase = 3100;

    // Kept well below KnownPluginList::addToMenu's own ID range.
    constexpr int builtInMenuIdBase = 1000;
    constexpr int scanMenuId = 999;
    constexpr int parallelRackId = 998;
    constexpr int browseMenuId = 997;
    constexpr int channelStripMenuId = 996;
    constexpr int airwindowsIdBase = 20000; // + index into the menu's own list of names
    constexpr int bundledIdBase = 30000;    // + index into the menu's own list of bundled plugins

    // "Compressor MidSide" -> "Compressor", "Crossover Stereo x8" -> "Crossover",
    // "A/B Tester x2 Mono" -> "A/B Tester": the name without its channel/size
    // variant words.
    juce::String getPluginFamily (const juce::String& name)
    {
        auto words = juce::StringArray::fromTokens (name, " ", {});

        auto isVariant = [] (const juce::String& w)
        {
            return w == "Mono" || w == "Stereo" || w == "LeftRight" || w == "MidSide"
                || (w.length() > 1 && w[0] == 'x' && w.substring (1).containsOnly ("0123456789"));
        };

        while (words.size() > 1 && isVariant (words[words.size() - 1]))
            words.remove (words.size() - 1);

        return words.joinIntoString (" ");
    }

    enum class Placement { preFader, postFader, first };

    void insertPlugin (te::Track& track, const juce::String& xmlType, const juce::PluginDescription& desc,
                       Placement placement = Placement::preFader, int busNumber = -1)
    {
        auto& edit = track.edit;
        auto plugin = edit.getPluginCache().createNewPlugin (xmlType, desc);

        if (plugin != nullptr && busNumber >= 0)
        {
            if (auto* send = dynamic_cast<te::AuxSendPlugin*> (plugin.get()))
                send->busNumber = busNumber;
            else if (auto* ret = dynamic_cast<te::AuxReturnPlugin*> (plugin.get()))
                ret->busNumber = busNumber;
        }

        if (plugin == nullptr)
            return;

        if (auto ext = dynamic_cast<te::ExternalPlugin*> (plugin.get()))
        {
            if (ext->getAudioPluginInstance() == nullptr)
            {
                edit.engine.getUIBehaviour().showWarningAlert ("Couldn't load plugin",
                                                               desc.name + ": " + ext->getLoadError());
                return;
            }
        }

        // Pre-fader inserts go just before the volume plugin (after any
        // existing inserts); sends go after it (post-fader, PT's default);
        // a bus return goes first, so effects inserted after it process
        // the bus.
        auto volumeIndex = track.pluginList.indexOf (TrackStacks::getVolumePlugin (track));
        auto index = placement == Placement::first     ? 0
                   : placement == Placement::postFader ? volumeIndex + 1
                                                       : volumeIndex;

        track.pluginList.insertPlugin (plugin, index, nullptr);
        plugin->showWindowExplicitly();
    }

    // The effect menus shared by track inserts and clip FX: Built-in,
    // Airwindows (every effect by category, plus Airwindows' own picks) and
    // every scanned VST3/AU plugin. Remembers what each menu id means.
    struct EffectMenu
    {
        juce::StringArray airwindowsNames;
        juce::Array<juce::PluginDescription> externalTypes;
        juce::Array<juce::PluginDescription> bundledTypes;

        void addTo (juce::PopupMenu& menu, bool withInstruments)
        {
            // The bundled plugins get their own submenus, out of the scanned list.
            for (int i = externalTypes.size(); --i >= 0;)
                if (PluginHosting::getBundledCollection (externalTypes.getReference (i)).isNotEmpty())
                {
                    bundledTypes.add (externalTypes.getReference (i));
                    externalTypes.remove (i);
                }

            std::sort (bundledTypes.begin(), bundledTypes.end(), [] (auto& a, auto& b) { return a.name.compareNatural (b.name) < 0; });

            juce::PopupMenu builtIns;
            for (int i = 0; i < (int) std::size (builtInEffects); ++i)
                if (*builtInEffects[i].xmlType != 0)
                    builtIns.addItem (builtInMenuIdBase + i, builtInEffects[i].name);

            menu.addSubMenu ("Built-in", builtIns);

            if (withInstruments)
            {
                juce::PopupMenu instruments;
                for (int i = 0; i < (int) std::size (builtInInstruments); ++i)
                    instruments.addItem (builtInInstrumentIdBase + i, builtInInstruments[i].name);

                menu.addSubMenu ("Built-in Instruments", instruments);
            }

            juce::PopupMenu aw, recommended;

            for (auto& name : AirwindowsPlugin::getCollection ("Recommended"))
            {
                recommended.addItem (airwindowsIdBase + airwindowsNames.size(), name);
                airwindowsNames.add (name);
            }

            aw.addSubMenu ("Recommended", recommended);
            aw.addSeparator();

            for (auto& [category, names] : AirwindowsPlugin::getEffectsByCategory())
            {
                juce::PopupMenu cat;

                for (auto& n : names)
                {
                    cat.addItem (airwindowsIdBase + airwindowsNames.size(), n, true, false);
                    airwindowsNames.add (n);
                }

                aw.addSubMenu (juce::String (category) + "  (" + juce::String ((int) names.size()) + ")", cat);
            }

            menu.addSubMenu ("Airwindows  (" + juce::String ((int) AirwindowsPlugin::getEffectsByCategory().size()) + " categories)", aw);

            juce::StringArray collections;

            for (auto& d : bundledTypes)
                collections.addIfNotAlreadyThere (PluginHosting::getBundledCollection (d));

            for (auto& collection : collections)
            {
                juce::Array<int> items;

                for (int i = 0; i < bundledTypes.size(); ++i)
                    if (PluginHosting::getBundledCollection (bundledTypes.getReference (i)) == collection
                         && (withInstruments || ! bundledTypes.getReference (i).isInstrument))
                        items.add (i);

                juce::PopupMenu sub;

                // A big collection (LSP has ~200) gets one submenu per plugin
                // family: "Compressor" > Mono / Stereo / LeftRight / MidSide.
                if (items.size() > 40)
                {
                    juce::StringArray families;
                    std::map<juce::String, juce::Array<int>> byFamily;

                    for (auto i : items)
                    {
                        auto family = getPluginFamily (bundledTypes.getReference (i).name);
                        families.addIfNotAlreadyThere (family);
                        byFamily[family].add (i);
                    }

                    for (auto& family : families)
                    {
                        auto& members = byFamily[family];

                        if (members.size() == 1)
                        {
                            sub.addItem (bundledIdBase + members[0], bundledTypes.getReference (members[0]).name);
                            continue;
                        }

                        juce::PopupMenu variants;

                        for (auto i : members)
                        {
                            auto variant = bundledTypes.getReference (i).name.substring (family.length()).trim();
                            variants.addItem (bundledIdBase + i, variant.isNotEmpty() ? variant : family);
                        }

                        sub.addSubMenu (family, variants);
                    }
                }
                else
                {
                    for (auto i : items)
                        sub.addItem (bundledIdBase + i, bundledTypes.getReference (i).name);
                }

                menu.addSubMenu (collection, sub);
            }
        }

        void addScannedTo (juce::PopupMenu& menu)
        {
            if (externalTypes.isEmpty())
            {
                menu.addItem (-1, "(No other VST3/AU plugins scanned yet)", false);
            }
            else
            {
                menu.addSeparator();
                juce::KnownPluginList::addToMenu (menu, externalTypes, juce::KnownPluginList::sortByManufacturer);
            }
        }

        // The plugin a menu result asks for (not inserted anywhere yet), or
        // nullptr if the result isn't an effect/instrument or won't load.
        te::Plugin::Ptr create (te::Edit& edit, int result) const
        {
            auto& cache = edit.getPluginCache();

            if (result >= airwindowsIdBase && result < airwindowsIdBase + airwindowsNames.size())
                return cache.createNewPlugin (AirwindowsPlugin::createState (airwindowsNames[result - airwindowsIdBase]));

            if (result >= builtInInstrumentIdBase && result < builtInInstrumentIdBase + (int) std::size (builtInInstruments))
                return cache.createNewPlugin (builtInInstruments[result - builtInInstrumentIdBase].xmlType, {});

            if (result >= builtInMenuIdBase && result < builtInMenuIdBase + (int) std::size (builtInEffects))
                return cache.createNewPlugin (builtInEffects[result - builtInMenuIdBase].xmlType, {});

            if (result >= bundledIdBase && result < bundledIdBase + bundledTypes.size())
            {
                auto& desc = bundledTypes.getReference (result - bundledIdBase);
                auto plugin = PluginHosting::createExternal (edit, desc);

                if (auto ext = dynamic_cast<te::ExternalPlugin*> (plugin.get()); ext != nullptr && ext->getAudioPluginInstance() == nullptr)
                {
                    edit.engine.getUIBehaviour().showWarningAlert ("Couldn't load plugin", desc.name + ": " + ext->getLoadError());
                    return {};
                }

                return plugin;
            }

            auto index = juce::KnownPluginList::getIndexChosenByMenu (externalTypes, result);

            if (! juce::isPositiveAndBelow (index, externalTypes.size()))
                return {};

            auto& desc = externalTypes.getReference (index);
            auto plugin = PluginHosting::createExternal (edit, desc);

            if (auto ext = dynamic_cast<te::ExternalPlugin*> (plugin.get()); ext != nullptr && ext->getAudioPluginInstance() == nullptr)
            {
                edit.engine.getUIBehaviour().showWarningAlert ("Couldn't load plugin", desc.name + ": " + ext->getLoadError());
                return {};
            }

            return plugin;
        }
    };
}

//==============================================================================
namespace
{
    // One shared set of category names, whichever way a plugin describes
    // itself (VST3 "Fx|Dynamics", an Airwindows group...), falling back on
    // its name ("x42-comp", "ZamGate") when it says nothing useful.
    juce::String normaliseCategory (const juce::String& raw, const juce::String& name, bool isInstrument)
    {
        if (isInstrument)
            return "Instruments";

        auto parts = juce::StringArray::fromTokens (raw, "|", {});
        parts.removeString ("Fx");
        parts.removeString ("Instrument");
        parts.removeEmptyStrings();
        auto c = parts.isEmpty() ? juce::String() : parts[0].trim();

        const std::pair<const char*, const char*> synonyms[] =
        {
            { "Dynamics", "Dynamics" }, { "Compressor", "Dynamics" }, { "Limiter", "Dynamics" }, { "Gate", "Dynamics" },
            { "Expander", "Dynamics" }, { "EQ", "EQ" }, { "Equaliser", "EQ" }, { "Equalizer", "EQ" }, { "Biquad", "Filter" },
            { "Filter", "Filter" }, { "Reverb", "Reverb" }, { "Ambience", "Reverb" }, { "Delay", "Delay" }, { "Echo", "Delay" },
            { "Distortion", "Saturation & Distortion" }, { "Saturation", "Saturation & Distortion" },
            { "Clipping", "Saturation & Distortion" }, { "Amp", "Amps" }, { "Tape", "Tape" },
            { "Modulation", "Modulation" }, { "Chorus", "Modulation" }, { "Flanger", "Modulation" }, { "Phaser", "Modulation" },
            { "Pitch", "Pitch" }, { "Spatial", "Stereo & Spatial" }, { "Stereo", "Stereo & Spatial" }, { "Surround", "Stereo & Spatial" },
            { "Ambisonic", "Stereo & Spatial" }, { "Analy", "Analysers & Meters" }, { "Meter", "Analysers & Meters" },
            { "Tools", "Utility" }, { "Utility", "Utility" }, { "Generator", "Utility" }, { "Restoration", "Utility" },
            { "Lo-Fi", "Lo-Fi" }, { "Noise", "Lo-Fi" }, { "Bass", "Tone" }, { "Brightness", "Tone" }, { "Tone", "Tone" },
            { "Subtlety", "Tone" }, { "Dither", "Utility" }, { "Mastering", "Mastering" },
        };

        for (auto& [word, category] : synonyms)
            if (c.containsIgnoreCase (word))
                return category;

        // Nothing usable from the plugin itself: guess from its name.
        const std::pair<const char*, const char*> nameHints[] =
        {
            { "comp", "Dynamics" }, { "limit", "Dynamics" }, { "gate", "Dynamics" }, { "dpl", "Dynamics" }, { "maxim", "Dynamics" },
            { "eq", "EQ" }, { "filter", "Filter" }, { "verb", "Reverb" }, { "delay", "Delay" }, { "echo", "Delay" },
            { "tube", "Saturation & Distortion" }, { "satur", "Saturation & Distortion" }, { "drive", "Saturation & Distortion" },
            { "tape", "Tape" }, { "chorus", "Modulation" }, { "flang", "Modulation" }, { "phas", "Modulation" },
            { "pitch", "Pitch" }, { "stereo", "Stereo & Spatial" }, { "analy", "Analysers & Meters" }, { "meter", "Analysers & Meters" },
            { "nam", "Amps" }, { "amp", "Amps" },
        };

        for (auto& [word, category] : nameHints)
            if (name.containsIgnoreCase (word))
                return category;

        return c.isNotEmpty() ? c : juce::String ("Other Effects");
    }

    const char* builtInCategory (const juce::String& xmlType)
    {
        if (xmlType == te::EqualiserPlugin::xmlTypeName)  return "EQ";
        if (xmlType == te::CompressorPlugin::xmlTypeName) return "Dynamics";
        if (xmlType == te::ReverbPlugin::xmlTypeName)     return "Reverb";
        if (xmlType == te::DelayPlugin::xmlTypeName)      return "Delay";
        if (xmlType == te::PitchShiftPlugin::xmlTypeName) return "Pitch";
        if (xmlType == te::LowPassPlugin::xmlTypeName)    return "Filter";
        if (xmlType == AmpPlayer::getTypeName() && xmlType.isNotEmpty()) return "Amps";
        if (xmlType == juce::String (MasteringPlugin::xmlTypeName))  return "Mastering";
        if (xmlType == juce::String (RepairPlugin::xmlTypeName))     return "Utility";
        if (xmlType == juce::String (ConvolutionPlugin::xmlTypeName)) return "Reverb";
        if (xmlType == juce::String (TunerPlugin::xmlTypeName))      return "Analysers & Meters";
        if (xmlType == juce::String (SpatialPanner::xmlTypeName))    return "Stereo";
        if (xmlType == juce::String (AnalyzerPlugin::xmlTypeName))   return "Analysers & Meters";
        if (xmlType == juce::String (PitchCorrectPlugin::xmlTypeName)
             || xmlType == juce::String (HarmonyPlugin::xmlTypeName)
             || xmlType == juce::String (DoublerPlugin::xmlTypeName)) return "Vocal";
        if (xmlType == juce::String (ArpeggiatorPlugin::xmlTypeName)) return "MIDI FX";
        if (xmlType == juce::String (RealTimePropsPlugin::xmlTypeName)) return "MIDI FX";
        if (xmlType == juce::String (ChordTools::TriggerPlugin::xmlTypeName)) return "MIDI FX";
        if (xmlType == juce::String (Microtuning::Plugin::xmlTypeName)) return "MIDI FX";
        if (xmlType == juce::String (te::InsertPlugin::xmlTypeName)) return "Utility";
        return "Modulation"; // chorus, phaser
    }
}

juce::String PluginHosting::getShortName (te::Plugin& plugin)
{
    auto name = getDisplayName (plugin);

    if (plugin.state[customNameProperty].toString().isEmpty() && name.startsWith ("ToneMatic ") && name.length() > 10)
        return name.substring (10);

    return name;
}

juce::String PluginHosting::getDisplayName (te::Plugin& plugin)
{
    if (auto custom = plugin.state[customNameProperty].toString(); custom.isNotEmpty())
        return custom;

    // (ToneMatic's own plugins already carry the name; Tracktion's built-ins get theirs from the lists,
    // without the description in brackets.)
    if (dynamic_cast<te::ExternalPlugin*> (&plugin) == nullptr)
    {
        const auto type = plugin.getPluginType();

        auto find = [&] (const auto& list) -> juce::String
        {
            for (auto& e : list)
                if (type == e.xmlType && juce::String (e.name).startsWith ("ToneMatic ")
                     && ! plugin.getName().startsWith ("ToneMatic"))
                    return juce::String (e.name).upToFirstOccurrenceOf (" (", false, false);

            return {};
        };

        if (auto name = find (builtInEffects); name.isNotEmpty())      return name;
        if (auto name = find (builtInInstruments); name.isNotEmpty())  return name;
    }

    return plugin.getName();
}

std::unique_ptr<te::Plugin::EditorComponent> PluginHosting::createEditorFor (te::Plugin& plugin)
{
    if (auto* insert = dynamic_cast<te::InsertPlugin*> (&plugin))
        return std::make_unique<HardwareInsertEditor> (*insert);

    if (dynamic_cast<DrumKit::Plugin*> (&plugin) != nullptr)
        return Drummer::createKitEditor (plugin);

    if (auto builtIn = BuiltInPanels::create (plugin))
        return builtIn;

    if (! usesTonematicPanel (plugin))
        if (auto e = plugin.createEditor())
        {
            // ToneMatic's own editors get hardware buttons, menus and sliders (unless they have a look of their own).
            if (dynamic_cast<te::ExternalPlugin*> (&plugin) == nullptr && ! AmpPlayer::isAmp (plugin)
                 && &e->getLookAndFeel() == &juce::LookAndFeel::getDefaultLookAndFeel())
                e->setLookAndFeel (&PanelLookAndFeel::get());

            return e;
        }

    if (auto handMade = PluginPanels::create (plugin))
        return handMade;

    return std::make_unique<GenericPluginEditor> (plugin);
}

juce::Array<PluginHosting::CatalogueEntry> PluginHosting::getCatalogue (te::Engine& engine, bool withInstruments)
{
    juce::Array<CatalogueEntry> entries;

    for (auto& e : builtInEffects)
        if (*e.xmlType != 0)
            entries.add ({ "builtin:" + juce::String (e.xmlType), e.name, "ToneMatic", builtInCategory (e.xmlType), "Built-in", "Built-in", {}, false });

    if (withInstruments)
        for (auto& e : builtInInstruments)
            entries.add ({ "builtin:" + juce::String (e.xmlType), e.name, "ToneMatic", "Instruments", "Built-in", "Built-in", {}, true });

    for (auto& [category, names] : AirwindowsPlugin::getEffectsByCategory())
        for (auto& n : names)
            entries.add ({ "aw:" + juce::String (n), n, "Airwindows", normaliseCategory (category, n, false), "Airwindows",
                           "Built-in", AirwindowsPlugin::getDescription (n), false });

    // Script FX: the Lua effects in the Effects folder (yours and the examples).
    for (auto& f : ScriptFXPlugin::getEffectFiles())
    {
        const auto code = f.loadFileAsString();
        const auto name = ScriptFXPlugin::readGlobal (code, "name");
        const auto category = ScriptFXPlugin::readGlobal (code, "category");
        entries.add ({ "sfx:" + f.getFileName(), name.isNotEmpty() ? name : f.getFileNameWithoutExtension(), "ToneMatic Script",
                       category.isNotEmpty() ? normaliseCategory (category, name, false) : juce::String ("Utility"), "Script FX", "Lua",
                       ScriptFXPlugin::readGlobal (code, "desc"), false });
    }

    for (auto& d : engine.getPluginManager().knownPluginList.getTypes())
    {
        if (d.isInstrument && ! withInstruments)
            continue;

        auto collection = getBundledCollection (d);
        entries.add ({ "ext:" + d.createIdentifierString(), d.name,
                       d.manufacturerName.isNotEmpty() ? d.manufacturerName : collection,
                       normaliseCategory (d.category, d.name, d.isInstrument),
                       collection.isNotEmpty() ? collection : "Your Plugins (" + d.pluginFormatName + ")",
                       d.pluginFormatName, {}, d.isInstrument });
    }

    return entries;
}

te::Plugin::Ptr PluginHosting::createFromCatalogue (te::Edit& edit, const juce::String& key)
{
    auto& cache = edit.getPluginCache();
    auto value = key.fromFirstOccurrenceOf (":", false, false);

    if (key.startsWith ("aw:"))
        return cache.createNewPlugin (AirwindowsPlugin::createState (value));

    if (key.startsWith ("builtin:"))
        return cache.createNewPlugin (value, {});

    // A Script FX from the Effects folder.
    if (key.startsWith ("sfx:"))
    {
        auto plugin = cache.createNewPlugin (ScriptFXPlugin::xmlTypeName, {});

        if (auto* sfx = dynamic_cast<ScriptFXPlugin*> (plugin.get()))
            sfx->loadFile (ScriptFXPlugin::getEffectsFolder().getChildFile (value));

        return plugin;
    }

    if (key.startsWith ("ext:"))
    {
        auto desc = edit.engine.getPluginManager().knownPluginList.getTypeForIdentifierString (value);

        if (desc == nullptr)
        {
            edit.engine.getUIBehaviour().showWarningAlert ("Couldn't load plugin",
                                                           "It's no longer in the plugin list -- try Plugin Manager.");
            return {};
        }

        auto plugin = PluginHosting::createExternal (edit, *desc);

        if (auto ext = dynamic_cast<te::ExternalPlugin*> (plugin.get()); ext != nullptr && ext->getAudioPluginInstance() == nullptr)
        {
            edit.engine.getUIBehaviour().showWarningAlert ("Couldn't load plugin", desc->name + ": " + ext->getLoadError());
            return {};
        }

        return plugin;
    }

    return {};
}

void PluginHosting::insertPreFader (te::Track& track, te::Plugin::Ptr plugin)
{
    if (plugin == nullptr)
        return;

    auto& list = track.pluginList;
    list.insertPlugin (plugin, insertIndexForPlugin (track, *plugin), nullptr);

    if (getAutoFloatNewWindows (track.edit.engine))
        plugin->showWindowExplicitly();
}

namespace
{
    constexpr const char* autoFloatKey = "autoFloatNewFxWindows";
}

bool PluginHosting::getAutoFloatNewWindows (te::Engine& engine)
{
    return engine.getPropertyStorage().getPropertiesFile().getBoolValue (autoFloatKey, true);
}

void PluginHosting::setAutoFloatNewWindows (te::Engine& engine, bool shouldFloat)
{
    engine.getPropertyStorage().getPropertiesFile().setValue (autoFloatKey, shouldFloat);
}

juce::File PluginHosting::getChainsFolder (te::Engine& engine)
{
    return engine.getPropertyStorage().getPropertiesFile().getFile().getSiblingFile ("FX Chains");
}

juce::File PluginHosting::getDefaultChainFile (te::Engine& engine)
{
    return getChainsFolder (engine).getChildFile ("Default for New Tracks.tonechain");
}

juce::Array<juce::ValueTree> PluginHosting::readChain (const juce::File& file)
{
    juce::Array<juce::ValueTree> states;

    if (auto xml = juce::XmlDocument::parse (file))
        for (auto child : juce::ValueTree::fromXml (*xml))
            states.add (child);

    return states;
}

te::Plugin::Ptr PluginHosting::pluginFromState (te::Edit& edit, const juce::ValueTree& state)
{
    auto copy = state.createCopy();
    te::EditItemID::remapIDs (copy, nullptr, edit);
    return edit.getPluginCache().createNewPlugin (copy);
}

void PluginHosting::applyDefaultChain (te::Track& track)
{
    // (Not for the self-tests: they make tracks of their own and expect them bare.)
    if (juce::SystemStats::getEnvironmentVariable ("TONEMATIC_NO_RECENT", {}).isNotEmpty())
        return;

    for (auto& state : readChain (getDefaultChainFile (track.edit.engine)))
        if (auto p = pluginFromState (track.edit, state))
            track.pluginList.insertPlugin (p, insertIndexForPlugin (track, *p), nullptr);
}

void PluginHosting::browseForInsert (te::Track& track)
{
    te::Track::Ptr trackPtr (&track);
    PluginBrowser::show (track.edit, "Insert on \"" + track.getName() + "\"", true,
                         [trackPtr] (te::Plugin::Ptr p) { insertPreFader (*trackPtr, p); });
}

//==============================================================================
std::unique_ptr<juce::Component> AtijUIBehaviour::createPluginWindow (te::PluginWindowState& pws)
{
    auto ws = dynamic_cast<te::Plugin::WindowState*> (&pws);

    if (ws == nullptr)
        return {};

    if (auto ext = dynamic_cast<te::ExternalPlugin*> (&ws->plugin))
        if (ext->getAudioPluginInstance() == nullptr)
            return {};

    if (ParallelRack::getRackType (ws->plugin) != nullptr)
        return ParallelRack::createWindow (ws->plugin);

    auto w = std::make_unique<PluginWindow> (ws->plugin);

    if (! w->hasEditor())
        return {};

    w->setVisible (true);
    w->toFront (true);
    return w;
}

void AtijUIBehaviour::recreatePluginWindowContentAsync (te::Plugin& p)
{
    if (auto w = dynamic_cast<PluginWindow*> (p.windowState->pluginWindow.get()))
        return w->recreateEditorAsync();

    UIBehaviour::recreatePluginWindowContentAsync (p);
}

//==============================================================================
juce::Array<te::Plugin*> PluginHosting::getInserts (te::Track& track)
{
    juce::Array<te::Plugin*> inserts;

    for (auto* p : track.pluginList)
        if (p != TrackStacks::getVolumePlugin (track) && p != TrackStacks::getLevelMeterPlugin (track)
             && dynamic_cast<ConsolePlugin*> (p) == nullptr      // the console channel lives on the mixer strip
             && dynamic_cast<TrackAlign::Plugin*> (p) == nullptr  // and so do polarity and delay
             && dynamic_cast<StereoPan::Plugin*> (p) == nullptr   // and stereo width / dual pan
             && ! MonitorSection::isTalkGate (p)                  // (talkback's gate: the TALK button)
             && ! NoteExtras::isHiddenPlugin (p))                 // (note chance plays by itself)
            inserts.add (p);

    return inserts;
}

void PluginHosting::showInsertMenu (te::Track& track, juce::Component& target, juce::Rectangle<int> screenArea)
{
    auto& engine = track.edit.engine;
    auto sendDestinations = Routing::getPossibleDestinations (track, false);

    EffectMenu effects;
    effects.externalTypes = engine.getPluginManager().knownPluginList.getTypes();

    juce::PopupMenu menu;
    menu.addSectionHeader ("Insert Plugin");
    menu.addItem (browseMenuId, "Search / Browse Plugins...");
    menu.addSeparator();
    effects.addTo (menu, true);

    {
        juce::PopupMenu sends, returns, toTrackPost, toTrackPre;

        // Reaper-style: straight to any track (it gets a receive on a bus
        // of its own) -- except ones that would feed back into this one.
        for (int i = 0; i < sendDestinations.size(); ++i)
        {
            toTrackPost.addItem (trackSendPostIdBase + i, sendDestinations[i]->getName());
            toTrackPre.addItem (trackSendPreIdBase + i, sendDestinations[i]->getName());
        }

        sends.addSubMenu ("To Track (post-fader)", toTrackPost, ! sendDestinations.isEmpty());
        sends.addSubMenu ("To Track (pre-fader)", toTrackPre, ! sendDestinations.isEmpty());
        sends.addSeparator();

        for (int i = 0; i < numBusses; ++i)
        {
            sends.addItem (sendIdBase + i, "To Bus " + juce::String (i + 1) + " (post-fader)");
            returns.addItem (returnIdBase + i, "Bus " + juce::String (i + 1) + " Return");
        }

        menu.addSubMenu ("Sends", sends);
        menu.addSubMenu ("Bus Returns (put effects after)", returns);
    }

    menu.addItem (parallelRackId, "Parallel FX Rack  (chains side by side)");
    menu.addItem (channelStripMenuId, "Channel Strip (Analog Obsession)...",
                  dynamic_cast<te::AudioTrack*> (&track) != nullptr && ChannelStrip::isAvailable (engine));
    effects.addScannedTo (menu);

    menu.addSeparator();
    menu.addItem (scanMenuId, "Plugin Manager...");

    te::Track::Ptr trackPtr (&track);
    juce::Array<te::Track::Ptr> destPtrs;

    for (auto* d : sendDestinations)
        destPtrs.add (d);

    auto options = screenArea.isEmpty() ? juce::PopupMenu::Options().withTargetComponent (&target)
                                        : juce::PopupMenu::Options().withTargetScreenArea (screenArea);

    menu.showMenuAsync (options,
                        [trackPtr, effects, destPtrs, &engine] (int result)
    {
        if (result == 0)
            return;

        for (auto [base, pre] : { std::pair { trackSendPostIdBase, false }, std::pair { trackSendPreIdBase, true } })
        {
            if (result >= base && result < base + destPtrs.size())
            {
                if (Routing::addSend (*trackPtr, *destPtrs[result - base], pre) == nullptr)
                    engine.getUIBehaviour().showWarningAlert ("Send", "No free bus left for a new receive.");

                return;
            }
        }

        if (result == scanMenuId)
        {
            showPluginScanner (engine);
            return;
        }

        if (result == browseMenuId)
        {
            browseForInsert (*trackPtr);
            return;
        }

        if (result == channelStripMenuId)
        {
            if (auto* audioTrack = dynamic_cast<te::AudioTrack*> (trackPtr.get()))
                ChannelStrip::show (*audioTrack);

            return;
        }

        if (result == parallelRackId)
        {
            if (auto rack = ParallelRack::create (trackPtr->edit))
            {
                auto& list = trackPtr->pluginList;
                list.insertPlugin (rack, list.indexOf (TrackStacks::getVolumePlugin (*trackPtr)), nullptr);
                rack->showWindowExplicitly();
            }

            return;
        }

        if (result >= sendIdBase && result < sendIdBase + numBusses)
        {
            insertPlugin (*trackPtr, te::AuxSendPlugin::xmlTypeName, {}, Placement::postFader, result - sendIdBase);
            return;
        }

        if (result >= returnIdBase && result < returnIdBase + numBusses)
        {
            insertPlugin (*trackPtr, te::AuxReturnPlugin::xmlTypeName, {}, Placement::first, result - returnIdBase);
            return;
        }

        // An effect or instrument: pre-fader, after any existing inserts.
        if (auto plugin = effects.create (trackPtr->edit, result))
        {
            auto& list = trackPtr->pluginList;
            list.insertPlugin (plugin, insertIndexForPlugin (*trackPtr, *plugin), nullptr);

            if (getAutoFloatNewWindows (trackPtr->edit.engine))
                plugin->showWindowExplicitly();
        }
    });
}

void PluginHosting::chooseEffect (te::Edit& edit, const juce::String& title, std::function<void (te::Plugin::Ptr)> onChosen)
{
    EffectMenu effects;
    effects.externalTypes = edit.engine.getPluginManager().knownPluginList.getTypes();

    juce::PopupMenu menu;
    menu.addSectionHeader (title);
    menu.addItem (browseMenuId, "Search / Browse Plugins...");
    menu.addSeparator();
    effects.addTo (menu, false);
    effects.addScannedTo (menu);

    menu.showMenuAsync (juce::PopupMenu::Options(), [&edit, effects, onChosen, title] (int result)
    {
        if (result == browseMenuId)
            PluginBrowser::show (edit, title, false, onChosen);
        else if (result != 0)
            if (auto plugin = effects.create (edit, result))
                onChosen (plugin);
    });
}

void PluginHosting::addClipEffect (te::Clip& clip, te::Plugin::Ptr plugin)
{
    if (auto* list = clip.getPluginList(); list != nullptr && plugin != nullptr)
    {
        list->insertPlugin (plugin, -1, nullptr);
        plugin->showWindowExplicitly();
    }
}

juce::String PluginHosting::renderClipEffects (te::AudioClipBase& clip)
{
    auto& edit = clip.edit;
    auto* clipFx = clip.getPluginList();

    // Only the FX that are switched on get rendered (and removed after);
    // bypassed ones stay on the clip, untouched.
    juce::Array<te::Plugin*> toRender;

    if (clipFx != nullptr)
        for (auto* p : *clipFx)
            if (p->isEnabled())
                toRender.add (p);

    if (toRender.isEmpty())
        return "This clip has no active clip FX to render.";

    auto sessionFile = edit.editFileRetriever ? edit.editFileRetriever() : juce::File();

    if (sessionFile == juce::File())
        return "Save the session first -- the rendered file goes in its Audio folder.";

    std::unique_ptr<juce::AudioFormatReader> reader (edit.engine.getAudioFileFormatManager().readFormatManager
                                                       .createReaderFor (clip.getAudioFile().getFile()));

    if (reader == nullptr)
        return "Couldn't read the clip's audio file.";

    auto folder = SessionFiles::getAudioFolder (sessionFile);
    folder.createDirectory();
    auto dest = folder.getNonexistentChildFile (juce::File::createLegalFileName (clip.getName()) + "_AS", ".wav", false);

    // Offline, like AudioSuite: the clip's stretch of its source file goes
    // through *copies* of its clip FX (the originals stay with the live
    // playback graph), with nothing else -- no track inserts, fader or pan
    // law, no clip gain or fades (the clip keeps those; they still apply on
    // top of the new file). A mono clip feeding a stereo effect is
    // duplicated to both sides first, as the engine does live.
    const double sampleRate = reader->sampleRate;
    const int blockSize = 512;
    const auto pos = clip.getPosition();
    const auto sourceStart = (juce::int64) std::llround (pos.getOffset().inSeconds() * sampleRate);
    const auto numSamples = (juce::int64) std::llround (pos.getLength().inSeconds() * sampleRate);

    te::Plugin::Array copies;
    int channels = (int) reader->numChannels;

    for (auto* p : toRender)
    {
        auto state = p->state.createCopy();
        state.setProperty (te::IDs::id, edit.createNewItemID().toString(), nullptr);

        if (auto copy = edit.getPluginCache().createNewPlugin (state))
        {
            auto busses = copy->getBusses();
            auto inputs = busses.inputs.empty() ? 0 : busses.inputs.front().getNumChannels();
            channels = juce::jmax (channels, inputs, copy->getNumOutputChannelsGivenInputs (juce::jmax (channels, inputs)));
            copy->baseClassInitialise ({ pos.getStart(), sampleRate, blockSize });
            copies.add (copy);
        }
    }

    std::unique_ptr<juce::AudioFormatWriter> writer;

    if (std::unique_ptr<juce::OutputStream> out { dest.createOutputStream() })
        writer = juce::WavAudioFormat().createWriterFor (out, juce::AudioFormatWriterOptions().withSampleRate (sampleRate).withNumChannels ((int) channels).withBitsPerSample (24));

    if (writer == nullptr)
    {
        for (auto& c : copies)
            c->baseClassDeinitialise();

        return "Couldn't write " + dest.getFullPathName();
    }

    juce::AudioBuffer<float> buffer (channels, blockSize);
    te::MidiMessageArray midi;

    for (juce::int64 done = 0; done < numSamples;)
    {
        const auto n = (int) juce::jmin ((juce::int64) blockSize, numSamples - done);
        buffer.clear();
        reader->read (&buffer, 0, n, sourceStart + done, true, channels > 1);

        if (reader->numChannels == 1)
            for (int ch = 1; ch < channels; ++ch)
                buffer.copyFrom (ch, 0, buffer, 0, 0, n);

        auto time = pos.getStart() + te::TimeDuration::fromSeconds ((double) done / sampleRate);
        te::TimeRange range (time, te::TimeDuration::fromSeconds (n / sampleRate));

        for (auto& c : copies)
        {
            midi.clear();
            c->applyToBufferWithAutomation (te::PluginRenderContext (&buffer, 0, n, &midi, 0.0, range,
                                                                     true, false, true, false));
        }

        writer->writeFromAudioSampleBuffer (buffer, 0, n);
        done += n;
    }

    writer.reset();

    for (auto& c : copies)
        c->baseClassDeinitialise();

    // Point the clip at the new file (which starts where the clip does)
    // and drop the FX that are now baked in.
    clip.getSourceFileReference().source = te::SourceFileReference::findPathFromFile (edit, dest, true).replaceCharacter ('\\', '/');
    clip.setOffset ({});

    for (auto* p : toRender)
        remove (*p);

    return {};
}

void PluginHosting::moveInsert (te::Track& track, te::Plugin& plugin, int newIndex)
{
    auto inserts = getInserts (track);
    auto from = inserts.indexOf (&plugin);
    newIndex = juce::jlimit (0, inserts.size() - 1, newIndex);

    if (from < 0 || from == newIndex)
        return;

    // The plugins are children of the track's state; moving the child is
    // what reorders the track's plugin list (and undoes as one step).
    auto parent = plugin.state.getParent();
    auto& um = track.edit.getUndoManager();
    um.beginNewTransaction ("Move " + plugin.getName());
    parent.moveChild (parent.indexOf (plugin.state), parent.indexOf (inserts[newIndex]->state), &um);
}

namespace
{
    // Per track (by its ID): the insert being auditioned, and every insert's bypass from before.
    struct AuditionState
    {
        te::EditItemID soloed;
        std::vector<std::pair<te::EditItemID, bool>> enabledBefore;
    };

    std::map<juce::String, AuditionState>& auditions()
    {
        static std::map<juce::String, AuditionState> states;
        return states;
    }

    juce::String auditionKey (te::Track& t)   { return juce::String::toHexString ((juce::pointer_sized_int) &t.edit) + t.itemID.toString(); }
}

void PluginHosting::toggleAudition (te::Track& track, te::Plugin& plugin)
{
    auto& states = auditions();
    auto key = auditionKey (track);
    auto it = states.find (key);

    if (it != states.end() && it->second.soloed == plugin.itemID)
        return endAudition (track);

    auto inserts = getInserts (track);

    if (! inserts.contains (&plugin))
        return;

    track.edit.getUndoManager().beginNewTransaction ("Audition " + getDisplayName (plugin));

    if (it == states.end())
    {
        AuditionState s;

        for (auto* p : inserts)
            s.enabledBefore.push_back ({ p->itemID, p->isEnabled() });

        it = states.emplace (key, std::move (s)).first;
    }

    it->second.soloed = plugin.itemID;

    for (auto* p : inserts)
        p->setEnabled (p == &plugin);
}

void PluginHosting::endAudition (te::Track& track)
{
    auto& states = auditions();
    auto it = states.find (auditionKey (track));

    if (it == states.end())
        return;

    track.edit.getUndoManager().beginNewTransaction ("End Audition");

    for (auto* p : getInserts (track))
    {
        bool before = true;   // (an insert added during the audition stays on)

        for (auto& [id, enabled] : it->second.enabledBefore)
            if (id == p->itemID)
                before = enabled;

        p->setEnabled (before);
    }

    states.erase (it);
}

te::Plugin* PluginHosting::getAuditioned (te::Track& track)
{
    auto& states = auditions();
    auto it = states.find (auditionKey (track));

    if (it == states.end())
        return nullptr;

    for (auto* p : getInserts (track))
        if (p->itemID == it->second.soloed)
            return p;

    states.erase (it);   // (the auditioned insert is gone)
    return nullptr;
}

void PluginHosting::showInsertOptionsMenu (te::Plugin& plugin, juce::Component& target, juce::Rectangle<int> screenArea)
{
    enum { openId = 1, bypassId, removeId, parallelId, safeModeId, auditionId, endAuditionId, sidechainBase = 100 };

    juce::PopupMenu menu;
    menu.addSectionHeader (getDisplayName (plugin));
    menu.addItem (openId, "Open Plugin Window");
    menu.addItem (bypassId, "Bypass", true, ! plugin.isEnabled());

    if (auto* track = plugin.getOwnerTrack(); track != nullptr && getInserts (*track).contains (&plugin))
    {
        auto* auditioned = getAuditioned (*track);
        menu.addItem (auditionId, "Audition  (only this one on, the others bypassed)", true, auditioned == &plugin);

        if (auditioned != nullptr && auditioned != &plugin)
            menu.addItem (endAuditionId, "End Audition  (all back as they were)");
    }

    // Sidechain (key input): another track drives this plugin -- a
    // compressor ducking the bass under the kick, say.
    juce::StringArray sources;

    if (plugin.canSidechain())
    {
        sources = plugin.getSidechainSourceNames (true);
        auto current = plugin.getSidechainSourceName();
        juce::PopupMenu sc;

        for (int i = 0; i < sources.size(); ++i)
            sc.addItem (sidechainBase + i, i == 0 ? juce::String ("None") : sources[i], true,
                        i == 0 ? ! plugin.getSidechainSourceID().isValid()
                               : sources[i].fromFirstOccurrenceOf (". ", false, false) == current); // names are "2. Noise"

        menu.addSubMenu ("Sidechain Input", sc);
    }

    // Parallel processing in one step: the plugin moves into a new
    // parallel rack, beside a dry chain.
    if (plugin.getOwnerTrack() != nullptr && plugin.canBeAddedToRack() && ParallelRack::getRackType (plugin) == nullptr)
        menu.addItem (parallelId, "Make Parallel  (move into a rack beside a dry chain)");

    // MIDI Learn: a controller knob for any of its parameters.
    {
        juce::PopupMenu learn;
        auto params = plugin.getAutomatableParameters();

        for (int i = 0; i < juce::jmin (params.size(), 120); ++i)
        {
            juce::PopupMenu one;
            MidiLearn::addToMenu (one, *params[i]);
            learn.addSubMenu (params[i]->getParameterName() + (MidiLearn::isMapped (*params[i]) ? "   (mapped)" : ""), one);
        }

        menu.addSubMenu ("MIDI Learn", learn, ! params.isEmpty());
    }

    // Safe Mode: a third-party plugin in its own process (src/sandbox/).
    if (dynamic_cast<te::ExternalPlugin*> (&plugin) != nullptr && SandboxedPlugin::getHostExecutable().existsAsFile())
        menu.addItem (safeModeId, "Run in Safe Mode  (its own process: a crash can't take ToneMatic down)");
    else if (dynamic_cast<SandboxedPlugin*> (&plugin) != nullptr)
        menu.addItem (safeModeId, "Safe Mode  (untick to run it normally)", true, true);

    menu.addSeparator();
    menu.addItem (removeId, "Remove");

    te::Plugin::Ptr pluginPtr (&plugin);

    menu.showMenuAsync (screenArea.isEmpty() ? juce::PopupMenu::Options().withTargetComponent (&target)
                                           : juce::PopupMenu::Options().withTargetScreenArea (screenArea),
                        [pluginPtr, sources] (int result)
    {
        if (result >= sidechainBase && result < sidechainBase + sources.size())
        {
            setSidechain (*pluginPtr, result == sidechainBase ? juce::String() : sources[result - sidechainBase]);
            return;
        }

        switch (result)
        {
            case openId:   pluginPtr->showWindowExplicitly(); break;
            case bypassId: pluginPtr->setEnabled (! pluginPtr->isEnabled()); break;
            case auditionId:    if (auto* t = pluginPtr->getOwnerTrack()) toggleAudition (*t, *pluginPtr); break;
            case endAuditionId: if (auto* t = pluginPtr->getOwnerTrack()) endAudition (*t); break;
            case removeId: remove (*pluginPtr); break;
            case safeModeId: toggleSafeMode (*pluginPtr); break;

            case parallelId:
                if (auto* track = pluginPtr->getOwnerTrack())
                {
                    auto& list = track->pluginList;
                    auto index = list.indexOf (pluginPtr.get());

                    if (index < 0)
                        break;

                    track->edit.getUndoManager().beginNewTransaction ("Make Parallel");
                    pluginPtr->windowState->closeWindowExplicitly();

                    if (auto rackPlugin = ParallelRack::create (track->edit))
                    {
                        pluginPtr->removeFromParent();
                        list.insertPlugin (rackPlugin, index, nullptr);

                        if (auto* rack = ParallelRack::getRackType (*rackPlugin))
                        {
                            ParallelRack::renameChain (*rack, 1, pluginPtr->getName());
                            ParallelRack::addPlugin (*rack, 1, pluginPtr);
                        }

                        rackPlugin->showWindowExplicitly();
                    }
                }
                break;

            default: break;
        }
    });
}

bool PluginHosting::isAlwaysSafe (te::Engine& engine, const juce::PluginDescription& desc)
{
    auto list = juce::StringArray::fromTokens (engine.getPropertyStorage().getPropertiesFile().getValue ("safeModePlugins"), "|", {});
    return list.contains (desc.createIdentifierString());
}

void PluginHosting::setAlwaysSafe (te::Engine& engine, const juce::PluginDescription& desc, bool always)
{
    auto& settings = engine.getPropertyStorage().getPropertiesFile();
    auto list = juce::StringArray::fromTokens (settings.getValue ("safeModePlugins"), "|", {});
    list.removeString (desc.createIdentifierString());

    if (always)
        list.add (desc.createIdentifierString());

    list.removeEmptyStrings();
    settings.setValue ("safeModePlugins", list.joinIntoString ("|"));
}

te::Plugin::Ptr PluginHosting::createExternal (te::Edit& edit, const juce::PluginDescription& desc)
{
    if (isAlwaysSafe (edit.engine, desc) && SandboxedPlugin::getHostExecutable().existsAsFile())
    {
        auto plugin = edit.getPluginCache().createNewPlugin (SandboxedPlugin::createState (desc));

        if (auto* sb = dynamic_cast<SandboxedPlugin*> (plugin.get()); sb != nullptr && sb->isRunning())
            return plugin;
    }

    return edit.getPluginCache().createNewPlugin (te::ExternalPlugin::xmlTypeName, desc);
}

// Swaps a plugin for itself in (or out of) Safe Mode, in the same slot, with
// its settings carried across.
void PluginHosting::toggleSafeMode (te::Plugin& plugin)
{
    auto* track = plugin.getOwnerTrack();

    if (track == nullptr)
        return;

    auto& list = track->pluginList;
    const int index = list.indexOf (&plugin);

    if (index < 0)
        return;

    te::Plugin::Ptr replacement;
    juce::String stateBase64;

    if (auto* ext = dynamic_cast<te::ExternalPlugin*> (&plugin))
    {
        if (auto* instance = ext->getAudioPluginInstance())
        {
            juce::MemoryBlock mb;
            instance->getStateInformation (mb);
            stateBase64 = mb.toBase64Encoding();
        }

        // The running instance's own description is complete (Tracktion's copy
        // keeps only the identity -- no format).
        auto desc = ext->getAudioPluginInstance() != nullptr ? ext->getAudioPluginInstance()->getPluginDescription() : ext->desc;
        replacement = plugin.edit.getPluginCache().createNewPlugin (SandboxedPlugin::createState (desc, stateBase64));

        if (auto* sb = dynamic_cast<SandboxedPlugin*> (replacement.get()); sb == nullptr || ! sb->isRunning())
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Safe Mode",
                                                    plugin.getName() + " couldn't start in Safe Mode"
                                                    + (sb != nullptr ? ": " + sb->getLoadError() : juce::String()) + ". It stays as it was.");
            return;
        }
    }
    else if (auto* sb = dynamic_cast<SandboxedPlugin*> (&plugin))
    {
        sb->flushPluginStateToValueTree();
        stateBase64 = sb->state[SandboxedPlugin::stateProp].toString();
        replacement = plugin.edit.getPluginCache().createNewPlugin (te::ExternalPlugin::xmlTypeName, sb->getDescription());

        if (auto* ext = dynamic_cast<te::ExternalPlugin*> (replacement.get()))
            if (auto* instance = ext->getAudioPluginInstance())
            {
                juce::MemoryBlock mb;

                if (mb.fromBase64Encoding (stateBase64) && mb.getSize() > 0)
                    instance->setStateInformation (mb.getData(), (int) mb.getSize());
            }
    }

    if (replacement == nullptr)
        return;

    // The parameters' values, by name (not every plugin's state blob carries them).
    for (auto* from : plugin.getAutomatableParameters())
        for (auto* to : replacement->getAutomatableParameters())
            if (to->getParameterName() == from->getParameterName() && from->getParameterName() != "Dry Level" && from->getParameterName() != "Wet Level")
            {
                const auto fromRange = from->getValueRange(), toRange = to->getValueRange();
                const auto normalised = fromRange.getLength() > 0.0f ? (from->getCurrentValue() - fromRange.getStart()) / fromRange.getLength() : 0.0f;
                to->setParameter (toRange.getStart() + normalised * toRange.getLength(), juce::sendNotificationSync);
                break;
            }

    if (auto* sb = dynamic_cast<SandboxedPlugin*> (replacement.get()))
        setAlwaysSafe (plugin.edit.engine, sb->getDescription(), true);
    else if (auto* old = dynamic_cast<SandboxedPlugin*> (&plugin))
        setAlwaysSafe (plugin.edit.engine, old->getDescription(), false);

    plugin.edit.getUndoManager().beginNewTransaction (dynamic_cast<SandboxedPlugin*> (replacement.get()) != nullptr ? "Run in Safe Mode" : "Run Normally");
    plugin.windowState->closeWindowExplicitly();
    replacement->setEnabled (plugin.isEnabled());
    plugin.removeFromParent();
    list.insertPlugin (replacement, index, nullptr);
}

juce::File PluginHosting::getBundledPluginsFolder()
{
    return juce::File::getSpecialLocation (juce::File::currentExecutableFile).getSiblingFile ("Plugins");
}

// The user's own collections, organised the same way:
// %APPDATA%/Tonematic/Plugins/<collection>/[<category>/]<plugin>.vst3
// (e.g. Analog Obsession/EQ/N4.vst3) -- scanned on every start like the
// bundled ones, and shown as collections in the plugin browser.
juce::File PluginHosting::getUserPluginsFolder()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
             .getChildFile ("ToneMatic").getChildFile ("Plugins");
}

// The folder a plugin sits in below the collection, e.g. "EQ" for
// Analog Obsession/EQ/N4.vst3 -- empty for a plugin directly in its collection.
juce::String PluginHosting::getCollectionCategory (const juce::PluginDescription& d)
{
    if (! juce::File::isAbsolutePath (d.fileOrIdentifier))
        return {};

    const auto file = juce::File (d.fileOrIdentifier);

    for (auto root : { getUserPluginsFolder(), getBundledPluginsFolder() })
    {
        if (! file.isAChildOf (root))
            continue;

        auto parts = juce::StringArray::fromTokens (file.getRelativePathFrom (root), "\\/", {});
        return parts.size() > 2 && ! parts[1].endsWithIgnoreCase (".vst3") && ! parts[1].endsWithIgnoreCase (".lv2") ? parts[1]
                                                                                                                      : juce::String();
    }

    return {};
}

// LV2 plugins are known by URI rather than by file, so registerBundledPlugins
// remembers which collection each bundled one came from.
static std::map<juce::String, juce::String>& bundledLv2Collections()
{
    static std::map<juce::String, juce::String> m;
    return m;
}

juce::String PluginHosting::getBundledCollection (const juce::PluginDescription& d)
{
    if (auto it = bundledLv2Collections().find (d.fileOrIdentifier); it != bundledLv2Collections().end())
        return it->second;

    if (! juce::File::isAbsolutePath (d.fileOrIdentifier))
        return {};

    auto file = juce::File (d.fileOrIdentifier);

    if (file.isAChildOf (getUserPluginsFolder()))
    {
        auto parts = juce::StringArray::fromTokens (file.getRelativePathFrom (getUserPluginsFolder()), "\\/", {});
        return parts.size() > 1 && ! parts[0].endsWithIgnoreCase (".vst3") ? parts[0] : juce::String ("My Plugins");
    }

    if (! file.isAChildOf (getBundledPluginsFolder()))
        return {};

    // Plugins/<collection>/<plugin>.vst3 -- the scan can name the binary inside
    // the bundle (<plugin>.vst3/Contents/x86_64-win/<plugin>.vst3) instead.
    auto parts = juce::StringArray::fromTokens (file.getRelativePathFrom (getBundledPluginsFolder()), "\\/", {});
    return parts.size() > 1 && ! parts[0].endsWithIgnoreCase (".vst3") ? parts[0] : juce::String ("Bundled");
}

void PluginHosting::registerBundledPlugins (te::Engine& engine)
{
    auto& pm = engine.getPluginManager();
    juce::AudioPluginFormat* vst3 = nullptr;
    juce::AudioPluginFormat* lv2 = nullptr;

    for (int i = 0; i < pm.pluginFormatManager.getNumFormats(); ++i)
    {
        auto* f = pm.pluginFormatManager.getFormat (i);
        if (f->getName() == "VST3") vst3 = f;
        if (f->getName() == "LV2")  lv2 = f;
    }

    // Forget bundled plugins that aren't there any more (moved or removed).
    for (auto& t : pm.knownPluginList.getTypes())
        if (juce::File::isAbsolutePath (t.fileOrIdentifier)
             && juce::File (t.fileOrIdentifier).isAChildOf (getBundledPluginsFolder()) && ! juce::File (t.fileOrIdentifier).exists())
            pm.knownPluginList.removeType (t);

    // Plugins/<bundle> or Plugins/<collection>/<bundle>
    auto folder = getBundledPluginsFolder();
    auto findBundles = [&] (const juce::String& pattern)
    {
        auto bundles = folder.findChildFiles (juce::File::findDirectories, false, pattern);

        for (auto& collection : folder.findChildFiles (juce::File::findDirectories, false))
            if (! collection.hasFileExtension ("vst3;lv2"))
                bundles.addArray (collection.findChildFiles (juce::File::findDirectories, false, pattern));

        return bundles;
    };

    // LV2 bundles have to be loaded into the host on every start (it finds an
    // LV2 plugin by URI among the bundles it knows), so they're always read.
    if (lv2 != nullptr)
    {
        for (auto& bundle : findBundles ("*.lv2"))
        {
            juce::OwnedArray<juce::PluginDescription> found;
            lv2->findAllTypesForFile (found, bundle.getFullPathName());

            auto parent = bundle.getParentDirectory();
            auto collection = parent == folder ? juce::String ("Bundled") : parent.getFileName();

            for (auto* d : found)
            {
                bundledLv2Collections()[d->fileOrIdentifier] = collection;

                if (pm.knownPluginList.getTypeForIdentifierString (d->createIdentifierString()) == nullptr)
                    pm.knownPluginList.addType (*d);
            }
        }
    }

    if (vst3 == nullptr)
        return;

    // The user's collections: <collection>/[<category>/]<plugin>.vst3, as a
    // bundle folder or a single file (older VST3s, e.g. KONSOL).
    auto userBundles = [&]
    {
        juce::Array<juce::File> found;
        const auto user = getUserPluginsFolder();

        for (auto& collection : user.findChildFiles (juce::File::findDirectories, false))
        {
            if (collection.hasFileExtension ("vst3"))
            {
                found.add (collection);
                continue;
            }

            for (auto& item : collection.findChildFiles (juce::File::findFilesAndDirectories, false, "*"))
            {
                if (item.hasFileExtension ("vst3"))
                    found.add (item);
                else if (item.isDirectory())
                    found.addArray (item.findChildFiles (juce::File::findFilesAndDirectories, false, "*.vst3"));
            }
        }

        for (auto& f : user.findChildFiles (juce::File::findFiles, false, "*.vst3"))
            found.add (f);

        return found;
    };

    for (auto& t : pm.knownPluginList.getTypes())
        if (juce::File::isAbsolutePath (t.fileOrIdentifier)
             && juce::File (t.fileOrIdentifier).isAChildOf (getUserPluginsFolder()) && ! juce::File (t.fileOrIdentifier).exists())
            pm.knownPluginList.removeType (t);

    auto bundles = findBundles ("*.vst3");
    bundles.addArray (userBundles());

    // These are scanned inside ToneMatic: a plugin that crashes while being
    // scanned would take the app down on every start. So the file about to
    // be scanned is noted first and the note removed afterwards -- one left
    // behind means the last start died scanning it, and it's skipped from
    // then on (it can still be loaded by hand from the Plugin Manager).
    const auto pedal = getUserPluginsFolder().getSiblingFile ("plugin-scan-in-progress.txt");

    if (auto crashed = pedal.loadFileAsString().trim(); crashed.isNotEmpty())
    {
        pm.knownPluginList.addToBlacklist (crashed);
        pedal.deleteFile();
    }

    for (auto& bundle : bundles)
    {
        if (pm.knownPluginList.getBlacklistedFiles().contains (bundle.getFullPathName()))
            continue;

        auto path = bundle.getFullPathName();
        bool known = false;

        for (auto& t : pm.knownPluginList.getTypes())
            known = known || t.fileOrIdentifier == path || juce::File (t.fileOrIdentifier).isAChildOf (bundle);

        juce::OwnedArray<juce::PluginDescription> found;

        if (! known)
        {
            pedal.getParentDirectory().createDirectory();
            pedal.replaceWithText (path);
            pm.knownPluginList.scanAndAddFile (path, true, found, *vst3);
            pedal.deleteFile();
        }
    }
}

#if JUCE_WINDOWS
extern "C" __declspec (dllimport) juce::pointer_sized_int __stdcall GetWindowLongPtrW (void* hwnd, int index);
#endif

void PluginHosting::useGdiForEmbeddedPluginWindows()
{
   #if JUCE_WINDOWS
    constexpr int gwlStyle = -16;
    constexpr juce::pointer_sized_int wsChild = 0x40000000L;

    for (int i = 0; i < juce::ComponentPeer::getNumPeers(); ++i)
        if (auto* peer = juce::ComponentPeer::getPeer (i))
            if (auto* hwnd = peer->getNativeHandle(); hwnd != nullptr && (GetWindowLongPtrW (hwnd, gwlStyle) & wsChild) != 0)
                if (peer->getCurrentRenderingEngine() != 0)
                    peer->setCurrentRenderingEngine (0); // 0 = GDI ("Software Renderer")
   #endif
}

void PluginHosting::openWindow (te::Plugin& plugin)
{
    if (ChannelStrip::getSlot (plugin).isNotEmpty())
        if (auto* track = dynamic_cast<te::AudioTrack*> (plugin.getOwnerTrack()))
            return ChannelStrip::show (*track);

    if (dynamic_cast<DrumKit::Plugin*> (&plugin) != nullptr)
        if (auto* track = plugin.getOwnerTrack())
            if (auto* region = Drummer::findRegion (*track))
                return Drummer::showEditor (*region);

    plugin.showWindowExplicitly();
}

void PluginHosting::toggleWindow (te::Plugin& plugin)
{
    // The Drummer for a Drummer track's kit.
    if (dynamic_cast<DrumKit::Plugin*> (&plugin) != nullptr)
        if (auto* track = plugin.getOwnerTrack())
            if (auto* region = Drummer::findRegion (*track))
                return Drummer::showEditor (*region);

    // A channel strip module opens its strip (ChannelStrip.h).
    if (ChannelStrip::getSlot (plugin).isNotEmpty())
        if (auto* track = dynamic_cast<te::AudioTrack*> (plugin.getOwnerTrack()))
        {
            ChannelStrip::show (*track);
            return;
        }

    if (plugin.windowState->isWindowShowing())
        plugin.windowState->closeWindowExplicitly();
    else
        plugin.showWindowExplicitly();
}

void PluginHosting::remove (te::Plugin& plugin)
{
    plugin.windowState->closeWindowExplicitly();
    plugin.deleteFromParent();
}

namespace
{
    // Scans still waiting when the scanner moved on (a licence or first-run
    // dialog open, as Reaper allows): checked twice a second; whatever they
    // find when they finish -- the user dealt with the dialog -- goes into the
    // plugin list then.
    struct PendingScans : private juce::Timer,
                          public juce::DeletedAtShutdown   // (goes with the app, before JUCE's timers)
    {
        struct Scan { std::unique_ptr<juce::ChildProcess> process; juce::File out; juce::String file; };

        static PendingScans& get()
        {
            static PendingScans* p = new PendingScans();
            return *p;
        }

        ~PendingScans() override   { stopTimer(); }

        void add (juce::KnownPluginList& list, std::unique_ptr<juce::ChildProcess> process, juce::File out, juce::String file)
        {
            const juce::ScopedLock sl (lock);
            target = &list;
            scans.push_back ({ std::move (process), std::move (out), std::move (file) });
            juce::MessageManager::callAsync ([] { get().startTimer (500); });
        }

        bool isPending (const juce::String& file)
        {
            const juce::ScopedLock sl (lock);

            for (auto& s : scans)
                if (s.file == file)
                    return true;

            return false;
        }

    private:
        juce::CriticalSection lock;
        std::vector<Scan> scans;
        juce::KnownPluginList* target = nullptr;

        void timerCallback() override
        {
            const juce::ScopedLock sl (lock);

            for (auto it = scans.begin(); it != scans.end();)
            {
                if (it->process->isRunning())
                {
                    ++it;
                    continue;
                }

                if (it->process->getExitCode() == 0 && target != nullptr)
                    if (auto xml = juce::XmlDocument::parse (it->out))
                        for (auto* e : xml->getChildIterator())
                        {
                            juce::PluginDescription d;

                            if (d.loadFromXml (*e))
                                target->addType (d);
                        }

                it->out.deleteFile();
                it = scans.erase (it);
            }

            if (scans.empty())
                stopTimer();
        }
    };

    struct OutOfProcessScanner : public juce::KnownPluginList::CustomScanner
    {
        explicit OutOfProcessScanner (juce::KnownPluginList& l) : list (l) {}

        bool findPluginTypesFor (juce::AudioPluginFormat& format, juce::OwnedArray<juce::PluginDescription>& result,
                                 const juce::String& fileOrIdentifier) override
        {
            auto host = SandboxedPlugin::getHostExecutable();

            if (! host.existsAsFile())
            {
                format.findAllTypesForFile (result, fileOrIdentifier);   // no host: the old way
                return true;
            }

            if (PendingScans::get().isPending (fileOrIdentifier))
                return true;   // still waiting on its dialog from an earlier pass

            auto out = juce::File::createTempFile (".xml");
            auto scan = std::make_unique<juce::ChildProcess>();

            if (! scan->start (juce::StringArray { host.getFullPathName(), "--scan", format.getName(), fileOrIdentifier, out.getFullPathName() }, 0))
                return false;

            // Not done in 20 s: most likely a dialog waiting for the user. Move
            // on and leave it open; its result is added whenever it finishes.
            if (! scan->waitForProcessToFinish (20 * 1000))
            {
                PendingScans::get().add (list, std::move (scan), out, fileOrIdentifier);
                return true;
            }

            auto xml = juce::XmlDocument::parse (out);
            out.deleteFile();

            if (scan->getExitCode() != 0 || xml == nullptr)
                return false;   // it crashed or quit while being scanned: skipped (tried again on a later scan)

            for (auto* e : xml->getChildIterator())
            {
                juce::PluginDescription d;

                if (d.loadFromXml (*e))
                    result.add (new juce::PluginDescription (d));
            }

            return true;
        }

        juce::KnownPluginList& list;
    };
}

void PluginHosting::useOutOfProcessScanning (te::Engine& engine)
{
    auto& list = engine.getPluginManager().knownPluginList;
    list.setCustomScanner (std::make_unique<OutOfProcessScanner> (list));
}

juce::String PluginHosting::testScan (te::Engine& engine, const juce::StringArray& files)
{
    juce::KnownPluginList list;
    list.setCustomScanner (std::make_unique<OutOfProcessScanner> (list));
    juce::String report;

    // (Every format that might hold it, until one finds something: LV2 claims any file at all.)
    for (auto& f : files)
    {
        juce::String line;

        for (auto* format : engine.getPluginManager().pluginFormatManager.getFormats())
            if (format->fileMightContainThisPluginType (f))
            {
                juce::OwnedArray<juce::PluginDescription> found;
                list.scanAndAddFile (f, true, found, *format);
                line = juce::File (f).getFileName() + " (" + format->getName() + "): ";

                if (found.isEmpty())
                {
                    line << (list.getBlacklistedFiles().contains (f) ? "failed -- skipped" : "nothing found");
                    continue;
                }

                for (auto* d : found)
                    line << d->name << (d->hasARAExtension ? " [ARA]" : "") << "  ";

                break;
            }

        report << line << juce::newLine;
    }

    return report << "ToneMatic still running" << juce::newLine;
}

void PluginHosting::showPluginScanner (te::Engine& engine)
{
    auto& pm = engine.getPluginManager();

    // Plugins skipped last time (no iLok then, say) get another go.
    pm.knownPluginList.clearBlacklistedFiles();

    juce::DialogWindow::LaunchOptions o;
    o.dialogTitle = "Plugin Manager";
    o.dialogBackgroundColour = PT::panelBg;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = true;

    // The "dead man's pedal" file records which plugin was being scanned,
    // so one that crashes the scan gets blacklisted on the next attempt
    // instead of crashing it again.
    auto* list = new juce::PluginListComponent (pm.pluginFormatManager, pm.knownPluginList,
                                                // (kept with the settings: the temp folder is emptied at start)
                                                engine.getPropertyStorage().getPropertiesFile().getFile().getSiblingFile ("PluginScanDeadMansPedal"),
                                                std::addressof (engine.getPropertyStorage().getPropertiesFile()),
                                                true);
    list->setSize (760, 520);
    o.content.setOwned (list);
    o.launchAsync();
}

//==============================================================================
juce::String PluginHosting::testPluginHeader (te::Edit& edit, const juce::File& png)
{
    juce::String report;
    auto line = [&report] (const juce::String& t) { report << t << juce::newLine; };
    auto tracks = te::getAudioTracks (edit);

    if (tracks.size() < 2)
        return "need two tracks";

    // A compressor on track 1 (it takes a sidechain), its window's header built as the window builds it.
    auto& track = *tracks[0];
    auto plugin = edit.getPluginCache().createNewPlugin (te::CompressorPlugin::xmlTypeName, {});
    track.pluginList.insertPlugin (plugin, 0, nullptr);
    auto editor = createEditorFor (*plugin);
    PresetBarContent header (*plugin, *editor);
    header.setSize (900, 400);
    header.refreshNow();

    auto threshold = plugin->getAutomatableParameterByID ("threshold");

    if (threshold == nullptr)
        return "the compressor has no threshold parameter";

    // Values from the parameter's own range: a quarter, three quarters, a tenth, ninety percent.
    const auto range = threshold->getValueRange();
    auto at = [range] (float f) { return range.getStart() + f * range.getLength(); };
    auto val = [&threshold] { return juce::String (threshold->getCurrentValue(), 3); };

    // A/B: A at 1/4, B (a copy) changed to 3/4, back to A, then B again.
    threshold->setParameter (at (0.25f), juce::sendNotificationSync);
    const auto a = val();
    header.switchCompare (true);
    line ("A at " + a + ", switched to B: " + val() + " (a copy of A)");
    threshold->setParameter (at (0.75f), juce::sendNotificationSync);
    const auto b = val();
    header.switchCompare (false);
    line ("B changed to " + b + ", back to A: " + val() + " (expected " + a + ")");
    header.switchCompare (true);
    line ("to B again: " + val() + " (expected " + b + ")");
    header.copyCompare();
    header.switchCompare (false);
    line ("Copy B > A, then A: " + val() + " (expected " + b + ")");

    // Preset arrows over two saved presets (removed again after).
    threshold->setParameter (at (0.1f), juce::sendNotificationSync);
    PluginPresets::save (*plugin, "zz test one");
    threshold->setParameter (at (0.9f), juce::sendNotificationSync);
    PluginPresets::save (*plugin, "zz test two");
    const int before = header.numSteppablePresets();
    header.stepPreset (1);
    const auto first = header.getPresetName() + " (" + val() + ")";
    header.stepPreset (1);
    const auto second = header.getPresetName() + " (" + val() + ")";
    header.stepPreset (1);
    const auto wrapped = header.getPresetName();
    line ("presets " + juce::String (before) + "; > " + first + ", > " + second + ", > " + wrapped + " (wraps; one " + juce::String (at (0.1f), 3)
          + ", two " + juce::String (at (0.9f), 3) + ")");

    for (auto& f : PluginPresets::getPresets (*plugin))
        if (f.getFileName().startsWith ("zz test "))
            f.deleteFile();

    // Sidechain from track 2, shown in the header.
    auto sources = plugin->getSidechainSourceNames (true);
    setSidechain (*plugin, sources.size() > 1 ? sources[1] : juce::String());
    header.refreshNow();
    line ("sidechain sources " + juce::String (sources.size() - 1) + "; set to the first: header shows \"" + header.getSidechainText() + "\"");
    setSidechain (*plugin, {});
    header.refreshNow();
    line ("cleared: \"" + header.getSidechainText() + "\"; latency shown: \"" + header.getLatencyText() + "\" (none for the compressor)");

    if (png != juce::File())
    {
        header.setSize (juce::jmax (860, editor->getWidth()), editor->getHeight() + PresetBarContent::barHeight);
        header.resized();
        png.deleteFile();
        juce::FileOutputStream out (png);
        juce::PNGImageFormat().writeImageToStream (header.createComponentSnapshot (header.getLocalBounds()), out);
    }

    return report;
}
