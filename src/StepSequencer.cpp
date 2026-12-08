#include "StepSequencer.h"
#include "DrumKit.h"
#include "pt/PTColours.h"

namespace
{
    constexpr int toolbarHeight = 34;
    constexpr int numbersHeight = 18;
    constexpr int nameWidth     = 104;

    struct StepOption { const char* name; double beats; };

    constexpr StepOption stepOptions[] =
    {
        { "1/8",  0.5 },
        { "1/16", 0.25 },
        { "1/32", 0.125 },
    };

    struct VelocityOption { const char* name; int velocity; };

    constexpr VelocityOption velocityOptions[] =
    {
        { "Soft (60)",    60 },
        { "Normal (100)", 100 },
        { "Accent (127)", 127 },
    };

    constexpr int barOptions[] = { 1, 2, 3, 4, 8 };

    // Stored on the clip, so each pattern keeps its own.
    const juce::Identifier stepsID ("tonematicSteps"); // index into stepOptions
    const juce::Identifier swingID ("tonematicSwing"); // 50..75 %

    int& newVelocityIndex()
    {
        static int index = 1; // shared by every window
        return index;
    }

    std::function<bool (const juce::KeyPress&)>& fallbackKeyHandler()
    {
        static std::function<bool (const juce::KeyPress&)> handler;
        return handler;
    }

    //==============================================================================
    class SequencerView : public juce::Component,
                          private juce::ValueTree::Listener,
                          private juce::AsyncUpdater,
                          private juce::Timer
    {
    public:
        explicit SequencerView (te::MidiClip& c)
            : clip (&c), clipState (c.state)
        {
            setWantsKeyboardFocus (true);

            addAndMakeVisible (playButton);
            playButton.setWantsKeyboardFocus (false);
            playButton.setTooltip ("Play the pattern in a loop (Space plays the session)");
            playButton.onClick = [this] { togglePlay(); };

            auto setUpBox = [this] (juce::Label& label, juce::ComboBox& box)
            {
                addAndMakeVisible (label);
                addAndMakeVisible (box);
                label.setJustificationType (juce::Justification::centredRight);
                box.setWantsKeyboardFocus (false);
            };

            setUpBox (stepsLabel, stepsBox);
            for (int i = 0; i < (int) std::size (stepOptions); ++i)
                stepsBox.addItem (stepOptions[i].name, i + 1);
            stepsBox.setTooltip ("How long each step is");
            stepsBox.onChange = [this]
            {
                clipState.setProperty (stepsID, stepsBox.getSelectedItemIndex(), nullptr);
                repaint();
            };

            setUpBox (barsLabel, barsBox);
            for (auto b : barOptions)
                barsBox.addItem (juce::String (b), b);
            barsBox.setTooltip ("The pattern's length -- the clip's length -- in bars");
            barsBox.onChange = [this] { setLengthInBars (barsBox.getSelectedId()); };

            setUpBox (velocityLabel, velocityBox);
            for (int i = 0; i < (int) std::size (velocityOptions); ++i)
                velocityBox.addItem (velocityOptions[i].name, i + 1);
            velocityBox.setSelectedItemIndex (newVelocityIndex(), juce::dontSendNotification);
            velocityBox.setTooltip ("Velocity of new steps (Shift+click: accent)");
            velocityBox.onChange = [this] { newVelocityIndex() = velocityBox.getSelectedItemIndex(); };

            addAndMakeVisible (swingLabel);
            swingLabel.setJustificationType (juce::Justification::centredRight);
            addAndMakeVisible (swingSlider);
            swingSlider.setSliderStyle (juce::Slider::LinearHorizontal);
            swingSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 44, 20);
            swingSlider.setRange (50.0, 75.0, 1.0);
            swingSlider.setTextValueSuffix ("%");
            swingSlider.setWantsKeyboardFocus (false);
            swingSlider.setTooltip ("Swing: delays every second step (50% = straight, 66% = triplet feel)");
            swingSlider.onDragStart = [this] { undoManager().beginNewTransaction ("Swing"); };
            swingSlider.onValueChange = [this] { setSwing ((int) swingSlider.getValue()); };

            addAndMakeVisible (hint);
            hint.setText ("Click: on/off   Shift: accent   Ctrl+drag: velocity   Right-click: more",
                          juce::dontSendNotification);
            hint.setColour (juce::Label::textColourId, PT::textDimmed);
            hint.setFont (juce::FontOptions (12.0f));

            clipState.addListener (this);
            refresh();
            startTimerHz (30);
        }

