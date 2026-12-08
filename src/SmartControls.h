#pragma once

#include <JuceHeader.h>
#include "PluginHosting.h"
#include "TrackStacks.h"
#include "pt/PTColours.h"

namespace te = tracktion;

// Logic's Smart Controls: eight knobs for the selected track's most useful
// plugin parameters, so a sound can be shaped without opening each plugin.
// They follow the track selection. Unmapped knobs map themselves across
// the track's inserts (each insert's first parameter, then each one's
// second, ...); right-click a knob to map it to any parameter of the
// track's plugins or its fader/pan, or back to Auto. Mappings are saved
// on the track:
//   <TONEMATIC_SMART> <MAP slot="0" plugin="<item ID>" param="<param ID>"/> ...
// Every knob turn is one undo step ("Smart Control").
namespace SmartControls
{
    inline const juce::Identifier smartType { "TONEMATIC_SMART" }, mapType { "MAP" },
                                  slotProp { "slot" }, pluginProp { "plugin" }, paramProp { "param" };
    constexpr int numSlots = 8;

    // The plugins a knob can point at: the inserts, then the fader.
    inline juce::Array<te::Plugin*> getCandidatePlugins (te::Track& track)
    {
        auto plugins = PluginHosting::getInserts (track);

        if (auto vp = TrackStacks::getVolumePlugin (track))
            plugins.add (vp);

        return plugins;
    }

    inline te::AutomatableParameter* findParam (te::Track& track, const juce::String& pluginID, const juce::String& paramID)
    {
        for (auto* p : getCandidatePlugins (track))
            if (p->itemID.toString() == pluginID)
                return p->getAutomatableParameterByID (paramID).get();

        return nullptr;
    }

    inline juce::ValueTree findMapping (te::Track& track, int slot)
    {
        for (auto m : track.state.getChildWithName (smartType))
            if ((int) m[slotProp] == slot)
                return m;

        return {};
    }

    inline void setMapping (te::Track& track, int slot, te::Plugin* plugin, te::AutomatableParameter* param)
    {
        auto* um = &track.edit.getUndoManager();

        if (auto old = findMapping (track, slot); old.isValid())
            old.getParent().removeChild (old, um);

        if (plugin == nullptr || param == nullptr)
            return; // back to Auto

        track.state.getOrCreateChildWithName (smartType, um)
            .appendChild (juce::ValueTree (mapType, { { slotProp, slot }, { pluginProp, plugin->itemID.toString() },
                                                      { paramProp, param->paramID } }), um);
    }

    // The eight parameters, after explicit mappings (nullptr = nothing to map).
    inline std::array<te::AutomatableParameter*, numSlots> resolve (te::Track& track)
    {
        std::array<te::AutomatableParameter*, numSlots> result {};
        juce::Array<te::AutomatableParameter*> used;

        for (int s = 0; s < numSlots; ++s)
            if (auto m = findMapping (track, s); m.isValid())
                if (auto* p = findParam (track, m[pluginProp].toString(), m[paramProp].toString()))
                {
                    result[(size_t) s] = p;
                    used.add (p);
                }

        // Auto: round-robin across the inserts (the fader only if there are none).
        auto inserts = PluginHosting::getInserts (track);

        if (inserts.isEmpty())
            if (auto vp = TrackStacks::getVolumePlugin (track))
                inserts.add (vp);

        juce::Array<te::AutomatableParameter*> pool;

        // Each plugin's most "playable" parameters first, the way Logic picks
        // cutoff/resonance/envelope or drive/mix -- by name, then in order.
        auto ranked = [] (te::Plugin& plugin)
        {
            static const char* keywords[] = { "filter freq", "cutoff", "resonance", "amp attack", "amp release", "drive",
                                               "threshold", "ratio", "attack", "release", "dry/wet", "mix", "wet", "decay",
                                               "room", "size", "time", "feedback", "freq", "gain", "level", "tone", "depth", "rate" };
            auto params = plugin.getAutomatableParameters();
            auto score = [] (te::AutomatableParameter* p)
            {
                auto name = p->getParameterName().toLowerCase();

                for (int k = 0; k < (int) std::size (keywords); ++k)
                    if (name.contains (keywords[k]))
                        return k;

                return (int) std::size (keywords);
            };

            std::stable_sort (params.begin(), params.end(), [&] (auto* a, auto* b) { return score (a) < score (b); });
            return params;
        };

        for (int depth = 0; depth < 64 && pool.size() < numSlots * 2; ++depth)
        {
            bool any = false;

            for (auto* p : inserts)
            {
                auto params = ranked (*p);

                if (depth < params.size())
                {
                    any = true;

                    // One knob per name -- three effects' "Mix" aren't three useful knobs.
                    auto name = params[depth]->getParameterName();
                    bool duplicate = false;

                    for (auto* q : pool)
                        duplicate = duplicate || q->getParameterName() == name;

                    if (! used.contains (params[depth]) && ! duplicate)
                        pool.add (params[depth]);
                }
            }

            if (! any)
                break;
        }

        for (int s = 0, next = 0; s < numSlots; ++s)
            if (result[(size_t) s] == nullptr && next < pool.size())
                result[(size_t) s] = pool[next++];

        return result;
    }

