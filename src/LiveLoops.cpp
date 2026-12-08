#include "LiveLoops.h"
#include "ClipTempo.h"
#include "EngineHelpers.h"
#include "Dialogs.h"
#include "pt/PTColours.h"

namespace
{
    constexpr int defaultScenes = 8, toolbarHeight = 34, headerHeight = 28, rowHeight = 48, nameWidth = 150, cellWidth = 118;

    //==============================================================================
    // Launch timing (as Tracktion's clip launcher demo does it).
    te::LaunchQuantisation& quantisationFor (te::Clip& c)
    {
        if (! c.usesGlobalLaunchQuatisation())
            if (auto q = c.getLaunchQuantisation())
                return *q;

        return c.edit.getLaunchQuantisation();
    }

    std::optional<te::MonotonicBeat> launchPosition (te::Edit& edit, const te::LaunchQuantisation& lq)
    {
        auto epc = edit.getTransport().getCurrentPlaybackContext();

        if (epc == nullptr)
            return {};

        auto syncPoint = epc->getSyncPoint();

        if (! syncPoint)
            return {};

        auto pos = syncPoint->beat;
        auto quantised = pos;

        for (int guard = 0; guard < 64; ++guard)
        {
            quantised = lq.getNext (quantised);

            if (quantised >= te::BeatPosition())
                break;

            quantised = quantised + te::BeatDuration::fromBeats (0.001);
        }

        return te::MonotonicBeat { syncPoint->monotonicBeat.v + (quantised - pos) };
    }

    void ensureGrid (te::Edit& edit, int scenes)
    {
        scenes = juce::jmax (scenes, edit.getSceneList().getNumScenes());
        edit.getSceneList().ensureNumberOfScenes (scenes);

        for (auto* t : te::getAudioTracks (edit))
            t->getClipSlotList().ensureNumberOfSlots (scenes);
    }

    te::ClipSlot* slotAt (te::AudioTrack& track, int scene)
    {
        auto slots = track.getClipSlotList().getClipSlots();
        return scene >= 0 && scene < slots.size() ? slots[scene] : nullptr;
    }

    bool isPlayingOrQueued (te::Clip& c)
    {
        if (auto lh = c.getLaunchHandle())
            return lh->getPlayingStatus() == te::LaunchHandle::PlayState::playing
                    || lh->getQueuedStatus() == te::LaunchHandle::QueueState::playQueued;

        return false;
    }

    void stopClip (te::Clip& c)
    {
        if (auto lh = c.getLaunchHandle())
            lh->stop (c.edit.getTransport().isPlaying() ? launchPosition (c.edit, quantisationFor (c)) : std::nullopt);
    }

    // A cell's clip loops over its whole length.
    void makeLoop (te::Clip& c)
    {
        if (auto* ac = dynamic_cast<te::AudioClipBase*> (&c))
            ac->setUsesProxy (false);

        if (auto* mc = dynamic_cast<te::MidiClip*> (&c))
            mc->setLoopRangeBeats (mc->getEditBeatRange());
        else if (auto* wave = dynamic_cast<te::WaveAudioClip*> (&c))
        {
            if (ClipTempo::getBpm (*wave) <= 0.0)   // unknown: as recorded, at the session tempo
                ClipTempo::setBpm (*wave, c.edit.tempoSequence.getTempoAt (te::TimePosition()).getBpm());

            wave->setAutoTempo (true);
            wave->setLoopRangeBeats ({ te::BeatPosition(), wave->getLengthInBeats() });
        }
    }