        ~SequencerView() override
        {
            clipState.removeListener (this);
            stopAudition();
            restoreLoop();
        }

        te::MidiClip* getClip() const noexcept   { return clip.get(); }

        // Tall enough for every row at a comfortable height.
        int getIdealHeight() const   { return toolbarHeight + numbersHeight + (int) rows.size() * 26 + 10; }

        //==============================================================================
        void resized() override
        {
            auto bar = getLocalBounds().removeFromTop (toolbarHeight).reduced (6, 5);
            playButton.setBounds (bar.removeFromLeft (60));
            bar.removeFromLeft (6);
            stepsLabel.setBounds (bar.removeFromLeft (44));
            stepsBox.setBounds (bar.removeFromLeft (70));
            barsLabel.setBounds (bar.removeFromLeft (44));
            barsBox.setBounds (bar.removeFromLeft (54));
            swingLabel.setBounds (bar.removeFromLeft (52));
            swingSlider.setBounds (bar.removeFromLeft (150));
            velocityLabel.setBounds (bar.removeFromLeft (66));
            velocityBox.setBounds (bar.removeFromLeft (116));
            bar.removeFromLeft (10);
            hint.setBounds (bar);
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (PT::panelBg);

            auto grid = getGridArea();
            auto n = numSteps();
            auto stepsPerBeat = juce::jmax (1, (int) std::round (1.0 / stepBeats()));
            auto stepsPerBar = stepsPerBeat * getBeatsPerBar();
            auto playing = getPlayingStep();

            // Step numbers, one per beat.
            g.setFont (juce::FontOptions (11.0f));

            for (int i = 0; i < n; ++i)
            {
                auto cell = getCellBounds (0, i).withY (grid.getY() - numbersHeight).withHeight (numbersHeight);

                if (i == playing)
                {
                    g.setColour (PT::loopRange);
                    g.fillRect (cell.reduced (1, 3));
                }

                if (i % stepsPerBeat == 0)
                {
                    g.setColour (i % stepsPerBar == 0 ? PT::textPrimary : PT::textSecondary);
                    auto label = i % stepsPerBar == 0 ? juce::String (i / stepsPerBar + 1)
                                                      : juce::String (i / stepsPerBar + 1) + "." + juce::String ((i % stepsPerBar) / stepsPerBeat + 1);
                    g.drawText (label, cell.withWidth (40).translated (2, 0), juce::Justification::centredLeft, false);
                }
            }

            g.setColour (PT::timelineBg);
            g.fillRect (grid);

            for (int r = 0; r < (int) rows.size(); ++r)
            {
                auto pitch = rows[(size_t) r];
                auto nameArea = getNameBounds (r);
                auto colour = getRowColour (r);

                g.setColour (pitch == auditionPitch ? colour.darker (0.2f) : (r % 2 == 0 ? PT::headerBg : PT::recessedBg));
                g.fillRect (nameArea);
                g.setColour (colour);
                g.fillRect (nameArea.removeFromLeft (4));
                g.setColour (PT::textPrimary);
                g.setFont (juce::FontOptions (13.0f));
                g.drawText (DrumKit::getDrumName (pitch), nameArea.reduced (6, 0), juce::Justification::centredLeft, true);

                for (int i = 0; i < n; ++i)
                {
                    auto cell = getCellBounds (r, i).reduced (1.5f);
                    auto beatShade = (i / stepsPerBeat) % 2 == 0 ? juce::Colour (0xff2b2e3b) : juce::Colour (0xff22252f);
                    g.setColour (i == playing ? beatShade.brighter (0.35f) : beatShade);
                    g.fillRoundedRectangle (cell, 2.0f);

                    if (auto* note = findNote (pitch, i))
                    {
                        auto v = note->getVelocity() / 127.0f;
                        g.setColour (colour.withMultipliedBrightness (0.45f + 0.55f * v));
                        g.fillRoundedRectangle (cell, 2.0f);

                        // Velocity: a bar along the bottom.
                        g.setColour (juce::Colours::white.withAlpha (0.75f));
                        g.fillRect (cell.removeFromBottom (3.0f).withWidth (cell.getWidth() * v));
                    }
                }
            }

            // Bar lines.
            g.setColour (PT::textDimmed);

            for (int i = stepsPerBar; i < n; i += stepsPerBar)
            {
                auto x = getCellBounds (0, i).getX();
                g.drawVerticalLine (juce::roundToInt (x), (float) grid.getY() - numbersHeight, (float) grid.getBottom());
            }
        }

