#include "MidiSync.h"
#include "pt/PTColours.h"

namespace MidiSync
{
static te::MidiOutputDevice* find (te::Engine& engine, const juce::String& name)
{
    auto& dm = engine.getDeviceManager();

    for (int i = 0; i < dm.getNumMidiOutDevices(); ++i)
        if (auto* d = dm.getMidiOutDevice (i); d != nullptr && d->getName() == name)
            return d;

    return nullptr;
}

juce::Array<Output> getOutputs (te::Engine& engine)
{
    juce::Array<Output> outputs;
    auto& dm = engine.getDeviceManager();

    for (int i = 0; i < dm.getNumMidiOutDevices(); ++i)
        if (auto* d = dm.getMidiOutDevice (i))
            outputs.add ({ d->getName(), d->isEnabled(), d->isSendingClock(), d->isSendingTimecode() });

    return outputs;
}

void setClock (te::Engine& engine, const juce::String& name, bool on)
{
    if (auto* d = find (engine, name))
        d->setSendingClock (on);
}

void setTimecode (te::Engine& engine, const juce::String& name, bool on)
{
    if (auto* d = find (engine, name); d != nullptr && d->isSendingTimecode() != on)
        d->flipSendingTimecode();
}

void setEnabled (te::Engine& engine, const juce::String& name, bool on)
{
    if (auto* d = find (engine, name))
        d->setEnabled (on);
}

//==============================================================================
namespace
{
    class Content : public juce::Component
    {
    public:
        Content (te::Engine& e, std::function<void()> restart) : engine (e), restartPlayback (std::move (restart))
        {
            addAndMakeVisible (info);
            info.setText ("Clock: tempo and song position for drum machines, sequencers, arpeggiators and pedals.\n"
                          "Timecode (MTC): hours:minutes:seconds:frames, for video or another recorder.",
                          juce::dontSendNotification);
            info.setColour (juce::Label::textColourId, PT::textSecondary);
            info.setJustificationType (juce::Justification::topLeft);

            for (auto& o : getOutputs (engine))
            {
                auto* row = rows.add (new Row());
                row->name = o.name;
                row->label.setText (o.name, juce::dontSendNotification);

                for (auto* b : { &row->enabled, &row->clock, &row->timecode })
                    addAndMakeVisible (*b);

                addAndMakeVisible (row->label);
                row->enabled.setToggleState (o.enabled, juce::dontSendNotification);
                row->clock.setToggleState (o.clock, juce::dontSendNotification);
                row->timecode.setToggleState (o.timecode, juce::dontSendNotification);

                row->enabled.onClick = [this, row] { MidiSync::setEnabled (engine, row->name, row->enabled.getToggleState()); changed(); };
                row->clock.onClick = [this, row]
                {
                    // Sending anything needs the port open.
                    if (row->clock.getToggleState() && ! row->enabled.getToggleState())
                    {
                        row->enabled.setToggleState (true, juce::dontSendNotification);
                        MidiSync::setEnabled (engine, row->name, true);
                    }

                    setClock (engine, row->name, row->clock.getToggleState());
                    changed();
                };
                row->timecode.onClick = [this, row]
                {
                    if (row->timecode.getToggleState() && ! row->enabled.getToggleState())
                    {
                        row->enabled.setToggleState (true, juce::dontSendNotification);
                        MidiSync::setEnabled (engine, row->name, true);
                    }

                    setTimecode (engine, row->name, row->timecode.getToggleState());
                    changed();
                };
            }

            setSize (600, 100 + juce::jmax (1, rows.size()) * 28 + 10);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (12);
            info.setBounds (r.removeFromTop (52));
            r.removeFromTop (26);   // (the column names)

            for (auto* row : rows)
            {
                auto line = r.removeFromTop (28);
                row->label.setBounds (line.removeFromLeft (260));
                row->enabled.setBounds (line.removeFromLeft (90));
                row->clock.setBounds (line.removeFromLeft (80));
                row->timecode.setBounds (line.removeFromLeft (110));
            }
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (PT::panelBg);
            g.setColour (PT::textSecondary);
            g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
            auto header = getLocalBounds().reduced (12).withTrimmedTop (56).removeFromTop (20);
            g.drawText ("MIDI OUTPUT", header.removeFromLeft (260), juce::Justification::centredLeft);
            g.drawText ("PORT ON", header.removeFromLeft (90), juce::Justification::centredLeft);
            g.drawText ("CLOCK", header.removeFromLeft (80), juce::Justification::centredLeft);
            g.drawText ("TIMECODE", header.removeFromLeft (110), juce::Justification::centredLeft);

            if (rows.isEmpty())
            {
                g.setFont (juce::FontOptions (13.0f));
                g.drawText ("No MIDI outputs found -- connect an interface or device and reopen this.",
                            getLocalBounds().withTrimmedTop (96), juce::Justification::centredTop);
            }
        }

    private:
        struct Row
        {
            juce::String name;
            juce::Label label;
            juce::ToggleButton enabled { "on" }, clock { "send" }, timecode { "send" };
        };

        te::Engine& engine;
        std::function<void()> restartPlayback;
        juce::Label info;
        juce::OwnedArray<Row> rows;

        void changed()
        {
            if (restartPlayback)
                restartPlayback();   // (the graph gains or loses the sync nodes)
        }
    };
}

void showDialog (te::Engine& engine, std::function<void()> restartPlayback)
{
    juce::DialogWindow::LaunchOptions o;
    o.dialogTitle = "MIDI Sync Out";
    o.content.setOwned (new Content (engine, std::move (restartPlayback)));
    o.dialogBackgroundColour = PT::panelBg;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.launchAsync();
}

//==============================================================================
juce::String test (te::Engine& engine)
{
    juce::String r;
    auto outputs = getOutputs (engine);
    r << outputs.size() << " MIDI output(s)" << juce::newLine;

    for (auto& o : outputs)
    {
        setClock (engine, o.name, true);
        setTimecode (engine, o.name, true);
        auto* d = find (engine, o.name);
        r << "  " << o.name << ": clock " << (d->isSendingClock() ? "on" : "OFF") << ", timecode " << (d->isSendingTimecode() ? "on" : "OFF");

        // Back as it was (these are the machine's device settings).
        setClock (engine, o.name, o.clock);
        setTimecode (engine, o.name, o.timecode);
        r << " -> restored: clock " << (d->isSendingClock() == o.clock ? "yes" : "NO") << ", timecode " << (d->isSendingTimecode() == o.timecode ? "yes" : "NO") << juce::newLine;
    }

    Content content (engine, {});
    content.setBounds (0, 0, content.getWidth(), content.getHeight());
    juce::Image image (juce::Image::RGB, content.getWidth(), content.getHeight(), true, juce::SoftwareImageType());
    {
        juce::Graphics g (image);
        content.paintEntireComponent (g, true);
    }
    auto png = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tonematic-tests").getChildFile ("midi-sync.png");
    png.deleteFile();
    juce::FileOutputStream out (png);
    juce::PNGImageFormat().writeImageToStream (image, out);
    return r;
}
}