    //==============================================================================
    class Grid : public juce::Component,
                 private juce::Timer
    {
    public:
        Grid (te::Edit& e, std::function<void (te::Clip&)> openEditor) : edit (e), openMidiEditor (std::move (openEditor))
        {
            ensureGrid (edit, defaultScenes);
            updateSize();
            startTimerHz (15);
        }

        void updateSize()
        {
            setSize (nameWidth + numScenes() * cellWidth + 60, headerHeight + juce::jmax (1, (int) te::getAudioTracks (edit).size()) * rowHeight + 4);
        }

        int numScenes() const   { return edit.getSceneList().getNumScenes(); }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (PT::timelineBg);
            auto tracks = te::getAudioTracks (edit);
            const bool blink = (juce::Time::getMillisecondCounter() / 250) % 2 == 0;

            // Scene buttons along the top.
            g.setFont (juce::FontOptions (12.0f, juce::Font::bold));

            for (int s = 0; s < numScenes(); ++s)
            {
                auto r = sceneButton (s).toFloat().reduced (3.0f, 3.0f);
                g.setColour (PT::headerBg.brighter (0.1f));
                g.fillRoundedRectangle (r, 3.0f);
                g.setColour (PT::textSecondary);
                g.drawText (juce::String (juce::CharPointer_UTF8 ("\xe2\x96\xb6  Scene ")) + juce::String (s + 1), r.toNearestInt(), juce::Justification::centred);
            }

            g.setColour (PT::textDimmed);
            g.setFont (juce::FontOptions (11.0f));
            g.drawText ("TRACKS", juce::Rectangle<int> (8, 0, nameWidth - 8, headerHeight), juce::Justification::centredLeft);

            for (int t = 0; t < tracks.size(); ++t)
            {
                auto* track = tracks[t];
                const auto colour = PT::trackColourFor (track->getColour(), AtijEngine::trackColourSeed (*track));
                auto row = juce::Rectangle<int> (0, headerHeight + t * rowHeight, getWidth(), rowHeight);

                // Name, with the track's stop button.
                g.setColour (PT::headerBg);
                g.fillRect (row.withWidth (nameWidth));
                g.setColour (colour);
                g.fillRect (row.withWidth (5));
                g.setColour (PT::textPrimary);
                g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
                g.drawText (track->getName(), row.withWidth (nameWidth).withTrimmedLeft (12).withTrimmedRight (30), juce::Justification::centredLeft, true);

                bool anyPlaying = false;

                for (auto* slot : track->getClipSlotList().getClipSlots())
                    if (auto* c = slot->getClip())
                        anyPlaying = anyPlaying || isPlayingOrQueued (*c);

                auto stop = trackStopButton (t).toFloat();
                g.setColour (anyPlaying ? PT::textPrimary : PT::textDimmed.withAlpha (0.5f));
                g.fillRect (stop.withSizeKeepingCentre (10.0f, 10.0f));

                for (int s = 0; s < numScenes(); ++s)
                {
                    auto cell = cellBounds (t, s).toFloat().reduced (3.0f);
                    auto* slot = slotAt (*track, s);
                    auto* clip = slot != nullptr ? slot->getClip() : nullptr;

                    if (clip == nullptr)
                    {
                        g.setColour (PT::recessedBg);
                        g.fillRoundedRectangle (cell, 4.0f);
                        continue;
                    }

                    auto lh = clip->getLaunchHandle();
                    const bool playing = lh != nullptr && lh->getPlayingStatus() == te::LaunchHandle::PlayState::playing;
                    const auto queued = lh != nullptr ? lh->getQueuedStatus() : std::nullopt;

                    g.setColour (playing ? colour : colour.darker (0.9f).withSaturation (colour.getSaturation() * 0.7f));
                    g.fillRoundedRectangle (cell, 4.0f);

                    // How far through the loop it is.
                    if (playing)
                        if (auto played = lh->getPlayedRange())
                        {
                            const auto loopLength = juce::jmax (0.001, clip->getLengthInBeats().inBeats());
                            const auto f = std::fmod (played->getEnd().inBeats(), loopLength) / loopLength;
                            g.setColour (juce::Colours::white.withAlpha (0.35f));
                            g.fillRect (cell.removeFromBottom (4.0f).withWidth (cell.getWidth() * (float) f));
                        }

                    if (queued && blink)
                    {
                        g.setColour (*queued == te::LaunchHandle::QueueState::playQueued ? juce::Colour (0xffffb24a) : PT::toolSelected);
                        g.drawRoundedRectangle (cell, 4.0f, 2.0f);
                    }

                    g.setColour (playing ? juce::Colours::black : PT::textPrimary);
                    g.setFont (juce::FontOptions (12.0f));
                    g.drawText ((playing ? juce::String (juce::CharPointer_UTF8 ("\xe2\x96\xb6 ")) : juce::String()) + clip->getName(),
                                cell.reduced (6.0f, 2.0f).toNearestInt(), juce::Justification::centredLeft, true);
                }
            }

            if (tracks.isEmpty())
            {
                g.setColour (PT::textDimmed);
                g.drawText ("No tracks yet", getLocalBounds(), juce::Justification::centred);
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            auto tracks = te::getAudioTracks (edit);
            auto p = e.getPosition();

            for (int s = 0; s < numScenes(); ++s)
                if (sceneButton (s).contains (p))
                    return LiveLoops::launchScene (edit, s);

            for (int t = 0; t < tracks.size(); ++t)
            {
                if (trackStopButton (t).contains (p))
                {
                    for (auto* slot : tracks[t]->getClipSlotList().getClipSlots())
                        if (auto* c = slot->getClip())
                            stopClip (*c);

                    return;
                }

                for (int s = 0; s < numScenes(); ++s)
                    if (cellBounds (t, s).contains (p))
                        return cellClicked (*tracks[t], s, e);
            }
        }

    private:
        te::Edit& edit;
        std::function<void (te::Clip&)> openMidiEditor;

        juce::Rectangle<int> sceneButton (int s) const       { return { nameWidth + s * cellWidth, 0, cellWidth, headerHeight }; }
        juce::Rectangle<int> cellBounds (int t, int s) const { return { nameWidth + s * cellWidth, headerHeight + t * rowHeight, cellWidth, rowHeight }; }
        juce::Rectangle<int> trackStopButton (int t) const   { return { nameWidth - 26, headerHeight + t * rowHeight + rowHeight / 2 - 10, 20, 20 }; }

        void timerCallback() override
        {
            // Tracks added or removed elsewhere.
            if (getHeight() != headerHeight + juce::jmax (1, (int) te::getAudioTracks (edit).size()) * rowHeight + 4)
            {
                ensureGrid (edit, numScenes());
                updateSize();
            }

            repaint();
        }

        void cellClicked (te::AudioTrack& track, int scene, const juce::MouseEvent& e)
        {
            auto* slot = slotAt (track, scene);

            if (slot == nullptr)
                return;

            auto* clip = slot->getClip();

            if (clip != nullptr && ! e.mods.isPopupMenu())
            {
                if (isPlayingOrQueued (*clip))
                    stopClip (*clip);
                else
                    LiveLoops::launch (*clip);

                return;
            }

            juce::PopupMenu menu;
            te::AudioTrack::Ptr tp (&track);
            juce::Component::SafePointer<Grid> sp (this);

            if (clip != nullptr)
            {
                te::Clip::Ptr cp (clip);
                menu.addSectionHeader (clip->getName());

                if (dynamic_cast<te::MidiClip*> (clip) != nullptr)
                    menu.addItem ("Edit Notes (MIDI Editor)...", [sp, cp] { if (sp != nullptr && sp->openMidiEditor) sp->openMidiEditor (*cp); });

                menu.addItem ("Rename...", [cp]
                {
                    auto* w = new juce::AlertWindow ("Rename Loop", {}, juce::MessageBoxIconType::NoIcon);
                    w->addTextEditor ("name", cp->getName());
                    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
                    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
                    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, cp] (int r)
                    {
                        if (r == 1 && w->getTextEditorContents ("name").trim().isNotEmpty())
                            cp->setName (w->getTextEditorContents ("name").trim());
                    }), true);
                    focusAlertTextField (*w, "name");
                });
                menu.addItem ("Copy into the Arrangement at the Playhead", [cp, tp]
                {
                    auto copy = cp->state.createCopy();
                    te::EditItemID::remapIDs (copy, nullptr, cp->edit);
                    cp->edit.getUndoManager().beginNewTransaction ("Loop to Arrangement");

                    if (auto* c = te::insertClipWithState (*tp, copy))
                        c->setStart (cp->edit.getTransport().getPosition(), false, true);
                });
                // Follow actions (Live's, Bitwig's): after it's played a while, what plays next.
                if (auto* fa = clip->getFollowActions())
                {
                    const auto actions = fa->getActions();
                    const auto now = actions.empty() ? te::FollowAction::none : actions[0]->action.get();
                    juce::PopupMenu follow, when;
                    const std::pair<te::FollowAction, const char*> choices[] =
                    {
                        { te::FollowAction::none, "None (keep looping)" },
                        { te::FollowAction::trackNext, "Next loop on this track" },
                        { te::FollowAction::trackPrevious, "Previous loop" },
                        { te::FollowAction::trackFirst, "First loop" },
                        { te::FollowAction::trackAny, "Any loop (random)" },
                        { te::FollowAction::trackOther, "Another loop (random, never this one)" },
                        { te::FollowAction::trackRoundRobin, "Round robin" },
                        { te::FollowAction::globalPlayAgain, "Play this again (restart)" },
                        { te::FollowAction::globalStop, "Stop everything" },
                        { te::FollowAction::globalReturnToArrangement, "Back to the arrangement" },
                    };

                    for (auto [action, name] : choices)
                        follow.addItem (name, true, now == action, [cp, a = action]
                        {
                            if (auto* f = cp->getFollowActions())
                            {
                                cp->edit.getUndoManager().beginNewTransaction ("Follow Action");

                                for (auto* old : f->getActions())
                                    f->removeAction (*old);

                                if (a != te::FollowAction::none)
                                {
                                    auto& added = f->addAction();
                                    added.action = a;
                                    added.weight = 1.0;
                                }
                            }
                        });

                    const bool byLoops = clip->followActionDurationType.get() == te::Clip::FollowActionDurationType::loops;

                    for (double loops : { 1.0, 2.0, 4.0, 8.0 })
                        when.addItem ("After " + juce::String ((int) loops) + (loops == 1.0 ? " loop" : " loops"), true,
                                      byLoops && std::abs (clip->followActionNumLoops.get() - loops) < 0.01, [cp, loops]
                        {
                            cp->followActionDurationType = te::Clip::FollowActionDurationType::loops;
                            cp->followActionNumLoops = loops;
                        });

                    const int beatsPerBar = clip->edit.tempoSequence.getTimeSigAt (te::TimePosition()).numerator;

                    for (int bars : { 1, 2, 4 })
                        when.addItem ("After " + juce::String (bars) + (bars == 1 ? " bar" : " bars"), true,
                                      ! byLoops && std::abs (clip->followActionBeats.get().inBeats() - bars * beatsPerBar) < 0.01, [cp, bars, beatsPerBar]
                        {
                            cp->followActionDurationType = te::Clip::FollowActionDurationType::beats;
                            cp->followActionBeats = te::BeatDuration::fromBeats (bars * beatsPerBar);
                        });

                    menu.addSeparator();
                    menu.addSubMenu ("Follow Action" + juce::String (now == te::FollowAction::none ? "" : " (on)"), follow);
                    menu.addSubMenu ("Follow After", when, now != te::FollowAction::none);
                }