        //==============================================================================
        void mouseDown (const juce::MouseEvent& e) override
        {
            gesture = Gesture::none;
            auto row = getRowAt (e.y);

            if (row < 0)
                return;

            auto pitch = rows[(size_t) row];

            if (e.x < getGridArea().getX() + nameWidth)
            {
                if (e.mods.isPopupMenu())
                    showRowMenu (row);
                else
                    audition (pitch, velocityOptions[newVelocityIndex()].velocity);

                return;
            }

            auto step = getStepAt (e.x);

            if (step < 0)
                return;

            auto* note = findNote (pitch, step);

            if (e.mods.isPopupMenu())
            {
                showStepMenu (row, step);
                return;
            }

            if (e.mods.isCommandDown())
            {
                if (note != nullptr)
                {
                    undoManager().beginNewTransaction ("Step Velocity");
                    gesture = Gesture::velocity;
                    dragNote = note;
                    dragStartVelocity = note->getVelocity();
                    audition (pitch, dragStartVelocity);
                }

                return;
            }

            undoManager().beginNewTransaction ("Step Sequencer");
            gesture = Gesture::paint;
            paintOn = note == nullptr;
            paintVelocity = e.mods.isShiftDown() ? 127 : velocityOptions[newVelocityIndex()].velocity;
            lastCell = { row, step };
            setStep (row, step, paintOn, paintVelocity);

            if (paintOn)
                audition (pitch, paintVelocity);
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (gesture == Gesture::velocity && dragNote != nullptr)
            {
                auto v = juce::jlimit (1, 127, dragStartVelocity - e.getDistanceFromDragStartY() / 2);

                if (v != dragNote->getVelocity())
                {
                    dragNote->setVelocity (v, &undoManager());
                    hint.setText ("Velocity " + juce::String (v), juce::dontSendNotification);
                }
            }
            else if (gesture == Gesture::paint)
            {
                auto row = getRowAt (e.y);
                auto step = getStepAt (e.x);

                if (row >= 0 && step >= 0 && std::make_pair (row, step) != lastCell)
                {
                    lastCell = { row, step };

                    if ((findNote (rows[(size_t) row], step) == nullptr) == paintOn)
                    {
                        setStep (row, step, paintOn, paintVelocity);

                        if (paintOn)
                            audition (rows[(size_t) row], paintVelocity);
                    }
                }
            }
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (gesture == Gesture::velocity)
                updateHint();

            gesture = Gesture::none;
            dragNote = nullptr;
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            auto& handler = fallbackKeyHandler();
            return handler != nullptr && handler (key);
        }

    private:
        juce::ReferenceCountedObjectPtr<te::MidiClip> clip;
        juce::ValueTree clipState;
        std::vector<int> rows;

        juce::TextButton playButton { "Play" };
        juce::Label stepsLabel { {}, "Steps" }, barsLabel { {}, "Bars" }, swingLabel { {}, "Swing" },
                    velocityLabel { {}, "Velocity" }, hint;
        juce::ComboBox stepsBox, barsBox, velocityBox;
        juce::Slider swingSlider;

        enum class Gesture { none, paint, velocity };
        Gesture gesture = Gesture::none;
        bool paintOn = true;
        int paintVelocity = 100;
        std::pair<int, int> lastCell { -1, -1 };
        te::MidiNote* dragNote = nullptr;
        int dragStartVelocity = 100;

