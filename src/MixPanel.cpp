#include "StartupProfile.h"
#include "MixPanel.h"
#include "PreFaderMetering.h"
#include "TrackAlign.h"
#include "StereoPan.h"
#include "RecordingOptions.h"
#include "EngineHelpers.h"
#include "PluginHosting.h"
#include "TrackInputs.h"
#include "TrackStacks.h"
#include "Routing.h"
#include "TrackGroups.h"
#include "pt/PTColours.h"
#include "ui/HardwareStyle.h"
#include "MidiLearn.h"
#include "MasterPanel.h"
#include "PluginBrowser.h"

//==============================================================================
MixPanel::ChannelStrip::ChannelStrip (te::Edit& e, te::Track& t, MixPanel& o)
    : owner (o), edit (e), track (t), audioTrack (dynamic_cast<te::AudioTrack*> (&t)), colourSeed (AtijEngine::trackColourSeed (t))
{
    addChildComponent (commentsBox);
    addChildComponent (console);

    addChildComponent (consoleBar);
    consoleBar.setColour (juce::TextButton::buttonColourId, PT::recessedBg);
    consoleBar.onClick = [] { if (MixViews::toggleConsole) MixViews::toggleConsole(); };
    addAndMakeVisible (panKnob);
    addAndMakeVisible (fader);

    // What a screen reader calls them (the strip itself: the track's name, see refresh()).
    panKnob.setTitle ("Pan");
    fader.setTitle ("Volume");
    armButton.setTitle ("Record enable");
    soloButton.setTitle ("Solo");
    muteButton.setTitle ("Mute");
    monitorButton.setTitle ("Input monitoring");
    widthSlider.setTitle ("Stereo width");
    leftPanKnob.setTitle ("Left channel pan");
    rightPanKnob.setTitle ("Right channel pan");
    automationButton.setTitle ("Automation mode");
    inputButton.setTitle ("Input");
    outputButton.setTitle ("Output");
    polarityButton.setTitle ("Invert polarity");
    delayButton.setTitle ("Track delay");
    panKnob.addMouseListener (this, false);
    fader.addMouseListener (this, false);
    addAndMakeVisible (armButton);
    addAndMakeVisible (soloButton);
    addAndMakeVisible (muteButton);
    addAndMakeVisible (nameLabel);
    nameLabel.addMouseListener (this, false);   // a click on the name selects the track

    // Up to ten slots: the track's inserts and sends, and one empty one to add to (Logic's way).
    for (int i = 0; i < maxInsertSlots; ++i)
    {
        auto* slot = insertSlots.add (new InsertSlot());
        slot->onClick      = [this, i] { insertSlotClicked (i); };
        slot->onRightClick = [this, i] { insertSlotRightClicked (i); };
        addChildComponent (slot);
    }

    // Input monitoring, as the Edit window's I.
    addAndMakeVisible (monitorButton);
    monitorButton.setTooltip ("Input monitoring: hear what's coming in on this track's input");
    monitorButton.onClick = [this]
    {
        if (audioTrack != nullptr)
            AtijEngine::toggleInputMonitoring (*audioTrack);

        refresh();
    };

    // Stereo width under the pan knob (0% mono, 100% as it is, 200% wider)...
    addChildComponent (widthSlider);
    widthSlider.setSliderStyle (juce::Slider::LinearBar);
    widthSlider.setRange (0.0, 200.0, 1.0);
    widthSlider.setDoubleClickReturnValue (true, 100.0);
    widthSlider.setScrollWheelEnabled (false);
    widthSlider.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 0, 0);
    widthSlider.textFromValueFunction = [] (double v) { return v < 0.5 ? juce::String ("Mono") : "W " + juce::String (juce::roundToInt (v)) + "%"; };
    widthSlider.setColour (juce::Slider::trackColourId, PT::toolSelected.withAlpha (0.45f));
    widthSlider.setColour (juce::Slider::backgroundColourId, PT::compactHeaders ? PT::counterBg : PT::recessedBg);
    widthSlider.setColour (juce::Slider::textBoxTextColourId, PT::textSecondary);
    widthSlider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    widthSlider.setTooltip ("Stereo width: 0% folds the track to mono, 100% leaves it as it is, 200% spreads it wider -- the pan knob places it. "
                            "Double-click for 100%. Right-click the pan knob for Dual Pan.");
    widthSlider.onDragStart = [this] { track.edit.getUndoManager().beginNewTransaction ("Stereo Width"); };
    widthSlider.setValue (100.0, juce::dontSendNotification);
    widthSlider.onValueChange = [this] { StereoPan::setWidth (track, (float) (widthSlider.getValue() / 100.0), false); };

    // ...or, in Dual Pan, a knob for each side where the pan knob was.
    for (auto* k : { &leftPanKnob, &rightPanKnob })
    {
        addChildComponent (k);
        k->setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        k->getProperties().set ("tonematicPan", true);
        k->setScrollWheelEnabled (false);
        k->setRange (-1.0, 1.0, 0.01);
        k->setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
        k->addMouseListener (this, false);   // (right-click: the stereo mode)
        k->onDragStart = [this] { track.edit.getUndoManager().beginNewTransaction ("Dual Pan"); };
        k->onValueChange = [this] { StereoPan::setDualPan (track, (float) leftPanKnob.getValue(), (float) rightPanKnob.getValue(), false); };
    }

    leftPanKnob.setDoubleClickReturnValue (true, -1.0);
    rightPanKnob.setDoubleClickReturnValue (true, 1.0);
    leftPanKnob.setTooltip ("Dual Pan: where the left channel goes (double-click: hard left)");
    rightPanKnob.setTooltip ("Dual Pan: where the right channel goes (double-click: hard right)");

    // The track's automation mode (PT's, Logic's): Read, Touch, Latch, Write.
    addAndMakeVisible (automationButton);
    automationButton.onClick = [this] { showAutomationMenu(); };

    panKnob.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    panKnob.getProperties().set ("tonematicPan", true);   // drawn as a hardware knob (PTLookAndFeel)
    panKnob.setScrollWheelEnabled (false); // the wheel scrolls the mixer, never nudges a level
    panKnob.setRange (-1.0, 1.0, 0.01);
    panKnob.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    panKnob.setDoubleClickReturnValue (true, 0.0);
    panKnob.onValueChange = [this]
    {
        if (auto vp = TrackStacks::getVolumePlugin (track))
            vp->setPan ((float) panKnob.getValue());
    };

    fader.setSliderStyle (juce::Slider::LinearVertical);
    fader.getProperties().set ("tonematicFader", true);   // drawn as a console fader (PTLookAndFeel)
    fader.setScrollWheelEnabled (false); // the wheel scrolls the mixer, never nudges a level
    fader.setRange (-60.0, 6.0, 0.1);
    fader.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    fader.setDoubleClickReturnValue (true, 0.0);
    // Moves the track's group with it (TrackGroups.h).
    fader.onValueChange = [this] { TrackGroups::setVolumeDb (track, (float) fader.getValue()); };

    // Touch/Latch automation needs to know when a control is held.
    fader.onDragStart   = [this] { TrackGroups::volumeGesture (track, true); };
    fader.onDragEnd     = [this] { TrackGroups::volumeGesture (track, false); };
    panKnob.onDragStart = [this] { track.edit.getUndoManager().beginNewTransaction ("Pan"); if (auto vp = TrackStacks::getVolumePlugin (track)) vp->panParam->parameterChangeGestureBegin(); };
    panKnob.onDragEnd   = [this] { if (auto vp = TrackStacks::getVolumePlugin (track)) vp->panParam->parameterChangeGestureEnd(); };

    armButton.onClick  = [this]
    {
        if (audioTrack == nullptr)
            return;

        // Ctrl/Cmd+click: Record Safe (PT's), so it can't be armed by accident.
        if (juce::ModifierKeys::currentModifiers.isCommandDown())
        {
            RecordingOptions::setRecordSafe (*audioTrack, ! RecordingOptions::isRecordSafe (*audioTrack));
            refresh();
            return;
        }

        if (TrackInputs::getInput (*audioTrack) == nullptr)
        {
            TrackInputs::showMenu (*audioTrack, inputButton, [this] { refresh(); });
            return;
        }

        AtijEngine::setTrackArmed (*audioTrack, ! AtijEngine::isTrackArmed (*audioTrack));
        refresh();
    };

    addAndMakeVisible (inputButton);
    inputButton.onClick = [this]
    {
        if (audioTrack != nullptr)
            TrackInputs::showMenu (*audioTrack, inputButton, [this] { refresh(); });
    };

    addAndMakeVisible (groupLabel);
    groupLabel.setJustificationType (juce::Justification::centred);
    groupLabel.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
    groupLabel.setColour (juce::Label::textColourId, PT::toolSelected);

    addAndMakeVisible (outputButton);
    outputButton.onClick = [this] { Routing::showOutputMenu (track, outputButton, [this] { refresh(); }); };

    addAndMakeVisible (polarityButton);
    polarityButton.setButtonText (juce::String (juce::CharPointer_UTF8 ("\xc3\x98")));
    polarityButton.setTooltip ("Polarity: flip this track upside down (to line up two mics on one source)");
    polarityButton.onClick = [this] { TrackAlign::setInverted (track, ! TrackAlign::isInverted (track)); refresh(); };

    addAndMakeVisible (delayButton);
    delayButton.setTooltip ("Track delay: slide this track later (+) or earlier (-), up to 100 ms -- click to type a time");
    delayButton.onClick = [this] { TrackAlign::showDelayDialog (track, [this] { refresh(); }); };

    // A stack has no input and can't record: its I/O button just says
    // what it is, and there's no record button.
    if (audioTrack == nullptr)
    {
        armButton.setVisible (false);
        monitorButton.setVisible (false);
        inputButton.setButtonText ("Stack");
        inputButton.setTooltip ("Track Stack: sums the tracks inside it, then its own inserts, pan and fader");
        inputButton.setEnabled (false);
    }
    soloButton.onClick = [this] { if (AtijEngine::soloButtonClicked (track)) TrackGroups::followSolo (track); refresh(); };
    muteButton.onClick = [this] { AtijEngine::toggleMute (track); TrackGroups::followMute (track); refresh(); };

    for (auto* l : { &panLabel, &volumeLabel })
    {
        addAndMakeVisible (l);
        l->setJustificationType (juce::Justification::centred);
        l->setColour (juce::Label::textColourId, PT::textSecondary);
        l->setFont (juce::Font (juce::FontOptions (10.0f)));
    }

    panLabel.setTooltip ("Pan -- double-click or Alt+click the knob to centre it");
    volumeLabel.setTooltip ("Volume -- double-click to type a level in dB; double-click or Alt+click the fader for 0 dB");
    volumeLabel.setColour (juce::Label::backgroundColourId, PT::compactHeaders ? PT::counterBg : PT::recessedBg);
    panLabel.setColour (juce::Label::backgroundColourId, PT::compactHeaders ? PT::counterBg : PT::recessedBg);   // PT's pan readout box

    // SoundCraft style: green readouts and pan ring, the name on a light button.
    if (PT::compactHeaders)
    {
        volumeLabel.setColour (juce::Label::textColourId, PT::counterText);
        volumeLabel.setJustificationType (juce::Justification::centred);
        panLabel.setColour (juce::Label::textColourId, PT::counterText);
    }
    volumeLabel.setEditable (false, true, false);
    volumeLabel.onTextChange = [this]
    {
        auto text = volumeLabel.getText().trim().trimCharactersAtEnd ("dBdb ").trim();

        if (text.containsOnly ("+-0123456789.") && text.isNotEmpty())
            TrackGroups::setVolumeDb (track, juce::jlimit (-60.0f, 6.0f, text.getFloatValue()));

        refresh();
    };

    nameLabel.setJustificationType (juce::Justification::centred);
    nameLabel.setColour (juce::Label::textColourId, juce::Colours::white);
    nameLabel.setColour (juce::Label::backgroundColourId, PT::trackColourFor (track.getColour(), colourSeed).darker (0.3f));
    nameLabel.setFont (juce::Font (juce::FontOptions (11.0f, PT::compactHeaders ? juce::Font::bold : juce::Font::plain)));
    nameLabel.setEditable (false, true, false); // double-click to rename
    nameLabel.onTextChange = [this] { track.setName (nameLabel.getText()); };

    if (auto lp = TrackStacks::getLevelMeterPlugin (track))
        lp->measurer.addClient (meterClient);

    refresh();
}