                menu.addSeparator();
                menu.addItem ("Delete", [cp]
                {
                    cp->edit.getUndoManager().beginNewTransaction ("Delete Loop");
                    stopClip (*cp);
                    cp->removeFromParent();
                });
            }
            else
            {
                menu.addSectionHeader ("Empty cell");

                for (int bars : { 1, 2, 4, 8 })
                    menu.addItem ("New MIDI Loop, " + juce::String (bars) + (bars == 1 ? " bar" : " bars"), [tp, scene, bars, sp]
                    {
                        auto& ed = tp->edit;
                        ed.getUndoManager().beginNewTransaction ("New Loop");
                        const int perBar = ed.tempoSequence.getTimeSigAt (te::TimePosition()).numerator;
                        auto range = ed.tempoSequence.toTime ({ te::BeatPosition(), te::BeatDuration::fromBeats (bars * perBar) });

                        if (auto* s = slotAt (*tp, scene))
                            if (auto mc = te::insertMIDIClip (*s, "Loop " + juce::String (scene + 1), range))
                            {
                                makeLoop (*mc);

                                if (sp != nullptr && sp->openMidiEditor)
                                    sp->openMidiEditor (*mc);
                            }
                    });

                // The track's arrangement clips, to bring in as a loop.
                juce::PopupMenu fromArrangement;

                for (auto* c : track.getClips())
                {
                    te::Clip::Ptr cp (c);
                    auto bar = edit.tempoSequence.toBarsAndBeats (c->getPosition().getStart()).bars + 1;
                    fromArrangement.addItem (c->getName() + "  (bar " + juce::String (bar) + ")", [cp, tp, scene]
                    {
                        cp->edit.getUndoManager().beginNewTransaction ("Clip to Loop");
                        LiveLoops::copyIntoCell (*cp, *tp, scene);
                    });
                }

                menu.addSubMenu ("Copy a Clip from This Track's Arrangement", fromArrangement, ! track.getClips().isEmpty());
            }

            menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
        }
    };

    //==============================================================================
    class Content : public juce::Component
    {
    public:
        Content (te::Edit& e, std::function<void (te::Clip&)> openEditor) : edit (e), grid (e, std::move (openEditor))
        {
            viewport.setViewedComponent (&grid, false);
            viewport.setScrollBarsShown (true, true);
            addAndMakeVisible (viewport);

            for (auto* b : { &stopAllButton, &addSceneButton })
            {
                addAndMakeVisible (b);
                b->setWantsKeyboardFocus (false);
            }

            stopAllButton.setTooltip ("Stop every loop: the tracks go back to their arrangement");
            stopAllButton.onClick = [this] { LiveLoops::stopAll (edit); };
            addSceneButton.onClick = [this] { ensureGrid (edit, grid.numScenes() + 1); grid.updateSize(); };

            quantiseLabel.setText ("Start on", juce::dontSendNotification);
            quantiseLabel.setColour (juce::Label::textColourId, PT::textSecondary);
            addAndMakeVisible (quantiseLabel);
            const auto choices = te::getLaunchQTypeChoices();
            quantiseBox.addItemList (choices, 1);
            quantiseBox.setSelectedItemIndex (choices.indexOf (te::getName (edit.getLaunchQuantisation().type.get())), juce::dontSendNotification);
            quantiseBox.setTooltip ("Where a loop you click starts (and stops): the next bar, beat...");
            quantiseBox.onChange = [this]
            {
                if (auto t = te::launchQTypeFromName (quantiseBox.getText()))
                    edit.getLaunchQuantisation().type = *t;
            };
            addAndMakeVisible (quantiseBox);

            hint.setText ("Click a loop to start or stop it in time; right-click a cell for options", juce::dontSendNotification);
            hint.setColour (juce::Label::textColourId, PT::textDimmed);
            addAndMakeVisible (hint);
            setSize (juce::jmin (1100, grid.getWidth() + 20), juce::jmin (640, grid.getHeight() + toolbarHeight + 20));
        }

        void resized() override
        {
            auto r = getLocalBounds();
            auto bar = r.removeFromTop (toolbarHeight).reduced (4);
            stopAllButton.setBounds (bar.removeFromLeft (80));
            bar.removeFromLeft (6);
            quantiseLabel.setBounds (bar.removeFromLeft (58));
            quantiseBox.setBounds (bar.removeFromLeft (90));
            bar.removeFromLeft (6);
            addSceneButton.setBounds (bar.removeFromLeft (80));
            bar.removeFromLeft (10);
            hint.setBounds (bar);
            viewport.setBounds (r);
        }

        void paint (juce::Graphics& g) override   { g.fillAll (PT::panelBg); }

        Grid& getGrid()   { return grid; }

    private:
        te::Edit& edit;
        Grid grid;
        juce::Viewport viewport;
        juce::TextButton stopAllButton { "Stop All" }, addSceneButton { "+ Scene" };
        juce::Label quantiseLabel, hint;
        juce::ComboBox quantiseBox;
    };

    class Window : public juce::DocumentWindow,
                   private juce::Timer
    {
    public:
        Window (te::Edit& e, std::function<void (te::Clip&)> openEditor)
            : juce::DocumentWindow ("Live Loops", PT::panelBg, DocumentWindow::allButtons), edit (&e)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new Content (e, std::move (openEditor)), true);
            setResizable (true, false);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
            startTimerHz (2);
        }

        void closeButtonPressed() override;
        te::Edit* getEdit() const   { return edit; }

    private:
        te::Edit* edit;

        void timerCallback() override
        {
            const bool front = juce::Process::isForegroundProcess();

            if (front != isAlwaysOnTop())
                setAlwaysOnTop (front);
        }
    };

    std::unique_ptr<Window>& window()
    {
        static std::unique_ptr<Window> w;
        return w;
    }

    void Window::closeButtonPressed()
    {
        juce::MessageManager::callAsync ([] { window().reset(); });
    }
}