        int auditionPitch = -1;
        juce::uint32 auditionOffAt = 0;

        // Play loops the pattern; the session's own loop comes back on stop.
        bool loopTaken = false, sawPlaying = false, savedLooping = false;
        te::TimeRange savedLoop;

        //==============================================================================
        juce::UndoManager& undoManager()   { return clip->edit.getUndoManager(); }
        te::MidiList& sequence()           { return clip->getSequence(); }

        // The clip's visible content, in content beats.
        double firstBeat() const   { return clip->getContentBeatAtTime (clip->getPosition().getStart()).inBeats(); }
        double lastBeat() const    { return clip->getContentBeatAtTime (clip->getPosition().getEnd()).inBeats(); }

        int getBeatsPerBar() const
        {
            auto& sig = clip->edit.tempoSequence.getTimeSigAt (clip->getPosition().getStart());
            return juce::jmax (1, sig.numerator.get() * 4 / juce::jmax (1, sig.denominator.get()));
        }

        int getStepIndex() const    { return juce::jlimit (0, (int) std::size (stepOptions) - 1, (int) clipState.getProperty (stepsID, 1)); }
        double stepBeats() const    { return stepOptions[getStepIndex()].beats; }
        int getSwing() const        { return juce::jlimit (50, 75, (int) clipState.getProperty (swingID, 50)); }

        static double swingOffset (int swing, double step)   { return (swing / 50.0 - 1.0) * step; }

        int numSteps() const
        {
            return juce::jlimit (1, 512, (int) std::floor ((lastBeat() - firstBeat()) / stepBeats() + 1.0e-6));
        }

        double stepStart (int step, int swing) const
        {
            return firstBeat() + step * stepBeats() + (step % 2 == 1 ? swingOffset (swing, stepBeats()) : 0.0);
        }

        int stepOf (double beat) const
        {
            return (int) std::floor ((beat - firstBeat()) / stepBeats() + 1.0e-6);
        }

        te::MidiNote* findNote (int pitch, int step)
        {
            for (auto* n : sequence().getNotes())
                if (n->getNoteNumber() == pitch && n->getStartBeat().inBeats() >= firstBeat() - 1.0e-6
                     && stepOf (n->getStartBeat().inBeats()) == step)
                    return n;

            return nullptr;
        }

        void setStep (int row, int step, bool on, int velocity)
        {
            auto pitch = rows[(size_t) row];

            if (on)
            {
                if (findNote (pitch, step) == nullptr)
                {
                    auto start = stepStart (step, getSwing());
                    auto length = firstBeat() + (step + 1) * stepBeats() - start;
                    sequence().addNote (pitch, te::BeatPosition::fromBeats (start), te::BeatDuration::fromBeats (length),
                                        velocity, 0, &undoManager());
                }
            }
            else
            {
                // Every note of this pitch in the step (there may be several).
                while (auto* n = findNote (pitch, step))
                    sequence().removeNote (*n, &undoManager());
            }
        }

        //==============================================================================
        juce::Rectangle<int> getGridArea() const
        {
            return getLocalBounds().withTrimmedTop (toolbarHeight + numbersHeight).reduced (6, 0).withTrimmedBottom (6);
        }

        float getRowHeight() const
        {
            return juce::jlimit (14.0f, 30.0f, getGridArea().getHeight() / (float) juce::jmax (1, (int) rows.size()));
        }

        juce::Rectangle<int> getNameBounds (int row) const
        {
            auto grid = getGridArea();
            auto h = getRowHeight();
            return juce::Rectangle<float> ((float) grid.getX(), grid.getY() + row * h, (float) nameWidth, h).toNearestInt();
        }

        juce::Rectangle<float> getCellBounds (int row, int step) const
        {
            auto grid = getGridArea().withTrimmedLeft (nameWidth + 4);
            auto w = grid.getWidth() / (float) numSteps();
            auto h = getRowHeight();
            return { grid.getX() + step * w, grid.getY() + row * h, w, h };
        }

        int getRowAt (int y) const
        {
            auto grid = getGridArea();
            auto row = (int) std::floor ((y - grid.getY()) / getRowHeight());
            return y >= grid.getY() && row >= 0 && row < (int) rows.size() ? row : -1;
        }

