#include "MidiLearn.h"
#include "pt/PTColours.h"

namespace
{
    const juce::Identifier mapsType ("TONEMATIC_MIDI_MAP"), mapType ("MAP"),
                           chProp ("channel"), ccProp ("controller"), pluginProp ("plugin"), paramProp ("param");

    constexpr int numSlots = 16 * 129;   // channel x (CC 0-127 + pitch wheel)
    int slotOf (int channel, int controller)   { return (juce::jlimit (1, 16, channel) - 1) * 129 + juce::jlimit (0, 128, controller); }

    te::AutomatableParameter::Ptr resolve (te::Edit& edit, const juce::String& pluginID, const juce::String& paramID)
    {
        if (auto plugin = te::findPluginForID (edit, te::EditItemID::fromString (pluginID)))
            return plugin->getAutomatableParameterByID (paramID);

        return {};
    }

    juce::String nameOf (te::AutomatableParameter& p)
    {
        juce::String owner;

        if (auto* plugin = p.getPlugin())
        {
            if (auto* track = plugin->getOwnerTrack())
                owner = track->getName() + ": ";

            if (dynamic_cast<te::VolumeAndPanPlugin*> (plugin) == nullptr)
                owner << plugin->getName() << " ";
        }

        return owner + p.getParameterName();
    }

    juce::String controlName (int channel, int controller)
    {
        return (controller == MidiLearn::pitchWheel ? juce::String ("Pitch wheel") : "CC " + juce::String (controller)) + " (ch " + juce::String (channel) + ")";
    }

    //==============================================================================
    // "Move a control on your MIDI controller..." while a parameter is armed.
    class LearnWindow : public juce::DocumentWindow
    {
    public:
        explicit LearnWindow (const juce::String& paramName)
            : juce::DocumentWindow ("MIDI Learn", PT::panelBg, 0)
        {
            auto* content = new juce::Component();
            label.setText ("Move a knob, fader or the pitch wheel on your MIDI controller\nto control:  " + paramName,
                           juce::dontSendNotification);
            label.setColour (juce::Label::textColourId, PT::textPrimary);
            label.setJustificationType (juce::Justification::centred);
            content->addAndMakeVisible (label);
            cancel.onClick = [] { MidiLearn::disarm(); };
            content->addAndMakeVisible (cancel);
            content->setSize (420, 110);
            label.setBounds (10, 8, 400, 56);
            cancel.setBounds (160, 72, 100, 26);
            setContentOwned (content, true);
            setUsingNativeTitleBar (true);
            setAlwaysOnTop (true);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }

        juce::Label label;
        juce::TextButton cancel { "Cancel" };
    };

