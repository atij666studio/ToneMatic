#include "StartupProfile.h"
#include "SongKey.h"
#include "Timecode.h"
#include "TransportBar.h"
#include "ui/HardwareStyle.h"
#include "TempoMap.h"
#include "PrePostRoll.h"
#include "Varispeed.h"
#include "EngineHelpers.h"
#include "ToolbarLayout.h"
#include "pt/PTColours.h"

using namespace tracktion::literals;
using namespace std::literals; // brings in the chrono "0s" literal TimePosition converts from

namespace
{
    juce::String formatBarsBeatsTicks (te::Edit& edit, te::TimePosition pos)
    {
        auto bb = edit.tempoSequence.toBarsAndBeats (pos);
        auto ticks = juce::roundToInt (bb.getFractionalBeats().inBeats() * 960.0);

        // Both fields are stored 0-based; Pro Tools counters are 1-based.
        return juce::String::formatted ("%03d|%02d|%03d", bb.bars + 1, bb.getWholeBeats() + 1, ticks);
    }

    void styleValueLabel (juce::Label& l)
    {
        l.setEditable (false, true, false); // double-click to type
        l.setJustificationType (juce::Justification::centred);
        l.setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);   // (in a display window: paint)
        l.setColour (juce::Label::textColourId, PT::counterText);
        l.setFont (juce::Font (juce::FontOptions (15.0f, juce::Font::bold)));
    }

    void styleCaption (juce::Label& l)
    {
        l.setJustificationType (juce::Justification::centredRight);
        l.setColour (juce::Label::textColourId, PT::textSecondary);
        l.setFont (juce::Font (juce::FontOptions (12.0f)));
    }
}