void MixPanel::ChannelStrip::mouseDown (const juce::MouseEvent& e)
{
    // The peak readout: a click clears it.
    if (e.eventComponent == this && peakArea.contains (e.getPosition()))
    {
        maxPeakDb = -100.0f;
        repaint();
        return;
    }

    // A click on the strip itself or its name: select the track (Ctrl: add or remove it).
    if (! e.mods.isPopupMenu() && (e.eventComponent == this || e.eventComponent == &nameLabel))
        return select (e.mods.isCommandDown());

    const bool onPan = e.eventComponent == &panKnob || e.eventComponent == &leftPanKnob || e.eventComponent == &rightPanKnob;

    if (! e.mods.isPopupMenu() || (e.eventComponent != &fader && ! onPan))
        return;

    juce::PopupMenu menu;

    // The stereo mode (not for a VCA, which has no pan).
    if (onPan && TrackStacks::getVolumePlugin (track) != nullptr)
    {
        const bool dual = StereoPan::getMode (track) == StereoPan::Mode::dualPan;
        juce::Component::SafePointer<ChannelStrip> sp (this);
        menu.addSectionHeader ("Stereo");
        menu.addItem ("Pan and Width (one knob, width under it)", true, ! dual, [sp]
        {
            if (sp != nullptr) { StereoPan::setMode (sp->track, StereoPan::Mode::width); sp->refresh(); }
        });
        menu.addItem ("Dual Pan (a knob for each side)", true, dual, [sp]
        {
            if (sp != nullptr) { StereoPan::setMode (sp->track, StereoPan::Mode::dualPan); sp->refresh(); }
        });
        menu.addItem ("Reset Stereo (100%, centred)", [sp]
        {
            if (sp == nullptr) return;
            sp->track.edit.getUndoManager().beginNewTransaction ("Reset Stereo");
            StereoPan::setMode (sp->track, StereoPan::Mode::width, false);
            StereoPan::setWidth (sp->track, 1.0f, false);
            if (auto vp = TrackStacks::getVolumePlugin (sp->track)) vp->setPan (0.0f);
            sp->refresh();
        });
        menu.addSeparator();
    }

    if (auto vp = TrackStacks::getVolumePlugin (track))
        MidiLearn::addToMenu (menu, e.eventComponent == &fader ? *vp->volParam : *vp->panParam);   // (the dual knobs: the fader's pan, centred)
    else if (auto vca = TrackStacks::getVcaPlugin (track); vca != nullptr && e.eventComponent == &fader)
        MidiLearn::addToMenu (menu, *vca->volParam);

    if (menu.getNumItems() > 0)
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (e.eventComponent));
}

