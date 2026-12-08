#pragma once

#include <JuceHeader.h>
#include "ui/HardwareStyle.h"
#include "LatencyCheck.h"

namespace te = tracktion;

// Measuring a hardware insert's real round trip: clicks out of its send,
// timed coming back on its return -- through the gear, so its own delay
// (a digital processor, the Eleven Rack's DSP) counts too. The engine
// already allows for what the driver reports; the rest becomes the trim.
namespace HardwareInsertPing
{
    // The interface channels behind one of the insert's device names (empty: not an audio device).
    inline std::vector<int> channelsOf (te::Engine& engine, const juce::String& deviceName, bool input)
    {
        auto& dm = engine.getDeviceManager();
        std::vector<int> result;

        auto add = [&result] (const te::ChannelConfiguration& channels)
        {
            for (auto& c : channels)
                if (c.indexInDevice >= 0)
                    result.push_back (c.indexInDevice);
        };

        if (input)
        {
            for (int i = 0; i < dm.getNumWaveInDevices(); ++i)
                if (auto* d = dm.getWaveInDevice (i); d != nullptr && d->getName() == deviceName)
                    add (d->getChannels());
        }
        else
        {
            for (int i = 0; i < dm.getNumWaveOutDevices(); ++i)
                if (auto* d = dm.getWaveOutDevice (i); d != nullptr && d->getName() == deviceName)
                    add (d->getChannels());
        }

        return result;
    }

    // Sets the trim (one undo step) and rebuilds playback, so the delay
    // compensation takes it at once.
    inline void setTrim (te::InsertPlugin& plugin, double ms, const juce::String& undoName)
    {
        plugin.edit.getUndoManager().beginNewTransaction (undoName);
        plugin.manualAdjustMs = std::round (ms * 10.0) / 10.0;
        plugin.edit.restartPlayback();
    }
}