TransportBar::TransportBar (te::Edit& editToControl, AtijEdit::State& editStateToShare)
    : edit (editToControl), state (editStateToShare)
{
    for (auto* b : { &returnButton, &rewindButton, &stopButton, &playButton, &forwardButton, &recordButton, &loopButton, &clickButton,
                     &countButton, &punchButton, &prePostButton, &speedButton })
        addAndMakeVisible (b);

    for (auto* l : { &tempoCaption, &tempoValue, &meterCaption, &meterValue })
        addAndMakeVisible (l);

    addAndMakeVisible (loudness);
    addAndMakeVisible (cpu);

    // Hardware keys: symbols on the transport keys, LEDs on the switches.
    for (auto* b : { &returnButton, &rewindButton, &stopButton, &playButton, &forwardButton, &recordButton, &loopButton, &clickButton,
                     &countButton, &punchButton, &prePostButton, &speedButton })
        b->setLookAndFeel (&keysLook);

    const std::pair<juce::TextButton*, const char*> icons[] =
        { { &returnButton, "return" }, { &rewindButton, "rewind" }, { &stopButton, "stop" }, { &playButton, "play" }, { &forwardButton, "forward" }, { &recordButton, "record" } };

    for (auto& [b, icon] : icons)
        b->getProperties().set ("icon", icon);

    punchButton.getProperties().set ("ledColour", (juce::int64) 0xffff4436);
    clickButton.getProperties().set ("ledColour", (juce::int64) 0xff4bea6a);

    returnButton.setTooltip ("Return to start");
    rewindButton.setTooltip ("Rewind 2 seconds (approximation -- not true press-and-hold scrub yet)");
    forwardButton.setTooltip ("Forward 2 seconds (approximation -- not true press-and-hold scrub yet)");
    loopButton.setTooltip ("Loop Playback (Ctrl/Cmd+Shift+L): loops the time selection -- make one with the Select tool");
    clickButton.setTooltip ("Metronome click on/off -- right-click for level, accent and record-only");
    countButton.setTooltip ("Count-in before recording (Off / beats / bars)");
    punchButton.setTooltip ("Punch recording: record only inside the time selection");
    countButton.onClick = [this] { showCountMenu(); };
    punchButton.onClick = [this] { togglePunch(); };
    prePostButton.onClick = [this] { togglePrePostRoll(); };
    speedButton.onClick = [this] { showSpeedMenu(); };
    prePostButton.addMouseListener (this, false); // right-click: amounts (see mouseDown)
    clickButton.addMouseListener (this, false);   // right-click: metronome options

    returnButton.onClick = [this] { edit.getTransport().setPosition (0s); };

    rewindButton.onClick = [this]
    {
        auto& transport = edit.getTransport();
        auto newPos = juce::jmax (0.0, transport.getPosition().inSeconds() - 2.0);
        transport.setPosition (te::TimePosition::fromSeconds (newPos));
    };

    forwardButton.onClick = [this]
    {
        auto& transport = edit.getTransport();
        transport.setPosition (te::TimePosition::fromSeconds (transport.getPosition().inSeconds() + 2.0));
    };

    playButton.onClick   = [this] { PrePostRoll::togglePlayback (edit, state); };

    // Stop (keeps a recording); pressed again when stopped, back to the start (Logic).
    stopButton.setTooltip ("Stop -- again to go back to the start");
    stopButton.onClick = [this]
    {
        auto& transport = edit.getTransport();
        state.playStopAt = -1.0;

        if (transport.isPlaying() || transport.isRecording())
            transport.stop (false, false);   // (false: keep what was recorded)
        else
            transport.setPosition (0s);
    };
    recordButton.onClick = [this] { AtijEngine::toggleRecording (edit); };
    loopButton.onClick   = [this] { toggleLoop(); };
    clickButton.onClick  = [this] { toggleClick(); };

    styleCaption (tempoCaption);
    styleCaption (meterCaption);
    styleValueLabel (tempoValue);
    styleValueLabel (meterValue);
    tempoValue.setTooltip ("Tempo at the playhead in BPM -- double-click to type a new one "
                           "(add tempo changes on the Tempo ruler)");
    meterValue.setTooltip ("Time signature at the playhead -- double-click to type e.g. 3/4 or 6/8 "
                           "(add meter changes on the Meter ruler)");

    // Both edit whichever tempo/meter is in effect at the playhead; clips
    // stay on their bars (see TempoMap.h).
    tempoValue.onTextChange = [this]
    {
        TempoMap::setBpm (edit.tempoSequence.getTempoAt (edit.getTransport().getPosition()),
                          tempoValue.getText().getDoubleValue());
        refreshTempoAndMeter(); // shows the real value, e.g. after junk input
    };

    addAndMakeVisible (keyButton);
    keyButton.setTooltip ("The song's key -- the MIDI editor, Chord Pads and the Chord Trigger follow it. Click to choose or detect it.");
    keyButton.onClick = [this] { SongKey::showMenu (edit, &keyButton, [this] { refreshTempoAndMeter(); }); };

    meterValue.onTextChange = [this]
    {
        if (auto [num, den] = TempoMap::parseMeter (meterValue.getText()); num > 0)
            TempoMap::setMeter (edit, edit.tempoSequence.getTimeSigAt (edit.getTransport().getPosition()), num, den);

        refreshTempoAndMeter();
    };

    edit.getTransport().addChangeListener (this);
    updateButtonStates();
    refreshTempoAndMeter();
    startTimerHz (15);
}

TransportBar::~TransportBar()
{
    for (auto* b : { &returnButton, &rewindButton, &stopButton, &playButton, &forwardButton, &recordButton, &loopButton, &clickButton,
                     &countButton, &punchButton, &prePostButton, &speedButton })
        b->setLookAndFeel (nullptr);

    edit.getTransport().removeChangeListener (this);
}