MixPanel::ChannelStrip::~ChannelStrip()
{
    if (auto lp = TrackStacks::getLevelMeterPlugin (track))
        lp->measurer.removeClient (meterClient);
}

namespace
{
    // One meter bar over -60..0 dB, its peak held: LED segments, or (the
    // theme's smooth meters) one bar under a fixed green-yellow-red gradient.
    void drawMeterBar (juce::Graphics& g, juce::Rectangle<int> bounds, float levelDb, float peakDb)
    {
        if (PT::meterLook == PT::MeterLook::led)
        {
            HardwareStyle::drawLedMeter (g, bounds.toFloat(), levelDb, peakDb);
            return;
        }

        auto bar = bounds.toFloat();
        g.setColour (juce::Colour (0xff070708));
        g.fillRect (bar);

        auto inner = bar.reduced (1.0f);
        auto yFor = [&inner] (float db) { return inner.getBottom() - inner.getHeight() * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f); };

        juce::ColourGradient gradient (juce::Colour (0xffff3b2f), 0.0f, yFor (0.0f), juce::Colour (0xff3fe05a), 0.0f, yFor (-60.0f), false);
        gradient.addColour (3.0 / 60.0, juce::Colour (0xffffa526));
        gradient.addColour (18.0 / 60.0, juce::Colour (0xffe9e23a));
        gradient.addColour (30.0 / 60.0, juce::Colour (0xff3fe05a));

        if (levelDb > -60.0f)
        {
            g.setGradientFill (gradient);
            g.fillRect (inner.withTop (yFor (levelDb)));
        }

        if (peakDb > -60.0f)
        {
            g.setGradientFill (gradient);
            g.fillRect (inner.withTop (yFor (peakDb)).withHeight (1.5f));
        }

        // The 0 dB and -18 dB marks, faint.
        g.setColour (juce::Colours::white.withAlpha (0.12f));

        for (float db : { -18.0f, 0.0f })
            g.fillRect (inner.getX(), yFor (db), inner.getWidth(), 1.0f);
    }
}

void MixPanel::ChannelStrip::resized()
{
    auto r = getLocalBounds().reduced (4);

    const bool vca = TrackStacks::getVcaPlugin (track) != nullptr;

    // The insert slots: at the top of the strip (the theme's layout, as in
    // Pro Tools) or over the fader.
    auto layOutInserts = [&]
    {
        insertsLabelArea = {};
        laidOutSlots = numShownSlots();

        for (int i = 0; i < insertSlots.size(); ++i)
            insertSlots[i]->setVisible (MixViews::inserts && ! vca && i < laidOutSlots);

        if (MixViews::inserts)
        {
            auto slots = r.removeFromTop (MixViews::insertRowsHeight (laidOutSlots));
            insertsLabelArea = slots.removeFromTop (13);

            for (int i = 0; i < laidOutSlots; ++i)
                insertSlots[i]->setBounds (slots.removeFromTop (16).reduced (0, 1));
        }
    };

    if (PT::mixerInsertsFirst)
        layOutInserts();

    // View > Mix Window Views: each section can be hidden; the fader gets the room.
    ioLabelArea = {};
    inputButton.setVisible (MixViews::io);
    outputButton.setVisible (MixViews::io);

    if (MixViews::io)
    {
        auto io = r.removeFromTop (MixViews::ioRowsHeight());
        ioLabelArea = io.removeFromTop (13);
        inputButton.setBounds (io.removeFromTop (18));
        io.removeFromTop (2);
        outputButton.setBounds (io.removeFromTop (18));
        io.removeFromTop (2);
        auto alignRow = io.removeFromTop (18);
        polarityButton.setBounds (alignRow.removeFromLeft (juce::jmin (24, alignRow.getWidth() / 3)));
        alignRow.removeFromLeft (2);
        delayButton.setBounds (alignRow);
    }

    polarityButton.setVisible (MixViews::io);
    delayButton.setVisible (MixViews::io);

    // The console channel (View > Mix Window Views > Console), under the I/O as on Mixbus.
    console.setVisible (MixViews::consoleShown() && ! vca);

    // Its fold bar (all strips at once, so the faders stay lined up).
    if (! MixViews::narrow)
    {
        auto bar = r.removeFromTop (MixViews::consoleBarRowHeight());
        consoleBar.setVisible (! vca);
        consoleBar.setBounds (bar.withTrimmedBottom (1));
        consoleBar.setButtonText (! MixViews::console ? "SHOW EQ / COMP" : MixViews::consoleFits ? "HIDE EQ / COMP" : "EQ / COMP: NO ROOM");
        consoleBar.setEnabled (MixViews::consoleFits || ! MixViews::console);
        consoleBar.setTooltip (MixViews::consoleFits || ! MixViews::console
                                 ? "Fold the EQ and compressor away on every strip, so the faders get the room (and back)"
                                 : "The window is too short for the EQ / compressor and the faders -- make it taller to show them");
    }
    else
    {
        consoleBar.setVisible (false);
    }

    if (console.isVisible())
    {
        console.setBounds (r.removeFromTop (ConsoleSection::preferredHeight));
        r.removeFromTop (3);
    }

    // Pan: one knob (and the width bar under it), or a knob per side in Dual Pan.
    const bool dual = ! vca && StereoPan::getMode (track) == StereoPan::Mode::dualPan;
    laidOutDual = dual;
    panKnob.setVisible (MixViews::pan && ! vca && ! dual);
    leftPanKnob.setVisible (MixViews::pan && dual);
    rightPanKnob.setVisible (MixViews::pan && dual);
    panLabel.setVisible (MixViews::pan && ! vca);
    widthSlider.setVisible (MixViews::pan && ! vca && ! dual);

    if (MixViews::pan)
    {
        auto pan = r.removeFromTop (MixViews::panRowsHeight());   // (a VCA's width row stays empty: its fader in line with the rest)
        auto knobs = pan.removeFromTop (PT::compactHeaders ? 40 : 34);
        panKnob.setBounds (knobs);
        leftPanKnob.setBounds (knobs.removeFromLeft (knobs.getWidth() / 2));
        rightPanKnob.setBounds (knobs);
        panLabel.setBounds (pan.removeFromTop (14).withSizeKeepingCentre (juce::jmin (dual ? 84 : 44, pan.getWidth()), 13));
        pan.removeFromTop (2);
        widthSlider.setBounds (pan.removeFromTop (12).reduced (2, 0));
    }

    // R I S M, or M S R I (the theme's layout), then the automation mode.
    auto buttons = r.removeFromTop (MixViews::buttonRowsHeight());
    auto buttonRow = buttons.removeFromTop (20);
    juce::Array<juce::Button*> rowButtons;

    for (auto* b : PT::inTrackButtonOrder<juce::Button> (&armButton, &monitorButton, &soloButton, &muteButton))
        if (b->isVisible())
            rowButtons.add (b);

    const int bw = buttonRow.getWidth() / juce::jmax (1, rowButtons.size());

    for (auto* b : rowButtons)
        b->setBounds (buttonRow.removeFromLeft (bw).reduced (1));

    buttons.removeFromTop (2);
    automationButton.setBounds (buttons.removeFromTop (16).reduced (1, 0));

    if (! PT::mixerInsertsFirst)
        layOutInserts();

    r.removeFromTop (MixViews::faderGap);

    // Under the fader: comments, name, level and group (bottom up).
    auto foot = r.removeFromBottom (MixViews::footRowsHeight());
    commentsBox.setVisible (MixViews::comments);

    if (MixViews::comments)
        commentsBox.setBounds (foot.removeFromBottom (40).withTrimmedTop (3));

    nameStripe = PT::compactHeaders ? foot.removeFromBottom (4) : juce::Rectangle<int>();   // the track colour under the name
    nameLabel.setBounds (foot.removeFromBottom (PT::compactHeaders ? 20 : 24));
    foot.removeFromBottom (2);
    // The fader's level, and (wide strips) the highest peak since it was clicked.
    auto levels = foot.removeFromBottom (16);
    peakArea = MixViews::narrow ? juce::Rectangle<int>() : levels.removeFromRight (juce::jmin (38, levels.getWidth() / 2));
    volumeLabel.setBounds (levels.withTrimmedRight (peakArea.isEmpty() ? 0 : 2));
    groupLabel.setBounds (foot.removeFromBottom (14));

    meterBounds = r.removeFromRight (14);
    r.removeFromRight (4);
    fader.setBounds (r);
}