//==============================================================================
void LiveLoops::show (te::Edit& edit, std::function<void (te::Clip&)> openMidiEditor)
{
    if (window() != nullptr && window()->getEdit() == &edit)
    {
        window()->toFront (true);
        return;
    }

    window() = std::make_unique<Window> (edit, std::move (openMidiEditor));
}

void LiveLoops::closeAll()   { window().reset(); }
bool LiveLoops::isShowing()  { return window() != nullptr; }

void LiveLoops::launch (te::Clip& clip)
{
    auto& edit = clip.edit;
    auto& transport = edit.getTransport();

    if (! transport.isPlaying())
    {
        // From the start of the bar the playhead is in.
        auto& ts = edit.tempoSequence;
        transport.setPosition (ts.toTime (te::tempo::BarsAndBeats { ts.toBarsAndBeats (transport.getPosition()).bars, {} }));

        if (auto epc = transport.getCurrentPlaybackContext())
            epc->blockUntilSyncPointChange();
    }

    if (auto* track = dynamic_cast<te::AudioTrack*> (clip.getTrack()))
        for (auto* slot : track->getClipSlotList().getClipSlots())
            if (auto* other = slot->getClip(); other != nullptr && other != &clip)
                stopClip (*other);

    if (auto lh = clip.getLaunchHandle())
        lh->play (launchPosition (edit, quantisationFor (clip)));

    if (! transport.isPlaying())
        transport.play (false);
}

