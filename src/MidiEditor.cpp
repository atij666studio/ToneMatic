#include "NoteExpression.h"
#include "NoteExtras.h"
#include "MidiTransform.h"
#include "SongKey.h"
#include "MidiEditor.h"
#include "LowerZone.h"
#include "pt/PTColours.h"
#include "Groove.h"
#include "DrumKit.h"
#include "Drummer.h"
#include "InstrumentPlayer.h"

namespace
{
    //==============================================================================
    // Layout
    constexpr int toolbarHeight  = 34;
    constexpr int rulerHeight    = 22;
    constexpr int keyboardWidth  = 56;
    constexpr int velocityHeight = 90;
    constexpr int infoHeight     = 22;
    constexpr int scrollBarSize  = 12;
    constexpr int resizeZone     = 5;
    constexpr int ticksPerBeat   = 960;

    struct GridOption { const char* name; double beats; }; // 0 = off

    constexpr GridOption gridOptions[] =
    {
        { "1/4",    1.0 },
        { "1/8",    0.5 },
        { "1/8 T",  1.0 / 3.0 },
        { "1/16",   0.25 },
        { "1/16 T", 1.0 / 6.0 },
        { "1/32",   0.125 },
        { "Off",    0.0 },
    };

    // Length of a drawn note; the first entry follows the grid.
    constexpr GridOption lengthOptions[] =
    {
        { "Grid", 0.0 },
        { "1/1",  4.0 },
        { "1/2",  2.0 },
        { "1/4",  1.0 },
        { "1/8",  0.5 },
        { "1/16", 0.25 },
        { "1/32", 0.125 },
    };

    // Shared by every editor window, like PT's MIDI editor settings.
    struct Prefs
    {
        int gridIndex = 3;      // 1/16
        int lengthIndex = 0;    // follow grid
        int newVelocity = 100;
        bool audition = true;
        int laneType = -1;      // the bottom lane: -1 velocity, else a controller type (CC number or pitch bend)
        bool showList = false;  // the Event List beside the grid
        int scaleRoot = -1;     // the Key box: -1 off, else 0 (C) .. 11 (B)
        bool scaleMinor = false;
        bool snapToKey = false; // drawn and dragged notes land on the song key's notes
        float bendRange = 2.0f; // the Note Pitch Bend lane's least range (+- semitones; wider if the notes bend further)
    };

    Prefs& prefs()
    {
        static Prefs p;
        return p;
    }

    // Copied notes, relative to the earliest one.
    struct NoteData { int pitch; double start, length; int velocity; };

    std::vector<NoteData>& noteClipboard()
    {
        static std::vector<NoteData> c;
        return c;
    }

    bool isBlackKey (int note)
    {
        auto n = note % 12;
        return n == 1 || n == 3 || n == 6 || n == 8 || n == 10;
    }

    juce::String noteName (int note)   { return juce::MidiMessage::getMidiNoteName (note, true, true, 3); }

    // The General MIDI drum map (notes 35-81), as a drum track's rows are named.
    juce::String gmDrumName (int note)
    {
        static const char* const names[] =
        {
            "Kick 2", "Kick", "Side Stick", "Snare", "Clap", "Snare 2", "Low Floor Tom", "Closed Hat", "High Floor Tom",
            "Pedal Hat", "Low Tom", "Open Hat", "Low-Mid Tom", "Hi-Mid Tom", "Crash", "High Tom", "Ride", "China",
            "Ride Bell", "Tambourine", "Splash", "Cowbell", "Crash 2", "Vibraslap", "Ride 2", "Hi Bongo", "Low Bongo",
            "Mute Hi Conga", "Open Hi Conga", "Low Conga", "High Timbale", "Low Timbale", "High Agogo", "Low Agogo",
            "Cabasa", "Maracas", "Short Whistle", "Long Whistle", "Short Guiro", "Long Guiro", "Claves", "Hi Wood Block",
            "Low Wood Block", "Mute Cuica", "Open Cuica", "Mute Triangle", "Open Triangle"
        };

        return note >= 35 && note < 35 + (int) std::size (names) ? juce::String (names[note - 35]) : noteName (note);
    }

    bool isInScale (int note, int root, bool minor)
    {
        static const bool major[12] = { 1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 1 };
        static const bool natural[12] = { 1, 0, 1, 1, 0, 1, 0, 1, 1, 0, 1, 0 };
        const int degree = ((note - root) % 12 + 12) % 12;
        return minor ? natural[degree] : major[degree];
    }

    // The chord the pitches make ("Cmaj7", "F#m", "G7/B"), or "" if none fits.
    juce::String chordName (const juce::Array<int>& pitches)
    {
        if (pitches.size() < 2)
            return {};

        int lowest = 127;
        juce::uint32 classes = 0;

        for (auto p : pitches)
        {
            lowest = juce::jmin (lowest, p);
            classes |= 1u << (p % 12);
        }

        struct Shape { juce::uint32 intervals; const char* suffix; };
        static const Shape shapes[] =   // intervals above the root, as bits
        {
            { 0b000010010001, "" },     { 0b000010001001, "m" },     { 0b000001001001, "dim" },  { 0b000100010001, "aug" },
            { 0b000010000101, "sus2" }, { 0b000010100001, "sus4" },  { 0b010010010001, "7" },    { 0b100010010001, "maj7" },
            { 0b010010001001, "m7" },   { 0b010001001001, "m7b5" },  { 0b001001001001, "dim7" }, { 0b001010010001, "6" },
            { 0b001010001001, "m6" },   { 0b000010010101, "add9" },  { 0b000010000001, "5" },    { 0b100010001001, "m(maj7)" },
        };
        static const char* const names[] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };

        for (int root = 0; root < 12; ++root)
        {
            if ((classes & (1u << root)) == 0)
                continue;

            const juce::uint32 rotated = ((classes >> root) | (classes << (12 - root))) & 0xfffu;

            for (auto& s : shapes)
                if (rotated == s.intervals)
                {
                    auto name = juce::String (names[root]) + s.suffix;
                    return lowest % 12 == root ? name : name + "/" + names[lowest % 12];
                }
        }