void MixPanel::ChannelStrip::paint (juce::Graphics& g)
{
    const bool selected = owner.editState != nullptr && owner.editState->isTrackSelected (track.itemID);
    g.setColour (selected ? PT::panelBg.brighter (0.12f) : PT::panelBg);
    g.fillRect (getLocalBounds());

    // Section labels, as on a console strip -- and the track's number.
    g.setColour (PT::textSecondary);
    g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
    g.drawText ("I / O", ioLabelArea, juce::Justification::centred);

    if (number > 0)
        g.drawText (juce::String (number), (ioLabelArea.isEmpty() ? getLocalBounds().reduced (4).removeFromTop (13) : ioLabelArea).withTrimmedLeft (2),
                    juce::Justification::centredLeft);

    // The peak readout: red once it's gone over 0 dBFS (click to clear).
    if (! peakArea.isEmpty())
    {
        const bool over = maxPeakDb > 0.0f;
        g.setColour (over ? juce::Colour (0xffd03030) : (PT::compactHeaders ? PT::counterBg : PT::recessedBg));
        g.fillRect (peakArea);
        g.setColour (over ? juce::Colours::white : maxPeakDb > -100.0f ? PT::textPrimary : PT::textDimmed);
        g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
        g.drawText (maxPeakDb <= -99.0f ? juce::String ("-inf") : juce::String (maxPeakDb, 1), peakArea, juce::Justification::centred);
    }
    {
        // "INSERTS / SENDS" where it fits, otherwise just "INSERTS" (not cut off).
        const juce::String full ("INSERTS / SENDS");
        const bool fits = ! MixViews::narrow
                          && juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), full) <= (float) insertsLabelArea.getWidth() - 2.0f;
        g.drawText (fits ? full : juce::String ("INSERTS"), insertsLabelArea, juce::Justification::centred);
    }

    if (! nameStripe.isEmpty())
    {
        g.setColour (PT::trackColourFor (track.getColour(), colourSeed));
        g.fillRect (nameStripe);
    }

    drawMeterBar (g, meterBounds, displayedLevelDb, peakHold.db);

    if (selected)
    {
        g.setColour (PT::toolSelected);
        g.drawRect (getLocalBounds(), 2);
    }

    // A plugin dragged over it, from the Plugin Browser.
    if (dropHover)
    {
        g.setColour (PT::fxLit);
        g.drawRect (getLocalBounds(), 3);
    }
}

void MixPanel::ChannelStrip::select (bool addOrRemove)
{
    if (owner.editState == nullptr)
        return;

    auto& st = *owner.editState;

    if (addOrRemove)
    {
        auto ids = st.getSelectedTrackIDs();

        if (ids.contains (track.itemID)) ids.removeFirstMatchingValue (track.itemID);
        else                             ids.add (track.itemID);

        st.selectedTracks = ids;
        st.selectedTrackID = ids.isEmpty() ? te::EditItemID() : (ids.contains (st.selectedTrackID) ? st.selectedTrackID : ids.getLast());
    }
    else
    {
        st.selectOnlyTrack (track.itemID);
    }

    if (owner.onSelectionChanged)
        owner.onSelectionChanged();

    for (auto* s : owner.strips)
        s->repaint();
}

bool MixPanel::ChannelStrip::isInterestedInDragSource (const SourceDetails& details)
{
    return TrackStacks::getVcaPlugin (track) == nullptr && ! PluginBrowser::getDraggedPlugins (details).isEmpty();
}

void MixPanel::ChannelStrip::itemDropped (const SourceDetails& details)
{
    dropHover = false;
    PluginBrowser::insertDragged (track, PluginBrowser::getDraggedPlugins (details));
    refresh();
    repaint();
}

int MixPanel::ChannelStrip::numShownSlots() const
{
    return juce::jlimit (PluginHosting::numInsertSlots, maxInsertSlots, PluginHosting::getInserts (track).size() + 1);
}

