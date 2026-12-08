#include "CueMixes.h"
#include "Routing.h"
#include "TrackStacks.h"
#include "MonitorSection.h"
#include "EngineHelpers.h"
#include "pt/PTColours.h"

namespace CueMixes
{
static const juce::Identifier cueProperty ("tonematicCue");

bool isCue (const te::Track& t)   { return (bool) t.state.getProperty (cueProperty, false); }

juce::Array<te::AudioTrack*> getCues (te::Edit& edit)
{
    juce::Array<te::AudioTrack*> cues;

    for (auto* t : te::getAudioTracks (edit))
        if (isCue (*t))
            cues.add (t);

    return cues;
}

juce::Array<te::AudioTrack*> getSources (te::Edit& edit)
{
    juce::Array<te::AudioTrack*> sources;

    for (auto* t : te::getAudioTracks (edit))
        if (! isCue (*t))
            sources.add (t);

    return sources;
}

te::AuxSendPlugin* getSend (te::Track& source, te::AudioTrack& cue)
{
    auto sends = Routing::getSends (source, cue);
    return sends.isEmpty() ? nullptr : sends.getFirst();
}

te::AuxSendPlugin* getOrCreateSend (te::Track& source, te::AudioTrack& cue)
{
    if (auto* s = getSend (source, cue))
        return s;

    return dynamic_cast<te::AuxSendPlugin*> (Routing::addSend (source, cue, true));
}

void copyMainMix (te::AudioTrack& cue)
{
    for (auto* source : getSources (cue.edit))
        if (auto* send = getOrCreateSend (*source, cue))
        {
            // (Talkback's fader is always down: it goes to the cues at full level.)
            auto* fader = TrackStacks::getVolumePlugin (*source);
            send->setGainDb (fader != nullptr && ! MonitorSection::isTalkbackTrack (*source) ? fader->getVolumeDb() : 0.0f);
            send->setMute (source->isMuted (false));
        }
}

te::AudioTrack* addCue (te::Edit& edit, const juce::String& name)
{
    edit.getUndoManager().beginNewTransaction ("New Cue Mix");

    auto track = edit.insertNewAudioTrack (te::TrackInsertPoint (nullptr, te::getAllTracks (edit).getLast()), nullptr);

    if (track == nullptr)
        return nullptr;

    track->setName ("Cue - " + name);
    track->state.setProperty (cueProperty, true, &edit.getUndoManager());
    track->setColour (juce::Colour (0xff6a8f9e));
    Routing::getOrCreateReceiveBus (*track);

    // Its own output: the second output pair if there is one (the first is the speakers).
    auto outputs = getOutputNames (edit.engine);

    if (outputs.size() > 1)
        setOutput (*track, outputs[1]);

    copyMainMix (*track);
    edit.restartPlayback();
    return track.get();
}

void removeCue (te::AudioTrack& cue)
{
    auto& edit = cue.edit;
    edit.getUndoManager().beginNewTransaction ("Delete Cue Mix");

    for (auto* source : getSources (edit))
        Routing::removeSends (*source, cue);

    edit.deleteTrack (&cue);
}

juce::StringArray getOutputNames (te::Engine& engine)
{
    juce::StringArray names;
    auto& dm = engine.getDeviceManager();

    for (int i = 0; i < dm.getNumWaveOutDevices(); ++i)
        if (auto* d = dm.getWaveOutDevice (i); d != nullptr && d->isEnabled())
            names.add (d->getName());

    return names;
}

juce::String getOutputName (te::AudioTrack& cue)
{
    auto& out = cue.getOutput();

    if (out.outputsToNone())
        return "None";

    if (out.getDestinationTrack() != nullptr)
        return "> " + out.getDestinationTrack()->getName();

    return out.getOutputName();
}

void setOutput (te::AudioTrack& cue, const juce::String& deviceName)
{
    auto& dm = cue.edit.engine.getDeviceManager();

    for (int i = 0; i < dm.getNumWaveOutDevices(); ++i)
        if (auto* d = dm.getWaveOutDevice (i); d != nullptr && d->getName() == deviceName)
            cue.getOutput().setOutputToDeviceID (d->getDeviceID());

    cue.edit.restartPlayback();
}

//==============================================================================
namespace
{
    // One track's send into the cue: name, fader, mute.
    struct SendStrip : public juce::Component
    {
        SendStrip (te::Track& s, te::AudioTrack& c) : source (s), cue (c)
        {
            addAndMakeVisible (name);
            name.setText (source.getName(), juce::dontSendNotification);
            name.setJustificationType (juce::Justification::centred);
            name.setFont (juce::FontOptions (11.0f, juce::Font::bold));
            name.setColour (juce::Label::backgroundColourId, PT::trackColourFor (source.getColour(), AtijEngine::trackColourSeed (source)).darker (0.3f));

            addAndMakeVisible (fader);
            fader.setSliderStyle (juce::Slider::LinearVertical);
            fader.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 60, 16);
            fader.setRange (-60.0, 6.0, 0.1);
            fader.setSkewFactorFromMidPoint (-12.0);
            fader.setDoubleClickReturnValue (true, 0.0);
            fader.textFromValueFunction = [] (double v) { return v <= -59.9 ? juce::String ("-inf") : juce::String (v, 1) + " dB"; };
            fader.onDragStart = [this] { cue.edit.getUndoManager().beginNewTransaction ("Cue Send Level"); };
            fader.onValueChange = [this]
            {
                if (auto* send = getOrCreateSend (source, cue))
                    send->setGainDb (fader.getValue() <= -59.9 ? -100.0f : (float) fader.getValue());
            };