void TransportBar::paint (juce::Graphics& g)
{
    TONEMATIC_PROFILE_SCOPE ("TransportBar::paint");
    HardwareStyle::drawPanelStrip (g, getLocalBounds());
    HardwareStyle::drawDisplayWindow (g, counterArea.toFloat(), PT::counterBg);

    for (auto* l : { &tempoValue, &meterValue })
        if (l->isVisible())
            HardwareStyle::drawDisplayWindow (g, l->getBounds().toFloat(), PT::counterBg);

    // As big as the counter's height allows, smaller if the text wouldn't fit across.
    const auto text = formatCounter (edit.getTransport().getPosition());
    juce::Font font (juce::FontOptions (counterArea.getHeight() * 0.55f, juce::Font::bold));
    const auto room = (float) counterArea.getWidth() - 20.0f;

    if (const auto w = juce::GlyphArrangement::getStringWidth (font, text); w > room && w > 0.0f)
        font = font.withHeight (font.getHeight() * room / w);

    g.setColour (PT::counterText);
    g.setFont (font);
    g.drawText (text, counterArea.reduced (10, 0), juce::Justification::centredRight);

    // Which format, small in the corner.
    static const char* const names[] = { "Bars|Beats", "Min:Sec", "Samples", "Timecode" };
    g.setColour (PT::counterText.withAlpha (0.45f));
    g.setFont (juce::Font (juce::FontOptions (9.0f)));
    g.drawText (names[juce::jlimit (0, (int) numCounterFormats - 1, counterFormat)],
                counterArea.reduced (5, 2), juce::Justification::topLeft);
}

juce::String TransportBar::formatCounter (te::TimePosition pos) const
{
    switch (counterFormat)
    {
        case minSecs:
        {
            auto s = pos.inSeconds();
            auto mins = (int) (s / 60.0);
            return juce::String (mins) + ":" + juce::String (s - mins * 60.0, 3).paddedLeft ('0', 6);
        }

        case samples:
            return juce::String ((juce::int64) std::llround (pos.inSeconds() * edit.engine.getDeviceManager().getSampleRate()));

        case timecode:
            return Timecode::format (edit, pos);

        default:
            return formatBarsBeatsTicks (edit, pos);
    }
}

void TransportBar::mouseDown (const juce::MouseEvent& e)
{
    if (e.eventComponent == &clickButton)
    {
        if (e.mods.isPopupMenu())
            showClickMenu();

        return;
    }

    if (e.eventComponent == &prePostButton)
    {
        if (e.mods.isPopupMenu())
            showPrePostMenu();

        return;
    }

    if (e.eventComponent != this)
        return;

    if (! counterArea.contains (e.getPosition()))
    {
        if (e.mods.isPopupMenu())
            ToolbarLayout::showMenu();

        return;
    }

    auto choose = [] (int format)
    {
        counterFormat = format;
        if (onCounterFormatChanged) onCounterFormatChanged();
    };

    if (e.mods.isPopupMenu())
    {
        juce::PopupMenu menu;
        menu.addSectionHeader ("Counter");
        menu.addItem (1, "Bars|Beats", true, counterFormat == barsBeats);
        menu.addItem (2, "Min:Sec", true, counterFormat == minSecs);
        menu.addItem (3, "Samples", true, counterFormat == samples);
        menu.addItem (4, "Timecode (" + juce::String (Timecode::getRate (edit).name) + " fps)", true, counterFormat == timecode);
        menu.addSeparator();
        menu.addItem (5, "Timecode Settings (frame rate, session start)...");
        menu.showMenuAsync ({}, [this, choose] (int r)
        {
            if (r == 5)
                Timecode::showSettings (edit, [this] { repaint(); });
            else if (r > 0)
                choose (r - 1);
        });
    }
    else
    {
        choose ((counterFormat + 1) % numCounterFormats);
    }
}

int TransportBar::getMinimumWidth() const
{
    using ToolbarLayout::isShown;
    int w = 8 + 44 + 36 + 12 + 150 + 8 + 10;    // play, record, a readable counter

    if (isShown ("locate"))      w += 3 * 36;
    if (isShown ("tempoMeter"))  w += 210;   // (the Key button only takes room the counter can spare)
    if (isShown ("loop"))        w += 52;
    if (isShown ("click"))       w += 52;
    if (isShown ("count"))       w += 56;
    if (isShown ("punch"))       w += 56;
    if (isShown ("prePost"))     w += 70;
    if (isShown ("speed"))       w += 60;
    if (isShown ("loudness"))    w += 112;
    if (isShown ("cpu"))         w += 84;

    return w;
}