    //==============================================================================
    class Knob : public juce::Component
    {
    public:
        Knob()
        {
            addAndMakeVisible (slider);
            slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            slider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
            slider.setColour (juce::Slider::rotarySliderFillColourId, PT::toolSelected);
            slider.onDragStart = [this]
            {
                if (param != nullptr)
                {
                    param->getEdit().getUndoManager().beginNewTransaction ("Smart Control");
                    param->parameterChangeGestureBegin();
                }
            };
            slider.onDragEnd = [this] { if (param != nullptr) param->parameterChangeGestureEnd(); };
            slider.onValueChange = [this] { if (param != nullptr) param->setParameter ((float) slider.getValue(), juce::sendNotification); };

            for (auto* l : { &nameLabel, &valueLabel })
            {
                addAndMakeVisible (l);
                l->setJustificationType (juce::Justification::centred);
                l->setInterceptsMouseClicks (false, false);
            }

            nameLabel.setFont (juce::FontOptions (12.0f));
            nameLabel.setColour (juce::Label::textColourId, PT::textPrimary);
            valueLabel.setFont (juce::FontOptions (11.0f));
            valueLabel.setColour (juce::Label::textColourId, PT::textSecondary);
            slider.addMouseListener (this, false);
        }

        std::function<void()> onRightClick;

        void setParam (te::AutomatableParameter* p, const juce::String& pluginName)
        {
            if (p != param.get())
            {
                param = p;

                if (p != nullptr)
                {
                    auto range = p->getValueRange();
                    slider.setRange (range.getStart(), range.getEnd(), 0.0);

                    if (auto def = p->getDefaultValue())
                        slider.setDoubleClickReturnValue (true, *def);
                }
            }

            slider.setEnabled (p != nullptr);
            nameLabel.setText (p != nullptr ? p->getParameterName() : juce::String ("--"), juce::dontSendNotification);
            nameLabel.setTooltip (p != nullptr ? pluginName + ": " + p->getParameterName() : juce::String());
            refresh();
        }

        void refresh()
        {
            if (param == nullptr)
            {
                valueLabel.setText ({}, juce::dontSendNotification);
                return;
            }

            if (! slider.isMouseButtonDown())
                slider.setValue (param->getCurrentValue(), juce::dontSendNotification);

            valueLabel.setText (param->getCurrentValueAsStringWithLabel(), juce::dontSendNotification);
        }

        void resized() override
        {
            auto r = getLocalBounds();
            nameLabel.setBounds (r.removeFromTop (18));
            valueLabel.setBounds (r.removeFromBottom (16));
            slider.setBounds (r.reduced (4));
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu() && onRightClick)
                onRightClick();
        }