void LiveLoops::launchScene (te::Edit& edit, int scene)
{
    for (auto* track : te::getAudioTracks (edit))
    {
        auto* slot = slotAt (*track, scene);

        if (slot == nullptr)
            continue;

        if (auto* c = slot->getClip())
            launch (*c);
        else   // an empty cell in the scene stops the track, as in Logic
            for (auto* other : track->getClipSlotList().getClipSlots())
                if (auto* oc = other->getClip())
                    stopClip (*oc);
    }
}

void LiveLoops::stopAll (te::Edit& edit)
{
    for (auto* track : te::getAudioTracks (edit))
        for (auto* slot : track->getClipSlotList().getClipSlots())
            if (auto* c = slot->getClip())
                stopClip (*c);
}

te::Clip* LiveLoops::copyIntoCell (te::Clip& clip, te::AudioTrack& track, int scene)
{
    ensureGrid (track.edit, scene + 1);
    auto* slot = slotAt (track, scene);

    if (slot == nullptr)
        return nullptr;

    if (auto* existing = slot->getClip())
        existing->removeFromParent();

    auto copy = clip.state.createCopy();
    te::EditItemID::remapIDs (copy, nullptr, clip.edit);
    auto* c = te::insertClipWithState (*slot, copy);

    if (c != nullptr)
    {
        auto pos = c->getPosition();
        c->setPosition ({ { te::TimePosition(), pos.getLength() }, pos.getOffset() });
        makeLoop (*c);
    }

    return c;
}