void MixPanel::ChannelStrip::showAutomationMenu()
{
    const std::pair<te::AutomationMode, const char*> modes[] =
    {
        { te::AutomationMode::read,  "Read  (play automation back)" },
        { te::AutomationMode::touch, "Touch  (write while a control is held)" },
        { te::AutomationMode::latch, "Latch  (write from the first touch until stop)" },
        { te::AutomationMode::write, "Write  (write everything from play)" },
    };

    juce::PopupMenu menu;
    menu.addSectionHeader ("Automation mode");

    for (int i = 0; i < (int) std::size (modes); ++i)
        menu.addItem (i + 1, modes[i].second, true, track.automationMode.get() == modes[i].first);

    juce::Component::SafePointer<ChannelStrip> sp (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (automationButton), [sp, modes] (int result)
    {
        if (sp != nullptr && result > 0)
        {
            sp->track.automationMode.setValue (modes[result - 1].first, nullptr);
            sp->refresh();
        }
    });
}

void MixPanel::ChannelStrip::refresh()
{
    commentsBox.follow();

    if (console.isVisible())
        console.refresh();
    const bool armed  = audioTrack != nullptr && AtijEngine::isTrackArmed (*audioTrack);
    const bool soloed = track.isSolo (false);
    const bool muted  = track.isMuted (false);

    armButton.setColour (juce::TextButton::buttonColourId, armed ? PT::recordLit : PT::recordDim);
    RecordingOptions::styleArmButton (armButton, track);
    AtijEngine::styleSoloButton (soloButton, track, PT::soloLit, PT::soloDim);
    juce::ignoreUnused (soloed);
    muteButton.setColour (juce::TextButton::buttonColourId, muted ? PT::muteLit : PT::muteDim);

    if (audioTrack != nullptr)
        monitorButton.setColour (juce::TextButton::buttonColourId, AtijEngine::isInputMonitoringEnabled (*audioTrack) ? PT::monitorLit : PT::monitorDim);

    {
        const auto mode = track.automationMode.get();
        const juce::String text = mode == te::AutomationMode::touch ? "Touch" : mode == te::AutomationMode::latch ? "Latch"
                                : mode == te::AutomationMode::write ? "Write" : "Read";

        if (automationButton.getButtonText() != text)
        {
            automationButton.setButtonText (text);
            automationButton.setTooltip ("Automation mode: " + text + " -- click to change");
            automationButton.setColour (juce::TextButton::buttonColourId, mode == te::AutomationMode::write ? PT::recordLit.darker (0.2f)
                                                                         : mode == te::AutomationMode::read ? PT::recessedBg
                                                                                                            : juce::Colour (0xffc8a020));
            automationButton.setColour (juce::TextButton::textColourOffId, mode == te::AutomationMode::read ? PT::textSecondary : juce::Colours::black);
        }
    }

    // An insert added or removed changes how many slots show.
    if (numShownSlots() != laidOutSlots)
        resized();

    if (! nameLabel.isBeingEdited())
        nameLabel.setText (track.getName(), juce::dontSendNotification);

    setTitle (track.getName());

    nameLabel.setColour (juce::Label::backgroundColourId, PT::compactHeaders ? PT::nameFieldFor (PT::trackColourFor (track.getColour(), colourSeed))
                                                                        : PT::trackColourFor (track.getColour(), colourSeed).darker (0.3f));
    nameLabel.setColour (juce::Label::textColourId, PT::compactHeaders ? PT::textPrimary : juce::Colours::white);

    if (audioTrack != nullptr)
    {
        inputButton.setButtonText (TrackInputs::getInputName (*audioTrack));
        inputButton.setTooltip ("Input: " + TrackInputs::getInputName (*audioTrack) + " -- click to change");
    }

    {
        juce::String letters, names;
        bool anyActive = false;

        for (auto& grp : TrackGroups::getGroupsOf (track))
        {
            letters << TrackGroups::getLetter (edit, grp);
            names << (names.isEmpty() ? "" : ", ") << grp[TrackGroups::nameProp].toString();
            anyActive = anyActive || (bool) grp[TrackGroups::activeProp];
        }

        if (groupLabel.getText() != letters)
        {
            groupLabel.setText (letters, juce::dontSendNotification);
            groupLabel.setTooltip (letters.isEmpty() ? juce::String() : "Groups: " + names);
        }

        // Dim while the group is switched off, as in the Edit window.
        groupLabel.setColour (juce::Label::textColourId, anyActive ? PT::toolSelected : PT::textSecondary.withAlpha (0.5f));
    }

    const bool flipped = TrackAlign::isInverted (track);
    polarityButton.setColour (juce::TextButton::buttonColourId, flipped ? PT::toolSelected : PT::recessedBg);
    const auto delay = TrackAlign::getDelayMs (track);
    delayButton.setButtonText (TrackAlign::describeDelay (delay));
    delayButton.setColour (juce::TextButton::buttonColourId, std::abs (delay) > 0.005f ? PT::toolSelected.darker (0.3f) : PT::recessedBg);

    auto outputName = Routing::getOutputName (track);

    if (outputButton.getButtonText() != outputName)
    {
        outputButton.setButtonText (outputName);
        outputButton.setTooltip ("Output: " + outputName + " -- click to send this track's output to the master, "
                                 "another track, or nowhere");
    }

    auto inserts = PluginHosting::getInserts (track);

    for (int i = 0; i < insertSlots.size(); ++i)
    {
        auto* slot = insertSlots[i];
        auto* plugin = inserts[i];

        auto slotName = plugin == nullptr ? juce::String() : PluginHosting::getShortName (*plugin);

        if (plugin != nullptr && dynamic_cast<te::AuxSendPlugin*> (plugin) != nullptr && Routing::isPreFader (*plugin))
            slotName << " (pre)";

        if (plugin != nullptr && plugin->getSidechainSourceID().isValid())
            slotName << " (SC)";

        if (auto* ext = dynamic_cast<te::ExternalPlugin*> (plugin); ext != nullptr && ext->isMissing())
            slotName << " (missing)";

        slot->setButtonText (slotName);
        slot->setTitle (slotName.isEmpty() ? juce::String ("Empty slot, add a plugin or send") : (slot->getSend() != nullptr || dynamic_cast<te::AuxSendPlugin*> (plugin) != nullptr ? "Send " : "Insert ") + juce::String (i + 1) + ": " + slotName);
        slot->setSend (plugin);

        if (auto* send = slot->getSend())
            slot->setTooltip (send->getName() + ": " + juce::Decibels::toString (send->getGainDb(), 1)
                              + (plugin->isEnabled() ? "" : " (bypassed)") + " -- drag sideways to set the level (Shift: finer), Alt+click for 0 dB");
        else
            slot->setTooltip (plugin != nullptr ? PluginHosting::getDisplayName (*plugin) + (plugin->isEnabled() ? "" : " (bypassed)")
                                                : "Click to insert a plugin");
        slot->setColour (juce::TextButton::buttonColourId,
                         plugin == nullptr        ? PT::recessedBg
                         : plugin->isEnabled()    ? PT::insertActive
                                                  : PT::insertBypassed);
    }

    // A VCA: its fader, no pan or inserts (its tracks keep their own).
    if (auto vca = TrackStacks::getVcaPlugin (track))
    {
        panKnob.setVisible (false);
        panLabel.setVisible (false);

        for (auto* slot : insertSlots)
            slot->setVisible (false);

        if (! fader.isMouseButtonDown())
            fader.setValue (vca->getVolumeDb(), juce::dontSendNotification);

        auto db = vca->getVolumeDb();
        auto volumeText = db <= -59.95f ? juce::String ("-inf") : juce::String (db, 1) + " dB";

        if (! volumeLabel.isBeingEdited() && volumeLabel.getText() != volumeText)
            volumeLabel.setText (volumeText, juce::dontSendNotification);
    }

    if (auto vp = TrackStacks::getVolumePlugin (track))
    {
        if (! fader.isMouseButtonDown())
            fader.setValue (vp->getVolumeDb(), juce::dontSendNotification);
        if (! panKnob.isMouseButtonDown())
            panKnob.setValue (vp->getPan(), juce::dontSendNotification);

        auto db = vp->getVolumeDb();
        auto volumeText = db <= -59.95f ? juce::String ("-inf") : juce::String (db, 1) + " dB";
        auto pan = juce::roundToInt (vp->getPan() * 100.0f);
        auto panText = pan == 0 ? juce::String ("C") : pan < 0 ? "<" + juce::String (-pan) : juce::String (pan) + ">";

        if (! volumeLabel.isBeingEdited() && volumeLabel.getText() != volumeText)
            volumeLabel.setText (volumeText, juce::dontSendNotification);

        // With volume automation the fader follows the curve (PT's Read
        // mode), so a typed or dragged level won't stick -- say so.
        const bool automated = vp->volParam != nullptr && vp->volParam->getCurve().getNumPoints() > 0;
        auto wanted = automated ? PT::automationLine : PT::compactHeaders ? PT::counterText : PT::textSecondary;

        if (volumeLabel.findColour (juce::Label::textColourId) != wanted)
        {
            volumeLabel.setColour (juce::Label::textColourId, wanted);
            volumeLabel.setTooltip (automated ? "Volume follows this track's automation -- edit the Volume lane in the Edit window"
                                              : "Volume -- double-click to type a level in dB; double-click or Alt+click the fader for 0 dB");
        }

        // Stereo: the width bar, or the two knobs (and both in the readout).
        const bool dual = StereoPan::getMode (track) == StereoPan::Mode::dualPan;

        if (dual != laidOutDual)
            resized();

        if (dual)
        {
            panText = StereoPan::describe (track);

            if (! leftPanKnob.isMouseButtonDown())
                leftPanKnob.setValue (StereoPan::getLeftPan (track), juce::dontSendNotification);
            if (! rightPanKnob.isMouseButtonDown())
                rightPanKnob.setValue (StereoPan::getRightPan (track), juce::dontSendNotification);
        }
        else if (! widthSlider.isMouseButtonDown())
        {
            widthSlider.setValue (StereoPan::getWidth (track) * 100.0, juce::dontSendNotification);
        }

        if (panLabel.getText() != panText)
            panLabel.setText (panText, juce::dontSendNotification);
    }

    // Falling-meter behaviour: jump up instantly on a new peak, decay
    // slowly otherwise, rather than jittering with every poll.
    auto latest = meterClient.getAndClearAudioLevel (0);
    displayedLevelDb = juce::jmax (latest.dB, displayedLevelDb - 1.5f);
    peakHold.update (latest.dB);
    maxPeakDb = juce::jmax (maxPeakDb, latest.dB);

    repaint();
}