void TransportBar::resized()
{
    using ToolbarLayout::isShown;
    auto r = getLocalBounds().reduced (4);

    const bool locate = isShown ("locate"), tempoMeter = isShown ("tempoMeter");

    for (auto* c : std::initializer_list<juce::Component*> { &returnButton, &rewindButton, &forwardButton })
        c->setVisible (locate);

    for (auto* c : std::initializer_list<juce::Component*> { &tempoCaption, &tempoValue, &meterCaption, &meterValue })
        c->setVisible (tempoMeter);

    // The toggles on the right, in order, with their widths.
    const std::pair<juce::TextButton*, const char*> toggles[] =
    {
        { &loopButton, "loop" }, { &clickButton, "click" }, { &countButton, "count" }, { &punchButton, "punch" }, { &prePostButton, "prePost" },
        { &speedButton, "speed" }
    };

    auto widthOf = [this] (const juce::TextButton* b) { return b == &prePostButton ? 64 : b == &speedButton ? 72 : b == &countButton ? 84 : (b == &loopButton || b == &clickButton ? 52 : 56); };
    int togglesWidth = 0;

    for (auto& [button, id] : toggles)
    {
        button->setVisible (isShown (id));

        if (button->isVisible())
            togglesWidth += widthOf (button);
    }

    if (locate) returnButton.setBounds (r.removeFromLeft (36).reduced (1));
    if (locate) rewindButton.setBounds (r.removeFromLeft (36).reduced (1));
    stopButton.setBounds (r.removeFromLeft (36).reduced (1));
    playButton.setBounds (r.removeFromLeft (44).reduced (1));
    if (locate) forwardButton.setBounds (r.removeFromLeft (36).reduced (1));
    recordButton.setBounds (r.removeFromLeft (36).reduced (1));

    // The counter takes whatever the rest leaves (the floating transport
    // can be resized), within reason.
    r.removeFromLeft (12);
    const bool showLoudness = isShown ("loudness");
    loudness.setVisible (showLoudness);
    const bool showCpu = isShown ("cpu");
    cpu.setVisible (showCpu);
    const auto rest = 8 + (tempoMeter ? 210 : 0) + (showLoudness ? 112 : 0) + (showCpu ? 84 : 0) + 10 + togglesWidth;
    int counterWidth = juce::jlimit (120, 420, r.getWidth() - rest);
    const bool keyFits = tempoMeter && counterWidth >= 190;

    if (keyFits)
        counterWidth -= 64;

    keyButton.setVisible (keyFits);
    counterArea = r.removeFromLeft (counterWidth);

    r.removeFromLeft (8);

    if (tempoMeter)
    {
        tempoCaption.setBounds (r.removeFromLeft (44));
        tempoValue.setBounds (r.removeFromLeft (70).reduced (2, 4));
        meterCaption.setBounds (r.removeFromLeft (46));
        meterValue.setBounds (r.removeFromLeft (50).reduced (2, 4));
        if (keyFits)
            keyButton.setBounds (r.removeFromLeft (64).reduced (2, 4));
    }

    if (showLoudness)
    {
        r.removeFromLeft (8);
        loudness.setBounds (r.removeFromLeft (104));
    }

    if (showCpu)
    {
        r.removeFromLeft (6);
        cpu.setBounds (r.removeFromLeft (78));
    }

    r.removeFromLeft (10);

    for (auto& [button, id] : toggles)
        if (button->isVisible())
            button->setBounds (r.removeFromLeft (widthOf (button)).reduced (1));
}

