#pragma once

#include <JuceHeader.h>
#include "pt/PTColours.h"
#include "HuiControlSurface.h"

namespace te = tracktion;

// Hardware control surfaces: Tracktion's Mackie Control driver (MCU, plus
// XT extenders), which most fader controllers speak in their "MCU mode"
// (Behringer X-Touch, iCON, PreSonus FaderPort, Icon, Nektar...), and
// ToneMatic's own HUI driver (HuiControlSurface.h) for surfaces that only
// speak Pro Tools' HUI. Faders, pans, mute/solo/arm, transport and the jog
// wheel follow the open session. Options > Control Surface... picks the
// protocol and its MIDI in and out; Tracktion keeps the choice in the app's
// settings.
namespace ControlSurfaces
{
    inline te::ExternalController* findMackie (te::Engine& engine)
    {
        for (auto* c : engine.getExternalControllerManager().getControllers())
            if (c->getName().containsIgnoreCase ("Mackie") && ! c->getName().containsIgnoreCase ("XT"))
                return c;

        return nullptr;
    }

    inline te::ExternalController* findHui (te::Engine& engine)
    {
        for (auto* c : engine.getExternalControllerManager().getControllers())
            if (c->getControlSurfaceIfType<HuiControlSurface>() != nullptr)
                return c;

        return nullptr;
    }

    // Once, at start-up (Tracktion's manager only makes its own types).
    inline void addHui (te::Engine& engine)
    {
        if (findHui (engine) == nullptr)
        {
            auto& ecm = engine.getExternalControllerManager();
            ecm.addControlSurface (new HuiControlSurface (ecm));
        }
    }

    class Panel : public juce::Component
    {
    public:
        explicit Panel (te::Engine& e) : engine (e)
        {
            auto& dm = engine.getDeviceManager();

            for (auto& d : dm.getMidiInDevices())
                if (dynamic_cast<te::PhysicalMidiInputDevice*> (d.get()) != nullptr)
                    inputs.add (d->getName());

            for (int i = 0; i < dm.getNumMidiOutDevices(); ++i)
                if (auto* d = dm.getMidiOutDevice (i))
                    outputs.add (d->getName());

            auto* mackie = findMackie (engine);
            auto* hui = findHui (engine);
            auto* current = hui != nullptr && hui->isEnabled() ? hui : mackie;

            addAndMakeVisible (protocolBox);
            protocolBox.addItem ("Off", 1);
            protocolBox.addItem ("Mackie Control (MCU)", 2);
            protocolBox.addItem ("HUI (Pro Tools protocol)", 3);
            protocolBox.setItemEnabled (2, mackie != nullptr);
            protocolBox.setItemEnabled (3, hui != nullptr);
            protocolBox.setSelectedId (hui != nullptr && hui->isEnabled() ? 3 : mackie != nullptr && mackie->isEnabled() ? 2 : 1,
                                       juce::dontSendNotification);
            protocolBox.onChange = [this] { updateNote(); };

            for (auto* box : { &inBox, &outBox })
            {
                addAndMakeVisible (box);
                box->addItem ("(none)", 1);
            }

            inBox.addItemList (inputs, 2);
            outBox.addItemList (outputs, 2);
            inBox.setSelectedId (current != nullptr ? inputs.indexOf (current->getMidiInputDevice (0)) + 2 : 1, juce::dontSendNotification);
            outBox.setSelectedId (current != nullptr ? outputs.indexOf (current->getBackChannelDevice (0)) + 2 : 1, juce::dontSendNotification);

            if (inBox.getSelectedId() == 0) inBox.setSelectedId (1, juce::dontSendNotification);
            if (outBox.getSelectedId() == 0) outBox.setSelectedId (1, juce::dontSendNotification);

            for (auto* l : { &protocolLabel, &inLabel, &outLabel, &note })
            {
                addAndMakeVisible (l);
                l->setColour (juce::Label::textColourId, PT::textSecondary);
            }

            note.setFont (juce::FontOptions (12.5f));
            note.setMinimumHorizontalScale (1.0f);   // (wrapped onto lines, not squeezed into one)
            note.setJustificationType (juce::Justification::topLeft);
            updateNote();

            addAndMakeVisible (applyButton);
            applyButton.onClick = [this] { apply(); };

            setSize (480, 250);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (14);
            auto row = r.removeFromTop (26);
            protocolLabel.setBounds (row.removeFromLeft (90));
            protocolBox.setBounds (row);
            r.removeFromTop (8);
            row = r.removeFromTop (26);
            inLabel.setBounds (row.removeFromLeft (90));
            inBox.setBounds (row);
            r.removeFromTop (6);
            row = r.removeFromTop (26);
            outLabel.setBounds (row.removeFromLeft (90));
            outBox.setBounds (row);
            r.removeFromTop (8);
            applyButton.setBounds (r.removeFromBottom (28).removeFromRight (90));
            note.setBounds (r);
        }

    private:
        void updateNote()
        {
            note.setText (protocolBox.getSelectedId() == 3
                            ? "Set the controller to its HUI mode. Its faders (motorised ones follow the session), V-pots (pan), "
                              "select / mute / solo / record buttons, scribble strips, meters, transport, bank and channel buttons "
                              "and jog wheel then work with this session."
                            : protocolBox.getSelectedId() == 2
                                ? "Set the controller to its Mackie Control / MCU mode. Its faders, pans, mute / solo / record "
                                  "buttons, transport and jog wheel then follow this session."
                                : "No control surface. (Mackie Control suits most current controllers; HUI is for ones "
                                  "that only speak Pro Tools' protocol.)",
                          juce::dontSendNotification);
        }

        void apply()
        {
            // One protocol at a time (two drivers on one port would both answer). A MIDI
            // surface is "on" when it has a MIDI input -- Tracktion ignores setEnabled for
            // them -- so the others' ports are cleared.
            const int chosen = protocolBox.getSelectedId();
            const auto in = inBox.getSelectedId() > 1 ? inputs[inBox.getSelectedId() - 2] : juce::String();
            const auto out = outBox.getSelectedId() > 1 ? outputs[outBox.getSelectedId() - 2] : juce::String();
            auto& ecm = engine.getExternalControllerManager();

            for (auto [controller, id] : { std::pair { findMackie (engine), 2 }, std::pair { findHui (engine), 3 } })
            {
                if (controller == nullptr)
                    continue;

                controller->setMidiInputDevice (0, chosen == id ? in : juce::String());
                controller->setBackChannelDevice (0, chosen == id ? out : juce::String());

                // Switched on with a session open: it follows that session now, not at
                // the next one (the manager only tells surfaces that were already on).
                if (chosen == id)
                {
                    controller->currentEditChanged (engine.getUIBehaviour().getCurrentlyFocusedEdit());
                    controller->currentSelectionManagerChanged (ecm.getSelectionManager());
                }
            }

            if (auto* w = findParentComponentOfClass<juce::DialogWindow>())
                w->exitModalState (1);
        }

        te::Engine& engine;
        juce::StringArray inputs, outputs;
        juce::ComboBox protocolBox, inBox, outBox;
        juce::Label protocolLabel { {}, "Protocol" }, inLabel { {}, "MIDI In" }, outLabel { {}, "MIDI Out" }, note;
        juce::TextButton applyButton { "OK" };
    };

    inline void showDialog (te::Engine& engine)
    {
        juce::DialogWindow::LaunchOptions o;
        o.content.setOwned (new Panel (engine));
        o.dialogTitle = "Control Surface";
        o.dialogBackgroundColour = PT::panelBg;
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = false;
        o.launchAsync();
    }
}