    //==============================================================================
    class Learner : public te::PhysicalMidiInputDevice::Listener,
                    private juce::Timer
    {
    public:
        Learner()
        {
            for (auto& v : values)
                v = -1;
        }

        te::Engine* engine = nullptr;
        te::Edit* edit = nullptr;
        std::vector<std::shared_ptr<te::MidiInputDevice>> attached;
        std::array<std::atomic<int>, numSlots> values;      // latest value 0..16383, -1 = nothing new
        std::atomic<int> learntSlot { -1 };
        te::AutomatableParameter::Ptr armed;
        std::function<void (juce::String)> onLearnt;
        std::unique_ptr<LearnWindow> window;
        int ticks = 0;

        void setEdit (te::Engine& e, te::Edit* newEdit)
        {
            if (newEdit == nullptr || &e != engine)
                detachAll();

            engine = &e;
            edit = newEdit;
            disarm();

            if (edit != nullptr)
            {
                attachAll();
                startTimerHz (60);
            }
            else
            {
                stopTimer();
            }
        }

        void attachAll()
        {
            if (engine == nullptr)
                return;

            for (auto& d : engine->getDeviceManager().getMidiInDevices())
                if (auto* physical = dynamic_cast<te::PhysicalMidiInputDevice*> (d.get()))
                    if (std::find (attached.begin(), attached.end(), d) == attached.end())
                    {
                        physical->addListener (this);
                        attached.push_back (d);
                    }
        }

        void detachAll()
        {
            for (auto& d : attached)
                if (auto* physical = dynamic_cast<te::PhysicalMidiInputDevice*> (d.get()))
                    physical->removeListener (this);

            attached.clear();
        }

        // MIDI thread.
        void handleIncomingMidiMessage (const juce::MidiMessage& m) override   { take (m); }

        void take (const juce::MidiMessage& m)
        {
            int slot = -1, value = 0;

            if (m.isController())
            {
                slot = slotOf (m.getChannel(), m.getControllerNumber());
                value = juce::roundToInt (m.getControllerValue() * 16383.0 / 127.0);
            }
            else if (m.isPitchWheel())
            {
                slot = slotOf (m.getChannel(), MidiLearn::pitchWheel);
                value = m.getPitchWheelValue();
            }

            if (slot < 0)
                return;

            values[(size_t) slot] = value;

            if (armed != nullptr)
                learntSlot = slot;
        }

        void arm (te::AutomatableParameter& p, std::function<void (juce::String)> callback)
        {
            armed = &p;
            onLearnt = std::move (callback);
            learntSlot = -1;
            window = std::make_unique<LearnWindow> (nameOf (p));
        }

        void disarm()
        {
            armed = nullptr;
            onLearnt = {};
            learntSlot = -1;
            window.reset();
        }

        juce::ValueTree mapsTree (bool create)
        {
            if (edit == nullptr)
                return {};

            return create ? edit->state.getOrCreateChildWithName (mapsType, nullptr) : edit->state.getChildWithName (mapsType);
        }

        void timerCallback() override   { applyPending(); }

        void applyPending()
        {
            if (edit == nullptr)
                return;

            if ((++ticks % 120) == 0)   // a controller plugged in later
                attachAll();

            // A control moved while armed: map it.
            if (const int slot = learntSlot.exchange (-1); slot >= 0 && armed != nullptr)
            {
                auto* plugin = armed->getPlugin();

                if (plugin != nullptr)
                {
                    const int channel = slot / 129 + 1, controller = slot % 129;
                    auto maps = mapsTree (true);

                    // One control drives one parameter, and a parameter follows one control.
                    for (int i = maps.getNumChildren(); --i >= 0;)
                    {
                        auto m = maps.getChild (i);
                        const bool sameControl = (int) m[chProp] == channel && (int) m[ccProp] == controller;
                        const bool sameParam = m[pluginProp].toString() == plugin->itemID.toString() && m[paramProp].toString() == armed->paramID;

                        if (sameControl || sameParam)
                            maps.removeChild (i, nullptr);
                    }

                    juce::ValueTree m (mapType);
                    m.setProperty (chProp, channel, nullptr);
                    m.setProperty (ccProp, controller, nullptr);
                    m.setProperty (pluginProp, plugin->itemID.toString(), nullptr);
                    m.setProperty (paramProp, armed->paramID, nullptr);
                    maps.appendChild (m, nullptr);

                    auto text = controlName (channel, controller) + "  ->  " + nameOf (*armed);
                    auto callback = onLearnt;
                    disarm();

                    if (callback)
                        callback (text);
                }
            }

            // Mapped controls: their latest values.
            auto maps = mapsTree (false);

            for (auto m : maps)
            {
                const int slot = slotOf ((int) m[chProp], (int) m[ccProp]);
                const int v = values[(size_t) slot].exchange (-1);

                if (v < 0)
                    continue;

                if (auto p = resolve (*edit, m[pluginProp].toString(), m[paramProp].toString()))
                    p->setNormalisedParameter ((float) v / 16383.0f, juce::sendNotification);
            }
        }
    };

    Learner& learner()
    {
        static Learner l;
        return l;
    }

    //==============================================================================
    class MappingsWindow : public juce::DocumentWindow,
                           private juce::ListBoxModel,
                           private juce::Timer
    {
    public:
        explicit MappingsWindow (te::Edit& e)
            : juce::DocumentWindow ("MIDI Learn Mappings", PT::panelBg, juce::DocumentWindow::closeButton), edit (&e)
        {
            auto* content = new juce::Component();
            list.setModel (this);
            list.setRowHeight (24);
            list.setColour (juce::ListBox::backgroundColourId, PT::recessedBg);
            content->addAndMakeVisible (list);
            remove.onClick = [this]
            {
                if (auto* ed = dynamic_cast<te::Edit*> (edit.get()); ed != nullptr && list.getSelectedRow() >= 0)
                    MidiLearn::removeMapping (*ed, list.getSelectedRow());
            };
            content->addAndMakeVisible (remove);
            hint.setText ("Right-click a fader, pan knob or plugin control > MIDI Learn to add one.", juce::dontSendNotification);
            hint.setColour (juce::Label::textColourId, PT::textDimmed);
            content->addAndMakeVisible (hint);
            content->setSize (520, 320);
            list.setBounds (8, 8, 504, 240);
            remove.setBounds (8, 256, 140, 26);
            hint.setBounds (8, 288, 504, 24);
            setContentOwned (content, true);
            setUsingNativeTitleBar (true);
            setResizable (false, false);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
            startTimerHz (4);
        }

        void closeButtonPressed() override   { juce::MessageManager::callAsync ([] { window().reset(); }); }

        static std::unique_ptr<MappingsWindow>& window()
        {
            static std::unique_ptr<MappingsWindow> w;
            return w;
        }

    private:
        te::Edit::WeakRef edit;
        juce::ListBox list;
        juce::TextButton remove { "Remove Selected" };
        juce::Label hint;
        juce::StringArray rows;

        int getNumRows() override   { return rows.size(); }

        void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
        {
            if (selected) g.fillAll (PT::toolSelected);
            g.setColour (PT::textPrimary);
            g.setFont (juce::FontOptions (13.0f));
            g.drawText (rows[row], 8, 0, w - 16, h, juce::Justification::centredLeft, true);
        }

        void timerCallback() override
        {
            auto* ed = dynamic_cast<te::Edit*> (edit.get());

            if (ed == nullptr)
                return closeButtonPressed();

            juce::StringArray now;
            for (auto& m : MidiLearn::getMappings (*ed))
                now.add (m.describe (*ed));

            if (now != rows)
            {
                rows = now;
                list.updateContent();
                list.repaint();
            }
        }
    };
}