void TransportBar::toggleLoop()
{
    auto& transport = edit.getTransport();

    if (transport.looping.get())
    {
        transport.looping = false;
    }
    else if (! state.timeSelection.isEmpty())
    {
        transport.setLoopRange (state.timeSelection);
        transport.looping = true;
    }
    else if (transport.getLoopRange().getLength().inSeconds() > 0.01)   // the last loop again (drawn in the ruler)
    {
        transport.looping = true;
    }

    updateButtonStates();
}

void TransportBar::showClickMenu()
{
    // Tracktion's click level is a gain from 0.2 to 1.0.
    const float levels[] = { 1.0f, 0.71f, 0.5f, 0.35f, 0.2f };
    juce::PopupMenu level;

    for (int i = 0; i < (int) std::size (levels); ++i)
        level.addItem (100 + i, juce::String (juce::roundToInt (juce::Decibels::gainToDecibels (levels[i]))) + " dB", true,
                       std::abs (edit.getClickTrackVolume() - levels[i]) < 0.02f);

    juce::PopupMenu menu;
    menu.addSectionHeader ("Metronome");
    menu.addItem (1, "Click on", true, edit.clickTrackEnabled.get());
    menu.addSubMenu ("Level", level);
    menu.addItem (2, "Accent the first beat of each bar", true, edit.clickTrackEmphasiseBars.get());
    menu.addItem (3, "Only while recording", true, edit.clickTrackRecordingOnly.get());

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&clickButton),
                        [this, sp = juce::Component::SafePointer<TransportBar> (this), levels] (int r)
    {
        if (sp == nullptr || r == 0)
            return;

        if (r == 1)        toggleClick();
        else if (r == 2)   edit.clickTrackEmphasiseBars = ! edit.clickTrackEmphasiseBars.get();
        else if (r == 3)   edit.clickTrackRecordingOnly = ! edit.clickTrackRecordingOnly.get();
        else if (r >= 100) edit.setClickTrackVolume (levels[r - 100]);

        updateButtonStates();
    });
}

void TransportBar::showSpeedMenu()
{
    juce::PopupMenu menu;
    Varispeed::addToMenu (menu, edit, [sp = juce::Component::SafePointer<TransportBar> (this)] { if (sp != nullptr) sp->updateButtonStates(); });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&speedButton));
}

void TransportBar::showPrePostMenu()
{
    const double amounts[] = { 0.0, 0.5, 1.0, 2.0, 3.0, 4.0 };
    juce::PopupMenu pre, post;

    for (int i = 0; i < (int) std::size (amounts); ++i)
    {
        auto label = amounts[i] == 0.0 ? juce::String ("None") : juce::String (amounts[i], 1) + " s";
        pre.addItem (100 + i, label, true, std::abs (PrePostRoll::getPre (edit) - amounts[i]) < 1.0e-6);
        post.addItem (200 + i, label, true, std::abs (PrePostRoll::getPost (edit) - amounts[i]) < 1.0e-6);
    }

    juce::PopupMenu menu;
    menu.addItem (1, "Pre/Post-Roll on", true, PrePostRoll::isOn (edit));
    menu.addSubMenu ("Pre-Roll", pre);
    menu.addSubMenu ("Post-Roll", post);

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&prePostButton),
                        [this, sp = juce::Component::SafePointer<TransportBar> (this), amounts] (int r)
    {
        if (sp == nullptr || r == 0)
            return;

        if (r == 1)                        PrePostRoll::setOn (edit, ! PrePostRoll::isOn (edit));
        else if (r >= 200)                 PrePostRoll::setPost (edit, amounts[r - 200]);
        else if (r >= 100)                 PrePostRoll::setPre (edit, amounts[r - 100]);

        updateButtonStates();
    });
}