            addAndMakeVisible (mute);
            mute.setClickingTogglesState (false);
            mute.setTooltip ("Take " + source.getName() + " out of this cue mix");
            mute.onClick = [this]
            {
                if (auto* send = getOrCreateSend (source, cue))
                {
                    cue.edit.getUndoManager().beginNewTransaction ("Cue Send Mute");
                    send->setMute (! send->isMute());
                }

                refresh();
            };

            refresh();
        }

        void refresh()
        {
            auto* send = getSend (source, cue);
            const auto db = send != nullptr ? send->getGainDb() : -100.0f;

            if (! fader.isMouseButtonDown())
                fader.setValue (juce::jmax (-60.0f, db), juce::dontSendNotification);

            const bool muted = send != nullptr && send->isMute();
            mute.setColour (juce::TextButton::buttonColourId, muted ? PT::muteLit : PT::muteDim);
            fader.setAlpha (send == nullptr || muted ? 0.5f : 1.0f);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (2);
            name.setBounds (r.removeFromTop (20));
            r.removeFromTop (2);
            mute.setBounds (r.removeFromBottom (20).reduced (8, 0));
            r.removeFromBottom (2);
            fader.setBounds (r);
        }

        te::Track& source;
        te::AudioTrack& cue;
        juce::Label name;
        juce::Slider fader;
        juce::TextButton mute { "M" };
    };