//==============================================================================
juce::String MidiLearn::Mapping::describe (te::Edit& edit) const
{
    auto p = resolve (edit, pluginID, paramID);
    return controlName (channel, controller) + "  ->  " + (p != nullptr ? nameOf (*p) : juce::String ("(removed)"));
}

void MidiLearn::setEdit (te::Engine& engine, te::Edit* edit)
{
    if (edit == nullptr)
        MappingsWindow::window().reset();

    learner().setEdit (engine, edit);
}

void MidiLearn::arm (te::AutomatableParameter& p, std::function<void (juce::String)> onLearnt)   { learner().arm (p, std::move (onLearnt)); }
void MidiLearn::disarm()                     { learner().disarm(); }
bool MidiLearn::isArmed()                    { return learner().armed != nullptr; }
juce::String MidiLearn::getArmedName()       { return learner().armed != nullptr ? nameOf (*learner().armed) : juce::String(); }
void MidiLearn::handleMessage (const juce::MidiMessage& m)   { learner().take (m); }
void MidiLearn::applyPendingNow()            { learner().applyPending(); }

juce::Array<MidiLearn::Mapping> MidiLearn::getMappings (te::Edit& edit)
{
    juce::Array<Mapping> result;

    for (auto m : edit.state.getChildWithName (mapsType))
        result.add ({ (int) m[chProp], (int) m[ccProp], m[pluginProp].toString(), m[paramProp].toString() });

    return result;
}

void MidiLearn::removeMapping (te::Edit& edit, int index)
{
    auto maps = edit.state.getChildWithName (mapsType);

    if (juce::isPositiveAndBelow (index, maps.getNumChildren()))
        maps.removeChild (index, nullptr);
}

void MidiLearn::removeMappingsFor (te::AutomatableParameter& p)
{
    auto* plugin = p.getPlugin();

    if (plugin == nullptr)
        return;

    auto maps = plugin->edit.state.getChildWithName (mapsType);

    for (int i = maps.getNumChildren(); --i >= 0;)
        if (maps.getChild (i)[pluginProp].toString() == plugin->itemID.toString() && maps.getChild (i)[paramProp].toString() == p.paramID)
            maps.removeChild (i, nullptr);
}

bool MidiLearn::isMapped (te::AutomatableParameter& p)
{
    auto* plugin = p.getPlugin();

    if (plugin == nullptr)
        return false;

    for (auto m : plugin->edit.state.getChildWithName (mapsType))
        if (m[pluginProp].toString() == plugin->itemID.toString() && m[paramProp].toString() == p.paramID)
            return true;

    return false;
}

void MidiLearn::addToMenu (juce::PopupMenu& menu, te::AutomatableParameter& p)
{
    te::AutomatableParameter::Ptr param (&p);
    menu.addItem ("MIDI Learn: " + p.getParameterName() + "...", [param] { MidiLearn::arm (*param); });

    if (isMapped (p))
        menu.addItem ("Forget MIDI Control", [param] { MidiLearn::removeMappingsFor (*param); });
}

void MidiLearn::showMappingsWindow (te::Edit& edit)
{
    auto& w = MappingsWindow::window();

    if (w != nullptr)
        w->toFront (true);
    else
        w = std::make_unique<MappingsWindow> (edit);
}