void MixPanel::ChannelStrip::insertSlotClicked (int slotIndex)
{
    if (auto* plugin = PluginHosting::getInserts (track)[slotIndex])
        PluginHosting::toggleWindow (*plugin);
    else
        PluginHosting::showInsertMenu (track, *insertSlots[slotIndex]);
}

void MixPanel::ChannelStrip::insertSlotRightClicked (int slotIndex)
{
    if (auto* plugin = PluginHosting::getInserts (track)[slotIndex])
        PluginHosting::showInsertOptionsMenu (*plugin, *insertSlots[slotIndex]);
    else
        PluginHosting::showInsertMenu (track, *insertSlots[slotIndex]);
}


MixPanel::MasterStrip::MasterStrip (te::Edit& e)
    : edit (e)
{
    setTitle ("Master");
    fader.setTitle ("Master volume");
    addAndMakeVisible (fader);
    addAndMakeVisible (nameLabel);
    addAndMakeVisible (dbLabel);
    addAndMakeVisible (monitor);

    for (int i = 0; i < PluginHosting::numInsertSlots; ++i)
    {
        auto* slot = insertSlots.add (new InsertSlot());
        addAndMakeVisible (slot);

        slot->onClick = [this, i]
        {
            if (auto* p = MasterPanel::getMasterPlugins (edit)[i])
            {
                PluginHosting::toggleWindow (*p);
            }
            else
            {
                te::Edit* e = &edit;
                PluginBrowser::show (edit, "Master", false, [e] (te::Plugin::Ptr p) { MasterPanel::addMasterPlugin (*e, p); });
            }
        };

        slot->onRightClick = [this, i]
        {
            if (auto* p = MasterPanel::getMasterPlugins (edit)[i])
                PluginHosting::showInsertOptionsMenu (*p, *insertSlots[i]);
            else if (insertSlots[i]->onClick)
                insertSlots[i]->onClick();
        };
    }

    fader.setSliderStyle (juce::Slider::LinearVertical);
    fader.getProperties().set ("tonematicFader", true);
    fader.setScrollWheelEnabled (false); // the wheel scrolls the mixer, never nudges a level
    fader.setRange (-60.0, 6.0, 0.1);
    fader.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    fader.setDoubleClickReturnValue (true, 0.0);
    fader.onValueChange = [this]
    {
        if (auto vp = edit.getMasterVolumePlugin())
            vp->setVolumeDb ((float) fader.getValue());
    };

    nameLabel.setJustificationType (juce::Justification::centred);
    nameLabel.setColour (juce::Label::textColourId, juce::Colours::white);
    nameLabel.setColour (juce::Label::backgroundColourId, PT::toolSelected.darker (0.4f));
    nameLabel.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));

    dbLabel.setJustificationType (juce::Justification::centred);
    dbLabel.setColour (juce::Label::textColourId, PT::textSecondary);
    dbLabel.setFont (juce::Font (juce::FontOptions (10.0f)));

    refresh();
}

MixPanel::MasterStrip::~MasterStrip()
{
    detachMeter();
}

void MixPanel::MasterStrip::detachMeter()
{
    if (auto* m = measurer.get())
        m->removeClient (meterClient);

    measurer = nullptr;
}