    class Content : public juce::Component, private juce::Timer
    {
    public:
        explicit Content (te::Edit& e) : edit (e)
        {
            for (auto* c : { &newButton, &renameButton, &deleteButton, &copyButton })
                addAndMakeVisible (*c);

            addAndMakeVisible (cueBox);
            addAndMakeVisible (outputBox);
            addAndMakeVisible (outputLabel);
            addAndMakeVisible (levelLabel);
            addAndMakeVisible (level);
            addAndMakeVisible (viewport);
            viewport.setViewedComponent (&strips, false);
            viewport.setScrollBarsShown (false, true);

            outputLabel.setText ("Output", juce::dontSendNotification);
            levelLabel.setText ("Level", juce::dontSendNotification);
            level.setSliderStyle (juce::Slider::LinearHorizontal);
            level.setTextBoxStyle (juce::Slider::TextBoxRight, false, 60, 18);
            level.setRange (-60.0, 6.0, 0.1);
            level.setDoubleClickReturnValue (true, 0.0);
            level.onDragStart = [this] { edit.getUndoManager().beginNewTransaction ("Cue Level"); };
            level.onValueChange = [this]
            {
                if (auto* cue = current())
                    if (auto* v = TrackStacks::getVolumePlugin (*cue))
                        v->setVolumeDb ((float) level.getValue());
            };

            newButton.onClick = [this] { askName ({}, true); };
            renameButton.onClick = [this] { if (auto* c = current()) askName (c->getName().fromFirstOccurrenceOf ("Cue - ", false, false), false); };
            deleteButton.onClick = [this] { if (auto* c = current()) { removeCue (*c); rebuild(); } };
            copyButton.onClick = [this]
            {
                if (auto* c = current())
                {
                    edit.getUndoManager().beginNewTransaction ("Copy Main Mix to Cue");
                    copyMainMix (*c);
                    rebuild();
                }
            };
            copyButton.setTooltip ("Set every send to its track's main fader level (and mute)");

            cueBox.onChange = [this] { selected = cueBox.getSelectedItemIndex(); rebuild(); };
            outputBox.onChange = [this]
            {
                if (auto* c = current(); c != nullptr && outputBox.getSelectedItemIndex() >= 0)
                    setOutput (*c, outputBox.getText());
            };

            setSize (760, 420);
            rebuild();
            startTimerHz (5);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (8);
            auto top = r.removeFromTop (26);
            cueBox.setBounds (top.removeFromLeft (180));
            top.removeFromLeft (6);

            for (auto* b : { &newButton, &renameButton, &deleteButton })
            {
                b->setBounds (top.removeFromLeft (78));
                top.removeFromLeft (4);
            }

            copyButton.setBounds (top.removeFromRight (130));
            r.removeFromTop (6);
            auto second = r.removeFromTop (24);
            outputLabel.setBounds (second.removeFromLeft (50));
            outputBox.setBounds (second.removeFromLeft (220));
            second.removeFromLeft (16);
            levelLabel.setBounds (second.removeFromLeft (40));
            level.setBounds (second.removeFromLeft (260));
            r.removeFromTop (8);
            viewport.setBounds (r);
            strips.setSize (juce::jmax (r.getWidth(), stripList.size() * 76), r.getHeight() - 14);

            for (int i = 0; i < stripList.size(); ++i)
                stripList[i]->setBounds (i * 76, 0, 74, strips.getHeight());
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (PT::panelBg);

            if (current() == nullptr)
            {
                g.setColour (PT::textSecondary);
                g.drawText ("No cue mixes yet -- New Cue gives a player their own headphone mix on an output of your interface.",
                            getLocalBounds().withTrimmedTop (80), juce::Justification::centredTop);
            }
        }

    private:
        te::Edit& edit;
        juce::ComboBox cueBox, outputBox;
        juce::TextButton newButton { "New Cue..." }, renameButton { "Rename..." }, deleteButton { "Delete" }, copyButton { "Copy Main Mix" };
        juce::Label outputLabel, levelLabel;
        juce::Slider level;
        juce::Viewport viewport;
        juce::Component strips;
        juce::OwnedArray<SendStrip> stripList;
        int selected = 0;
        juce::String signature;

        te::AudioTrack* current()   { return getCues (edit)[selected]; }

        juce::String currentSignature()
        {
            juce::String s;

            for (auto* c : getCues (edit))
                s << c->getName() << c->itemID.toString() << ";";

            for (auto* t : getSources (edit))
                s << t->itemID.toString() << ",";

            return s + juce::String (getOutputNames (edit.engine).size());
        }

        void timerCallback() override
        {
            if (currentSignature() != signature)
                rebuild();

            for (auto* s : stripList)
                s->refresh();
        }

        void rebuild()
        {
            signature = currentSignature();
            auto cues = getCues (edit);
            selected = juce::jlimit (0, juce::jmax (0, cues.size() - 1), selected);

            cueBox.clear (juce::dontSendNotification);

            for (int i = 0; i < cues.size(); ++i)
                cueBox.addItem (cues[i]->getName(), i + 1);

            cueBox.setSelectedItemIndex (selected, juce::dontSendNotification);

            outputBox.clear (juce::dontSendNotification);
            stripList.clear();
            auto* cue = current();

            for (auto* c : { (juce::Component*) &renameButton, (juce::Component*) &deleteButton, (juce::Component*) &copyButton,
                             (juce::Component*) &outputBox, (juce::Component*) &level, (juce::Component*) &cueBox })
                c->setEnabled (cue != nullptr);

            if (cue != nullptr)
            {
                auto outputs = getOutputNames (edit.engine);

                for (int i = 0; i < outputs.size(); ++i)
                    outputBox.addItem (outputs[i], i + 1);

                const auto now = getOutputName (*cue);

                if (outputs.contains (now))
                    outputBox.setSelectedItemIndex (outputs.indexOf (now), juce::dontSendNotification);
                else
                    outputBox.setText (now, juce::dontSendNotification);

                if (auto* v = TrackStacks::getVolumePlugin (*cue))
                    level.setValue (v->getVolumeDb(), juce::dontSendNotification);

                for (auto* source : getSources (edit))
                    strips.addAndMakeVisible (stripList.add (new SendStrip (*source, *cue)));
            }

            resized();
            repaint();
        }