juce::String LiveLoops::test (te::Edit& edit, const juce::File& png)
{
    juce::String r;
    auto tracks = te::getAudioTracks (edit);
    ensureGrid (edit, defaultScenes);
    r << "Scenes: " << edit.getSceneList().getNumScenes() << ", cells per track: " << tracks[0]->getClipSlotList().getClipSlots().size() << juce::newLine;

    // Each track's first arrangement clip into scene 1, the Keys' into scene 2 too.
    int copied = 0;

    for (auto* t : tracks)
        if (auto* c = t->getClips().getFirst())
            if (copyIntoCell (*c, *t, 0) != nullptr)
                ++copied;

    for (auto* t : tracks)
        if (t->getName() == "Keys")
            if (auto* c = t->getClips().getFirst())
                copyIntoCell (*c, *t, 1);

    r << "Copied into scene 1: " << copied << " clips" << juce::newLine;

    launchScene (edit, 0);
    int queuedOrPlaying = 0;

    for (auto* t : tracks)
        if (auto* s = slotAt (*t, 0))
            if (auto* c = s->getClip())
                queuedOrPlaying += isPlayingOrQueued (*c) ? 1 : 0;

    r << "After launching scene 1: " << queuedOrPlaying << " loops playing or queued" << juce::newLine;

    if (png != juce::File())
    {
        Content content (edit, {});
        content.setSize (1000, 460);
        png.deleteFile();
        juce::FileOutputStream out (png);
        juce::PNGImageFormat().writeImageToStream (content.createComponentSnapshot (content.getLocalBounds()), out);
    }

    stopAll (edit);
    edit.getTransport().stop (false, false);
    return r;
}