void MixPanel::MasterStrip::resized()
{
    auto r = getLocalBounds().reduced (4);

    // Lined up with a channel strip, row for row (MixViews' row heights), so the
    // faders, the insert slots and the names line up across the mixer.
    // Underneath: a channel's comments (left empty here), name, level and group rows.
    auto foot = r.removeFromBottom (MixViews::footRowsHeight());

    if (MixViews::comments)
        foot.removeFromBottom (40);

    nameLabel.setBounds (foot.removeFromBottom (24));   // (a channel's 20 + its 4-pixel colour stripe)
    foot.removeFromBottom (2);
    dbLabel.setBounds (foot.removeFromBottom (16));

    // Above: a channel's input, output, console, pan, width and buttons; the
    // monitor buttons go in the room that leaves.
    const int linedUp = MixViews::ioRowsHeight() + MixViews::consoleBarRowHeight()
                        + (MixViews::consoleShown() ? ConsoleSection::preferredHeight + 3 : 0)
                        + MixViews::panRowsHeight() + MixViews::buttonRowsHeight();

    auto layOutInserts = [&]
    {
        for (auto* slot : insertSlots)
            slot->setVisible (MixViews::inserts);

        insertsLabelArea = {};

        if (MixViews::inserts)
        {
            auto slots = r.removeFromTop (MixViews::insertRowsHeight (insertSlots.size()));
            insertsLabelArea = slots.removeFromTop (13);

            for (auto* slot : insertSlots)
                slot->setBounds (slots.removeFromTop (16).reduced (0, 1));
        }
    };

    // (Inserts first or last, as the channel strips have them.)
    if (PT::mixerInsertsFirst)
        layOutInserts();

    auto top = r.removeFromTop (juce::jmax (linedUp, MonitorSection::Buttons::preferredHeight));
    monitor.setBounds (top.removeFromTop (MonitorSection::Buttons::preferredHeight));

    if (! PT::mixerInsertsFirst)
        layOutInserts();

    r.removeFromTop (MixViews::faderGap);
    meterBounds = r.removeFromRight (22);
    r.removeFromRight (4);
    fader.setBounds (r);
}

void MixPanel::MasterStrip::paint (juce::Graphics& g)
{
    g.setColour (PT::panelBg);
    g.fillRect (getLocalBounds());

    // The master's insert slots, labelled like a channel strip's.
    if (! insertsLabelArea.isEmpty())
    {
        g.setColour (PT::textSecondary);
        g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
        g.drawText ("MASTER INSERTS", insertsLabelArea, juce::Justification::centred);
    }

    auto left = meterBounds.withWidth (meterBounds.getWidth() / 2 - 1);
    auto right = meterBounds.withLeft (left.getRight() + 2);
    drawMeterBar (g, left, displayedDb[0], peakHolds[0].db);
    drawMeterBar (g, right, displayedDb[1], peakHolds[1].db);
}

void MixPanel::MasterStrip::refresh()
{
    if (auto vp = edit.getMasterVolumePlugin())
    {
        if (! fader.isMouseButtonDown())
            fader.setValue (vp->getVolumeDb(), juce::dontSendNotification);

        dbLabel.setText (juce::String (vp->getVolumeDb(), 1) + " dB", juce::dontSendNotification);
    }

    auto plugins = MasterPanel::getMasterPlugins (edit);

    for (int i = 0; i < insertSlots.size(); ++i)
    {
        auto* slot = insertSlots[i];
        auto* p = plugins[i];
        auto name = p == nullptr ? juce::String() : PluginHosting::getShortName (*p);

        if (i == insertSlots.size() - 1 && plugins.size() > insertSlots.size())
            name = "+" + juce::String (plugins.size() - i) + " more (Master tab)";

        if (slot->getButtonText() != name)
            slot->setButtonText (name);

        slot->setTitle (name.isEmpty() ? juce::String ("Empty master insert, add a plugin") : "Master insert " + juce::String (i + 1) + ": " + name);

        slot->setTooltip (p != nullptr ? PluginHosting::getDisplayName (*p) + (p->isEnabled() ? "" : " (bypassed)") : "Click to add a plugin to the master");
        slot->setColour (juce::TextButton::buttonColourId,
                         p == nullptr ? PT::recessedBg : p->isEnabled() ? PT::insertActive : PT::insertBypassed);
    }

    // Follow the current playback context's master meter.
    auto* ctx = edit.getCurrentPlaybackContext();

    if (ctx == nullptr)
    {
        detachMeter();
    }
    else if (&ctx->masterLevels != measurer.get())
    {
        detachMeter();
        measurer = &ctx->masterLevels;
        measurer->addClient (meterClient);
    }

    for (int ch = 0; ch < 2; ++ch)
    {
        auto latest = measurer != nullptr ? meterClient.getAndClearAudioLevel (ch).dB : -100.0f;
        displayedDb[ch] = juce::jmax (latest, displayedDb[ch] - 1.5f);
        peakHolds[ch].update (latest);
    }

    repaint();
}

//==============================================================================
MixPanel::MixPanel (te::Edit& editToShow)
    : edit (editToShow)
{
    addAndMakeVisible (masterStrip);
    addAndMakeVisible (stripArea);
    stripArea.addAndMakeVisible (addTracksButton);
    addTracksButton.setColour (juce::TextButton::buttonColourId, PT::buttonFace.withAlpha (0.45f));   // a slim column after the last strip
    addTracksButton.setColour (juce::TextButton::textColourOffId, PT::textPrimary);
    addTracksButton.setTooltip ("Add tracks (New Tracks)");
    addTracksButton.onClick = [this] { if (onAddTracks) onAddTracks(); };
    addChildComponent (horizontalScrollBar);
    horizontalScrollBar.addListener (this);
    horizontalScrollBar.setAutoHide (false);

    rebuildStrips();
    // (The timer starts when the panel is shown -- see visibilityChanged.)
}

MixPanel::~MixPanel()
{
    horizontalScrollBar.removeListener (this);
}

void MixPanel::rebuildStrips()
{
    strips.clear();
    PreFaderMetering::apply (edit);   // new tracks' meters on the session's side of the fader

    const auto audioTracks = te::getAudioTracks (edit);

    for (auto* track : TrackStacks::getMixerTracks (edit))
    {
        if (TrackStacks::isHiddenTrack (*track))
            continue;

        auto* strip = strips.add (new ChannelStrip (edit, *track, *this));
        strip->number = audioTracks.indexOf (dynamic_cast<te::AudioTrack*> (track)) + 1;   // (as the Edit window numbers it)
        stripArea.addAndMakeVisible (strip);
    }

    resized();
}

void MixPanel::paint (juce::Graphics& g)
{
    g.fillAll (PT::recessedBg);
}