        int getStepAt (int x) const
        {
            auto grid = getGridArea().withTrimmedLeft (nameWidth + 4);
            auto step = (int) std::floor ((x - grid.getX()) / (grid.getWidth() / (float) numSteps()));
            return x >= grid.getX() && step >= 0 && step < numSteps() ? step : -1;
        }

        juce::Colour getRowColour (int row) const
        {
            static const juce::Colour colours[] =
            {
                juce::Colour (0xffd0663b), juce::Colour (0xffe8c13b), juce::Colour (0xffc9a24a), juce::Colour (0xffd88a5a),
                juce::Colour (0xff5ba8d0), juce::Colour (0xff4f8fc0), juce::Colour (0xff6cbf6c), juce::Colour (0xff58ad7a),
                juce::Colour (0xff48a090), juce::Colour (0xffb07fd0), juce::Colour (0xff9a7fd8), juce::Colour (0xffd07fa8),
            };

            return colours[(size_t) row % std::size (colours)];
        }

        // The kit's drums, then any other pitch the clip already uses.
        void rebuildRows()
        {
            rows.clear();

            for (auto& d : DrumKit::drums)
                rows.push_back (d.note);

            std::vector<int> others;

            for (auto* n : sequence().getNotes())
                if (std::find (rows.begin(), rows.end(), n->getNoteNumber()) == rows.end()
                     && std::find (others.begin(), others.end(), n->getNoteNumber()) == others.end())
                    others.push_back (n->getNoteNumber());

            std::sort (others.begin(), others.end());
            rows.insert (rows.end(), others.begin(), others.end());
        }

        void refresh()
        {
            rebuildRows();
            stepsBox.setSelectedItemIndex (getStepIndex(), juce::dontSendNotification);
            swingSlider.setValue (getSwing(), juce::dontSendNotification);

            auto bars = (lastBeat() - firstBeat()) / getBeatsPerBar();
            auto whole = (int) std::round (bars);
            barsBox.setSelectedId (std::abs (bars - whole) < 1.0e-6 ? whole : 0, juce::dontSendNotification);
            if (barsBox.getSelectedId() == 0)
                barsBox.setText (juce::String (bars, 2), juce::dontSendNotification);

            updateHint();
            repaint();
        }

        void updateHint()
        {
            hint.setText ("Click: on/off   Shift: accent   Ctrl+drag: velocity   Right-click: more", juce::dontSendNotification);
        }

        //==============================================================================
        void setLengthInBars (int bars)
        {
            if (bars <= 0)
                return;

            auto& ts = clip->edit.tempoSequence;
            auto startBeat = ts.toBeats (clip->getPosition().getStart());
            undoManager().beginNewTransaction ("Pattern Length");
            clip->setEnd (ts.toTime (startBeat + te::BeatDuration::fromBeats (bars * getBeatsPerBar())), true);
        }

        // Moves the notes sitting on every second step to the new swing.
        void setSwing (int newSwing)
        {
            auto oldSwing = getSwing();

            if (newSwing == oldSwing)
                return;

            auto step = stepBeats();
            juce::Array<te::MidiNote*> notes (sequence().getNotes());

            for (auto* n : notes)
            {
                auto start = n->getStartBeat().inBeats();
                auto s = stepOf (start);

                if (s < 0 || s % 2 == 0 || std::abs (start - stepStart (s, oldSwing)) > 1.0e-4)
                    continue;

                auto newStart = stepStart (s, newSwing);
                auto newLength = juce::jmax (step * 0.25, n->getLengthBeats().inBeats() - (newStart - start));
                n->setStartAndLength (te::BeatPosition::fromBeats (newStart), te::BeatDuration::fromBeats (newLength), &undoManager());
            }

            clipState.setProperty (swingID, newSwing, &undoManager());
        }