// The window for a hardware insert (PT's I/O insert, Reaper's ReaInsert,
// Tracktion's Insert plugin): the track's audio goes out of an interface
// output to outboard gear (or an amp for reamping, or the Eleven Rack) and
// comes back on an input, in the insert's place. Picks the send output and
// the return input, and a latency trim on top of the device latency the
// engine already allows for.
class HardwareInsertEditor : public te::Plugin::EditorComponent,
                             private juce::Timer
{
public:
    explicit HardwareInsertEditor (te::InsertPlugin& p) : plugin (p)
    {
        juce::StringArray aliases;
        juce::BigInteger hasAudio, hasMidi;

        for (auto forInput : { false, true })
        {
            auto& box = forInput ? returnBox : sendBox;
            auto& names = forInput ? inputNames : outputNames;
            names.clearQuick();
            aliases.clearQuick();
            te::InsertPlugin::getPossibleDeviceNames (plugin.engine, names, aliases, hasAudio, hasMidi, forInput);

            box.addItem ("(none)", 1);

            for (int i = 0; i < names.size(); ++i)
                box.addItem (aliases[i].isNotEmpty() && aliases[i] != names[i] ? aliases[i] + "  (" + names[i] + ")" : names[i], i + 2);

            const auto current = forInput ? plugin.inputDevice.get() : plugin.outputDevice.get();
            box.setSelectedId (names.contains (current) ? names.indexOf (current) + 2 : 1, juce::dontSendNotification);
            box.onChange = [this, forInput]
            {
                auto& b = forInput ? returnBox : sendBox;
                auto& n = forInput ? inputNames : outputNames;
                const auto name = b.getSelectedId() > 1 ? n[b.getSelectedId() - 2] : juce::String();
                plugin.edit.getUndoManager().beginNewTransaction ("Hardware Insert");

                if (forInput) plugin.inputDevice = name;
                else          plugin.outputDevice = name;
            };
            addAndMakeVisible (box);
        }

        for (auto* l : { &sendLabel, &returnLabel, &trimLabel, &latencyLabel })
        {
            HardwareStyle::styleCaption (*l);
            addAndMakeVisible (*l);
        }

        latencyLabel.setJustificationType (juce::Justification::centredLeft);
        trim.setSliderStyle (juce::Slider::LinearHorizontal);
        trim.setRange (-50.0, 150.0, 0.1);   // (outboard digital gear can add a lot)
        trim.setTextValueSuffix (" ms");
        trim.setTextBoxStyle (juce::Slider::TextBoxRight, false, 70, 20);
        trim.setValue (plugin.manualAdjustMs.get(), juce::dontSendNotification);
        trim.setTooltip ("Added to the latency the engine allows for: + if the return still arrives late (hits behind the beat), - if early");
        trim.onValueChange = [this] { plugin.manualAdjustMs = trim.getValue(); };
        trim.onDragStart = [this] { plugin.edit.getUndoManager().beginNewTransaction ("Hardware Insert Latency"); };
        trim.onDragEnd = [this] { plugin.edit.restartPlayback(); };   // (the compensation follows)
        addAndMakeVisible (trim);

        pingButton.setTooltip ("Sends eight clicks out of the send and times them coming back on the return, "
                               "through your gear -- and sets the trim to what the driver doesn't report");
        pingButton.onClick = [this] { askToPing(); };
        addAndMakeVisible (pingButton);

        setSize (440, 260);
        startTimerHz (2);
        timerCallback();
    }

    bool allowWindowResizing() override                        { return false; }
    juce::ComponentBoundsConstrainer* getBoundsConstrainer() override   { return nullptr; }

    void paint (juce::Graphics& g) override
    {
        HardwareStyle::drawPanel (g, getLocalBounds(), "HARDWARE INSERT", "outboard / reamping",
                                  HardwareStyle::accentFor ("Utility"));
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (18).withTrimmedTop (HardwareStyle::panelHeaderHeight);

        for (auto [label, control] : { std::pair<juce::Label*, juce::Component*> { &sendLabel, &sendBox }, { &returnLabel, &returnBox },
                                       { &trimLabel, &trim } })
        {
            auto line = r.removeFromTop (30);
            label->setBounds (line.removeFromLeft (110));
            control->setBounds (line.reduced (0, 3));
            r.removeFromTop (6);
        }

        auto bottom = r.removeFromTop (28);
        pingButton.setBounds (bottom.removeFromRight (90).reduced (0, 2));
        latencyLabel.setBounds (bottom.withTrimmedRight (8));
    }

private:
    te::InsertPlugin& plugin;
    juce::StringArray outputNames, inputNames;
    juce::ComboBox sendBox, returnBox;
    juce::Slider trim;
    juce::TextButton pingButton { "Ping" };
    juce::Label sendLabel { {}, "SEND TO" }, returnLabel { {}, "RETURN FROM" }, trimLabel { {}, "LATENCY TRIM" }, latencyLabel;
    bool pinging = false;

    void timerCallback() override
    {
        const bool ready = plugin.outputDevice.get().isNotEmpty() && plugin.inputDevice.get().isNotEmpty();
        pingButton.setEnabled (ready && ! pinging);

        if (std::abs (trim.getValue() - plugin.manualAdjustMs.get()) > 0.001)   // (undo, or a ping)
            trim.setValue (plugin.manualAdjustMs.get(), juce::dontSendNotification);

        latencyLabel.setText (pinging ? juce::String ("Pinging -- listening for the clicks...")
                              : ready ? "Compensating " + juce::String (plugin.getLatencySeconds() * 1000.0, 1) + " ms round trip"
                                      : "Pick an output and an input -- until then the track passes straight through",
                              juce::dontSendNotification);
    }

    void askToPing()
    {
        auto& engine = plugin.engine;
        const auto outs = HardwareInsertPing::channelsOf (engine, plugin.outputDevice, false);
        const auto ins = HardwareInsertPing::channelsOf (engine, plugin.inputDevice, true);

        if (outs.empty() || ins.empty())
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Ping",
                                                    "The ping needs an audio output for the send and an audio input for the return.");
            return;
        }

        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Ping the Hardware Insert",
                                            "Eight short clicks (-6 dBFS) go out of " + plugin.outputDevice.get() + " and are timed coming back on "
                                            + plugin.inputDevice.get() + ".\n\nConnect the gear as you'll use it, and turn the amp or monitors down -- "
                                            "the clicks are loud through a guitar amp. Playback stops while it listens (about 4 s).",
                                            "Ping", "Cancel", nullptr,
                                            juce::ModalCallbackFunction::create ([sp = juce::Component::SafePointer<HardwareInsertEditor> (this), outs, ins] (int ok)
                                            {
                                                if (ok == 1 && sp != nullptr)
                                                    sp->ping (outs, ins);
                                            }));
    }

    void ping (std::vector<int> outs, std::vector<int> ins)
    {
        plugin.edit.getTransport().stop (false, false);
        pinging = true;
        timerCallback();

        // The plugin is kept alive (and the editor checked) until the clicks are back.
        te::Plugin::Ptr keep (&plugin);
        auto pinger = std::make_shared<std::unique_ptr<LatencyCheck::Pinger>>();
        *pinger = std::make_unique<LatencyCheck::Pinger> (plugin.engine.getDeviceManager().deviceManager,
            [pinger, keep, sp = juce::Component::SafePointer<HardwareInsertEditor> (this)] (LatencyCheck::Result r)
            {
                juce::MessageManager::callAsync ([pinger] { pinger->reset(); });

                if (sp != nullptr)
                    sp->pinging = false;

                if (! r.ok)
                {
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Ping",
                                                            r.error.replace ("an output wired to an input (or the interface's loopback on)",
                                                                             "the gear connected between the send and the return"));
                    return;
                }

                auto* insert = dynamic_cast<te::InsertPlugin*> (keep.get());

                if (insert == nullptr)
                    return;

                const auto before = insert->manualAdjustMs.get();
                HardwareInsertPing::setTrim (*insert, r.extraMs(), "Hardware Insert Ping");

                juce::String msg;
                msg << "Round trip through the gear: " << juce::String (r.roundTripSamples * 1000.0 / r.sampleRate, 2) << " ms ("
                    << r.roundTripSamples << " samples, " << r.pings << " clicks). The driver reports "
                    << juce::String (r.reportedSamples * 1000.0 / r.sampleRate, 2) << " ms.\n\nTrim set to "
                    << juce::String (insert->manualAdjustMs.get(), 1) << " ms (was " << juce::String (before, 1)
                    << " ms): the return now lines up with the rest of the mix. Undo puts it back.";
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Ping", msg);

                if (sp != nullptr)
                    sp->timerCallback();
            },
            std::move (outs), std::move (ins));
    }
};