void TransportBar::showCountMenu()
{
    using CountIn = te::Edit::CountIn;
    auto current = edit.getCountInMode();

    juce::PopupMenu menu;
    menu.addSectionHeader ("Count-in before recording");
    menu.addItem (1, "Off",     true, current == CountIn::none);
    menu.addItem (2, "1 Beat",  true, current == CountIn::oneBeat);
    menu.addItem (3, "2 Beats", true, current == CountIn::twoBeat);
    menu.addItem (4, "1 Bar",   true, current == CountIn::oneBar);
    menu.addItem (5, "2 Bars",  true, current == CountIn::twoBar);

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&countButton),
                        [this, sp = juce::Component::SafePointer<TransportBar> (this)] (int result)
    {
        if (sp == nullptr || result == 0)
            return;

        const CountIn modes[] = { CountIn::none, CountIn::oneBeat, CountIn::twoBeat, CountIn::oneBar, CountIn::twoBar };
        edit.setCountInMode (modes[result - 1]);
        updateButtonStates();
    });
}

void TransportBar::togglePunch()
{
    // The engine punches in/out at the loop range, so that tracks the time
    // selection while Punch is on (see timerCallback).
    if (! edit.recordingPunchInOut.get() && state.timeSelection.isEmpty())
        return; // nothing to punch into

    edit.recordingPunchInOut = ! edit.recordingPunchInOut.get();

    if (edit.recordingPunchInOut.get())
        edit.getTransport().setLoopRange (state.timeSelection);

    updateButtonStates();
}

void TransportBar::togglePrePostRoll()
{
    PrePostRoll::setOn (edit, ! PrePostRoll::isOn (edit));
    updateButtonStates();
}

void TransportBar::toggleClick()
{
    edit.clickTrackEnabled = ! edit.clickTrackEnabled.get();
    updateButtonStates();
}

void TransportBar::changeListenerCallback (juce::ChangeBroadcaster*)
{
    updateButtonStates();
}

void TransportBar::timerCallback()
{
    TONEMATIC_PROFILE_SCOPE ("TransportBar::timerCallback");
    PrePostRoll::checkForEnd (edit, state);

    // Varispeed: new clips get the stretcher, a new playback context the speed.
    if (++speedTicks >= 8)
    {
        speedTicks = 0;
        Varispeed::apply (edit);
    }

    // Count-in, punch, pre/post-roll, loop and click can also change from
    // the menus, the other transport or a session load: follow them.
    {
        auto& t = edit.getTransport();
        const int buttonState = edit.getNumCountInBeats() * 32 + (edit.recordingPunchInOut.get() ? 1 : 0)
                              + (PrePostRoll::isOn (edit) ? 2 : 0) + (t.looping.get() ? 4 : 0) + (edit.clickTrackEnabled.get() ? 8 : 0)
                              + juce::roundToInt (Varispeed::getPercent (edit)) * 100000 + (Varispeed::keepsPitch (edit) ? 50000 : 0);

        if (buttonState != lastButtonState)
        {
            lastButtonState = buttonState;
            updateButtonStates();
        }
    }

    // Only redraw the counter when the position actually moved.
    auto pos = edit.getTransport().getPosition().inSeconds();

    if (pos != lastCounterPosition || counterFormat != lastCounterFormat)
    {
        lastCounterPosition = pos;
        lastCounterFormat = counterFormat;
        repaint (counterArea);
    }

    // Keep looping the *current* selection if it's redrawn while looping,
    // as PT does.
    auto& transport = edit.getTransport();

    if ((transport.looping.get() || edit.recordingPunchInOut.get()) && ! state.timeSelection.isEmpty()
         && transport.getLoopRange() != state.timeSelection)
        transport.setLoopRange (state.timeSelection);

    // Tempo/meter can change underneath (undo) -- keep the display honest.
    if (! tempoValue.isBeingEdited() && ! meterValue.isBeingEdited())
        refreshTempoAndMeter();

    updateButtonStates();
}