        //==============================================================================
        void showRowMenu (int row)
        {
            auto pitch = rows[(size_t) row];
            juce::PopupMenu m;
            m.addSectionHeader (DrumKit::getDrumName (pitch));
            m.addItem (1, "Fill every step");
            m.addItem (2, "Fill every 2nd step");
            m.addItem (4, "Fill every 4th step");
            m.addItem (8, "Fill every 8th step");
            m.addSeparator();
            m.addItem (20, "Shift left");
            m.addItem (21, "Shift right");
            m.addItem (22, "Random (25%)");
            m.addSeparator();
            m.addItem (30, "Clear row");

            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                             [sp = juce::Component::SafePointer<SequencerView> (this), row] (int result)
            {
                if (sp != nullptr && result > 0)
                    sp->rowCommand (row, result);
            });
        }

        void rowCommand (int row, int command)
        {
            if (row >= (int) rows.size())
                return;

            auto n = numSteps();
            auto pitch = rows[(size_t) row];
            auto vel = velocityOptions[newVelocityIndex()].velocity;

            // The row as velocities per step (0 = off), changed, then written back.
            std::vector<int> cells ((size_t) n, 0);

            for (int i = 0; i < n; ++i)
                if (auto* note = findNote (pitch, i))
                    cells[(size_t) i] = note->getVelocity();

            std::vector<int> result ((size_t) n, 0);
            juce::Random random;

            switch (command)
            {
                case 1: case 2: case 4: case 8:
                    for (int i = 0; i < n; i += command) result[(size_t) i] = vel;
                    break;
                case 20: for (int i = 0; i < n; ++i) result[(size_t) i] = cells[(size_t) ((i + 1) % n)]; break;
                case 21: for (int i = 0; i < n; ++i) result[(size_t) i] = cells[(size_t) ((i + n - 1) % n)]; break;
                case 22: for (int i = 0; i < n; ++i) result[(size_t) i] = random.nextInt (4) == 0 ? vel : 0; break;
                default: break; // clear
            }

            undoManager().beginNewTransaction ("Step Sequencer");

            for (int i = 0; i < n; ++i)
            {
                setStep (row, i, false, 0);

                if (result[(size_t) i] > 0)
                    setStep (row, i, true, result[(size_t) i]);
            }
        }

        void showStepMenu (int row, int step)
        {
            auto* note = findNote (rows[(size_t) row], step);
            juce::PopupMenu m;

            for (int i = 0; i < (int) std::size (velocityOptions); ++i)
                m.addItem (i + 1, velocityOptions[i].name, true,
                           note != nullptr && note->getVelocity() == velocityOptions[i].velocity);

            if (note != nullptr)
            {
                m.addSeparator();
                m.addItem (10, "Turn off");
            }

            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                             [sp = juce::Component::SafePointer<SequencerView> (this), row, step] (int result)
            {
                if (sp == nullptr || result <= 0 || row >= (int) sp->rows.size())
                    return;

                sp->undoManager().beginNewTransaction ("Step Sequencer");

                if (result == 10)
                {
                    sp->setStep (row, step, false, 0);
                    return;
                }

                auto v = velocityOptions[result - 1].velocity;

                if (auto* n = sp->findNote (sp->rows[(size_t) row], step))
                    n->setVelocity (v, &sp->undoManager());
                else
                    sp->setStep (row, step, true, v);
            });
        }

        //==============================================================================
        void audition (int pitch, int velocity)
        {
            if (auto* track = clip->getAudioTrack())
            {
                track->playGuideNote (pitch, te::MidiChannel (1), juce::jlimit (1, 127, velocity), true, true, false);
                auditionPitch = pitch;
                auditionOffAt = juce::Time::getMillisecondCounter() + 250;
                repaint();
            }
        }

        void stopAudition()
        {
            if (auditionPitch >= 0)
                if (auto* track = clip->getAudioTrack())
                    track->turnOffGuideNotes();

            auditionPitch = -1;
            auditionOffAt = 0;
            repaint();
        }

        //==============================================================================
        void togglePlay()
        {
            auto& transport = clip->edit.getTransport();

            if (transport.isPlaying())
            {
                transport.stop (false, false);
                return;
            }

            if (! loopTaken)
            {
                savedLoop = transport.getLoopRange();
                savedLooping = transport.looping.get();
                loopTaken = true;
                sawPlaying = false;
            }

            transport.setLoopRange (clip->getPosition().time);
            transport.looping = true;
            transport.setPosition (clip->getPosition().getStart());
            transport.play (false);
        }

        void restoreLoop()
        {
            if (! loopTaken || clip->edit.getTransport().isPlaying())
                return;

            auto& transport = clip->edit.getTransport();
            transport.setLoopRange (savedLoop);
            transport.looping = savedLooping;
            loopTaken = false;
        }

        // The step under the playhead, or -1.
        int getPlayingStep() const
        {
            auto& transport = clip->edit.getTransport();

            if (! transport.isPlaying())
                return -1;

            auto pos = transport.getPosition();

            if (! clip->getPosition().time.contains (pos))
                return -1;

            auto s = stepOf (clip->getContentBeatAtTime (pos).inBeats());
            return s >= 0 && s < numSteps() ? s : -1;
        }

        int lastPlayingStep = -1;

        void timerCallback() override
        {
            if (auditionOffAt != 0 && juce::Time::getMillisecondCounter() >= auditionOffAt)
                stopAudition();

            auto playing = clip->edit.getTransport().isPlaying();
            playButton.setButtonText (playing ? "Stop" : "Play");
            playButton.setColour (juce::TextButton::buttonColourId, playing ? PT::monitorDim : PT::buttonFace);

            if (loopTaken)
            {
                if (playing)
                    sawPlaying = true;
                else if (sawPlaying)
                    restoreLoop();
            }

            if (auto s = getPlayingStep(); s != lastPlayingStep)
            {
                lastPlayingStep = s;
                repaint();
            }
        }

        void handleAsyncUpdate() override   { refresh(); }

        void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override  { triggerAsyncUpdate(); }
        void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override             { triggerAsyncUpdate(); }
        void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override      { triggerAsyncUpdate(); }
    };

    //==============================================================================
    // Floats above the main window while the app is in front, like the MIDI
    // editor.
    class SequencerWindow : public juce::DocumentWindow,
                            private juce::Timer
    {
    public:
        explicit SequencerWindow (te::MidiClip& c)
            : DocumentWindow ("Step Sequencer - " + c.getName(), PT::panelBg, DocumentWindow::allButtons),
              view (c)
        {
            setUsingNativeTitleBar (true);
            setContentNonOwned (&view, false);
            setResizable (true, false);
            setResizeLimits (760, 260, 4000, 2000);

            const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
            auto area = display != nullptr ? display->userBounds.toNearestInt() : juce::Rectangle<int> (0, 0, 1280, 800);
            centreWithSize (juce::jmin (1100, area.getWidth() - 80), juce::jmin (view.getIdealHeight(), area.getHeight() - 80));
            setVisible (true);
            view.grabKeyboardFocus();
            startTimerHz (4);
        }

        ~SequencerWindow() override
        {
            clearContentComponent();
        }

        te::MidiClip* getClip() const noexcept   { return view.getClip(); }

        void closeButtonPressed() override;

    private:
        void timerCallback() override
        {
            auto shouldFloat = juce::Process::isForegroundProcess();

            if (shouldFloat != isAlwaysOnTop())
                setAlwaysOnTop (shouldFloat);

            if (getClip()->getTrack() == nullptr)
                closeButtonPressed();
        }

        SequencerView view;
    };

    juce::OwnedArray<SequencerWindow>& openWindows()
    {
        static juce::OwnedArray<SequencerWindow> windows;
        return windows;
    }

    void SequencerWindow::closeButtonPressed()
    {
        juce::MessageManager::callAsync ([w = juce::Component::SafePointer<SequencerWindow> (this)]
        {
            if (w != nullptr)
                openWindows().removeObject (w.getComponent());
        });
    }
}

void StepSequencer::open (te::MidiClip& clip)
{
    for (auto* w : openWindows())
    {
        if (w->getClip() == &clip)
        {
            w->toFront (true);
            return;
        }
    }

    openWindows().add (new SequencerWindow (clip));
}

void StepSequencer::closeAll()
{
    openWindows().clear();
}

void StepSequencer::setFallbackKeyHandler (std::function<bool (const juce::KeyPress&)> handler)
{
    fallbackKeyHandler() = std::move (handler);
}