void MixPanel::resized()
{
    auto r = getLocalBounds();
    const int stripWidth = MixViews::stripWidth();

    masterStrip.setBounds (r.removeFromRight (stripWidth).reduced (2));
    r.removeFromRight (4);

    const bool needsScroll = strips.size() * stripWidth + 44 > r.getWidth();
    horizontalScrollBar.setVisible (needsScroll);

    if (needsScroll)
        horizontalScrollBar.setBounds (r.removeFromBottom (12));

    stripArea.setBounds (r);

    // A short window (a laptop's): the console folds before the faders vanish.
    // The rows a strip has besides the console and its fader (its 4-pixel margins, too).
    {
        const int rows = 8 + MixViews::ioRowsHeight() + MixViews::consoleBarRowHeight() + MixViews::panRowsHeight() + MixViews::buttonRowsHeight()
                       + MixViews::insertRowsHeight (PluginHosting::numInsertSlots) + MixViews::faderGap + MixViews::footRowsHeight();
        const bool fits = r.getHeight() - rows - (ConsoleSection::preferredHeight + 3) >= 150;

        if (fits != MixViews::consoleFits)
        {
            MixViews::consoleFits = fits;

            for (auto* s : strips)
                s->resized();

            masterStrip.resized();
        }
    }

    layoutStrips();
}

int MixPanel::shownStripWidth() const
{
    // Wider strips while there's room (up to a third wider), the usual width once
    // they'd need scrolling -- rather than half the mixer left empty.
    const int base = MixViews::stripWidth();

    if (strips.isEmpty())
        return base;

    const int fits = (stripArea.getWidth() - 44) / strips.size();
    return juce::jlimit (base, base + base / 3, fits);
}

void MixPanel::layoutStrips()
{
    const int stripWidth = shownStripWidth();
    auto contentWidth = strips.size() * stripWidth + 44;   // (and the "+" after the last strip)
    auto visibleWidth = stripArea.getWidth();

    scrollX = juce::jlimit (0, juce::jmax (0, contentWidth - visibleWidth), scrollX);

    for (int i = 0; i < strips.size(); ++i)
        strips[i]->setBounds (juce::Rectangle<int> (i * stripWidth - scrollX, 0, stripWidth, stripArea.getHeight()).reduced (2));

    // The "+": a strip-high column after the last strip, lined up with them.
    addTracksButton.setBounds (juce::Rectangle<int> (strips.size() * stripWidth - scrollX, 0, 36, stripArea.getHeight()).reduced (2));

    horizontalScrollBar.setRangeLimits (0.0, (double) juce::jmax (contentWidth, visibleWidth), juce::dontSendNotification);
    horizontalScrollBar.setCurrentRange ((double) scrollX, (double) visibleWidth, juce::dontSendNotification);
}

void MixPanel::scrollBarMoved (juce::ScrollBar*, double newRangeStart)
{
    scrollX = juce::roundToInt (newRangeStart);
    layoutStrips();
}

void MixPanel::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
    if (! horizontalScrollBar.isVisible())
        return;

    auto delta = std::abs (wheel.deltaX) > std::abs (wheel.deltaY) ? wheel.deltaX : wheel.deltaY;
    scrollX = juce::roundToInt (scrollX - delta * 300.0f);
    layoutStrips();
}

void MixPanel::timerCallback()
{
    TONEMATIC_PROFILE_SCOPE ("MixPanel::timerCallback");
    // The track count can change while this view isn't visible (tracks
    // added from the Edit view) -- catch up before refreshing.
    {
        auto signature = TrackStacks::getLayoutSignature (edit);

        if (signature != layoutSignature)
        {
            layoutSignature = signature;
            rebuildStrips();
        }
    }

    Routing::syncReceiveBusNames (edit);

    for (auto* strip : strips)
        strip->refresh();

    masterStrip.refresh();
}

void MixPanel::visibilityChanged()
{
    // Only while on screen: hidden (Edit/Mix/Master switch), the timer
    // kept refreshing for nothing -- the Mix window alone was 2% of a core
    // at idle with 27 tracks.
    if (isVisible())
        startTimerHz (25);
    else
        stopTimer();
}

//==============================================================================
juce::String MixPanel::runTest()
{
    juce::String report;
    auto line = [&report] (const juce::String& t) { report << t << juce::newLine; };

    AtijEdit::State testState;
    auto* previous = editState;
    editState = &testState;
    setSize (1600, 1000);
    rebuildStrips();
    timerCallback();

    line ("strips: " + juce::String (strips.size()) + "; numbers: " + [this] { juce::StringArray n; for (auto* s : strips) n.add (juce::String (s->number)); return n.joinIntoString (" "); }());

    if (strips.size() < 2)
        return report + "need two tracks";

    auto* first = strips[0];
    auto* second = strips[1];

    first->select (false);
    line ("click strip 1: selected " + juce::String (testState.numSelectedTracks()) + ", it's strip 1: " + (testState.isTrackSelected (first->getTrackID()) ? "yes" : "no"));
    second->select (true);
    line ("Ctrl+click strip 2: selected " + juce::String (testState.numSelectedTracks()));
    second->select (true);
    line ("Ctrl+click strip 2 again: selected " + juce::String (testState.numSelectedTracks()));

    // Input monitoring.
    auto* track = dynamic_cast<te::AudioTrack*> (te::findTrackForID (edit, first->getTrackID()));
    const bool before = track != nullptr && AtijEngine::isInputMonitoringEnabled (*track);
    first->monitorButton.onClick();   // (what a click does; triggerClick would post it for later)
    line (juce::String ("I button: input monitoring ") + (before ? "on" : "off") + " -> " + (track != nullptr && AtijEngine::isInputMonitoringEnabled (*track) ? "on" : "off")
          + (TrackInputs::getInput (*track) == nullptr ? " (the track has no input, so nothing to monitor -- as in the Edit window)" : ""));

    // Automation mode.
    track->automationMode.setValue (te::AutomationMode::latch, nullptr);
    first->refresh();
    line ("automation mode Latch shows: " + first->automationButton.getButtonText());
    track->automationMode.setValue (te::AutomationMode::read, nullptr);
    first->refresh();

    // Insert slots: the inserts plus one empty, at least five, at most ten.
    auto countShown = [first] { return first->numShownSlots(); };
    line ("inserts " + juce::String (PluginHosting::getInserts (*track).size()) + ": slots shown " + juce::String (countShown()));

    for (int i = 0; i < 6; ++i)
        if (auto p = edit.getPluginCache().createNewPlugin (te::ReverbPlugin::xmlTypeName, {}))
            track->pluginList.insertPlugin (p, 0, nullptr);

    first->refresh();
    line ("inserts " + juce::String (PluginHosting::getInserts (*track).size()) + ": slots shown " + juce::String (countShown()));

    for (int i = 0; i < 6; ++i)
        if (auto p = edit.getPluginCache().createNewPlugin (te::ReverbPlugin::xmlTypeName, {}))
            track->pluginList.insertPlugin (p, 0, nullptr);

    first->refresh();
    line ("inserts " + juce::String (PluginHosting::getInserts (*track).size()) + ": slots shown " + juce::String (countShown()) + " (the most)");

    // The peak readout keeps the highest level until cleared.
    first->maxPeakDb = 1.5f;
    line ("peak readout over 0 dB: " + juce::String (first->maxPeakDb, 1) + " (shown red)");

    editState = previous;
    return report;
}