        return {};
    }

    enum class Tool { grab, pencil };

    std::function<bool (const juce::KeyPress&)>& fallbackKeyHandler()
    {
        static std::function<bool (const juce::KeyPress&)> handler;
        return handler;
    }

    //==============================================================================
    // The whole editor: tool bar, bar ruler, piano keyboard, note grid,
    // velocity lane and an info line, with its own scrolling so the
    // keyboard, ruler and velocity lane always stay lined up with the notes.
    class EditorView : public juce::Component,
                       private juce::ValueTree::Listener,
                       private juce::ScrollBar::Listener,
                       private juce::Timer
    {
    public:
        explicit EditorView (te::MidiClip& c) : clip (&c)
        {
            setWantsKeyboardFocus (true);
            clip->state.addListener (this);

            auto addTool = [this] (juce::TextButton& b, Tool t, const juce::String& tip)
            {
                addAndMakeVisible (b);
                b.setTooltip (tip);
                b.setWantsKeyboardFocus (false);
                b.onClick = [this, t] { setTool (t); };
            };

            addTool (grabButton, Tool::grab, "Grab (F8): select, move and resize notes; drag on empty space for a selection box");
            addTool (pencilButton, Tool::pencil, "Pencil (F10): click to draw a note, drag right to set its length");

            for (auto* l : { &gridLabel, &lengthLabel, &velocityLabel })
            {
                addAndMakeVisible (l);
                l->setColour (juce::Label::textColourId, PT::textSecondary);
                l->setFont (juce::Font (juce::FontOptions (12.0f)));
                l->setJustificationType (juce::Justification::centredRight);
            }

            addAndMakeVisible (gridBox);
            for (int i = 0; i < (int) std::size (gridOptions); ++i)
                gridBox.addItem (gridOptions[i].name, i + 1);
            gridBox.setSelectedId (prefs().gridIndex + 1, juce::dontSendNotification);
            gridBox.setTooltip ("Grid: what note starts, moves and lengths snap to");
            gridBox.setWantsKeyboardFocus (false);
            gridBox.onChange = [this] { prefs().gridIndex = gridBox.getSelectedId() - 1; repaint(); };

            addAndMakeVisible (lengthBox);
            for (int i = 0; i < (int) std::size (lengthOptions); ++i)
                lengthBox.addItem (lengthOptions[i].name, i + 1);
            lengthBox.setSelectedId (prefs().lengthIndex + 1, juce::dontSendNotification);
            lengthBox.setTooltip ("Length of newly drawn notes");
            lengthBox.setWantsKeyboardFocus (false);
            lengthBox.onChange = [this] { prefs().lengthIndex = lengthBox.getSelectedId() - 1; };

            // Key: the scale's notes stand out in the grid (Logic's scale view).
            addAndMakeVisible (keyBox);
            {
                static const char* const roots[] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
                keyBox.addItem ("Key: off", 1);

                for (int r = 0; r < 12; ++r)
                {
                    keyBox.addItem (juce::String (roots[r]) + " major", 2 + r * 2);
                    keyBox.addItem (juce::String (roots[r]) + " minor", 3 + r * 2);
                }

                keyBox.addSeparator();
                keyBox.addItem ("Other Scales and Modes...", 999);
                showKeyInBox();
                keyBox.setTooltip ("The song's key: shades the notes outside its scale (Ops > Snap New Notes to Key keeps drawn notes in it; "
                                   "Ops > Transpose > Fit to Scale moves notes into it)");
                keyBox.setWantsKeyboardFocus (false);
                keyBox.onChange = [this]
                {
                    const int id = keyBox.getSelectedId();

                    if (id == 999)
                    {
                        juce::Component::SafePointer<EditorView> sp (this);
                        SongKey::showMenu (clip->edit, &keyBox, [sp] { if (sp != nullptr) { sp->showKeyInBox(); sp->repaint(); } });
                        showKeyInBox();
                        return;
                    }

                    prefs().scaleRoot = id <= 1 ? -1 : (id - 2) / 2;
                    prefs().scaleMinor = id > 1 && (id - 2) % 2 == 1;
                    SongKey::set (clip->edit, { prefs().scaleRoot, prefs().scaleMinor ? 1 : 0 });
                    repaint();
                };
            }

            addAndMakeVisible (velocitySlider);
            velocitySlider.setSliderStyle (juce::Slider::LinearBar);
            velocitySlider.setRange (1, 127, 1);
            velocitySlider.setValue (prefs().newVelocity, juce::dontSendNotification);
            velocitySlider.setTooltip ("Velocity of newly drawn notes");
            velocitySlider.setWantsKeyboardFocus (false);
            velocitySlider.onValueChange = [this] { prefs().newVelocity = (int) velocitySlider.getValue(); };

            auto addButton = [this] (juce::TextButton& b, const juce::String& tip, std::function<void()> fn)
            {
                addAndMakeVisible (b);
                b.setTooltip (tip);
                b.setWantsKeyboardFocus (false);
                b.onClick = std::move (fn);
            };

            addButton (quantizeButton, "Quantize (Q): snap the selected notes' starts to the grid (all notes if none are selected)",
                       [this] { quantize(); });
            addButton (opsButton, "Event Operations: quantize strength / swing, velocity, duration (legato), transpose, selection",
                       [this] { showOperationsMenu(); });
            addButton (stepButton, "Step input: each key you play (MIDI keyboard or the keyboard here) enters a note of the Note length at the "
                                   "green cursor and moves it on; keys played together make a chord (Shift+click to add to one)",
                       [this] { setStepMode (! stepMode); });
            addButton (restButton, "Step input: a rest (moves the cursor on by the Note length)", [this] { stepRest(); });
            addButton (stepBackButton, "Step input: take back the last step (Backspace)", [this] { stepBack(); });
            restButton.setEnabled (false);
            stepBackButton.setEnabled (false);
            addButton (listButton, "Event List (Alt+=): every note and controller as a list beside the grid -- "
                                   "double-click a value to type it, Delete removes", [this] { showEventList (! prefs().showList); });
            listButton.setColour (juce::TextButton::buttonOnColourId, PT::toolSelected);
            addChildComponent (eventList);
            addButton (zoomOutButton, "Zoom out (Ctrl+[)", [this] { zoomHorizontally (0.5, getWidth() / 2); });
            addButton (zoomInButton,  "Zoom in (Ctrl+])",  [this] { zoomHorizontally (2.0, getWidth() / 2); });
            addButton (playButton, "Play / stop the session (Space)", [this] { togglePlay(); });

            addAndMakeVisible (auditionButton);
            auditionButton.setTooltip ("Hear notes as you click, draw and move them");
            auditionButton.setToggleState (prefs().audition, juce::dontSendNotification);
            auditionButton.setWantsKeyboardFocus (false);
            auditionButton.onClick = [this] { prefs().audition = auditionButton.getToggleState(); };

            for (auto* sb : { &hScroll, &vScroll })
            {
                addAndMakeVisible (sb);
                sb->setAutoHide (false);
                sb->addListener (this);
            }

            const char* captions[] = { "Pitch", "Start", "Length", "Vel" };
            const char* tips[] =
            {
                "Double-click to type a pitch (C3, F#2, Bb4 or a MIDI number). With several notes, the lowest goes there and the rest follow.",
                "Double-click to type a start as bars|beats|ticks (e.g. 2|3|240). With several notes, the earliest goes there and the rest follow.",
                "Double-click to type a length as bars|beats|ticks (e.g. 0|1|000 is one beat) -- sets every selected note.",
                "Double-click to type a velocity (1-127) -- sets every selected note."
            };

            for (int i = 0; i < numFields; ++i)
            {
                auto& caption = fieldCaptions[i];
                caption.setText (captions[i], juce::dontSendNotification);
                caption.setFont (juce::Font (juce::FontOptions (11.0f)));
                caption.setColour (juce::Label::textColourId, PT::textDimmed);
                caption.setJustificationType (juce::Justification::centredRight);
                addChildComponent (caption);

                auto& v = fieldValues[i];
                v.setEditable (false, true, false);
                v.setFont (juce::Font (juce::FontOptions (12.0f)));
                v.setColour (juce::Label::textColourId, PT::textPrimary);
                v.setColour (juce::Label::backgroundColourId, PT::recessedBg);
                v.setColour (juce::Label::outlineColourId, PT::windowBg);
                v.setTooltip (tips[i]);
                v.onTextChange = [this, i] { applyField ((FieldId) i, fieldValues[i].getText()); };
                addChildComponent (v);
            }

            infoHint.setFont (juce::Font (juce::FontOptions (12.0f)));
            infoHint.setColour (juce::Label::textColourId, PT::textSecondary);
            addAndMakeVisible (infoHint);

            setTool (Tool::grab);
            showEventList (prefs().showList);
            startTimerHz (30);
        }

        ~EditorView() override
        {
            setStepMode (false);
            stopAudition();
            clip->state.removeListener (this);
        }

        te::MidiClip* getClip() const noexcept   { return clip.get(); }

        // Fits the clip across the window and centres its notes vertically --
        // called once the window has its real size.
        void fitToClip()
        {
            pixelsPerBeat = juce::jlimit (16.0, 400.0, gridArea.getWidth() / juce::jmax (1.0, getClipLengthBeats() + 0.25));
            scrollBeat = getFirstBeat() - 0.1;

            // Rows short enough for every note to show (a docked editor is short),
            // down to 6 pixels -- not the top notes cut off.
            if (auto& ns = clip->getSequence().getNotes(); ! ns.isEmpty() && gridArea.getHeight() > 0)
            {
                int lo = 127, hi = 0;

                for (auto* n : ns)
                {
                    lo = juce::jmin (lo, n->getNoteNumber());
                    hi = juce::jmax (hi, n->getNoteNumber());
                }

                rowHeight = juce::jlimit (6, 14, gridArea.getHeight() / (hi - lo + 3));
            }

            scrollY = getInitialScrollY();
            clampScroll();
            updateScrollBars();
            repaint();
        }

        //==============================================================================
        void resized() override
        {
            auto r = getLocalBounds();

            // Tool bar.
            auto bar = r.removeFromTop (toolbarHeight).reduced (4, 4);
            grabButton.setBounds (bar.removeFromLeft (52));
            pencilButton.setBounds (bar.removeFromLeft (58));
            bar.removeFromLeft (8);
            gridLabel.setBounds (bar.removeFromLeft (34));
            gridBox.setBounds (bar.removeFromLeft (78));
            lengthLabel.setBounds (bar.removeFromLeft (44));
            lengthBox.setBounds (bar.removeFromLeft (70));
            velocityLabel.setBounds (bar.removeFromLeft (34));
            velocitySlider.setBounds (bar.removeFromLeft (64));
            bar.removeFromLeft (8);
            quantizeButton.setBounds (bar.removeFromLeft (70));
            opsButton.setBounds (bar.removeFromLeft (48));
            bar.removeFromLeft (8);
            stepButton.setBounds (bar.removeFromLeft (48));
            restButton.setBounds (bar.removeFromLeft (44));
            stepBackButton.setBounds (bar.removeFromLeft (44));
            bar.removeFromLeft (8);
            listButton.setBounds (bar.removeFromLeft (44));
            bar.removeFromLeft (6);
            keyBox.setBounds (bar.removeFromLeft (96));
            playButton.setBounds (bar.removeFromRight (60));
            bar.removeFromRight (6);
            zoomInButton.setBounds (bar.removeFromRight (28));
            zoomOutButton.setBounds (bar.removeFromRight (28));
            bar.removeFromRight (6);
            auditionButton.setBounds (bar.removeFromRight (70));

            infoArea = r.removeFromBottom (infoHeight);
            {
                auto info = infoArea.reduced (6, 2);
                const int widths[] = { 52, 86, 86, 40 };

                for (int i = 0; i < numFields; ++i)
                {
                    fieldCaptions[i].setBounds (info.removeFromLeft (i == velocityField ? 30 : 44));
                    fieldValues[i].setBounds (info.removeFromLeft (widths[i]));
                    info.removeFromLeft (4);
                }

                infoHintWithFields = info.withTrimmedLeft (8);
                infoHintAlone = infoArea.reduced (8, 0);
            }
            if (eventList.isVisible())
                eventList.setBounds (r.removeFromRight (juce::jlimit (240, 360, getWidth() / 3)).withTrimmedLeft (3));

            hScroll.setBounds (r.removeFromBottom (scrollBarSize).withTrimmedLeft (keyboardWidth).withTrimmedRight (scrollBarSize));
            velocityArea = r.removeFromBottom (velocityHeight).withTrimmedLeft (keyboardWidth).withTrimmedRight (scrollBarSize);
            velocityLabelArea = velocityArea.withX (0).withWidth (keyboardWidth);
            r.removeFromBottom (3); // divider
            rulerArea = r.removeFromTop (rulerHeight).withTrimmedLeft (keyboardWidth).withTrimmedRight (scrollBarSize);
            vScroll.setBounds (r.removeFromRight (scrollBarSize));
            keyboardArea = r.removeFromLeft (keyboardWidth);
            gridArea = r;

            clampScroll();
            updateScrollBars();
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (PT::panelBg);
            paintGrid (g);

            if (stepMode)
            {
                juce::Graphics::ScopedSaveState save (g);
                g.reduceClipRegion (gridArea.getUnion (rulerArea));
                auto x = beatToX (stepCursor);
                g.setColour (juce::Colour (0xff4cdc6c));
                g.fillRect (x - 1, gridArea.getY(), 2, gridArea.getHeight());
            }

            paintRuler (g);
            paintKeyboard (g);
            if (showingVelocity() || prefs().laneType == -2)
                paintVelocityLane (g);
            else if (prefs().laneType == -3)
                paintArticulationLane (g);
            else
                paintControllerLane (g);

            paintInfo (g);

            g.setColour (PT::windowBg);
            g.fillRect (0, velocityArea.getY() - 3, getWidth(), 3);
        }

        //==============================================================================
        void mouseDown (const juce::MouseEvent& e) override
        {
            grabKeyboardFocus();
            gesture = Gesture::none;
            didDrag = false;
            auto p = e.getPosition();

            // Right-click in the grid (Logic): the note it's on is selected, and
            // the event operations open at the mouse.
            if (e.mods.isPopupMenu() && gridArea.contains (p))
            {
                if (auto* n = noteAt (p); n != nullptr && ! selection.contains (n))
                {
                    selection.clearQuick();
                    selection.add (n);
                    repaint();
                    updateInfoFields();
                }

                showOperationsMenu (true);
                return;
            }

            if (rulerArea.contains (p))
            {
                locateTo (xToBeat (p.x));
                return;
            }

            if (keyboardArea.contains (p))
            {
                // PT: clicking a key selects every note of that pitch (and plays it).
                auto pitch = yToNote (p.y);

                if (stepMode)
                {
                    stepNote (pitch, prefs().newVelocity, e.mods.isShiftDown(), juce::Time::getMillisecondCounterHiRes());
                    return;
                }

                if (! e.mods.isShiftDown())
                    selection.clearQuick();

                for (auto* n : notes())
                    if (n->getNoteNumber() == pitch)
                        selection.addIfNotAlreadyThere (n);

                audition (pitch, prefs().newVelocity, false);
                gesture = Gesture::keyboardKey;
                repaint();
                return;
            }

            if (velocityLabelArea.contains (p))
            {
                showLaneMenu();
                return;
            }

            if (velocityArea.contains (p))
            {
                if (showingVelocity() || prefs().laneType == -2)
                    velocityMouseDown (e);
                else if (prefs().laneType == -3)
                    articulationMouseDown (e);
                else
                    controllerMouseDown (e);

                return;
            }

            if (! gridArea.contains (p))
                return;

            undoManager().beginNewTransaction ("Edit Notes");

            if (auto* n = noteAt (p))
            {
                noteMouseDown (*n, e);
                return;
            }

            if (tool == Tool::pencil || e.getNumberOfClicks() > 1)
            {
                drawNewNote (p);
                return;
            }

            // Grab tool on empty space: a selection box.
            if (! e.mods.isShiftDown())
                selection.clearQuick();

            selectionBeforeMarquee = selection;
            marqueeStart = p;
            marquee = { p, p };
            gesture = Gesture::marquee;
            repaint();
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (e.getDistanceFromDragStart() > 2)
                didDrag = true;

            auto p = e.getPosition();

            switch (gesture)
            {
                case Gesture::marquee:
                {
                    marquee = juce::Rectangle<int> (marqueeStart, p);
                    selection = selectionBeforeMarquee;

                    for (auto* n : notes())
                        if (noteBounds (*n).intersects (marquee.toFloat()))
                            selection.addIfNotAlreadyThere (n);

                    repaint();
                    break;
                }

                case Gesture::altOnNote:
                    if (didDrag)
                    {
                        // Alt+drag copies: leave the originals, move new copies.
                        duplicateOriginalsInPlace();
                        gesture = Gesture::move;
                        dragMove (e);
                    }
                    break;

                case Gesture::move:          dragMove (e); break;
                case Gesture::resizeEnd:     dragResize (e, true); break;
                case Gesture::resizeStart:   dragResize (e, false); break;
                case Gesture::drawLength:    dragDrawLength (e); break;
                case Gesture::noteVelocity:  dragNoteVelocity (e); break;
                case Gesture::laneVelocity:  dragLaneVelocity (e); break;
                case Gesture::lanePencil:    dragLanePencil (e); break;
                case Gesture::controllerPoint:  dragControllerPoint (e); break;
                case Gesture::controllerDraw:   dragControllerDraw (e); break;
                case Gesture::keyboardKey:
                case Gesture::none:
                    break;
            }

            autoScrollIfNeeded (p);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (gesture == Gesture::altOnNote && ! didDrag && altClickedNote != nullptr)
            {
                // Alt+click (no drag) deletes the note.
                selection.removeFirstMatchingValue (altClickedNote);
                sequence().removeNote (*altClickedNote, &undoManager());
                altClickedNote = nullptr;
            }

            if (gesture == Gesture::move || gesture == Gesture::resizeEnd || gesture == Gesture::drawLength)
                extendClipToFitNotes();

            gesture = Gesture::none;
            marquee = {};
            originals.clear();
            stopAuditionSoon();
            repaint();
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            auto p = e.getPosition();
            auto newCursor = juce::MouseCursor::NormalCursor;

            if (gridArea.contains (p))
            {
                if (auto* n = noteAt (p))
                {
                    auto b = noteBounds (*n);
                    newCursor = p.x >= b.getRight() - resizeZone ? juce::MouseCursor::RightEdgeResizeCursor
                           : (b.getWidth() > 14 && p.x <= b.getX() + resizeZone - 1) ? juce::MouseCursor::LeftEdgeResizeCursor
                           : juce::MouseCursor::DraggingHandCursor;
                }
                else if (tool == Tool::pencil)
                {
                    newCursor = juce::MouseCursor::CrosshairCursor;
                }
            }
            else if (rulerArea.contains (p))
            {
                newCursor = juce::MouseCursor::PointingHandCursor;
            }

            setMouseCursor (newCursor);
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            auto delta = (std::abs (w.deltaY) > std::abs (w.deltaX) ? w.deltaY : w.deltaX);

            if (e.mods.isCommandDown())
                zoomHorizontally (delta > 0 ? 1.25 : 0.8, e.x);
            else if (e.mods.isAltDown())
                zoomVertically (delta > 0 ? 1 : -1);
            else if (e.mods.isShiftDown() || std::abs (w.deltaX) > std::abs (w.deltaY))
                scrollBeat -= delta * 240.0 / pixelsPerBeat;
            else
                scrollY -= juce::roundToInt (delta * 240.0f);

            clampScroll();
            updateScrollBars();
            repaint();
        }

        //==============================================================================
        bool keyPressed (const juce::KeyPress& key) override
        {
            auto mods = key.getModifiers();
            auto code = key.getKeyCode();
            auto cmd = mods.isCommandDown();

            if (stepMode && key == juce::KeyPress::backspaceKey)
            {
                stepBack();
                return true;
            }

            if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
            {
                deleteSelected();
                return true;
            }

            if (code == juce::KeyPress::upKey || code == juce::KeyPress::downKey)
            {
                transposeSelected ((code == juce::KeyPress::upKey ? 1 : -1) * (mods.isShiftDown() ? 12 : 1));
                return true;
            }

            if ((code == juce::KeyPress::leftKey || code == juce::KeyPress::rightKey) && ! cmd)
            {
                nudgeSelected (code == juce::KeyPress::rightKey ? 1 : -1);
                return true;
            }

            if (key == juce::KeyPress::spaceKey)    { togglePlay(); return true; }
            if (key == juce::KeyPress::escapeKey)   { selection.clearQuick(); repaint(); return true; }
            if (key == juce::KeyPress::F8Key)       { setTool (Tool::grab); return true; }
            if (key == juce::KeyPress::F10Key)      { setTool (Tool::pencil); return true; }
            if (mods.isAltDown() && ! cmd && (code == '=' || code == '+'))   { showEventList (! prefs().showList); return true; }

            if (! cmd && ! mods.isAltDown() && (code == 'Q' || code == 'q'))
            {
                quantize();
                return true;
            }

            if (cmd)
            {
                switch (juce::CharacterFunctions::toUpperCase ((juce::juce_wchar) code))
                {
                    case 'A': selection = notes(); repaint(); return true;
                    case 'C': copySelected(); return true;
                    case 'X': copySelected(); deleteSelected(); return true;
                    case 'V': paste(); return true;
                    case 'D': duplicateSelected(); return true;
                    case 'Z':
                        if (mods.isShiftDown()) undoManager().redo(); else undoManager().undo();
                        return true;
                    case 'Y': undoManager().redo(); return true;
                    case ']': zoomHorizontally (2.0, gridArea.getCentreX()); return true;
                    case '[': zoomHorizontally (0.5, gridArea.getCentreX()); return true;
                    default: break;
                }
            }

            if (auto& fallback = fallbackKeyHandler())
                return fallback (key);

            return false;
        }

    private:
        te::MidiClip::Ptr clip;

        // A drum track (the Drum Kit, a Drummer region, a drum set in
        // ToneMatic Instruments): its rows are named for the drums.
        bool isDrumClip() const
        {
            if (Drummer::isDrummerClip (*clip))
                return true;

            if (auto* track = clip->getTrack())
                for (auto* p : track->pluginList)
                    if (dynamic_cast<DrumKit::Plugin*> (p) != nullptr)
                        return true;
                    else if (auto* player = dynamic_cast<InstrumentPlayer*> (p); player != nullptr && player->getFamily() == "Drum Kits")
                        return true;

            return false;
        }

        juce::String rowName (int note) const   { return isDrumClip() ? gmDrumName (note) : noteName (note); }
        Tool tool = Tool::grab;
        juce::Array<te::MidiNote*> selection;

        // View
        double pixelsPerBeat = 48.0, scrollBeat = 0.0;
        int rowHeight = 10, scrollY = 0;
        juce::Rectangle<int> gridArea, keyboardArea, rulerArea, velocityArea, velocityLabelArea, infoArea;
        juce::Rectangle<int> infoHintWithFields, infoHintAlone;

        // Gestures
        enum class Gesture { none, marquee, move, resizeEnd, resizeStart, drawLength, altOnNote,
                             noteVelocity, laneVelocity, lanePencil, keyboardKey, controllerPoint, controllerDraw };
        Gesture gesture = Gesture::none;
        bool didDrag = false;

        struct Original { te::MidiNote* note; double start, length; int pitch, velocity; };
        std::vector<Original> originals;
        te::MidiNote* anchor = nullptr;      // the note under the mouse when a drag began
        te::MidiNote* altClickedNote = nullptr;
        juce::Array<te::MidiNote*> selectionBeforeMarquee;
        juce::Point<int> marqueeStart;
        juce::Rectangle<int> marquee;
        int lastLaneX = 0, lastLaneY = 0;
        te::MidiControllerEvent* draggedController = nullptr;
        juce::ValueTree draggedExpression;   // an MPE point being dragged
        int lastAuditionPitch = -1;
        juce::uint32 auditionOffAt = 0;
        bool wasPlaying = false;

        // Controls
        juce::TextButton grabButton { "Grab" }, pencilButton { "Pencil" };
        juce::Label gridLabel { {}, "Grid" }, lengthLabel { {}, "Note" }, velocityLabel { {}, "Vel" };
        juce::ComboBox gridBox, lengthBox;
        juce::Slider velocitySlider;
        juce::TextButton quantizeButton { "Quantize" }, opsButton { "Ops" }, zoomOutButton { "-" }, zoomInButton { "+" }, playButton { "Play" };
        juce::ToggleButton auditionButton { "Hear" };
        juce::TextButton stepButton { "Step" }, restButton { "Rest" }, stepBackButton { "Back" };
        juce::TextButton listButton { "List" };
        juce::ComboBox keyBox;

        // Step input (Logic's / PT's): notes go in at stepCursor, one Note
        // length at a time; keys arriving within 90 ms of each other are a chord.
        struct Step { double beat, length; juce::Array<te::MidiNote*> notes; };
        std::vector<Step> steps;
        double stepCursor = 0.0, lastStepMs = 0.0;
        bool stepMode = false;

        struct StepMidiListener : public te::PhysicalMidiInputDevice::Listener
        {
            juce::Component::SafePointer<EditorView> owner;

            void handleIncomingMidiMessage (const juce::MidiMessage& m) override
            {
                if (! m.isNoteOn())
                    return;

                const auto when = juce::Time::getMillisecondCounterHiRes();
                juce::MessageManager::callAsync ([o = owner, pitch = m.getNoteNumber(), vel = (int) m.getVelocity(), when]
                {
                    if (o != nullptr && o->stepMode)
                        o->stepNote (pitch, vel, false, when);
                });
            }
        };
        StepMidiListener stepListener;

        // The info line: typed edits of the selected note(s), PT's event
        // list at its simplest. Double-click a value to type a new one.
        enum FieldId { pitchField, startField, lengthField, velocityField, numFields };
        juce::Label fieldCaptions[numFields], fieldValues[numFields];
        juce::Label infoHint;
        juce::ScrollBar hScroll { false }, vScroll { true };

        //==============================================================================
        te::MidiList& sequence()                     { return clip->getSequence(); }
        const juce::Array<te::MidiNote*>& notes()    { return clip->getSequence().getNotes(); }
        juce::UndoManager& undoManager()             { return clip->edit.getUndoManager(); }
        te::TempoSequence& tempoSequence()           { return clip->edit.tempoSequence; }

        // The clip's visible content, in content beats.
        double getFirstBeat() const     { return clip->getContentBeatAtTime (clip->getPosition().getStart()).inBeats(); }
        double getLastBeat() const      { return clip->getContentBeatAtTime (clip->getPosition().getEnd()).inBeats(); }
        double getClipLengthBeats() const { return getLastBeat() - getFirstBeat(); }

        // Content beats -> session beats (grid and bar lines follow the session).
        double getBeatOffset() const
        {
            return clip->edit.tempoSequence.toBeats (clip->getPosition().getStart()).inBeats() - getFirstBeat();
        }

        int getBeatsPerBar() const
        {
            return juce::jmax (1, clip->edit.tempoSequence.getTimeSigAt (clip->getPosition().getStart()).numerator.get());
        }

        // Shows the clip plus room after it to draw beyond its end.
        double getDisplayEndBeat()
        {
            auto end = getLastBeat();

            for (auto* n : notes())
                end = juce::jmax (end, n->getEndBeat().inBeats());

            return end + getBeatsPerBar() * 2;
        }

        double gridBeats() const       { return gridOptions[juce::jlimit (0, (int) std::size (gridOptions) - 1, prefs().gridIndex)].beats; }
        double stepBeats() const       { auto g = gridBeats(); return g > 0.0 ? g : 0.25; }

        double newNoteLength() const
        {
            auto l = lengthOptions[juce::jlimit (0, (int) std::size (lengthOptions) - 1, prefs().lengthIndex)].beats;
            return l > 0.0 ? l : stepBeats();
        }

        // Snaps a content beat to the grid, measured in session beats.
        double snap (double beat) const
        {
            auto g = gridBeats();

            if (g <= 0.0)
                return beat;

            auto offset = getBeatOffset();
            return std::round ((beat + offset) / g) * g - offset;
        }

        int beatToX (double beat) const   { return gridArea.getX() + juce::roundToInt ((beat - scrollBeat) * pixelsPerBeat); }
        double xToBeat (int x) const      { return scrollBeat + (x - gridArea.getX()) / pixelsPerBeat; }
        int noteToY (int note) const      { return gridArea.getY() + (127 - note) * rowHeight - scrollY; }
        int yToNote (int y) const         { return juce::jlimit (0, 127, 127 - (y - gridArea.getY() + scrollY) / rowHeight); }

        // The song's key (SongKey.h), or this editor's own choice when the song has none.
        SongKey::Key currentKey() const
        {
            if (auto k = SongKey::get (clip->edit); k.isSet())
                return k;

            return { prefs().scaleRoot, prefs().scaleMinor ? 1 : 0 };
        }

        int snapToKey (int pitch) const   { return prefs().snapToKey && ! isDrumClip() ? currentKey().snap (pitch) : pitch; }

        void showKeyInBox()
        {
            const auto k = currentKey();

            if (! k.isSet())
                keyBox.setSelectedId (1, juce::dontSendNotification);
            else if (k.scale <= 1)
                keyBox.setSelectedId (2 + k.root * 2 + k.scale, juce::dontSendNotification);
            else
                keyBox.setText (k.getName (true), juce::dontSendNotification);
        }

        juce::Rectangle<float> noteBounds (const te::MidiNote& n) const
        {
            auto x1 = beatToX (n.getStartBeat().inBeats());
            auto x2 = beatToX (n.getEndBeat().inBeats());
            return juce::Rectangle<int> (x1, noteToY (n.getNoteNumber()), juce::jmax (3, x2 - x1), rowHeight).toFloat().reduced (0.5f);
        }

        te::MidiNote* noteAt (juce::Point<int> p)
        {
            auto& ns = notes();

            for (int i = ns.size(); --i >= 0;)
                if (noteBounds (*ns[i]).contains (p.toFloat()))
                    return ns[i];

            return nullptr;
        }

        int getInitialScrollY() const
        {
            int lo = 60, hi = 60;
            auto& ns = clip->getSequence().getNotes();

            if (! ns.isEmpty())
            {
                lo = 127; hi = 0;

                for (auto* n : ns)
                {
                    lo = juce::jmin (lo, n->getNoteNumber());
                    hi = juce::jmax (hi, n->getNoteNumber());
                }
            }

            return (127 - (lo + hi) / 2) * rowHeight - gridArea.getHeight() / 2;
        }

        //==============================================================================
        void setTool (Tool t)
        {
            tool = t;
            grabButton.setColour (juce::TextButton::buttonColourId, t == Tool::grab ? PT::toolSelected : PT::buttonFace);
            pencilButton.setColour (juce::TextButton::buttonColourId, t == Tool::pencil ? PT::toolSelected : PT::buttonFace);
        }

        void clampScroll()
        {
            auto visibleBeats = gridArea.getWidth() / pixelsPerBeat;
            scrollBeat = juce::jlimit (getFirstBeat() - 1.0, juce::jmax (getFirstBeat() - 1.0, getDisplayEndBeat() - visibleBeats), scrollBeat);
            scrollY = juce::jlimit (0, juce::jmax (0, 128 * rowHeight - gridArea.getHeight()), scrollY);
        }

        void updateScrollBars()
        {
            hScroll.setRangeLimits (getFirstBeat() - 1.0, juce::jmax (getDisplayEndBeat(), scrollBeat + gridArea.getWidth() / pixelsPerBeat), juce::dontSendNotification);
            hScroll.setCurrentRange (scrollBeat, gridArea.getWidth() / pixelsPerBeat, juce::dontSendNotification);
            vScroll.setRangeLimits (0.0, 128.0 * rowHeight, juce::dontSendNotification);
            vScroll.setCurrentRange (scrollY, gridArea.getHeight(), juce::dontSendNotification);
        }

        void scrollBarMoved (juce::ScrollBar* sb, double newStart) override
        {
            if (sb == &hScroll) scrollBeat = newStart;
            else                scrollY = juce::roundToInt (newStart);

            clampScroll();
            repaint();
        }

        void zoomHorizontally (double factor, int aroundX)
        {
            auto beatAtMouse = xToBeat (aroundX);
            pixelsPerBeat = juce::jlimit (8.0, 1200.0, pixelsPerBeat * factor);
            scrollBeat = beatAtMouse - (aroundX - gridArea.getX()) / pixelsPerBeat;
            clampScroll();
            updateScrollBars();
            repaint();
        }

        void zoomVertically (int direction)
        {
            auto centreNote = yToNote (gridArea.getCentreY());
            rowHeight = juce::jlimit (6, 24, rowHeight + direction * 2);
            scrollY = (127 - centreNote) * rowHeight - gridArea.getHeight() / 2;
            clampScroll();
            updateScrollBars();
            repaint();
        }

        void autoScrollIfNeeded (juce::Point<int> p)
        {
            if (gesture == Gesture::none || gesture == Gesture::keyboardKey)
                return;

            bool scrolled = false;

            if (p.x > gridArea.getRight())       { scrollBeat += 8.0 / pixelsPerBeat; scrolled = true; }
            else if (p.x < gridArea.getX())      { scrollBeat -= 8.0 / pixelsPerBeat; scrolled = true; }

            if (gesture != Gesture::laneVelocity && gesture != Gesture::lanePencil)
            {
                if (p.y > gridArea.getBottom())  { scrollY += rowHeight; scrolled = true; }
                else if (p.y < gridArea.getY())  { scrollY -= rowHeight; scrolled = true; }
            }

            if (scrolled)
            {
                clampScroll();
                updateScrollBars();
                repaint();
            }
        }

        //==============================================================================
        // Hearing notes: through the track's own instrument, like PT.
        void audition (int pitch, int velocity, bool autoStop)
        {
            if (! prefs().audition || pitch == lastAuditionPitch)
                return;

            if (auto* track = clip->getAudioTrack())
            {
                track->playGuideNote (pitch, te::MidiChannel (1), juce::jlimit (1, 127, velocity), true, true, false);
                lastAuditionPitch = pitch;
                auditionOffAt = autoStop ? juce::Time::getMillisecondCounter() + 300 : 0;
            }
        }

        void stopAuditionSoon()
        {
            if (lastAuditionPitch >= 0)
                auditionOffAt = juce::Time::getMillisecondCounter() + 150;
        }

        void stopAudition()
        {
            if (lastAuditionPitch >= 0)
                if (auto* track = clip->getAudioTrack())
                    track->turnOffGuideNotes();

            lastAuditionPitch = -1;
            auditionOffAt = 0;
            repaint (keyboardArea); // un-highlight the key
        }

        void timerCallback() override
        {
            updateInfoFields();
            eventList.tick (clip->edit.getTransport().isPlaying(), clip->getContentBeatAtTime (clip->edit.getTransport().getPosition()).inBeats());

            if (auditionOffAt != 0 && juce::Time::getMillisecondCounter() >= auditionOffAt)
                stopAudition();

            auto& transport = clip->edit.getTransport();
            auto playing = transport.isPlaying();

            if (playing != wasPlaying)
            {
                wasPlaying = playing;
                playButton.setButtonText (playing ? "Stop" : "Play");
                playButton.setColour (juce::TextButton::buttonColourId, playing ? PT::monitorDim : PT::buttonFace);
            }

            if (playing)
            {
                // Follow the playhead a page at a time, as PT does.
                auto beat = clip->getContentBeatAtTime (transport.getPosition()).inBeats();
                auto visible = gridArea.getWidth() / pixelsPerBeat;

                if (gesture == Gesture::none && beat >= getFirstBeat() && beat <= getDisplayEndBeat()
                     && (beat > scrollBeat + visible || beat < scrollBeat))
                {
                    scrollBeat = beat - visible * 0.05;
                    clampScroll();
                    updateScrollBars();
                }

                repaint();
            }
        }

        //==============================================================================
        void captureOriginals()
        {
            originals.clear();

            for (auto* n : selection)
                originals.push_back ({ n, n->getStartBeat().inBeats(), n->getLengthBeats().inBeats(),
                                       n->getNoteNumber(), n->getVelocity() });
        }

        const Original* findOriginal (te::MidiNote* n) const
        {
            for (auto& o : originals)
                if (o.note == n)
                    return &o;

            return nullptr;
        }

        void noteMouseDown (te::MidiNote& n, const juce::MouseEvent& e)
        {
            if (e.mods.isShiftDown() && ! e.mods.isAltDown())
            {
                // Shift+click toggles the note in the selection.
                if (selection.contains (&n)) selection.removeFirstMatchingValue (&n);
                else                         selection.add (&n);

                repaint();
                return;
            }

            if (! selection.contains (&n))
            {
                selection.clearQuick();
                selection.add (&n);
            }

            anchor = &n;
            captureOriginals();
            audition (n.getNoteNumber(), n.getVelocity(), false);

            if (e.mods.isAltDown())
            {
                altClickedNote = &n;
                gesture = Gesture::altOnNote;
            }
            else if (e.mods.isCommandDown())
            {
                gesture = Gesture::noteVelocity;
            }
            else
            {
                auto b = noteBounds (n);

                if (e.x >= b.getRight() - resizeZone)                         gesture = Gesture::resizeEnd;
                else if (b.getWidth() > 14 && e.x <= b.getX() + resizeZone - 1) gesture = Gesture::resizeStart;
                else                                                          gesture = Gesture::move;
            }

            repaint();
        }

        void drawNewNote (juce::Point<int> p)
        {
            auto length = newNoteLength();
            auto start = juce::jmax (getFirstBeat(), gridBeats() > 0.0 ? std::floor ((xToBeat (p.x) + getBeatOffset()) / gridBeats()) * gridBeats() - getBeatOffset()
                                                                       : xToBeat (p.x));
            auto pitch = snapToKey (yToNote (p.y));

            if (auto* n = sequence().addNote (pitch, te::BeatPosition::fromBeats (start), te::BeatDuration::fromBeats (length),
                                              prefs().newVelocity, 0, &undoManager()))
            {
                selection.clearQuick();
                selection.add (n);
                anchor = n;
                captureOriginals();
                gesture = Gesture::drawLength;
                audition (pitch, prefs().newVelocity, false);
            }

            repaint();
        }

        void duplicateOriginalsInPlace()
        {
            juce::Array<te::MidiNote*> copies;

            for (auto& o : originals)
            {
                if (auto* copy = sequence().addNote (o.pitch, te::BeatPosition::fromBeats (o.start), te::BeatDuration::fromBeats (o.length),
                                                     o.velocity, 0, &undoManager()))
                {
                    if (o.note == anchor)
                        anchor = copy;

                    o.note = copy;
                    copies.add (copy);
                }
            }

            selection = copies;
            altClickedNote = nullptr;
        }

        void dragMove (const juce::MouseEvent& e)
        {
            auto* a = findOriginal (anchor);

            if (a == nullptr)
                return;

            // Snap the clicked note's new start to the grid; everything
            // selected moves by the same amount, and can't go before the clip.
            auto delta = snap (a->start + e.getDistanceFromDragStartX() / pixelsPerBeat) - a->start;
            auto pitchDelta = -juce::roundToInt ((float) e.getDistanceFromDragStartY() / (float) rowHeight);

            // (With Snap New Notes to Key, the clicked note lands on a note of the key; the rest move with it.)
            pitchDelta = snapToKey (a->pitch + pitchDelta) - a->pitch;

            for (auto& o : originals)
            {
                delta = juce::jmax (delta, getFirstBeat() - o.start);
                pitchDelta = juce::jlimit (-o.pitch, 127 - o.pitch, pitchDelta);
            }

            for (auto& o : originals)
            {
                o.note->setStartAndLength (te::BeatPosition::fromBeats (o.start + delta), te::BeatDuration::fromBeats (o.length), &undoManager());
                o.note->setNoteNumber (o.pitch + pitchDelta, &undoManager());
            }

            audition (a->pitch + pitchDelta, a->velocity, false);
            repaint();
        }

        void dragResize (const juce::MouseEvent& e, bool end)
        {
            auto* a = findOriginal (anchor);

            if (a == nullptr)
                return;

            auto minLength = gridBeats() > 0.0 ? gridBeats() : 1.0 / 32.0;

            if (end)
            {
                auto delta = snap (a->start + a->length + e.getDistanceFromDragStartX() / pixelsPerBeat) - (a->start + a->length);

                for (auto& o : originals)
                    o.note->setStartAndLength (te::BeatPosition::fromBeats (o.start),
                                               te::BeatDuration::fromBeats (juce::jmax (minLength, o.length + delta)), &undoManager());
            }
            else
            {
                auto delta = snap (a->start + e.getDistanceFromDragStartX() / pixelsPerBeat) - a->start;

                for (auto& o : originals)
                {
                    auto d = juce::jlimit (getFirstBeat() - o.start, o.length - minLength, delta);
                    o.note->setStartAndLength (te::BeatPosition::fromBeats (o.start + d),
                                               te::BeatDuration::fromBeats (o.length - d), &undoManager());
                }
            }

            repaint();
        }

        void dragDrawLength (const juce::MouseEvent& e)
        {
            auto* a = findOriginal (anchor);

            if (a == nullptr)
                return;

            // Pencil: dragging right stretches the new note, in grid steps.
            auto end = xToBeat (e.x);
            auto step = gridBeats() > 0.0 ? gridBeats() : 1.0 / 32.0;
            auto length = juce::jmax (a->length, std::ceil ((end - a->start) / step - 1.0e-6) * step);
            anchor->setStartAndLength (te::BeatPosition::fromBeats (a->start), te::BeatDuration::fromBeats (length), &undoManager());
            repaint();
        }

        void dragNoteVelocity (const juce::MouseEvent& e)
        {
            // Ctrl/Cmd+drag a note: up = louder, every selected note by the same amount.
            auto delta = -e.getDistanceFromDragStartY();

            for (auto& o : originals)
                o.note->setVelocity (juce::jlimit (1, 127, o.velocity + delta), &undoManager());

            repaint();
        }

        //==============================================================================
        int velocityToY (int v) const    { return velocityArea.getBottom() - 4 - juce::roundToInt ((velocityArea.getHeight() - 10) * v / 127.0f); }
        int yToVelocity (int y) const    { return juce::jlimit (1, 127, juce::roundToInt ((velocityArea.getBottom() - 4 - y) * 127.0f / (velocityArea.getHeight() - 10))); }

        te::MidiNote* stalkAt (int x)
        {
            te::MidiNote* best = nullptr;
            int bestDistance = 5;

            for (auto* n : notes())
            {
                auto d = std::abs (beatToX (n->getStartBeat().inBeats()) - x);

                if (d < bestDistance || (d == bestDistance && selection.contains (n)))
                {
                    best = n;
                    bestDistance = d;
                }
            }

            return best;
        }

        // (The Note Chance lane uses the same stalks: their height is the chance, 0-100 %.)
        bool laneIsChance() const   { return prefs().laneType == -2; }

        void setLaneValue (te::MidiNote& n, int v)
        {
            if (laneIsChance())
                NoteExtras::setChance (n, (v - 1) / 126.0f, &undoManager());
            else
                n.setVelocity (v, &undoManager());
        }

        int laneValueOf (const te::MidiNote& n) const
        {
            return laneIsChance() ? 1 + juce::roundToInt (NoteExtras::getChance (n) * 126.0f) : n.getVelocity();
        }

        void velocityMouseDown (const juce::MouseEvent& e)
        {
            undoManager().beginNewTransaction (laneIsChance() ? "Note Chance" : "Note Velocity");

            if (laneIsChance())
                if (auto* t = clip->getTrack())
                    NoteExtras::ensureChancePlayer (*t);

            if (tool == Tool::pencil)
            {
                // Pencil: draw across the stalks to set them to the line's height.
                lastLaneX = e.x;
                gesture = Gesture::lanePencil;
                dragLanePencil (e);
                return;
            }

            if (auto* n = stalkAt (e.x))
            {
                if (! selection.contains (n))
                {
                    selection.clearQuick();
                    selection.add (n);
                }

                anchor = n;
                captureOriginals();
                gesture = Gesture::laneVelocity;
                dragLaneVelocity (e);
            }
        }

        void dragLaneVelocity (const juce::MouseEvent& e)
        {
            auto* a = findOriginal (anchor);

            if (a == nullptr)
                return;

            // The grabbed stalk goes to the mouse; other selected notes
            // move by the same amount.
            const int start = laneIsChance() ? laneValueOf (*a->note) : a->velocity;
            auto delta = yToVelocity (e.y) - start;

            if (laneIsChance())
            {
                // (Chance: every selected note to the stalk's new height.)
                for (auto& o : originals)
                    setLaneValue (*o.note, juce::jlimit (1, 127, yToVelocity (e.y)));
            }
            else
            {
                for (auto& o : originals)
                    o.note->setVelocity (juce::jlimit (1, 127, o.velocity + delta), &undoManager());
            }

            repaint();
        }

        void dragLanePencil (const juce::MouseEvent& e)
        {
            auto x1 = juce::jmin (lastLaneX, e.x) - 2, x2 = juce::jmax (lastLaneX, e.x) + 2;
            auto v = yToVelocity (e.y);

            for (auto* n : notes())
            {
                auto x = beatToX (n->getStartBeat().inBeats());

                if (x >= x1 && x <= x2 && (selection.isEmpty() || selection.contains (n)))
                    setLaneValue (*n, v);
            }

            lastLaneX = e.x;
            repaint();
        }

    public:
        void setStepMode (bool on)
        {
            if (on == stepMode)
                return;

            stepMode = on;
            steps.clear();
            stepButton.setToggleState (on, juce::dontSendNotification);
            stepButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff3c9c50));
            restButton.setEnabled (on);
            stepBackButton.setEnabled (on);

            // Start where the playhead is, if it's inside the clip.
            if (on)
            {
                auto beat = clip->getContentBeatAtTime (clip->edit.getTransport().getPosition()).inBeats();
                stepCursor = beat >= getFirstBeat() && beat < getFirstBeat() + clip->getLengthInBeats().inBeats()
                               ? snapBeat (beat) : getFirstBeat();
            }

            stepListener.owner = this;

            for (auto& d : clip->edit.engine.getDeviceManager().getMidiInDevices())
                if (auto* physical = dynamic_cast<te::PhysicalMidiInputDevice*> (d.get()))
                {
                    if (on) physical->addListener (&stepListener);
                    else    physical->removeListener (&stepListener);
                }

            repaint();
        }

        void stepNote (int pitch, int velocity, bool addToChord, double whenMs)
        {
            const bool sameChord = ! steps.empty() && ! steps.back().notes.isEmpty()
                                     && (addToChord || whenMs - lastStepMs < 90.0);

            if (! sameChord)
            {
                undoManager().beginNewTransaction ("Step Input");
                steps.push_back ({ stepCursor, newNoteLength(), {} });
                stepCursor += newNoteLength();
            }

            auto& s = steps.back();

            if (auto* n = sequence().addNote (pitch, te::BeatPosition::fromBeats (s.beat), te::BeatDuration::fromBeats (s.length),
                                              juce::jlimit (1, 127, velocity), 0, &undoManager()))
                s.notes.add (n);

            lastStepMs = whenMs;
            selection = s.notes;
            extendClipToFitNotes();

            if (prefs().audition)
                audition (pitch, velocity, true);

            // Keep the cursor on screen.
            if (beatToX (stepCursor) > gridArea.getRight() - 40)
                scrollBeat = stepCursor - (gridArea.getWidth() * 0.25) / pixelsPerBeat;

            repaint();
        }

        void stepRest()
        {
            if (! stepMode)
                return;

            steps.push_back ({ stepCursor, newNoteLength(), {} });
            stepCursor += newNoteLength();
            repaint();
        }

        void stepBack()
        {
            if (! stepMode || steps.empty())
                return;

            auto s = steps.back();
            steps.pop_back();

            for (auto* n : s.notes)
                if (notes().contains (n))
                    sequence().removeNote (*n, &undoManager());

            stepCursor = s.beat;
            selection.clearQuick();
            repaint();
        }

        // --batch step-input: plays the editor's keyboard with mouse clicks.
        // --batch event-list: builds a known clip, then reads, selects, types
        // into and deletes through the Event List, and snapshots the editor.
        // --batch midi-look: a Cmaj7 and a stray F#, the chord selected, C major
        // as the key; what the info line and the rows say, and a picture.
        juce::String runLookTest (const juce::File& png)
        {
            juce::String r;
            setSize (1200, 650);
            auto* um = &undoManager();
            sequence().clear (um);
            const auto b0 = getFirstBeat();

            for (int pitch : { 60, 64, 67, 71 })
                sequence().addNote (pitch, te::BeatPosition::fromBeats (b0), te::BeatDuration::fromBeats (2.0), 100, 0, um);

            sequence().addNote (66, te::BeatPosition::fromBeats (b0 + 2.0), te::BeatDuration::fromBeats (1.0), 80, 0, um);
            sequence().addNote (38, te::BeatPosition::fromBeats (b0 + 3.0), te::BeatDuration::fromBeats (0.5), 110, 0, um);

            const auto saved = prefs();
            prefs().scaleRoot = 0;
            prefs().scaleMinor = false;
            keyBox.setSelectedId (2, juce::dontSendNotification);
            selection.clearQuick();

            for (auto* n : notes())
                if (n->getStartBeat().inBeats() < b0 + 0.01)
                    selection.add (n);

            scrollY = juce::jmax (0, noteToY (76) - noteToY (127) - 20);
            resized();
            updateInfoFields();
            r << "drum track: " << (isDrumClip() ? "yes" : "no") << ", note 38 row: " << rowName (38) << juce::newLine
              << "info: " << infoHint.getText() << juce::newLine
              << "chords: Am/C " << chordName ({ 48, 57, 64 }) << ", G7 " << chordName ({ 43, 47, 50, 53 }) << ", F#m7b5 " << chordName ({ 54, 57, 60, 64 })
              << ", power E5 " << chordName ({ 40, 47 }) << juce::newLine;

            png.deleteFile();
            juce::FileOutputStream stream (png);
            juce::PNGImageFormat().writeImageToStream (createComponentSnapshot (getLocalBounds()), stream);
            prefs() = saved;
            return r;
        }

        // --batch mpe: the Note Pitch Bend lane with a vibrato and a scoop drawn in.
        juce::String runMpeLookTest (const juce::File& png)
        {
            setSize (1200, 650);
            auto* um = &undoManager();
            sequence().clear (um);
            const auto b0 = getFirstBeat();

            for (int pitch : { 60, 64, 67 })
                sequence().addNote (pitch, te::BeatPosition::fromBeats (b0), te::BeatDuration::fromBeats (3.0), 100, 0, um);

            sequence().addNote (72, te::BeatPosition::fromBeats (b0 + 4.0), te::BeatDuration::fromBeats (3.0), 100, 0, um);

            auto* top = notes()[2];
            auto* last = notes()[3];
            const int vibrato = NoteExpression::draw (*top, NoteExpression::bend, 0.0, 3.0, [] (double b) { return (float) (0.6 * std::sin (b * 6.0 * juce::MathConstants<double>::pi)); }, um);
            const int scoop = NoteExpression::draw (*last, NoteExpression::bend, 0.0, 1.0, [] (double b) { return (float) (-2.0 + 2.0 * b); }, um);

            const auto saved = prefs();
            prefs().laneType = -100;   // Note Pitch Bend
            selection.clearQuick();
            selection.add (top);
            scrollY = juce::jmax (0, noteToY (76) - noteToY (127) - 20);
            resized();

            png.deleteFile();
            juce::FileOutputStream stream (png);
            juce::PNGImageFormat().writeImageToStream (createComponentSnapshot (getLocalBounds()), stream);
            prefs() = saved;
            return "editor: vibrato " + juce::String (vibrato) + " points on the selected top note, scoop " + juce::String (scoop) + " points, lane \""
                     + laneName (-100) + "\"" + juce::newLine;
        }

        juce::String runEventListTest (const juce::File& png)
        {
            juce::String r;
            setSize (1200, 650);
            auto* um = &undoManager();
            sequence().clear (um);
            const auto b0 = getFirstBeat();

            for (auto [pitch, beat] : { std::pair { 60, 0.0 }, { 64, 1.0 }, { 67, 2.0 } })
                sequence().addNote (pitch, te::BeatPosition::fromBeats (b0 + beat), te::BeatDuration::fromBeats (1.0), 100, 0, um);

            sequence().addControllerEvent (te::BeatPosition::fromBeats (b0 + 0.5), 1, 64 << 7, um);
            sequence().addControllerEvent (te::BeatPosition::fromBeats (b0 + 1.5), te::MidiControllerEvent::pitchWheelType, 8192 + 1000, um);

            showEventList (true);
            eventList.refresh();

            auto dump = [&] (const juce::String& heading)
            {
                eventList.refresh();
                r << heading << " (" << eventList.numRows() << " rows):" << juce::newLine;

                for (int row = 0; row < eventList.numRows(); ++row)
                {
                    r << "   ";

                    for (int c = EventList::positionCol; c <= EventList::lengthCol; ++c)
                        r << eventList.text (row, c).paddedRight (' ', 12);

                    r << juce::newLine;
                }
            };

            dump ("Listed");
            eventList.select (2);   // E3
            r << "Row 2 selected -> grid selection: " << selection.size() << " note(s), "
              << (selection.size() == 1 ? noteName (selection[0]->getNoteNumber()) : juce::String ("?")) << juce::newLine;

            r << "Typed: velocity 77 " << (eventList.type (2, EventList::valueCol, "77") ? "ok" : "refused");
            eventList.refresh();
            r << ", pitch F#3 on row 0 " << (eventList.type (0, EventList::numberCol, "F#3") ? "ok" : "refused");
            eventList.refresh();
            r << ", CC value 100 on row 1 " << (eventList.type (1, EventList::valueCol, "100") ? "ok" : "refused");
            eventList.refresh();
            r << ", bend -500 on row 3 " << (eventList.type (3, EventList::valueCol, "-500") ? "ok" : "refused");
            eventList.refresh();
            r << ", length 0|2|000 on row 4 " << (eventList.type (4, EventList::lengthCol, "0|2|000") ? "ok" : "refused");
            eventList.refresh();
            r << ", position of row 0 to " << formatPosition (b0 + 3.0) << " " << (eventList.type (0, EventList::positionCol, formatPosition (b0 + 3.0)) ? "ok" : "refused");
            r << ", pitch \"xyz\" " << (eventList.type (1, EventList::numberCol, "xyz") ? "ok" : "refused") << juce::newLine;
            dump ("After typing");

            eventList.select (0);
            eventList.deleteSelectedRows();
            dump ("After deleting row 0");
            um->undo();
            dump ("After undo");

            if (png != juce::File())
            {
                selection.clearQuick();
                eventList.select (1);
                eventList.refresh();
                fitToClip();
                png.deleteFile();
                juce::FileOutputStream out (png);
                juce::PNGImageFormat().writeImageToStream (createComponentSnapshot (getLocalBounds()), out);
            }

            // Event operations: a C major chord plus C#, Eb, F# and Bb notes.
            sequence().clear (um);

            for (auto [pitch, beat, vel] : { std::tuple { 60, 0.0, 40 }, { 64, 0.0, 70 }, { 67, 0.0, 70 }, { 61, 1.0, 70 },
                                              { 63, 2.0, 70 }, { 66, 3.0, 70 }, { 70, 4.0, 120 } })
                sequence().addNote (pitch, te::BeatPosition::fromBeats (b0 + beat), te::BeatDuration::fromBeats (0.5), vel, 0, um);

            auto pitches = [this]
            {
                juce::Array<te::MidiNote*> sorted (notes());
                std::sort (sorted.begin(), sorted.end(), [] (auto* a, auto* b)
                           { return a->getStartBeat() != b->getStartBeat() ? a->getStartBeat() < b->getStartBeat() : a->getNoteNumber() < b->getNoteNumber(); });
                juce::String t;
                for (auto* n : sorted) t << noteName (n->getNoteNumber()) << "/" << n->getVelocity() << " ";
                return t;
            };

            r << "Ops on: " << pitches() << juce::newLine;
            selection.clearQuick();
            applyOperation (opSelectTop);
            r << "Top notes selected: " << selection.size() << " (" << noteName (selection[0]->getNoteNumber()) << " first)" << juce::newLine;
            selection.clearQuick();
            applyOperation (opVelocityRamp);
            r << "Velocity ramp:  " << pitches() << juce::newLine;
            fitToScale (0, false);
            r << "Fit to C major: " << pitches() << juce::newLine;

            showEventList (false);
            return r;
        }

        juce::String runStepInputTest()
        {
            setSize (1100, 650);
            const auto before = notes().size();
            sequence().clear (&undoManager());
            prefs().lengthIndex = 0;   // follow the grid
            prefs().gridIndex = 3;     // 1/16 -> 0.25 beats
            setStepMode (true);
            stepCursor = getFirstBeat();
            scrollY = (127 - 68) * rowHeight - gridArea.getHeight() / 2;   // middle C on screen
            clampScroll();

            auto source = juce::Desktop::getInstance().getMainMouseSource();
            auto click = [&] (int pitch, bool shift)
            {
                juce::Point<int> p (keyboardArea.getCentreX(), noteToY (pitch) + rowHeight / 2);
                auto mods = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier | (shift ? juce::ModifierKeys::shiftModifier : 0));
                mouseDown (juce::MouseEvent (source, p.toFloat(), mods, 1.0f, 0, 0, 0, 0, this, this, juce::Time::getCurrentTime(),
                                             p.toFloat(), juce::Time::getCurrentTime(), 1, false));
                mouseUp (juce::MouseEvent (source, p.toFloat(), {}, 1.0f, 0, 0, 0, 0, this, this, juce::Time::getCurrentTime(),
                                           p.toFloat(), juce::Time::getCurrentTime(), 1, false));
                lastStepMs -= 1000.0;   // the clicks come faster than a player's would
            };

            click (60, false);   // C
            click (64, true);    // + E: a chord
            click (67, false);   // G, the next step
            stepRest();
            click (72, false);   // C, after the rest
            click (74, false);   // D ...
            stepBack();          // ... taken back

            juce::String r;
            r << "Clip had " << before << " notes; cleared and stepped in:" << juce::newLine;
            juce::Array<te::MidiNote*> sorted (notes());
            std::sort (sorted.begin(), sorted.end(), [] (auto* a, auto* b)
            {
                return a->getStartBeat() != b->getStartBeat() ? a->getStartBeat() < b->getStartBeat() : a->getNoteNumber() < b->getNoteNumber();
            });

            for (auto* n : sorted)
                r << "  note " << n->getNoteNumber() << " at beat " << (n->getStartBeat().inBeats() - getFirstBeat())
                  << " length " << n->getLengthBeats().inBeats() << juce::newLine;

            r << "Cursor at beat " << (stepCursor - getFirstBeat()) << juce::newLine;
            setStepMode (false);
            return r;
        }

        // --batch cc-lane: drives the controller lane with real mouse events
        // (off-screen) and reports what was stored and what plays.
        juce::String runControllerLaneTest (const juce::File& png)
        {
            juce::String r;
            setSize (1100, 650);
            prefs().laneType = 1;
            tool = Tool::pencil;

            auto source = juce::Desktop::getInstance().getMainMouseSource();
            auto make = [&] (juce::Point<int> p, juce::ModifierKeys mods, juce::Point<int> down)
            {
                return juce::MouseEvent (source, p.toFloat(), mods, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, this, this,
                                         juce::Time::getCurrentTime(), down.toFloat(), juce::Time::getCurrentTime(), 1, false);
            };
            const auto left = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);

            // A Pencil stroke rising over four beats.
            const juce::Point<int> a (beatToX (getFirstBeat()), velocityArea.getBottom() - 6), b (beatToX (getFirstBeat() + 4.0), velocityArea.getY() + 6);
            mouseDown (make (a, left, a));

            for (int i = 1; i <= 20; ++i)
                mouseDrag (make (a + (b - a) * i / 20, left, a));

            mouseUp (make (b, {}, a));
            auto events = laneEvents (1);
            r << "Pencil stroke over 4 beats: " << events.size() << " mod wheel points";

            if (! events.isEmpty())
                r << ", from " << (events.getFirst()->getControllerValue() >> 7) << " to " << (events.getLast()->getControllerValue() >> 7);

            r << juce::newLine;

            int ccs = 0;

            for (auto* m : sequence().exportToPlaybackMidiSequence (*clip, te::MidiList::TimeBase::beats, false))
                if (m->message.isControllerOfType (1))
                    ++ccs;

            r << "In the clip's playback MIDI: " << ccs << " CC1 messages" << juce::newLine;

            // Grab: a click adds a point, Alt+click removes it.
            tool = Tool::grab;
            const juce::Point<int> c (beatToX (getFirstBeat() + 6.0), velocityArea.getCentreY());
            mouseDown (make (c, left, c));
            mouseUp (make (c, {}, c));
            r << "Grab click: " << laneEvents (1).size() << " points" << juce::newLine;
            mouseDown (make (c, left.withFlags (juce::ModifierKeys::altModifier), c));
            mouseUp (make (c, {}, c));
            r << "Alt+click: " << laneEvents (1).size() << " points" << juce::newLine;

            for (int i = 0; i < 3; ++i)
                undoManager().undo();

            r << "Undo x3: " << laneEvents (1).size() << " points" << juce::newLine;
            undoManager().redo();
            r << "Redo: " << laneEvents (1).size() << " points" << juce::newLine;

            if (png != juce::File())
            {
                png.deleteFile();
                juce::FileOutputStream stream (png);
                juce::PNGImageFormat().writeImageToStream (createComponentSnapshot (getLocalBounds()), stream);
            }

            prefs().laneType = -1;
            return r;
        }

    private:
        //==============================================================================
        // The controller lanes (Logic's / PT's MIDI CC lanes): the bottom lane
        // shows velocity or one controller -- click its name to switch. The
        // Pencil draws a curve; Grab adds a point (or drags one up and down);
        // Alt+click removes a point. Values are stored 14-bit (CC x 128;
        // pitch bend 0-16383, 8192 = centre), as Tracktion keeps them.
        // (And MPE: each note's own pitch bend, pressure and slide -- -100, -101, -102.)
        static constexpr int laneTypes[] = { -1, -2, -3, 1, 2, 7, 10, 11, 64, te::MidiControllerEvent::pitchWheelType, -100, -101, -102 };

        static bool isExpressionLane (int type)                 { return type <= -100; }
        static NoteExpression::Kind kindOf (int type)           { return (NoteExpression::Kind) (-100 - type); }

        static juce::String laneName (int type)
        {
            if (isExpressionLane (type))
                return NoteExpression::nameOf (kindOf (type));

            switch (type)
            {
                case -1:  return "Velocity";
                case -2:  return "Note Chance";
                case -3:  return "Articulation";
                case 1:   return "Mod Wheel";
                case 2:   return "Breath";
                case 7:   return "Volume";
                case 10:  return "Pan";
                case 11:  return "Expression";
                case 64:  return "Sustain";
                case te::MidiControllerEvent::pitchWheelType:  return "Pitch Bend";
                default:  return "CC " + juce::String (type);
            }
        }

        bool showingVelocity() const    { return prefs().laneType == -1; }
        bool laneIsPitchBend() const    { return prefs().laneType == te::MidiControllerEvent::pitchWheelType; }

        int controllerToY (int v) const
        {
            return velocityArea.getBottom() - 4 - juce::roundToInt ((velocityArea.getHeight() - 10) * v / 16383.0f);
        }

        int yToController (int y) const
        {
            auto v = juce::jlimit (0, 16383, juce::roundToInt ((velocityArea.getBottom() - 4 - y) * 16383.0f / (velocityArea.getHeight() - 10)));
            return laneIsPitchBend() ? v : juce::jmin (127, (v + 64) >> 7) << 7;   // CCs are 7-bit
        }

        //==============================================================================
        // The MPE lanes: every note's own curve over its span. An edit goes to the
        // selected notes under the mouse if there are any, else every note there.
        // The lane's span: pressure and slide 0..1; bend +-2, 12, 24 or 48
        // semitones -- the least that shows every note's bend (and the menu's choice).
        float laneRange() const
        {
            float widest = prefs().bendRange;

            for (auto* n : const_cast<EditorView*> (this)->notes())
                for (auto& p : NoteExpression::pointsOf (*n, NoteExpression::bend))
                    widest = juce::jmax (widest, std::abs (p.value));

            for (auto r : { 2.0f, 12.0f, 24.0f })
                if (widest <= r + 1.0e-4f)
                    return r;

            return 48.0f;
        }

        int expressionToY (NoteExpression::Kind k, float v) const
        {
            const auto lo = k == NoteExpression::bend ? -laneRange() : 0.0f, hi = k == NoteExpression::bend ? laneRange() : 1.0f;
            const auto t = (v - lo) / (hi - lo);
            return velocityArea.getBottom() - 4 - juce::roundToInt ((velocityArea.getHeight() - 10) * juce::jlimit (0.0f, 1.0f, t));
        }

        float yToExpression (NoteExpression::Kind k, int y) const
        {
            const auto lo = k == NoteExpression::bend ? -laneRange() : 0.0f, hi = k == NoteExpression::bend ? laneRange() : 1.0f;
            const auto t = juce::jlimit (0.0f, 1.0f, (float) (velocityArea.getBottom() - 4 - y) / (float) juce::jmax (1, velocityArea.getHeight() - 10));
            return lo + t * (hi - lo);
        }

        juce::Array<te::MidiNote*> expressionNotesAt (double fromBeat, double toBeat)
        {
            juce::Array<te::MidiNote*> all, picked;

            for (auto* n : notes())
            {
                const auto start = n->getStartBeat().inBeats(), end = start + n->getLengthBeats().inBeats();

                if (end >= fromBeat && start <= toBeat)
                {
                    all.add (n);

                    if (selection.contains (n))
                        picked.add (n);
                }
            }

            return picked.isEmpty() ? all : picked;
        }

        int notesWithExpression (NoteExpression::Kind k)
        {
            int count = 0;

            for (auto* n : notes())
                if (NoteExpression::hasAny (*n, k))
                    ++count;

            return count;
        }

        void expressionMouseDown (const juce::MouseEvent& e)
        {
            const auto k = kindOf (prefs().laneType);
            undoManager().beginNewTransaction ("Draw " + NoteExpression::nameOf (k));
            draggedExpression = {};

            if (auto* c = getClip(); c != nullptr && ! c->getMPEMode())
                c->setMPEMode (true);   // (drawn into: it plays them)

            if (tool == Tool::pencil)
            {
                lastLaneX = e.x;
                lastLaneY = e.y;
                gesture = Gesture::controllerDraw;
                expressionDraw (e);
                return;
            }

            // A point near the mouse: Alt+click removes it, else it's dragged.
            int bestDistance = 6;
            te::MidiNote* bestNote = nullptr;

            for (auto* n : notes())
                for (auto& point : NoteExpression::pointsOf (*n, k))
                    if (auto d = std::abs (beatToX (n->getStartBeat().inBeats() + point.beat) - e.x); d < bestDistance)
                    {
                        bestDistance = d;
                        draggedExpression = point.state;
                        bestNote = n;
                    }

            if (draggedExpression.isValid() && e.mods.isAltDown())
            {
                NoteExpression::removePoint (*bestNote, draggedExpression, &undoManager());
                draggedExpression = {};
                repaint();
                return;
            }

            if (! draggedExpression.isValid())
            {
                const auto beat = xToBeat (e.x);

                if (auto targets = expressionNotesAt (beat, beat); ! targets.isEmpty())
                    draggedExpression = NoteExpression::addPoint (*targets.getFirst(), k, beat - targets.getFirst()->getStartBeat().inBeats(),
                                                                  yToExpression (k, e.y), &undoManager());
            }

            gesture = Gesture::controllerPoint;
            repaint();
        }

        // The Pencil along the notes under the stroke: a point every 1/32 note.
        void expressionDraw (const juce::MouseEvent& e)
        {
            const auto k = kindOf (prefs().laneType);
            const auto b1 = xToBeat (juce::jmin (lastLaneX, e.x)), b2 = xToBeat (juce::jmax (lastLaneX, e.x));

            for (auto* n : expressionNotesAt (b1, b2))
            {
                const auto start = n->getStartBeat().inBeats();
                NoteExpression::draw (*n, k, b1 - start, b2 - start, [&] (double rel)
                {
                    const auto x = beatToX (start + rel);
                    const auto t = e.x == lastLaneX ? 1.0f : juce::jlimit (0.0f, 1.0f, (float) (x - lastLaneX) / (float) (e.x - lastLaneX));
                    return yToExpression (k, juce::roundToInt ((float) lastLaneY + t * (float) (e.y - lastLaneY)));
                }, &undoManager());
            }

            lastLaneX = e.x;
            lastLaneY = e.y;
            repaint();
        }

        void paintExpressionLane (juce::Graphics& g, NoteExpression::Kind k)
        {
            const auto resting = (float) expressionToY (k, NoteExpression::restingOf (k));
            g.setColour (PT::gridLine);
            g.drawHorizontalLine ((int) resting, (float) velocityArea.getX(), (float) velocityArea.getRight());

            if (notesWithExpression (k) == 0)
            {
                g.setColour (PT::textDimmed);
                g.drawText ("Each note's own " + juce::String (k == NoteExpression::bend ? "bend" : k == NoteExpression::pressure ? "pressure" : "slide")
                              + " (MPE): draw it with the Pencil -- into the selected notes, if any are selected. Grab adds a point, Alt+click removes one.",
                            velocityArea.reduced (8, 0), juce::Justification::centredLeft);
            }

            for (auto* n : notes())
            {
                const auto start = n->getStartBeat().inBeats();
                const auto x1 = (float) beatToX (start), x2 = (float) beatToX (start + n->getLengthBeats().inBeats());

                if (x2 < (float) velocityArea.getX() || x1 > (float) velocityArea.getRight())
                    continue;

                const auto colour = selection.contains (n) ? PT::toolSelected : PT::automationLine;

                // The note's span, along the resting line.
                g.setColour (colour.withAlpha (0.25f));
                g.fillRect (juce::Rectangle<float> (x1, resting - 1.5f, juce::jmax (2.0f, x2 - x1), 3.0f));

                const auto points = NoteExpression::pointsOf (*n, k);

                if (points.empty())
                    continue;

                // A step line, each value holding until the next (as it plays).
                juce::Path line;
                line.startNewSubPath (x1, (float) expressionToY (k, points.front().value));

                for (size_t i = 0; i < points.size(); ++i)
                {
                    const auto x = (float) beatToX (start + points[i].beat);
                    const auto y = (float) expressionToY (k, points[i].value);
                    line.lineTo (x, y);
                    line.lineTo (i + 1 < points.size() ? (float) beatToX (start + points[i + 1].beat) : x2, y);
                }

                g.setColour (colour);
                g.strokePath (line, juce::PathStrokeType (1.6f));

                if (points.size() <= 64)   // (points of a recorded curve would only clutter)
                    for (auto& p : points)
                        g.fillEllipse ((float) beatToX (start + p.beat) - 2.5f, (float) expressionToY (k, p.value) - 2.5f, 5.0f, 5.0f);
            }
        }

        juce::Array<te::MidiControllerEvent*> laneEvents (int type)
        {
            juce::Array<te::MidiControllerEvent*> result;

            if (isExpressionLane (type))
                return result;

            for (auto* ev : sequence().getControllerEvents())
                if (ev->getType() == type)
                    result.add (ev);

            std::sort (result.begin(), result.end(), [] (auto* a, auto* b) { return a->getBeatPosition() < b->getBeatPosition(); });
            return result;
        }

        void showLaneMenu()
        {
            juce::PopupMenu menu;
            menu.addSectionHeader ("Bottom lane");

            for (int i = 0; i < (int) std::size (laneTypes); ++i)
            {
                if (laneTypes[i] == -100)
                    menu.addSeparator();

                const auto count = laneTypes[i] == -1 ? 0
                                 : laneTypes[i] == -2 ? notesWith ([] (const te::MidiNote& n) { return NoteExtras::getChance (n) < 1.0f; })
                                 : laneTypes[i] == -3 ? notesWith ([] (const te::MidiNote& n) { return NoteExtras::getArticulation (n) >= 0; })
                                 : isExpressionLane (laneTypes[i]) ? notesWithExpression (kindOf (laneTypes[i]))
                                                                   : laneEvents (laneTypes[i]).size();
                menu.addItem (i + 1, laneName (laneTypes[i]) + (count > 0 ? "  (" + juce::String (count) + (isExpressionLane (laneTypes[i]) ? " notes)" : ")") : juce::String()),
                              true, prefs().laneType == laneTypes[i]);
            }

            menu.addSeparator();
            const auto current = prefs().laneType;
            const bool hasSome = current == -2 ? notesWith ([] (const te::MidiNote& n) { return NoteExtras::getChance (n) < 1.0f; }) > 0
                               : current == -3 ? notesWith ([] (const te::MidiNote& n) { return NoteExtras::getArticulation (n) >= 0; }) > 0
                               : isExpressionLane (current) ? notesWithExpression (kindOf (current)) > 0 : (current != -1 && ! laneEvents (current).isEmpty());
            menu.addItem (100, "Clear " + laneName (current) + " in This Clip", hasSome);

            if (auto* c = getClip())
                menu.addItem (101, "Play as MPE (each note on its own channel, with its own expression)", true, c->getMPEMode());

            if (current == -3)
                if (auto* t = clip->getTrack())
                    menu.addItem ("Articulation Set for " + t->getName() + "...", [tp = te::Track::Ptr (t)] { NoteExtras::showArticulationEditor (*tp); });

            if (current == -100)
            {
                juce::PopupMenu ranges;

                for (auto [id, r] : { std::pair { 110, 2.0f }, { 111, 12.0f }, { 112, 24.0f }, { 113, 48.0f } })
                    ranges.addItem (id, "+/- " + juce::String ((int) r) + " semitones", true, juce::approximatelyEqual (prefs().bendRange, r));

                menu.addSubMenu ("Bend Range (at least)", ranges);
            }

            juce::Component::SafePointer<EditorView> safe (this);
            menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (velocityLabelArea)),
                                [safe, current] (int result)
            {
                if (safe == nullptr || result == 0)
                    return;

                if (result == 100)
                {
                    safe->undoManager().beginNewTransaction ("Clear " + laneName (current));

                    if (current == -2 || current == -3)
                    {
                        for (auto* n : safe->notes())
                            if (current == -2)
                                NoteExtras::setChance (*n, 1.0f, &safe->undoManager());
                            else
                                NoteExtras::setArticulation (*n, -1, &safe->undoManager());
                    }
                    else if (isExpressionLane (current))
                    {
                        for (auto* n : safe->notes())
                            for (auto& point : NoteExpression::pointsOf (*n, kindOf (current)))
                                NoteExpression::removePoint (*n, point.state, &safe->undoManager());
                    }
                    else
                    {
                        for (auto* ev : safe->laneEvents (current))
                            safe->sequence().removeControllerEvent (*ev, &safe->undoManager());
                    }
                }
                else if (result >= 110 && result <= 113)
                {
                    prefs().bendRange = std::array<float, 4> { 2.0f, 12.0f, 24.0f, 48.0f }[(size_t) (result - 110)];
                }
                else if (result == 101)
                {
                    if (auto* c = safe->getClip())
                        c->setMPEMode (! c->getMPEMode());
                }
                else
                {
                    prefs().laneType = laneTypes[result - 1];
                }

                safe->repaint();
            });
        }

        double snapBeat (double beat)
        {
            auto g = gridBeats();
            auto snapped = g > 0.0 ? std::round ((beat + getBeatOffset()) / g) * g - getBeatOffset() : beat;
            return juce::jmax (0.0, snapped);
        }

        te::MidiControllerEvent* controllerPointAt (int x)
        {
            te::MidiControllerEvent* best = nullptr;
            int bestDistance = 6;

            for (auto* ev : laneEvents (prefs().laneType))
            {
                auto d = std::abs (beatToX (ev->getBeatPosition().inBeats()) - x);

                if (d < bestDistance)
                {
                    best = ev;
                    bestDistance = d;
                }
            }

            return best;
        }

        void controllerMouseDown (const juce::MouseEvent& e)
        {
            if (isExpressionLane (prefs().laneType))
                return expressionMouseDown (e);

            const auto type = prefs().laneType;
            undoManager().beginNewTransaction ("Draw " + laneName (type));
            draggedController = nullptr;

            if (tool == Tool::pencil)
            {
                lastLaneX = e.x;
                lastLaneY = e.y;
                gesture = Gesture::controllerDraw;
                dragControllerDraw (e);
                return;
            }

            if (auto* ev = controllerPointAt (e.x))
            {
                if (e.mods.isAltDown())
                {
                    sequence().removeControllerEvent (*ev, &undoManager());
                    repaint();
                    return;
                }

                draggedController = ev;
            }
            else
            {
                draggedController = sequence().addControllerEvent (te::BeatPosition::fromBeats (snapBeat (xToBeat (e.x))),
                                                                   type, yToController (e.y), &undoManager());
            }

            gesture = Gesture::controllerPoint;
            dragControllerPoint (e);
        }

        void dragControllerPoint (const juce::MouseEvent& e)
        {
            if (isExpressionLane (prefs().laneType))
            {
                if (draggedExpression.isValid())
                    draggedExpression.setProperty (te::IDs::v, yToExpression (kindOf (prefs().laneType), e.y), &undoManager());

                repaint();
                return;
            }

            if (draggedController != nullptr && laneEvents (prefs().laneType).contains (draggedController))
                draggedController->setControllerValue (yToController (e.y), &undoManager());

            repaint();
        }

        // The Pencil: a point every 1/32 note along the stroke, replacing what
        // was there.
        void dragControllerDraw (const juce::MouseEvent& e)
        {
            if (isExpressionLane (prefs().laneType))
                return expressionDraw (e);

            constexpr double step = 0.125;
            const auto type = prefs().laneType;
            auto x1 = juce::jmin (lastLaneX, e.x), x2 = juce::jmax (lastLaneX, e.x);
            auto b1 = juce::jmax (0.0, xToBeat (x1)), b2 = juce::jmax (0.0, xToBeat (x2));
            auto first = std::ceil (b1 / step) * step, last = std::floor (b2 / step) * step;

            if (last < first)   // inside one step: just the nearest one
                first = last = std::round (b1 / step) * step;

            for (auto* ev : laneEvents (type))
            {
                auto b = ev->getBeatPosition().inBeats();

                if (b >= first - 0.001 && b <= last + 0.001)
                    sequence().removeControllerEvent (*ev, &undoManager());
            }

            for (auto b = first; b <= last + 0.0001; b += step)
            {
                auto x = beatToX (b);
                auto t = e.x == lastLaneX ? 1.0f : juce::jlimit (0.0f, 1.0f, (float) (x - lastLaneX) / (float) (e.x - lastLaneX));
                auto y = juce::roundToInt ((float) lastLaneY + t * (float) (e.y - lastLaneY));
                sequence().addControllerEvent (te::BeatPosition::fromBeats (b), type, yToController (y), &undoManager());
            }

            lastLaneX = e.x;
            lastLaneY = e.y;
            repaint();
        }

        void paintControllerLane (juce::Graphics& g)
        {
            const auto type = prefs().laneType;
            g.setColour (PT::headerBg);
            g.fillRect (velocityLabelArea);
            g.setColour (PT::textSecondary);
            g.setFont (juce::Font (juce::FontOptions (11.0f)));
            g.drawFittedText (laneName (type) + juce::String (juce::CharPointer_UTF8 (" \xe2\x96\xbe")), velocityLabelArea.reduced (4), juce::Justification::topLeft, 3, 1.0f);

            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (velocityArea);
            g.setColour (PT::recessedBg);
            g.fillRect (velocityArea);
            paintBeatLines (g, velocityArea);

            if (isExpressionLane (type))
                return paintExpressionLane (g, kindOf (type));

            g.setColour (PT::gridLine);
            g.drawHorizontalLine (controllerToY (laneIsPitchBend() ? 8192 : 64 << 7), (float) velocityArea.getX(), (float) velocityArea.getRight());

            auto events = laneEvents (type);

            if (events.isEmpty())
            {
                g.setColour (PT::textDimmed);
                g.drawText ("Draw with the Pencil, or click with Grab to add a point (Alt+click removes one)",
                            velocityArea.reduced (8, 0), juce::Justification::centredLeft);
                return;
            }

            // A step line, each value holding until the next (as the MIDI does).
            const auto colour = PT::automationLine;
            juce::Path line;

            for (int i = 0; i < events.size(); ++i)
            {
                auto x = (float) beatToX (events[i]->getBeatPosition().inBeats());
                auto nextX = i + 1 < events.size() ? (float) beatToX (events[i + 1]->getBeatPosition().inBeats()) : (float) velocityArea.getRight();
                auto y = (float) controllerToY (events[i]->getControllerValue());

                if (i == 0) line.startNewSubPath (x, y);
                else        line.lineTo (x, y);

                line.lineTo (nextX, y);

                g.setColour (colour.withAlpha (0.18f));
                g.fillRect (juce::Rectangle<float> (x, y, juce::jmax (1.0f, nextX - x), (float) velocityArea.getBottom() - y));
            }

            g.setColour (colour);
            g.strokePath (line, juce::PathStrokeType (1.6f));

            for (auto* ev : events)
            {
                auto x = (float) beatToX (ev->getBeatPosition().inBeats());
                auto y = (float) controllerToY (ev->getControllerValue());
                g.fillEllipse (x - 2.5f, y - 2.5f, 5.0f, 5.0f);
            }
        }

        //==============================================================================
        // Editing commands
        void deleteSelected()
        {
            if (selection.isEmpty())
                return;

            undoManager().beginNewTransaction ("Delete Notes");

            for (auto* n : juce::Array<te::MidiNote*> (selection))
                sequence().removeNote (*n, &undoManager());

            selection.clearQuick();
            repaint();
        }

        void transposeSelected (int semitones)
        {
            if (selection.isEmpty())
                return;

            for (auto* n : selection)
                if (n->getNoteNumber() + semitones < 0 || n->getNoteNumber() + semitones > 127)
                    return;

            undoManager().beginNewTransaction ("Transpose Notes");

            for (auto* n : selection)
                n->setNoteNumber (n->getNoteNumber() + semitones, &undoManager());

            if (selection.size() == 1)
            {
                audition (selection[0]->getNoteNumber(), selection[0]->getVelocity(), true);
                lastAuditionPitch = -1; // let the next press sound again
            }

            repaint();
        }

        void nudgeSelected (int direction)
        {
            if (selection.isEmpty())
                return;

            auto delta = direction * stepBeats();

            for (auto* n : selection)
                if (n->getStartBeat().inBeats() + delta < getFirstBeat() - 1.0e-9)
                    return;

            undoManager().beginNewTransaction ("Nudge Notes");

            for (auto* n : selection)
                n->setStartAndLength (n->getStartBeat() + te::BeatDuration::fromBeats (delta), n->getLengthBeats(), &undoManager());

            extendClipToFitNotes();
            repaint();
        }

        void quantize()
        {
            auto g = gridBeats();

            if (g <= 0.0)
                return;

            undoManager().beginNewTransaction ("Quantize Notes");
            auto targets = selection.isEmpty() ? notes() : selection;

            for (auto* n : targets)
            {
                auto start = n->getStartBeat().inBeats();
                auto snapped = juce::jmax (getFirstBeat(), snap (start));

                if (std::abs (snapped - start) > 1.0e-9)
                    n->setStartAndLength (te::BeatPosition::fromBeats (snapped), n->getLengthBeats(), &undoManager());
            }

            repaint();
        }

        //==============================================================================
        // PT's Event Operations, as one menu. Each applies to the selected
        // notes, or to every note when nothing is selected, as one undo step.
        enum Operation
        {
            opQuantize100 = 1, opQuantize75, opQuantize50, opQuantizeEnds, opSwing25, opSwing50, opHumanizeTime,
            opVelocitySet, opVelocitySofter, opVelocityLouder, opVelocityCompress, opVelocityHumanize,
            opLegato, opLengthSet, opStaccato, opLengthHalve, opLengthDouble,
            opOctaveUp, opOctaveDown,
            opSelectAll, opSelectInvert, opSelectPitch,
            opVelocityRamp, opSelectTop, opSelectBottom, opQuantizeGroove, opQuantizeGroove50,
            opScaleBase = 100   // + root * 2 + (minor ? 1 : 0): Fit to Scale
        };

        juce::Array<te::MidiNote*> getTargets()   { return selection.isEmpty() ? notes() : selection; }

        void showOperationsMenu (bool atMouse = false)
        {
            auto what = selection.isEmpty() ? juce::String ("all notes") : juce::String (selection.size()) + " selected";
            auto hasGrid = gridBeats() > 0.0;

            juce::PopupMenu quant;
            quant.addItem (opQuantize100, "Note starts to grid", hasGrid);
            quant.addItem (opQuantize75, "Note starts, 75% strength", hasGrid);
            quant.addItem (opQuantize50, "Note starts, 50% strength", hasGrid);
            quant.addItem (opQuantizeEnds, "Note starts and ends to grid", hasGrid);
            quant.addSeparator();
            quant.addItem (opSwing25, "Swing 25% (off-beat grid steps late)", hasGrid);
            quant.addItem (opSwing50, "Swing 50% (off-beat grid steps late)", hasGrid);
            quant.addItem (opHumanizeTime, "Humanize timing (random +/- 10 ticks)");
            quant.addSeparator();
            {
                auto groove = Groove::get (clip->edit);
                const auto name = groove ? " (\"" + groove->name + "\")" : juce::String (" -- make one from an audio clip's menu");
                quant.addItem (opQuantizeGroove, "To groove" + name, groove.has_value());
                quant.addItem (opQuantizeGroove50, "To groove, 50% strength", groove.has_value());
            }

            juce::PopupMenu vel;
            vel.addItem (opVelocitySet, "Set to " + juce::String (prefs().newVelocity) + " (the Vel box)");
            vel.addItem (opVelocitySofter, "Softer (x 0.8)");
            vel.addItem (opVelocityLouder, "Louder (x 1.2)");
            vel.addItem (opVelocityCompress, "Compress (halfway to the average)");
            vel.addItem (opVelocityHumanize, "Humanize (random +/- 8)");
            vel.addItem (opVelocityRamp, "Ramp (from the first note's velocity to the last's)");

            juce::PopupMenu dur;
            dur.addItem (opLegato, "Legato (each note up to the next)");
            dur.addItem (opLengthSet, "Set to the Note length");
            dur.addItem (opStaccato, "Staccato (half length)");
            dur.addItem (opLengthHalve, "Halve");
            dur.addItem (opLengthDouble, "Double");

            juce::PopupMenu trans;
            trans.addItem (opOctaveUp, "Octave up");
            trans.addItem (opOctaveDown, "Octave down");

            // Logic's Scale Quantize: notes outside the key go to the nearest note in it.
            juce::PopupMenu scales;
            const char* roots[] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };

            for (int root = 0; root < 12; ++root)
            {
                scales.addItem (opScaleBase + root * 2, juce::String (roots[root]) + " major");
                scales.addItem (opScaleBase + root * 2 + 1, juce::String (roots[root]) + " minor");
            }

            trans.addSubMenu ("Fit to Scale", scales);

            if (const auto key = currentKey(); key.isSet())
                trans.addItem ("Fit to the Song Key (" + key.getName() + ")", [this, key] { fitToKey (key); });

            juce::PopupMenu sel;
            sel.addItem (opSelectAll, "Select all");
            sel.addItem (opSelectInvert, "Invert selection");
            sel.addItem (opSelectPitch, "Select every note of the selected pitches", ! selection.isEmpty());
            sel.addItem (opSelectTop, "Select top notes (the highest of each chord)");
            sel.addItem (opSelectBottom, "Select bottom notes (the lowest of each chord)");

            juce::PopupMenu menu;
            menu.addSectionHeader ("Event Operations (" + what + ")");
            menu.addSubMenu ("Quantize", quant);
            menu.addSubMenu ("Velocity", vel);
            menu.addSubMenu ("Duration", dur);
            menu.addSubMenu ("Transpose", trans);
            menu.addSeparator();
            menu.addSubMenu ("Select", sel);
            menu.addSeparator();
            menu.addItem ("Snap New Notes to Key (" + currentKey().getName() + ")", currentKey().isSet(), prefs().snapToKey,
                          [] { prefs().snapToKey = ! prefs().snapToKey; });
            menu.addItem ("Transform (find notes by rule, change them)...", [this]
            {
                juce::Component::SafePointer<EditorView> safe (this);
                MidiTransform::showDialog (*clip, selection, [safe] (juce::Array<te::MidiNote*> found)
                {
                    if (safe != nullptr)
                    {
                        safe->selection = found;
                        safe->repaint();
                    }
                });
            });

            juce::Component::SafePointer<EditorView> sp (this);
            menu.showMenuAsync (atMouse ? juce::PopupMenu::Options() : juce::PopupMenu::Options().withTargetComponent (opsButton), [sp] (int result)
            {
                if (sp != nullptr && result >= opScaleBase)
                    sp->fitToScale ((result - opScaleBase) / 2, (result - opScaleBase) % 2 == 1);
                else if (sp != nullptr && result != 0)
                    sp->applyOperation ((Operation) result);
            });
        }

        void applyOperation (Operation op)
        {
            auto& all = notes();

            if (op == opSelectAll)
            {
                selection = all;
                repaint();
                return;
            }

            if (op == opSelectInvert)
            {
                juce::Array<te::MidiNote*> inverted;

                for (auto* n : all)
                    if (! selection.contains (n))
                        inverted.add (n);

                selection = inverted;
                repaint();
                return;
            }

            if (op == opSelectTop || op == opSelectBottom)
            {
                // Notes starting within 1/32 of a beat of each other are a chord.
                auto sorted = selection.isEmpty() ? all : selection;
                std::sort (sorted.begin(), sorted.end(), [] (auto* a, auto* b) { return a->getStartBeat() < b->getStartBeat(); });
                juce::Array<te::MidiNote*> picked;

                for (int i = 0; i < sorted.size();)
                {
                    auto* best = sorted[i];
                    int j = i + 1;

                    for (; j < sorted.size() && sorted[j]->getStartBeat().inBeats() - sorted[i]->getStartBeat().inBeats() < 1.0 / 32.0; ++j)
                        if (op == opSelectTop ? sorted[j]->getNoteNumber() > best->getNoteNumber() : sorted[j]->getNoteNumber() < best->getNoteNumber())
                            best = sorted[j];

                    picked.add (best);
                    i = j;
                }

                selection = picked;
                repaint();
                return;
            }

            if (op == opSelectPitch)
            {
                juce::Array<int> pitches;

                for (auto* n : selection)
                    pitches.addIfNotAlreadyThere (n->getNoteNumber());

                for (auto* n : all)
                    if (pitches.contains (n->getNoteNumber()))
                        selection.addIfNotAlreadyThere (n);

                repaint();
                return;
            }

            auto targets = getTargets();

            if (targets.isEmpty())
                return;

            auto* um = &undoManager();
            um->beginNewTransaction ("MIDI Function");
            auto g = gridBeats();
            auto offset = getBeatOffset();
            juce::Random random;

            auto setStart = [&] (te::MidiNote& n, double start)
            {
                n.setStartAndLength (te::BeatPosition::fromBeats (juce::jmax (getFirstBeat(), start)), n.getLengthBeats(), um);
            };

            auto setLength = [&] (te::MidiNote& n, double length)
            {
                n.setStartAndLength (n.getStartBeat(), te::BeatDuration::fromBeats (juce::jmax (1.0 / 64.0, length)), um);
            };

            switch (op)
            {
                case opQuantize100: case opQuantize75: case opQuantize50:
                {
                    auto strength = op == opQuantize100 ? 1.0 : op == opQuantize75 ? 0.75 : 0.5;

                    for (auto* n : targets)
                    {
                        auto s = n->getStartBeat().inBeats();
                        setStart (*n, s + (snap (s) - s) * strength);
                    }
                    break;
                }

                case opQuantizeEnds:
                    for (auto* n : targets)
                    {
                        auto s = juce::jmax (getFirstBeat(), snap (n->getStartBeat().inBeats()));
                        auto e = juce::jmax (s + g, snap (n->getEndBeat().inBeats()));
                        n->setStartAndLength (te::BeatPosition::fromBeats (s), te::BeatDuration::fromBeats (e - s), um);
                    }
                    break;

                case opSwing25: case opSwing50:
                {
                    // Snap to the grid, then push every odd grid step late.
                    auto amount = (op == opSwing25 ? 0.25 : 0.5) * g;

                    for (auto* n : targets)
                    {
                        auto s = snap (n->getStartBeat().inBeats());
                        auto step = (juce::int64) std::llround ((s + offset) / g);
                        setStart (*n, s + ((step % 2) != 0 ? amount : 0.0));
                    }
                    break;
                }

                case opQuantizeGroove: case opQuantizeGroove50:
                    if (auto groove = Groove::get (clip->edit))
                        for (auto* n : targets)
                            setStart (*n, Groove::apply (*groove, n->getStartBeat().inBeats() + offset, op == opQuantizeGroove ? 1.0 : 0.5) - offset);
                    break;

                case opHumanizeTime:
                    for (auto* n : targets)
                        setStart (*n, n->getStartBeat().inBeats() + (random.nextInt (21) - 10) / (double) ticksPerBeat);
                    break;

                case opVelocitySet:
                    for (auto* n : targets)
                        n->setVelocity (prefs().newVelocity, um);
                    break;

                case opVelocitySofter: case opVelocityLouder:
                    for (auto* n : targets)
                        n->setVelocity (juce::jlimit (1, 127, juce::roundToInt (n->getVelocity() * (op == opVelocitySofter ? 0.8 : 1.2))), um);
                    break;

                case opVelocityCompress:
                {
                    double average = 0.0;

                    for (auto* n : targets)
                        average += n->getVelocity();

                    average /= targets.size();

                    for (auto* n : targets)
                        n->setVelocity (juce::jlimit (1, 127, juce::roundToInt ((n->getVelocity() + average) * 0.5)), um);
                    break;
                }

                case opVelocityHumanize:
                    for (auto* n : targets)
                        n->setVelocity (juce::jlimit (1, 127, n->getVelocity() + random.nextInt (17) - 8), um);
                    break;

                case opVelocityRamp:
                {
                    auto sorted = targets;
                    std::sort (sorted.begin(), sorted.end(), [] (auto* a, auto* b) { return a->getStartBeat() < b->getStartBeat(); });
                    const auto t0 = sorted.getFirst()->getStartBeat().inBeats(), t1 = sorted.getLast()->getStartBeat().inBeats();
                    const int v0 = sorted.getFirst()->getVelocity(), v1 = sorted.getLast()->getVelocity();

                    for (auto* n : sorted)
                    {
                        const auto f = t1 > t0 ? (n->getStartBeat().inBeats() - t0) / (t1 - t0) : 0.0;
                        n->setVelocity (juce::jlimit (1, 127, juce::roundToInt (v0 + (v1 - v0) * f)), um);
                    }
                    break;
                }

                case opLegato:
                {
                    // Each note runs up to the start of the next later note.
                    auto sorted = targets;
                    std::sort (sorted.begin(), sorted.end(), [] (te::MidiNote* a, te::MidiNote* b)
                               { return a->getStartBeat() < b->getStartBeat(); });

                    for (int i = 0; i < sorted.size(); ++i)
                    {
                        auto s = sorted[i]->getStartBeat().inBeats();

                        for (int j = i + 1; j < sorted.size(); ++j)
                        {
                            auto next = sorted[j]->getStartBeat().inBeats();

                            if (next > s + 1.0e-6)
                            {
                                setLength (*sorted[i], next - s);
                                break;
                            }
                        }
                    }
                    break;
                }

                case opLengthSet:
                    for (auto* n : targets)
                        setLength (*n, newNoteLength());
                    break;

                case opStaccato: case opLengthHalve:
                    for (auto* n : targets)
                        setLength (*n, n->getLengthBeats().inBeats() * 0.5);
                    break;

                case opLengthDouble:
                    for (auto* n : targets)
                        setLength (*n, n->getLengthBeats().inBeats() * 2.0);
                    break;

                case opOctaveUp: case opOctaveDown:
                {
                    auto delta = op == opOctaveUp ? 12 : -12;

                    for (auto* n : targets)
                        if (n->getNoteNumber() + delta < 0 || n->getNoteNumber() + delta > 127)
                            return;

                    for (auto* n : targets)
                        n->setNoteNumber (n->getNoteNumber() + delta, um);
                    break;
                }

                case opSelectAll: case opSelectInvert: case opSelectPitch: case opSelectTop: case opSelectBottom: case opScaleBase:
                    break;
            }

            extendClipToFitNotes();
            repaint();
        }

        // Every target note into the key: notes outside it move to the
        // nearest note in it (down when both are as near).
        void fitToScale (int root, bool minor)   { fitToKey ({ root, minor ? 1 : 0 }); }

        void fitToKey (SongKey::Key key)
        {
            auto inKey = [&key] (int pitch) { return key.contains (pitch); };

            auto targets = getTargets();

            if (targets.isEmpty())
                return;

            undoManager().beginNewTransaction ("Fit to Scale");

            for (auto* n : targets)
            {
                const int p = n->getNoteNumber();

                if (inKey (p))
                    continue;

                const int to = inKey (p - 1) || p + 1 > 127 ? p - 1 : p + 1;
                n->setNoteNumber (juce::jlimit (0, 127, to), &undoManager());
            }

            repaint();
        }

        void copySelected()
        {
            if (selection.isEmpty())
                return;

            auto first = std::numeric_limits<double>::max();

            for (auto* n : selection)
                first = juce::jmin (first, n->getStartBeat().inBeats());

            auto& board = noteClipboard();
            board.clear();

            for (auto* n : selection)
                board.push_back ({ n->getNoteNumber(), n->getStartBeat().inBeats() - first,
                                   n->getLengthBeats().inBeats(), n->getVelocity() });
        }

        // Pastes at the playhead if it's inside the clip, otherwise at the clip's start.
        void paste()
        {
            auto& board = noteClipboard();

            if (board.empty())
                return;

            auto at = clip->getContentBeatAtTime (clip->edit.getTransport().getPosition()).inBeats();

            if (at < getFirstBeat() || at >= getLastBeat())
                at = getFirstBeat();

            insertNotes (board, snap (at));
        }

        // Ctrl+D: a copy of the selection straight after it.
        void duplicateSelected()
        {
            if (selection.isEmpty())
                return;

            auto first = std::numeric_limits<double>::max(), last = 0.0;

            for (auto* n : selection)
            {
                first = juce::jmin (first, n->getStartBeat().inBeats());
                last = juce::jmax (last, n->getEndBeat().inBeats());
            }

            // Round the span up to whole grid steps so patterns stay in time.
            auto step = stepBeats();
            auto span = std::ceil ((last - first) / step - 1.0e-6) * step;

            copySelected();
            insertNotes (noteClipboard(), first + span);
        }

        void insertNotes (const std::vector<NoteData>& data, double at)
        {
            undoManager().beginNewTransaction ("Paste Notes");
            selection.clearQuick();

            for (auto& d : data)
                if (auto* n = sequence().addNote (d.pitch, te::BeatPosition::fromBeats (at + d.start), te::BeatDuration::fromBeats (d.length),
                                                  d.velocity, 0, &undoManager()))
                    selection.add (n);

            extendClipToFitNotes();
            repaint();
        }

        // Notes drawn or moved past the clip's end lengthen the clip (to the
        // next bar), as in PT, so they're actually heard.
        void extendClipToFitNotes()
        {
            auto end = getLastBeat();

            for (auto* n : notes())
                end = juce::jmax (end, n->getEndBeat().inBeats());

            if (end > getLastBeat() + 1.0e-6)
            {
                auto bar = (double) getBeatsPerBar();
                auto offset = getBeatOffset();
                auto barEnd = std::ceil ((end + offset) / bar - 1.0e-6) * bar - offset;
                clip->setEnd (clip->getTimeOfContentBeat (te::BeatPosition::fromBeats (barEnd)), true);
                updateScrollBars();
            }
        }

        void locateTo (double beat)
        {
            auto& transport = clip->edit.getTransport();
            transport.setPosition (clip->getTimeOfContentBeat (te::BeatPosition::fromBeats (juce::jmax (getFirstBeat(), beat))));
            repaint();
        }

        void togglePlay()
        {
            auto& transport = clip->edit.getTransport();

            if (transport.isPlaying()) transport.stop (false, false);
            else                       transport.play (false);
        }

        //==============================================================================
        // Painting
        // Logic's velocity colours: soft notes blue, through green and
        // yellow, to red for the hardest -- the dynamics readable at a glance.
        static juce::Colour velocityColour (int velocity)
        {
            static const juce::Colour stops[] = { juce::Colour (0xff3f6fe0), juce::Colour (0xff35b8d8), juce::Colour (0xff3fcf6a),
                                                  juce::Colour (0xffe8d23c), juce::Colour (0xfff08a30), juce::Colour (0xffe8433a) };
            const float pos = juce::jlimit (0.0f, 1.0f, (float) velocity / 127.0f) * (float) (std::size (stops) - 1);
            const int i = juce::jmin ((int) pos, (int) std::size (stops) - 2);
            return stops[i].interpolatedWith (stops[i + 1], pos - (float) i);
        }

        void paintGrid (juce::Graphics& g)
        {
            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (gridArea);
            g.setColour (PT::timelineBg);
            g.fillRect (gridArea);

            // Outside the clip: darker.
            auto clipX1 = beatToX (getFirstBeat()), clipX2 = beatToX (getLastBeat());
            g.setColour (juce::Colours::black.withAlpha (0.35f));
            g.fillRect (gridArea.withRight (clipX1));
            g.fillRect (gridArea.withLeft (clipX2));

            // Rows: shaded for black keys (with a key chosen: for notes outside
            // its scale, the key's root rows lit), a line under each C.
            const auto key = currentKey();
            const int root = isDrumClip() ? -1 : key.root;   // (a drum track has no key)

            for (int note = yToNote (gridArea.getBottom()); note <= yToNote (gridArea.getY()); ++note)
            {
                auto y = noteToY (note);

                if (root >= 0 ? ! key.contains (note) : isBlackKey (note))
                {
                    g.setColour (juce::Colours::black.withAlpha (root >= 0 ? 0.34f : 0.22f));
                    g.fillRect (gridArea.getX(), y, gridArea.getWidth(), rowHeight);
                }

                if (root >= 0 && note % 12 == root)
                {
                    g.setColour (PT::toolSelected.withAlpha (0.12f));
                    g.fillRect (gridArea.getX(), y, gridArea.getWidth(), rowHeight);
                }

                if (note % 12 == 0)
                {
                    g.setColour (PT::barLine.withAlpha (0.6f));
                    g.drawHorizontalLine (y + rowHeight - 1, (float) gridArea.getX(), (float) gridArea.getRight());
                }
            }

            paintBeatLines (g, gridArea);

            // Notes, coloured by velocity.
            for (auto* n : notes())
            {
                auto r = noteBounds (*n);

                if (! r.intersects (gridArea.toFloat()))
                    continue;

                auto selected = selection.contains (n);
                auto base = velocityColour (n->getVelocity());
                g.setColour (selected ? base.brighter (0.45f) : base);
                g.fillRoundedRectangle (r, 1.5f);
                g.setColour (juce::Colours::white.withAlpha (selected ? 0.0f : 0.18f));   // a lit top edge
                g.fillRect (r.reduced (1.5f, 0.0f).withHeight (1.0f).translated (0.0f, 1.0f));
                g.setColour (selected ? juce::Colours::white : juce::Colours::black.withAlpha (0.6f));
                g.drawRoundedRectangle (r, 1.5f, selected ? 1.8f : 1.0f);

                if (r.getWidth() > 26.0f && rowHeight >= 9)
                {
                    g.setColour (juce::Colours::black.withAlpha (0.8f));
                    g.setFont (juce::Font (juce::FontOptions ((float) juce::jmin (11, rowHeight - 1))));
                    g.drawText (rowName (n->getNoteNumber()), r.reduced (3.0f, 0.0f), juce::Justification::centredLeft, false);
                }
            }

            if (! marquee.isEmpty())
            {
                g.setColour (PT::selectionFill);
                g.fillRect (marquee);
                g.setColour (juce::Colours::white.withAlpha (0.7f));
                g.drawRect (marquee);
            }

            paintPlayhead (g, gridArea);
        }

        void paintBeatLines (juce::Graphics& g, juce::Rectangle<int> area)
        {
            auto offset = getBeatOffset();
            auto bar = getBeatsPerBar();
            auto g1 = gridBeats();
            auto firstVisible = xToBeat (area.getX()), lastVisible = xToBeat (area.getRight());

            // Grid lines (faint), when they're far enough apart to be useful.
            if (g1 > 0.0 && g1 < 1.0 && g1 * pixelsPerBeat >= 6.0)
            {
                g.setColour (PT::gridLine.withAlpha (0.45f));

                for (auto s = std::floor ((firstVisible + offset) / g1); s * g1 - offset <= lastVisible; s += 1.0)
                    g.drawVerticalLine (beatToX (s * g1 - offset), (float) area.getY(), (float) area.getBottom());
            }

            // Beats, and brighter bars.
            for (auto b = std::floor (firstVisible + offset); b - offset <= lastVisible; b += 1.0)
            {
                auto isBar = ((juce::int64) b) % bar == 0;

                if (! isBar && pixelsPerBeat < 10.0)
                    continue;

                g.setColour (isBar ? PT::barLine : PT::gridLine);
                g.drawVerticalLine (beatToX (b - offset), (float) area.getY(), (float) area.getBottom());
            }
        }

        void paintPlayhead (juce::Graphics& g, juce::Rectangle<int> area)
        {
            auto beat = clip->getContentBeatAtTime (clip->edit.getTransport().getPosition()).inBeats();
            auto x = beatToX (beat);

            if (x >= area.getX() && x <= area.getRight())
            {
                g.setColour (juce::Colours::yellow.withAlpha (0.85f));
                g.drawVerticalLine (x, (float) area.getY(), (float) area.getBottom());
            }
        }

        void paintRuler (juce::Graphics& g)
        {
            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (rulerArea);
            g.setColour (PT::rulerBg);
            g.fillRect (rulerArea);

            auto offset = getBeatOffset();
            auto bar = getBeatsPerBar();
            g.setFont (juce::Font (juce::FontOptions (11.0f)));

            for (auto b = juce::jmax (0.0, std::floor (xToBeat (rulerArea.getX()) + offset)); b - offset <= xToBeat (rulerArea.getRight()); b += 1.0)
            {
                auto x = beatToX (b - offset);
                auto beatInBar = ((juce::int64) b) % bar;

                if (beatInBar == 0)
                {
                    g.setColour (PT::textPrimary);
                    g.drawVerticalLine (x, (float) rulerArea.getY() + 4.0f, (float) rulerArea.getBottom());
                    g.drawText (juce::String ((juce::int64) b / bar + 1), x + 3, rulerArea.getY(), 40, rulerArea.getHeight(),
                                juce::Justification::centredLeft);
                }
                else if (pixelsPerBeat >= 22.0)
                {
                    g.setColour (PT::textDimmed);
                    g.drawVerticalLine (x, (float) rulerArea.getBottom() - 6.0f, (float) rulerArea.getBottom());

                    if (pixelsPerBeat >= 50.0)
                        g.drawText (juce::String ((juce::int64) b / bar + 1) + "." + juce::String (beatInBar + 1),
                                    x + 3, rulerArea.getY(), 50, rulerArea.getHeight(), juce::Justification::centredLeft);
                }
            }

            paintPlayhead (g, rulerArea);
            g.setColour (juce::Colours::black);
            g.drawHorizontalLine (rulerArea.getBottom() - 1, (float) rulerArea.getX(), (float) rulerArea.getRight());
        }

        void paintKeyboard (juce::Graphics& g)
        {
            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (keyboardArea);
            const bool drums = isDrumClip();

            for (int note = yToNote (keyboardArea.getBottom()); note <= yToNote (keyboardArea.getY()); ++note)
            {
                auto key = juce::Rectangle<int> (keyboardArea.getX(), noteToY (note), keyboardWidth, rowHeight);
                auto playing = note == lastAuditionPitch;
                g.setColour (playing ? PT::toolSelected : isBlackKey (note) ? juce::Colour (0xff202020) : juce::Colour (0xffe8e8e8));
                g.fillRect (key);
                g.setColour (juce::Colours::black.withAlpha (0.4f));
                g.drawHorizontalLine (key.getBottom() - 1, (float) key.getX(), (float) key.getRight());

                if (! drums && currentKey().isSet() && ! currentKey().contains (note))
                {
                    g.setColour (juce::Colour (0xff6a6d72).withAlpha (0.55f));
                    g.fillRect (key.withTrimmedBottom (1));
                }

                if (drums && rowHeight >= 8)   // a drum track: each row is a drum
                {
                    g.setColour (isBlackKey (note) ? juce::Colours::white : juce::Colours::black);
                    g.setFont (juce::Font (juce::FontOptions ((float) juce::jmin (10, rowHeight))));
                    g.drawFittedText (gmDrumName (note), key.reduced (3, 0), juce::Justification::centredLeft, 1, 0.7f);
                }
                else if (note % 12 == 0 && rowHeight >= 8)
                {
                    g.setColour (juce::Colours::black);
                    g.setFont (juce::Font (juce::FontOptions ((float) juce::jmin (11, rowHeight))));
                    g.drawText (noteName (note), key.reduced (3, 0), juce::Justification::centredRight);
                }
            }

            g.setColour (juce::Colours::black);
            g.drawVerticalLine (keyboardArea.getRight() - 1, (float) keyboardArea.getY(), (float) keyboardArea.getBottom());

        }

        int notesWith (std::function<bool (const te::MidiNote&)> test)
        {
            int count = 0;

            for (auto* n : notes())
                count += test (*n) ? 1 : 0;

            return count;
        }

        // The Articulation lane: each note's articulation (from the track's set) under it.
        void paintArticulationLane (juce::Graphics& g)
        {
            g.setColour (PT::headerBg);
            g.fillRect (velocityLabelArea);
            g.setColour (PT::textSecondary);
            g.setFont (juce::Font (juce::FontOptions (11.0f)));
            g.drawFittedText (laneName (-3) + juce::String (juce::CharPointer_UTF8 (" \xe2\x96\xbe")), velocityLabelArea.reduced (4), juce::Justification::topLeft, 3, 1.0f);

            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (velocityArea);
            g.setColour (PT::recessedBg);
            g.fillRect (velocityArea);
            paintBeatLines (g, velocityArea);

            const auto set = clip->getTrack() != nullptr ? NoteExtras::getArticulations (*clip->getTrack()) : juce::Array<NoteExtras::Articulation>();

            if (set.isEmpty())
            {
                g.setColour (PT::textSecondary);
                g.drawText ("No articulation set on this track -- click the lane's name > Articulation Set...", velocityArea.reduced (8), juce::Justification::centredLeft);
                return;
            }

            g.setFont (juce::Font (juce::FontOptions (10.5f)));

            for (auto* n : notes())
            {
                const int a = NoteExtras::getArticulation (*n);
                const int x1 = beatToX (n->getStartBeat().inBeats()), x2 = beatToX (n->getEndBeat().inBeats());
                auto box = juce::Rectangle<int> (x1, velocityArea.getY() + 6, juce::jmax (6, x2 - x1 - 1), velocityArea.getHeight() - 12);
                const bool selected = selection.contains (n);
                g.setColour ((a >= 0 ? juce::Colour (0xff4f8fc0) : PT::gridLine).withAlpha (selected ? 1.0f : 0.6f));
                g.fillRoundedRectangle (box.toFloat(), 3.0f);

                if (a >= 0 && a < set.size())
                {
                    g.setColour (juce::Colours::white);
                    g.drawText (set[a].name, box.reduced (3, 0), juce::Justification::centredLeft, true);
                }
            }
        }

        void articulationMouseDown (const juce::MouseEvent& e)
        {
            auto* track = clip->getTrack();

            if (track == nullptr)
                return;

            const auto set = NoteExtras::getArticulations (*track);

            // The note under the click (and the rest of the selection with it).
            te::MidiNote* hit = nullptr;

            for (auto* n : notes())
                if (e.x >= beatToX (n->getStartBeat().inBeats()) && e.x < beatToX (n->getEndBeat().inBeats()))
                    hit = n;

            if (hit != nullptr && ! selection.contains (hit))
            {
                selection.clearQuick();
                selection.add (hit);
            }

            juce::PopupMenu menu;
            menu.addSectionHeader (selection.isEmpty() ? juce::String ("Articulation") : "Articulation for " + juce::String (selection.size()) + " note(s)");
            menu.addItem (1, "None", ! selection.isEmpty());

            for (int i = 0; i < set.size(); ++i)
                menu.addItem (10 + i, set[i].name, ! selection.isEmpty(), hit != nullptr && NoteExtras::getArticulation (*hit) == i);

            menu.addSeparator();
            menu.addItem (2, "Articulation Set for " + track->getName() + "...");
            juce::Component::SafePointer<EditorView> safe (this);
            te::Track::Ptr tp (track);

            menu.showMenuAsync ({}, [safe, tp] (int r)
            {
                if (safe == nullptr || r == 0)
                    return;

                if (r == 2)
                    return NoteExtras::showArticulationEditor (*tp);

                safe->undoManager().beginNewTransaction ("Articulation");

                for (auto* n : safe->selection)
                    NoteExtras::setArticulation (*n, r == 1 ? -1 : r - 10, &safe->undoManager());

                safe->repaint();
            });

            repaint();
        }

        void paintVelocityLane (juce::Graphics& g)
        {
            g.setColour (PT::headerBg);
            g.fillRect (velocityLabelArea);
            g.setColour (PT::textSecondary);
            g.setFont (juce::Font (juce::FontOptions (11.0f)));
            g.drawFittedText (laneName (prefs().laneType == -2 ? -2 : -1) + juce::String (juce::CharPointer_UTF8 (" \xe2\x96\xbe")), velocityLabelArea.reduced (4), juce::Justification::topLeft, 3, 1.0f);

            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (velocityArea);
            g.setColour (PT::recessedBg);
            g.fillRect (velocityArea);
            paintBeatLines (g, velocityArea);

            g.setColour (PT::gridLine);
            g.drawHorizontalLine (velocityToY (64), (float) velocityArea.getX(), (float) velocityArea.getRight());

            // Unselected first, so selected stalks draw on top.
            for (int pass = 0; pass < 2; ++pass)
            {
                for (auto* n : notes())
                {
                    auto selected = selection.contains (n);

                    if (selected != (pass == 1))
                        continue;

                    auto x = beatToX (n->getStartBeat().inBeats());
                    auto y = velocityToY (laneValueOf (*n));
                    g.setColour (selected ? juce::Colours::white : laneIsChance() ? juce::Colour (0xffd0a040).withAlpha (laneValueOf (*n) >= 127 ? 0.35f : 0.95f)
                                                                                  : velocityColour (n->getVelocity()).withAlpha (0.9f));
                    g.fillRect (x, y, 2, velocityArea.getBottom() - y);
                    g.fillEllipse ((float) x - 2.5f, (float) y - 3.0f, 7.0f, 7.0f);
                }
            }
        }

        juce::String formatPosition (double contentBeat)
        {
            auto bb = tempoSequence().toBarsAndBeats (clip->getTimeOfContentBeat (te::BeatPosition::fromBeats (contentBeat)));
            // Rounded to the tick first, so 2.9999999 beats reads 4|000, not 3|960.
            auto total = juce::roundToInt (bb.beats.inBeats() * ticksPerBeat);
            auto bars = bb.bars, beat = total / ticksPerBeat;

            if (beat >= getBeatsPerBar())
            {
                ++bars;
                beat -= getBeatsPerBar();
            }

            return juce::String (bars + 1) + "|" + juce::String (beat + 1) + "|" + juce::String (total % ticksPerBeat).paddedLeft ('0', 3);
        }

        juce::String formatLength (double beats)
        {
            auto totalTicks = juce::roundToInt (beats * ticksPerBeat);
            auto bar = getBeatsPerBar() * ticksPerBeat;
            return juce::String (totalTicks / bar) + "|" + juce::String ((totalTicks % bar) / ticksPerBeat) + "|"
                   + juce::String (totalTicks % ticksPerBeat).paddedLeft ('0', 3);
        }

        void paintInfo (juce::Graphics& g)
        {
            g.setColour (PT::headerBg);
            g.fillRect (infoArea);
        }

        // Shows the selection's values (or a hint) in the info line; leaves
        // a field alone while it's being typed into.
        void updateInfoFields()
        {
            auto hasSelection = ! selection.isEmpty();

            for (int i = 0; i < numFields; ++i)
            {
                fieldCaptions[i].setVisible (hasSelection);
                fieldValues[i].setVisible (hasSelection);
            }

            infoHint.setBounds (hasSelection ? infoHintWithFields : infoHintAlone);

            juce::String hint;

            if (! hasSelection)
            {
                hint = tool == Tool::pencil
                         ? "Pencil: click to draw a note, drag right to lengthen it    Alt+click a note to delete it"
                         : "Drag a box to select    Shift+click adds    Alt+drag copies    Ctrl+drag sets velocity    Double-click draws a note";
            }
            else
            {
                // Lowest pitch, earliest start, and the common length/velocity
                // (or a range) across the selection.
                int lowPitch = 127, loVel = 127, hiVel = 0;
                auto first = std::numeric_limits<double>::max();
                auto length = selection[0]->getLengthBeats().inBeats();
                bool sameLength = true;

                for (auto* n : selection)
                {
                    lowPitch = juce::jmin (lowPitch, n->getNoteNumber());
                    first = juce::jmin (first, n->getStartBeat().inBeats());
                    loVel = juce::jmin (loVel, n->getVelocity());
                    hiVel = juce::jmax (hiVel, n->getVelocity());
                    sameLength = sameLength && std::abs (n->getLengthBeats().inBeats() - length) < 1.0e-6;
                }

                juce::String texts[numFields] =
                {
                    noteName (lowPitch),
                    formatPosition (first),
                    sameLength ? formatLength (length) : juce::String ("(mixed)"),
                    loVel == hiVel ? juce::String (loVel) : juce::String (loVel) + "-" + juce::String (hiVel)
                };

                for (int i = 0; i < numFields; ++i)
                    if (! fieldValues[i].isBeingEdited() && fieldValues[i].getText() != texts[i])
                        fieldValues[i].setText (texts[i], juce::dontSendNotification);

                hint = selection.size() == 1 ? juce::String ("Double-click a value to type it")
                                             : juce::String (selection.size()) + " notes    Arrows: transpose / nudge    Q: quantize    Ctrl+D: duplicate";

                // The selected notes' chord (Logic shows it above the region).
                juce::Array<int> pitches;

                for (auto* n : selection)
                    pitches.add (n->getNoteNumber());

                if (auto chord = isDrumClip() ? juce::String() : chordName (pitches); chord.isNotEmpty())
                    hint = "Chord: " + chord + "    " + hint;
                else if (selection.size() == 1)
                    hint = rowName (selection[0]->getNoteNumber()) + "    " + hint;
            }

            if (infoHint.getText() != hint)
                infoHint.setText (hint, juce::dontSendNotification);
        }

        //==============================================================================
        // Typed values
        static int parsePitch (const juce::String& text)
        {
            auto s = text.trim();

            if (s.isEmpty())
                return -1;

            if (s.containsOnly ("0123456789"))
                return s.getIntValue();

            const int classes[] = { 9, 11, 0, 2, 4, 5, 7 }; // A B C D E F G
            auto letter = juce::CharacterFunctions::toUpperCase (s[0]);

            if (letter < 'A' || letter > 'G')
                return -1;

            auto pitchClass = classes[letter - 'A'];
            int i = 1;

            if (s[i] == '#')                  { ++pitchClass; ++i; }
            else if (s[i] == 'b' || s[i] == 'B') { --pitchClass; ++i; }

            auto octaveText = s.substring (i).trim();

            if (octaveText.isEmpty() || ! octaveText.containsOnly ("-0123456789"))
                return -1;

            return (octaveText.getIntValue() + 2) * 12 + pitchClass; // middle C (60) = C3, as PT
        }

        // "bars|beats|ticks" (also "." or ":" or spaces); missing parts default.
        static bool parseBBT (const juce::String& text, int& bars, int& beats, int& ticks)
        {
            auto parts = juce::StringArray::fromTokens (text.trim(), "|.: ", {});
            parts.removeEmptyStrings();

            if (parts.isEmpty() || parts.size() > 3)
                return false;

            for (auto& p : parts)
                if (! p.containsOnly ("0123456789"))
                    return false;

            bars = parts[0].getIntValue();
            beats = parts.size() > 1 ? parts[1].getIntValue() : -1;
            ticks = parts.size() > 2 ? parts[2].getIntValue() : 0;
            return true;
        }

        void applyField (FieldId field, const juce::String& text)
        {
            if (selection.isEmpty())
                return;

            auto* um = &undoManager();
            um->beginNewTransaction ("Note Properties");

            switch (field)
            {
                case pitchField:
                {
                    auto pitch = parsePitch (text);

                    if (pitch < 0 || pitch > 127)
                        break;

                    int low = 127, high = 0;

                    for (auto* n : selection)
                    {
                        low = juce::jmin (low, n->getNoteNumber());
                        high = juce::jmax (high, n->getNoteNumber());
                    }

                    auto delta = juce::jlimit (-low, 127 - high, pitch - low);

                    for (auto* n : selection)
                        n->setNoteNumber (n->getNoteNumber() + delta, um);

                    if (selection.size() == 1)
                        audition (selection[0]->getNoteNumber(), selection[0]->getVelocity(), true);
                    break;
                }

                case startField:
                {
                    int bars, beats, ticks;

                    if (! parseBBT (text, bars, beats, ticks) || bars < 1)
                        break;

                    beats = juce::jmax (1, beats < 0 ? 1 : beats);
                    te::tempo::BarsAndBeats bb { bars - 1, te::BeatDuration::fromBeats ((beats - 1) + ticks / (double) ticksPerBeat), getBeatsPerBar() };
                    auto target = clip->getContentBeatAtTime (tempoSequence().toTime (bb)).inBeats();

                    auto first = std::numeric_limits<double>::max();

                    for (auto* n : selection)
                        first = juce::jmin (first, n->getStartBeat().inBeats());

                    auto delta = juce::jmax (target, getFirstBeat()) - first;

                    for (auto* n : selection)
                        n->setStartAndLength (n->getStartBeat() + te::BeatDuration::fromBeats (delta), n->getLengthBeats(), um);
                    break;
                }

                case lengthField:
                {
                    int bars, beats, ticks;

                    if (! parseBBT (text, bars, beats, ticks))
                        break;

                    auto length = bars * getBeatsPerBar() + juce::jmax (0, beats) + ticks / (double) ticksPerBeat;

                    if (length <= 0.0)
                        break;

                    for (auto* n : selection)
                        n->setStartAndLength (n->getStartBeat(), te::BeatDuration::fromBeats (length), um);
                    break;
                }

                case velocityField:
                {
                    auto t = text.trim();

                    if (t.isEmpty() || ! t.containsOnly ("0123456789"))
                        break;

                    auto v = juce::jlimit (1, 127, t.getIntValue());

                    for (auto* n : selection)
                        n->setVelocity (v, um);
                    break;
                }

                case numFields:
                    break;
            }

            extendClipToFitNotes();
            updateInfoFields();
            grabKeyboardFocus();
            repaint();
        }

        //==============================================================================
        // Any change to the clip (notes, length, undo) -> redraw; notes that
        // no longer exist (deleted, or undone) leave the selection.
        void valueTreeChanged()
        {
            auto& ns = notes();

            for (int i = selection.size(); --i >= 0;)
                if (! ns.contains (selection.getUnchecked (i)))
                    selection.remove (i);

            if (anchor != nullptr && ! ns.contains (anchor))
                anchor = nullptr;

            eventList.markDirty();
            repaint();
        }

        void showEventList (bool show)
        {
            prefs().showList = show;
            listButton.setToggleState (show, juce::dontSendNotification);
            eventList.setVisible (show);

            if (show)
                eventList.refresh();

            resized();
            repaint();
        }

        // Brings a note into view in the grid (picked in the Event List).
        void revealNote (const te::MidiNote& n)
        {
            const auto start = n.getStartBeat().inBeats();
            const auto visible = gridArea.getWidth() / pixelsPerBeat;

            if (start < scrollBeat || start > scrollBeat + visible * 0.9)
                scrollBeat = start - visible * 0.2;

            const auto y = noteToY (n.getNoteNumber());

            if (y < gridArea.getY() || y + rowHeight > gridArea.getBottom())
                scrollY = (127 - n.getNoteNumber()) * rowHeight - gridArea.getHeight() / 2;

            clampScroll();
            updateScrollBars();
            repaint();
        }

        // A typed bars|beats|ticks position -> a content beat (the clip's start at the earliest).
        double positionToContentBeat (int bars, int beats, int ticks)
        {
            beats = juce::jmax (1, beats < 0 ? 1 : beats);
            te::tempo::BarsAndBeats bb { bars - 1, te::BeatDuration::fromBeats ((beats - 1) + ticks / (double) ticksPerBeat), getBeatsPerBar() };
            return juce::jmax (getFirstBeat(), clip->getContentBeatAtTime (tempoSequence().toTime (bb)).inBeats());
        }

        //==============================================================================
        // The Event List (PT's MIDI Event List, Logic's Event List): every note
        // and controller in the clip in time order, beside the grid. The list
        // and the grid share the note selection; double-click a cell (or press
        // Return) to type a value, Delete removes the selected rows, and while
        // the session plays the row at the playhead is marked and kept in view.
        class EventList : public juce::Component,
                          private juce::TableListBoxModel,
                          private juce::AsyncUpdater
        {
        public:
            enum Column { positionCol = 1, eventCol, numberCol, valueCol, lengthCol };
            enum Filter { allEvents, notesOnly, controllersOnly };

            explicit EventList (EditorView& o) : owner (o)
            {
                title.setText ("Event List", juce::dontSendNotification);
                title.setFont (juce::Font (juce::FontOptions (12.0f, juce::Font::bold)));
                title.setColour (juce::Label::textColourId, PT::textSecondary);
                addAndMakeVisible (title);

                filterBox.addItemList ({ "All Events", "Notes", "Controllers" }, 1);
                filterBox.setSelectedItemIndex (0, juce::dontSendNotification);
                filterBox.setWantsKeyboardFocus (false);
                filterBox.setTooltip ("Show every event, just the notes, or just the controllers");
                filterBox.onChange = [this] { filter = (Filter) filterBox.getSelectedItemIndex(); refresh(); };
                addAndMakeVisible (filterBox);

                table.setModel (this);
                table.setRowHeight (18);
                table.setMultipleSelectionEnabled (true);
                table.setColour (juce::ListBox::backgroundColourId, PT::recessedBg);
                table.setColour (juce::ListBox::outlineColourId, PT::windowBg);
                table.setOutlineThickness (1);

                auto& header = table.getHeader();
                const int flags = juce::TableHeaderComponent::visible | juce::TableHeaderComponent::resizable;
                header.addColumn ("Position", positionCol, 74, 50, 140, flags);
                header.addColumn ("Event",    eventCol,    78, 40, 140, flags);
                header.addColumn ("Num",      numberCol,   44, 30, 90,  flags);
                header.addColumn ("Val",      valueCol,    40, 30, 90,  flags);
                header.addColumn ("Length",   lengthCol,   66, 40, 140, flags);
                header.setStretchToFitActive (true);
                header.setColour (juce::TableHeaderComponent::backgroundColourId, PT::headerBg);
                header.setColour (juce::TableHeaderComponent::textColourId, PT::textSecondary);
                header.setColour (juce::TableHeaderComponent::outlineColourId, PT::windowBg);
                addAndMakeVisible (table);

                cellEditor.setFont (juce::Font (juce::FontOptions (12.0f)));
                cellEditor.setColour (juce::TextEditor::backgroundColourId, PT::panelBg);
                cellEditor.setColour (juce::TextEditor::textColourId, PT::textPrimary);
                cellEditor.setColour (juce::TextEditor::outlineColourId, PT::toolSelected);
                cellEditor.onReturnKey = [this] { commitEdit(); };
                cellEditor.onEscapeKey = [this] { cancelEdit(); };
                cellEditor.onFocusLost = [this] { commitEdit(); };
                addChildComponent (cellEditor);
            }

            void markDirty()
            {
                dirty = true;
                triggerAsyncUpdate();
            }

            // From the editor's timer: follows the grid's selection and marks
            // the row at the playhead.
            void tick (bool playing, double playBeat)
            {
                if (! isVisible())
                    return;

                if (dirty)
                    refresh();

                if (owner.selection != shownSelection)
                    showSelection();

                const int row = playing ? rowAt (playBeat) : -1;

                if (row != playRow)
                {
                    playRow = row;
                    table.repaint();

                    if (row >= 0)
                        table.scrollToEnsureRowIsOnscreen (row);
                }
            }

            void refresh()
            {
                dirty = false;
                rows.clear();

                if (filter != controllersOnly)
                    for (auto* n : owner.notes())
                        rows.push_back ({ n, nullptr });

                if (filter != notesOnly)
                    for (auto* c : owner.sequence().getControllerEvents())
                        rows.push_back ({ nullptr, c });

                std::stable_sort (rows.begin(), rows.end(), [] (const Row& a, const Row& b)
                {
                    if (std::abs (a.beat() - b.beat()) > 1.0e-9)
                        return a.beat() < b.beat();

                    if ((a.note != nullptr) != (b.note != nullptr))
                        return a.note != nullptr;

                    return a.note != nullptr && a.note->getNoteNumber() < b.note->getNoteNumber();
                });

                table.updateContent();
                showSelection();
                table.repaint();
            }

            void resized() override
            {
                auto r = getLocalBounds();
                auto top = r.removeFromTop (26).reduced (4, 3);
                title.setBounds (top.removeFromLeft (80));
                filterBox.setBounds (top.removeFromRight (112));
                table.setBounds (r);
            }

            void paint (juce::Graphics& g) override   { g.fillAll (PT::headerBg); }

            // The test's handles on it.
            int numRows() const                        { return (int) rows.size(); }
            void select (int row)                      { table.selectRow (row); }
            juce::String text (int row, int column)    { return dirty || row >= (int) rows.size() ? juce::String() : cellText (rows[(size_t) row], column); }
            bool type (int row, int column, const juce::String& t)  { return ! dirty && row < (int) rows.size() && applyCell (rows[(size_t) row], column, t); }
            void deleteSelectedRows()                  { deleteKeyPressed (0); }

        private:
            struct Row
            {
                te::MidiNote* note;
                te::MidiControllerEvent* controller;

                double beat() const   { return note != nullptr ? note->getStartBeat().inBeats() : controller->getBeatPosition().inBeats(); }
            };

            EditorView& owner;
            juce::Label title;
            juce::ComboBox filterBox;
            juce::TableListBox table;
            juce::TextEditor cellEditor;
            std::vector<Row> rows;
            juce::Array<te::MidiNote*> shownSelection;
            juce::Array<te::MidiControllerEvent*> selectedControllers;
            Filter filter = allEvents;
            bool dirty = true, syncing = false;
            int playRow = -1, editRow = -1, editColumn = 0;

            void handleAsyncUpdate() override
            {
                if (isVisible() && dirty)
                    refresh();
            }

            int rowAt (double beat) const
            {
                int found = -1;

                for (int i = 0; i < (int) rows.size() && rows[(size_t) i].beat() <= beat + 1.0e-9; ++i)
                    found = i;

                return found;
            }

            // The grid's selected notes (and the list's own controller picks) as selected rows.
            void showSelection()
            {
                shownSelection = owner.selection;
                juce::SparseSet<int> set;

                for (int i = 0; i < (int) rows.size(); ++i)
                {
                    auto& row = rows[(size_t) i];

                    if (row.note != nullptr ? owner.selection.contains (row.note) : selectedControllers.contains (row.controller))
                        set.addRange ({ i, i + 1 });
                }

                const juce::ScopedValueSetter<bool> svs (syncing, true);
                table.setSelectedRows (set, juce::dontSendNotification);
            }

            static juce::String typeName (int type)
            {
                switch (type)
                {
                    case te::MidiControllerEvent::programChangeType:    return "Program";
                    case te::MidiControllerEvent::pitchWheelType:       return "Pitch Bend";
                    case te::MidiControllerEvent::aftertouchType:       return "Poly Press";
                    case te::MidiControllerEvent::channelPressureType:  return "Aftertouch";
                    case te::MidiControllerEvent::sysExType:            return "SysEx";
                    default:                                            return type < 128 ? laneName (type) : juce::String ("Event");
                }
            }

            juce::String cellText (const Row& row, int column)
            {
                if (auto* n = row.note)
                {
                    switch (column)
                    {
                        case positionCol:  return owner.formatPosition (n->getStartBeat().inBeats());
                        case eventCol:     return "Note";
                        case numberCol:    return noteName (n->getNoteNumber());
                        case valueCol:     return juce::String (n->getVelocity());
                        case lengthCol:    return owner.formatLength (n->getLengthBeats().inBeats());
                        default:           return {};
                    }
                }

                auto* c = row.controller;
                const auto type = c->getType();

                switch (column)
                {
                    case positionCol:  return owner.formatPosition (c->getBeatPosition().inBeats());
                    case eventCol:     return typeName (type);
                    case numberCol:    return type < 128 ? juce::String (type) : juce::String();
                    case valueCol:     return type == te::MidiControllerEvent::pitchWheelType ? juce::String (c->getControllerValue() - 8192)
                                                                                                : juce::String (c->getControllerValue() >> 7);
                    default:           return {};
                }
            }

            // A typed value into one cell, as one undoable step.
            bool applyCell (const Row& row, int column, const juce::String& typed)
            {
                auto* um = &owner.undoManager();
                const auto t = typed.trim();
                int bars, beats, ticks;

                auto integer = [&t] (int& out)
                {
                    if (t.isEmpty() || ! t.substring (t[0] == '-' ? 1 : 0).containsOnly ("0123456789"))
                        return false;

                    out = t.getIntValue();
                    return true;
                };

                if (column == positionCol)
                {
                    if (! parseBBT (t, bars, beats, ticks) || bars < 1)
                        return false;

                    const auto at = te::BeatPosition::fromBeats (owner.positionToContentBeat (bars, beats, ticks));
                    um->beginNewTransaction ("Event Position");

                    if (row.note != nullptr)
                        row.note->setStartAndLength (at, row.note->getLengthBeats(), um);
                    else
                        row.controller->setBeatPosition (at, um);
                }
                else if (auto* n = row.note)
                {
                    if (column == numberCol)
                    {
                        const auto pitch = parsePitch (t);

                        if (pitch < 0 || pitch > 127)
                            return false;

                        um->beginNewTransaction ("Note Pitch");
                        n->setNoteNumber (pitch, um);
                        owner.audition (pitch, n->getVelocity(), true);
                    }
                    else if (column == valueCol)
                    {
                        int v;

                        if (! integer (v))
                            return false;

                        um->beginNewTransaction ("Note Velocity");
                        n->setVelocity (juce::jlimit (1, 127, v), um);
                    }
                    else if (column == lengthCol)
                    {
                        if (! parseBBT (t, bars, beats, ticks))
                            return false;

                        const auto length = bars * owner.getBeatsPerBar() + juce::jmax (0, beats) + ticks / (double) ticksPerBeat;

                        if (length <= 0.0)
                            return false;

                        um->beginNewTransaction ("Note Length");
                        n->setStartAndLength (n->getStartBeat(), te::BeatDuration::fromBeats (length), um);
                    }
                    else
                    {
                        return false;
                    }
                }
                else if (column == valueCol)
                {
                    int v;

                    if (! integer (v))
                        return false;

                    const bool bend = row.controller->getType() == te::MidiControllerEvent::pitchWheelType;
                    um->beginNewTransaction ("Controller Value");
                    row.controller->setControllerValue (bend ? juce::jlimit (0, 16383, v + 8192) : juce::jlimit (0, 127, v) << 7, um);
                }
                else
                {
                    return false;
                }

                owner.extendClipToFitNotes();
                markDirty();
                owner.repaint();
                return true;
            }

            //==============================================================================
            int getNumRows() override   { return (int) rows.size(); }

            void paintRowBackground (juce::Graphics& g, int row, int width, int height, bool selected) override
            {
                g.fillAll (selected ? PT::toolSelected.withAlpha (0.55f) : (row % 2 == 0 ? PT::recessedBg : PT::recessedBg.brighter (0.04f)));

                if (row == playRow)
                {
                    g.setColour (juce::Colour (0xffffb24a));
                    g.fillRect (0, 0, 3, height);
                }

                g.setColour (PT::windowBg.withAlpha (0.5f));
                g.drawHorizontalLine (height - 1, 0.0f, (float) width);
            }

            void paintCell (juce::Graphics& g, int row, int column, int width, int height, bool) override
            {
                if (dirty || row < 0 || row >= (int) rows.size())
                    return;

                auto& r = rows[(size_t) row];
                g.setColour (r.note != nullptr ? PT::textPrimary : juce::Colour (0xff9fc4e8));
                g.setFont (juce::Font (juce::FontOptions (12.0f)));
                g.drawText (cellText (r, column), 4, 0, width - 6, height,
                            column == positionCol || column == eventCol ? juce::Justification::centredLeft : juce::Justification::centredRight, true);
            }

            void selectedRowsChanged (int) override
            {
                if (syncing || dirty)
                    return;

                juce::Array<te::MidiNote*> notes;
                selectedControllers.clearQuick();

                for (int i = 0; i < table.getNumSelectedRows(); ++i)
                {
                    auto row = table.getSelectedRow (i);

                    if (row < 0 || row >= (int) rows.size())
                        continue;

                    if (auto* n = rows[(size_t) row].note)
                        notes.add (n);
                    else
                        selectedControllers.add (rows[(size_t) row].controller);
                }

                owner.selection = notes;
                shownSelection = notes;

                if (notes.size() == 1)
                {
                    owner.revealNote (*notes[0]);

                    if (prefs().audition)
                        owner.audition (notes[0]->getNoteNumber(), notes[0]->getVelocity(), true);
                }

                owner.repaint();
            }

            void cellDoubleClicked (int row, int column, const juce::MouseEvent&) override   { startEdit (row, column); }
            void returnKeyPressed (int row) override                                          { startEdit (row, valueCol); }
            void backgroundClicked (const juce::MouseEvent&) override                         { table.deselectAllRows(); }

            void deleteKeyPressed (int) override
            {
                if (dirty)
                    refresh();

                juce::Array<te::MidiNote*> notes;
                juce::Array<te::MidiControllerEvent*> controllers;

                for (int i = 0; i < table.getNumSelectedRows(); ++i)
                {
                    auto row = table.getSelectedRow (i);

                    if (row >= 0 && row < (int) rows.size())
                    {
                        if (rows[(size_t) row].note != nullptr)  notes.add (rows[(size_t) row].note);
                        else                                     controllers.add (rows[(size_t) row].controller);
                    }
                }

                if (notes.isEmpty() && controllers.isEmpty())
                    return;

                auto* um = &owner.undoManager();
                um->beginNewTransaction ("Delete Events");

                for (auto* n : notes)
                    owner.sequence().removeNote (*n, um);

                for (auto* c : controllers)
                    owner.sequence().removeControllerEvent (*c, um);

                owner.selection.clearQuick();
                selectedControllers.clearQuick();
                refresh();
                owner.repaint();
            }


            void startEdit (int row, int column)
            {
                if (dirty || row < 0 || row >= (int) rows.size())
                    return;

                auto& r = rows[(size_t) row];

                if (column == eventCol || (r.note == nullptr && (column == numberCol || column == lengthCol)))
                    return;   // a note's type and a controller's number/length aren't typed

                editRow = row;
                editColumn = column;
                cellEditor.setBounds (getLocalArea (&table, table.getCellPosition (column, row, true)).expanded (0, 1));
                cellEditor.setText (cellText (r, column), false);
                cellEditor.setVisible (true);
                cellEditor.grabKeyboardFocus();
                cellEditor.selectAll();
            }

            void commitEdit()
            {
                if (editRow < 0)
                    return;

                const auto row = editRow;
                editRow = -1;
                cellEditor.setVisible (false);

                if (! dirty && row < (int) rows.size())
                    applyCell (rows[(size_t) row], editColumn, cellEditor.getText());

                table.grabKeyboardFocus();
            }

            void cancelEdit()
            {
                editRow = -1;
                cellEditor.setVisible (false);
                table.grabKeyboardFocus();
            }
        };

        EventList eventList { *this };   // after everything it reads

        void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier&) override { valueTreeChanged(); }
        void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree&) override            { valueTreeChanged(); }
        void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree&, int) override     { valueTreeChanged(); }
    };

    //==============================================================================
    // Floats above the main window while the app is in front (like the
    // plugin windows) -- otherwise a click on the arrangement sends it behind.
    class EditorWindow : public juce::DocumentWindow,
                         private juce::Timer
    {
    public:
        explicit EditorWindow (te::MidiClip& c)
            : DocumentWindow ("MIDI Editor - " + c.getName(), PT::panelBg, DocumentWindow::allButtons),
              view (c)
        {
            setUsingNativeTitleBar (true);
            setContentNonOwned (&view, false);
            setResizable (true, false);
            setResizeLimits (820, 360, 4000, 3000);

            const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
            auto area = display != nullptr ? display->userBounds.toNearestInt() : juce::Rectangle<int> (0, 0, 1280, 800);
            centreWithSize (juce::jmin (1100, area.getWidth() - 80), juce::jmin (640, area.getHeight() - 80));
            view.fitToClip();
            setVisible (true);
            view.grabKeyboardFocus();
            startTimerHz (4);
        }

        ~EditorWindow() override
        {
            clearContentComponent(); // the view is a member, destroyed before the window
        }

        te::MidiClip* getClip() const noexcept   { return view.getClip(); }

        void closeButtonPressed() override;

    private:
        void timerCallback() override
        {
            auto shouldFloat = juce::Process::isForegroundProcess();

            if (shouldFloat != isAlwaysOnTop())
                setAlwaysOnTop (shouldFloat);

            // The clip was deleted (or its track was): nothing left to edit.
            if (getClip()->getTrack() == nullptr)
                closeButtonPressed();
        }

        EditorView view;
    };

    juce::OwnedArray<EditorWindow>& openWindows()
    {
        static juce::OwnedArray<EditorWindow> windows;
        return windows;
    }

    void EditorWindow::closeButtonPressed()
    {
        // Deleting ourselves: defer so we're not destroyed inside our own callback.
        juce::MessageManager::callAsync ([w = juce::Component::SafePointer<EditorWindow> (this)]
        {
            if (w != nullptr)
                openWindows().removeObject (w.getComponent());
        });
    }

    void openWindow (te::MidiClip& clip)
    {
        for (auto* w : openWindows())
        {
            if (w->getClip() == &clip)
            {
                w->toFront (true);
                return;
            }
        }

        openWindows().add (new EditorWindow (clip));
    }

}