        void askName (const juce::String& current, bool isNew)
        {
            auto* w = new juce::AlertWindow (isNew ? "New Cue Mix" : "Rename Cue Mix", "Who is it for? (e.g. Drummer, Vocal, Band)", juce::MessageBoxIconType::NoIcon);
            w->addTextEditor ("n", isNew ? "Cue " + juce::String (getCues (edit).size() + 1) : current);
            w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            juce::Component::SafePointer<Content> safe (this);

            w->enterModalState (true, juce::ModalCallbackFunction::create ([w, safe, isNew] (int r)
            {
                const auto name = w->getTextEditorContents ("n").trim();

                if (safe == nullptr || r == 0 || name.isEmpty())
                    return;

                if (isNew)
                {
                    addCue (safe->edit, name);
                    safe->selected = getCues (safe->edit).size() - 1;
                }
                else if (auto* c = safe->current())
                {
                    safe->edit.getUndoManager().beginNewTransaction ("Rename Cue Mix");
                    c->setName ("Cue - " + name);
                }

                safe->rebuild();
            }), true);
        }
    };
}

Window::Window (te::Edit& edit)
    : juce::DocumentWindow ("Cue Mixes", PT::panelBg, juce::DocumentWindow::closeButton)
{
    setUsingNativeTitleBar (true);
    setContentOwned (new Content (edit), true);
    setResizable (true, false);
    centreWithSize (getWidth(), getHeight());
}

//==============================================================================
juce::String test (te::Edit& edit, std::function<float()> renderRmsDb)
{
    juce::String r;
    const auto png = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tonematic-tests").getChildFile ("cue-window.png");
    const auto mainMix = renderRmsDb();
    auto* cue = addCue (edit, "Drummer");

    if (cue == nullptr)
        return "no cue made\n";

    int sends = 0, pre = 0;

    for (auto* s : getSources (edit))
        if (auto* send = getSend (*s, *cue))
        {
            ++sends;
            pre += Routing::isPreFader (*send) ? 1 : 0;
        }

    r << cue->getName() << ": " << sends << " sends (" << pre << " pre-fader), output " << getOutputName (*cue)
      << "; outputs available: " << getOutputNames (edit.engine).size() << juce::newLine;

    // To hear it in a bounce, the cue plays into the master; then every main fader goes down.
    cue->getOutput().setOutputToDefaultDevice (false);
    edit.restartPlayback();
    const auto both = renderRmsDb();

    for (auto* s : getSources (edit))
        if (auto* v = TrackStacks::getVolumePlugin (*s))
            v->setVolumeDb (-100.0f);

    const auto cueOnly = renderRmsDb();

    // Every send muted but one; then that one too.
    auto sources = getSources (edit);

    for (int i = 1; i < sources.size(); ++i)
        if (auto* send = getSend (*sources[i], *cue))
            send->setMute (true);

    const auto oneTrack = renderRmsDb();

    if (auto* send = getSend (*sources[0], *cue))
        send->setMute (true);

    const auto none = renderRmsDb();

    // The window, with the Kick's send pulled down and the Snare's muted.
    {
        if (auto* send = getSend (*sources[0], *cue)) { send->setMute (false); send->setGainDb (-12.0f); }
        Content content (edit);
        juce::Image image (juce::Image::RGB, content.getWidth(), content.getHeight(), true, juce::SoftwareImageType());
        {
            juce::Graphics g (image);
            content.paintEntireComponent (g, true);
        }
        png.deleteFile();
        juce::FileOutputStream out (png);
        juce::PNGImageFormat().writeImageToStream (image, out);
    }

    auto db = [] (float v) { return juce::String (v, 1) + " dB"; };
    r << "main mix " << db (mainMix) << "; main + cue " << db (both) << "; main faders down, cue only " << db (cueOnly)
      << "; cue of " << sources[0]->getName() << " alone " << db (oneTrack) << "; every send muted " << db (none) << juce::newLine;
    return r;
}
}