    private:
        juce::Slider slider;
        juce::Label nameLabel, valueLabel;
        te::AutomatableParameter::Ptr param;
    };

    //==============================================================================
    class Window : public juce::DocumentWindow
    {
    public:
        Window (te::Edit& e, std::function<te::Track*()> getSelectedTrack)
            : juce::DocumentWindow ("Smart Controls", PT::panelBg, juce::DocumentWindow::closeButton)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new Content (e, std::move (getSelectedTrack)), true);
            setAlwaysOnTop (true);
            setResizable (true, false);
            centreWithSize (560, 210);
        }

        void closeButtonPressed() override   { setVisible (false); }

    private:
        struct Content : public juce::Component, private juce::Timer
        {
            Content (te::Edit& e, std::function<te::Track*()> getTrack) : edit (e), selectedTrack (std::move (getTrack))
            {
                addAndMakeVisible (title);
                title.setFont (juce::FontOptions (14.0f, juce::Font::bold));
                title.setColour (juce::Label::textColourId, PT::textPrimary);

                for (int i = 0; i < numSlots; ++i)
                {
                    auto* k = knobs.add (new Knob());
                    addAndMakeVisible (k);
                    k->onRightClick = [this, i] { showMapMenu (i); };
                }

                startTimerHz (10);
                timerCallback();
            }

            void paint (juce::Graphics& g) override   { g.fillAll (PT::panelBg); }

            void resized() override
            {
                auto r = getLocalBounds().reduced (8);
                title.setBounds (r.removeFromTop (22));
                r.removeFromTop (4);
                auto w = r.getWidth() / (numSlots / 2);
                auto top = r.removeFromTop (r.getHeight() / 2);

                for (int i = 0; i < numSlots; ++i)
                    knobs[i]->setBounds ((i < numSlots / 2 ? top : r).withX (r.getX() + (i % (numSlots / 2)) * w).withWidth (w));
            }

        private:
            te::Edit& edit;
            std::function<te::Track*()> selectedTrack;
            juce::Label title;
            juce::OwnedArray<Knob> knobs;
            juce::String lastSignature;

            void timerCallback() override
            {
                auto* track = selectedTrack ? selectedTrack() : nullptr;

                if (track == nullptr)
                {
                    title.setText ("Select a track: its main controls (instrument, EQ, compressor...) appear here", juce::dontSendNotification);

                    // Not a row of dead knobs: none, until there's a track.
                    for (auto* k : knobs)
                    {
                        k->setParam (nullptr, {});
                        k->setVisible (false);
                    }

                    lastSignature = {};
                    return;
                }

                auto params = resolve (*track);

                for (auto* k : knobs)
                    if (! k->isVisible())
                        k->setVisible (true);

                // Re-map only when the mapping changed; otherwise just follow values.
                juce::String sig = track->itemID.toString();

                for (auto* p : params)
                    sig << "|" << (p != nullptr ? p->getFullName() : juce::String());

                if (sig != lastSignature)
                {
                    lastSignature = sig;
                    title.setText ("Smart Controls -- " + track->getName(), juce::dontSendNotification);

                    for (int i = 0; i < numSlots; ++i)
                    {
                        auto* p = params[(size_t) i];
                        knobs[i]->setParam (p, p != nullptr ? p->getPlugin()->getName() : juce::String());
                    }
                }

                for (auto* k : knobs)
                    k->refresh();
            }

            void showMapMenu (int slot)
            {
                auto* track = selectedTrack ? selectedTrack() : nullptr;

                if (track == nullptr)
                    return;

                juce::PopupMenu menu;
                menu.addSectionHeader ("Knob " + juce::String (slot + 1));
                menu.addItem (1, "Auto", true, ! findMapping (*track, slot).isValid());
                menu.addSeparator();

                juce::Array<std::pair<te::Plugin::Ptr, te::AutomatableParameter::Ptr>> choices;

                for (auto* plugin : getCandidatePlugins (*track))
                {
                    juce::PopupMenu sub;

                    for (auto* param : plugin->getAutomatableParameters())
                    {
                        if (choices.size() >= 2000)
                            break;

                        choices.add ({ plugin, param });
                        sub.addItem (100 + choices.size() - 1, param->getParameterName());
                    }

                    menu.addSubMenu (plugin == TrackStacks::getVolumePlugin (*track) ? juce::String ("Fader") : plugin->getName(), sub);
                }

                te::Track::Ptr trackPtr (track);

                menu.showMenuAsync (juce::PopupMenu::Options(), [trackPtr, slot, choices] (int result)
                {
                    if (result == 0)
                        return;

                    trackPtr->edit.getUndoManager().beginNewTransaction ("Map Smart Control");

                    if (result == 1)
                        setMapping (*trackPtr, slot, nullptr, nullptr);
                    else if (result - 100 < choices.size())
                        setMapping (*trackPtr, slot, choices[result - 100].first.get(), choices[result - 100].second.get());
                });
            }
        };
    };
}