void MidiEditor::open (te::MidiClip& clip)
{
    // Docked under the tracks when the main window has a place for it (and
    // docking is on) -- unless the clip already has a window of its own.
    for (auto* w : openWindows())
        if (w->getClip() == &clip)
            return w->toFront (true);

    if (LowerZone::isShowing (&clip))
        return LowerZone::focus();

    if (! LowerZone::canDock())
        return openWindow (clip);

    auto view = std::make_unique<EditorView> (clip);
    auto* raw = view.get();
    LowerZone::Content content;
    content.title = "MIDI Editor - " + clip.getName() + (clip.getTrack() != nullptr ? "  (" + clip.getTrack()->getName() + ")" : juce::String());
    content.view = std::move (view);
    content.key = &clip;
    content.floatOut = [c = te::MidiClip::Ptr (&clip)] { openWindow (*c); };
    content.stillValid = [c = te::MidiClip::Ptr (&clip)] { return c->getTrack() != nullptr; };
    content.afterShown = [raw] { raw->fitToClip(); };
    LowerZone::show (std::move (content));
}

void MidiEditor::openInWindow (te::MidiClip& clip)
{
    if (LowerZone::isShowing (&clip))
        LowerZone::close();

    openWindow (clip);
}

void MidiEditor::closeAll()
{
    openWindows().clear();
}

void MidiEditor::setFallbackKeyHandler (std::function<bool (const juce::KeyPress&)> handler)
{
    fallbackKeyHandler() = std::move (handler);
}

juce::String MidiEditor::testControllerLane (te::MidiClip& clip, const juce::File& png)
{
    EditorView view (clip);
    return view.runControllerLaneTest (png);
}

juce::String MidiEditor::testEventList (te::MidiClip& clip, const juce::File& png)
{
    EditorView view (clip);
    return view.runEventListTest (png);
}

juce::String MidiEditor::testLook (te::MidiClip& clip, const juce::File& png)
{
    EditorView view (clip);
    return view.runLookTest (png);
}

juce::String MidiEditor::testMpeLook (te::MidiClip& clip, const juce::File& png)
{
    EditorView view (clip);
    return view.runMpeLookTest (png);
}

juce::String MidiEditor::testStepInput (te::MidiClip& clip)
{
    EditorView view (clip);
    return view.runStepInputTest();
}