void TransportBar::refreshTempoAndMeter()
{
    auto pos = edit.getTransport().getPosition();
    auto tempoText = juce::String (edit.tempoSequence.getTempoAt (pos).getBpm(), 2);
    auto meterText = edit.tempoSequence.getTimeSigAt (pos).getStringTimeSig();

    if (tempoValue.getText() != tempoText) tempoValue.setText (tempoText, juce::dontSendNotification);
    if (meterValue.getText() != meterText) meterValue.setText (meterText, juce::dontSendNotification);

    if (const auto keyText = SongKey::get (edit).getName (true); keyButton.getButtonText() != keyText)
        keyButton.setButtonText (keyText);
}

void TransportBar::updateButtonStates()
{
    auto& transport = edit.getTransport();

    playButton.setColour (juce::TextButton::buttonColourId,
                           transport.isPlaying() ? PT::toolSelected : PT::buttonFace);

    // The hardware keys' lights.
    auto light = [] (juce::TextButton& b, bool on)
    {
        if (! b.getProperties().contains ("lit") || (bool) b.getProperties()["lit"] != on)
        {
            b.getProperties().set ("lit", on);
            b.repaint();
        }
    };

    light (playButton, transport.isPlaying());
    light (recordButton, transport.isRecording());
    light (loopButton, transport.looping.get());
    light (clickButton, edit.clickTrackEnabled.get());
    light (countButton, edit.getNumCountInBeats() > 0);
    light (prePostButton, PrePostRoll::isOn (edit));
    light (punchButton, edit.recordingPunchInOut.get());
    light (speedButton, Varispeed::isActive (edit));
    recordButton.setColour (juce::TextButton::buttonColourId,
                             transport.isRecording() ? PT::recordLit : PT::recordDim);
    recordButton.setColour (juce::TextButton::textColourOnId, juce::Colours::white);
    recordButton.setColour (juce::TextButton::textColourOffId, juce::Colours::white);

    loopButton.setColour (juce::TextButton::buttonColourId,
                          transport.looping.get() ? PT::toolSelected : PT::buttonFace);
    clickButton.setColour (juce::TextButton::buttonColourId,
                           edit.clickTrackEnabled.get() ? PT::toolSelected : PT::buttonFace);

    // Says what it counts ("Count 2 Bars"), not a bare number of beats.
    auto beats = edit.getNumCountInBeats();
    {
        using CountIn = te::Edit::CountIn;
        const auto mode = edit.getCountInMode();
        countButton.setButtonText (mode == CountIn::oneBeat ? "Count 1 Beat"
                                 : mode == CountIn::twoBeat ? "Count 2 Beats"
                                 : mode == CountIn::oneBar  ? "Count 1 Bar"
                                 : mode == CountIn::twoBar  ? "Count 2 Bars"
                                                            : "Count-In");
    }
    countButton.setColour (juce::TextButton::buttonColourId, beats > 0 ? PT::toolSelected : PT::buttonFace);
    prePostButton.setColour (juce::TextButton::buttonColourId, PrePostRoll::isOn (edit) ? PT::toolSelected : PT::buttonFace);
    prePostButton.setTooltip ("Pre/post-roll: play from " + juce::String (PrePostRoll::getPre (edit), 1) + " s before the selection to "
                              + juce::String (PrePostRoll::getPost (edit), 1) + " s after it -- click to switch on/off, right-click for amounts");
    punchButton.setColour (juce::TextButton::buttonColourId,
                           edit.recordingPunchInOut.get() ? PT::recordLit : PT::buttonFace);
    speedButton.setButtonText (Varispeed::isActive (edit) ? "Speed " + Varispeed::describe (edit) : juce::String ("Speed"));
    speedButton.setColour (juce::TextButton::buttonColourId, Varispeed::isActive (edit) ? PT::toolSelected : PT::buttonFace);
    speedButton.setTooltip ("Varispeed: play the session slower or faster"
                            + juce::String (Varispeed::keepsPitch (edit) ? " without changing its pitch" : ", pitch following (tape)")
                            + " -- for learning and practice. Click for speeds. Bounces stay at normal speed."); 
}
