#pragma once

#include <JuceHeader.h>
#include "MonitorSection.h"

#include "TrackComments.h"
#include "ui/ConsoleSection.h"
#include "pt/PTColours.h"
#include "EditState.h"

namespace te = tracktion;

// A meter's peak-hold segment: jumps to each new peak, stays about two
// seconds (the meters update ~30 times a second), then falls.
struct MeterPeakHold
{
    float db = -100.0f;
    int holdTicks = 0;

    void update (float latestDb)
    {
        if (latestDb >= db)        { db = latestDb; holdTicks = 60; }
        else if (holdTicks > 0)    --holdTicks;
        else                       db = juce::jmax (-100.0f, db - 1.0f);
    }
};

// Which parts of the Mix window's strips are shown (View > Mix Window
// Views, like PT's): I/O, pan, inserts/sends; and narrow strips (PT's
// Narrow Mix). Saved with the app's settings by MainComponent.
namespace MixViews
{
    inline bool io = true, pan = true, inserts = true, comments = true, narrow = false, console = true;
    inline std::function<void()> toggleConsole;
    inline bool consoleFits = true;                // the strips are tall enough for it and a usable fader (MixPanel::resized)
    inline bool consoleShown()   { return console && consoleFits && ! narrow; }   // (MainComponent: the View menu's Console item, for the strips' fold bar)
    constexpr int consoleBarHeight = 15;          // the strips' "EQ / COMP" fold bar, over the console
    inline int stripWidth()   { return narrow ? 66 : 92; }

    // A strip's fixed rows, top to bottom (ChannelStrip::resized lays them out).
    // The master strip and the console's auto-fold (MixPanel::resized) use the same
    // numbers, so a row added here moves all three together.
    inline int ioRowsHeight()                 { return io ? 13 + 18 + 2 + 18 + 2 + 18 + 2 : 0; }      // label, input, output, polarity/delay
    inline int consoleBarRowHeight()          { return narrow ? 0 : consoleBarHeight; }
    inline int panRowsHeight()                { return pan ? (PT::compactHeaders ? 40 : 34) + 14 + 2 + 12 + 2 : 0; }   // knob(s), value, width bar
    inline int buttonRowsHeight()             { return 20 + 2 + 16 + 2; }                         // R I S M, automation mode
    inline int insertRowsHeight (int slots)   { return inserts ? 13 + slots * 16 : 0; }           // label, slots
    constexpr int faderGap = 4;                                                                   // over the fader
    inline int footRowsHeight()               { return (comments ? 40 : 0) + 24 + 2 + 16 + 14 + 4; }   // comments, name, level, group
}

// Pro Tools' other signature view: vertical channel strips instead of the
// Edit window's horizontal track list. Pan and the fader are real -- the
// same VolumeAndPanPlugin the Edit view's controls use -- and the meter is
// real too, driven by the engine's own LevelMeasurer, not decorative.
// The five insert slots (A-E) are real: click an empty one to insert a
// plugin pre-fader, click a filled one to open/close its window, right-
// click for bypass/remove (see PluginHosting.h). A Master fader sits at
// the right-hand end, as in PT, with a real stereo output meter.
class MixPanel : public juce::Component,
                  private juce::ScrollBar::Listener,
                  private juce::Timer
{
public:
    explicit MixPanel (te::Edit& editToShow);
    ~MixPanel() override;

    // The Edit window's selection, shared: clicking a strip selects its track
    // (Ctrl+click adds or removes one), and the selected strips are outlined.
    void setEditState (AtijEdit::State* s)   { editState = s; }
    std::function<void()> onSelectionChanged;

    // --batch mix-strips: what the strips show and do (selection, I, automation
    // mode, insert slots, the peak readout).
    juce::String runTest();

    void paint (juce::Graphics&) override;
    void visibilityChanged() override;
    void resized() override;

private:
    // An insert slot: a TextButton that also reports right-clicks instead
    // of treating them as ordinary clicks.
    // An insert slot. Holding a send it's also the send's level control, as
    // PT's send faders: a bar shows the level; drag sideways to set it
    // (Shift: finer), Alt+click for 0 dB; a plain click still opens it.
    struct InsertSlot : public juce::TextButton
    {
        std::function<void()> onRightClick;

        void setSend (te::Plugin* p)
        {
            auto* s = dynamic_cast<te::AuxSendPlugin*> (p);

            if (s != send.get())
            {
                send = s;
                repaint();
            }
            else if (s != nullptr && std::abs (s->gain->getCurrentValue() - shownLevel) > 1.0e-4f)
            {
                repaint();
            }
        }

        te::AuxSendPlugin* getSend() const   { return dynamic_cast<te::AuxSendPlugin*> (send.get()); }

        void paintButton (juce::Graphics& g, bool over, bool down) override
        {
            // The button's face, then its name at a size that reads (a TextButton's
            // font follows its height -- tiny on a 14-pixel slot -- and squeezes long
            // names further): cut off with "..." instead.
            auto& lf = getLookAndFeel();
            lf.drawButtonBackground (g, *this, findColour (buttonColourId), over, down);
            g.setColour (findColour (textColourOffId).withMultipliedAlpha (isEnabled() ? 1.0f : 0.5f));
            g.setFont (juce::FontOptions (juce::jmin (11.0f, (float) getHeight() - 3.0f)));
            g.drawText (getButtonText(), getLocalBounds().reduced (4, 0), juce::Justification::centredLeft, true);

            if (auto* s = getSend())
            {
                shownLevel = s->gain->getCurrentValue();
                auto bar = getLocalBounds().reduced (3, 0).removeFromBottom (3).toFloat();
                g.setColour (PT::windowBg.withAlpha (0.7f));
                g.fillRect (bar);
                g.setColour (s->isMute() ? PT::textDimmed : juce::Colour (0xff6fc3ff));
                g.fillRect (bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, shownLevel)));

                // 0 dB's place on the bar.
                g.setColour (PT::textPrimary.withAlpha (0.6f));
                g.fillRect (bar.getX() + bar.getWidth() * te::decibelsToVolumeFaderPosition (0.0f), bar.getY() - 1.0f, 1.0f, bar.getHeight() + 1.0f);
            }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu()) { if (onRightClick) onRightClick(); return; }

            draggingLevel = false;

            if (auto* s = getSend())
            {
                if (e.mods.isAltDown())
                {
                    s->edit.getUndoManager().beginNewTransaction ("Send Level");
                    s->setGainDb (0.0f);
                    repaint();
                    return;
                }

                levelAtDown = s->gain->getCurrentValue();
            }

            juce::TextButton::mouseDown (e);
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            auto* s = getSend();

            if (s == nullptr || e.mods.isPopupMenu())
                return juce::TextButton::mouseDrag (e);

            if (! draggingLevel && std::abs (e.getDistanceFromDragStartX()) < 3)
                return;

            if (! draggingLevel)
            {
                draggingLevel = true;
                s->edit.getUndoManager().beginNewTransaction ("Send Level");
            }

            const auto scale = e.mods.isShiftDown() ? 4.0f : 1.0f;
            const auto value = juce::jlimit (0.0f, 1.0f, levelAtDown + e.getDistanceFromDragStartX() / (scale * juce::jmax (40.0f, (float) getWidth() * 1.5f)));
            s->gain->setParameter (value, juce::sendNotification);
            setTooltip (s->getName() + ": " + juce::Decibels::toString (s->getGainDb(), 1));
            repaint();
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (e.mods.isPopupMenu())
                return;

            if (draggingLevel)
            {
                draggingLevel = false;
                setState (juce::Button::buttonNormal);   // a level drag isn't a click
                return;
            }

            juce::TextButton::mouseUp (e);
        }

    private:
        te::Plugin::Ptr send;
        float levelAtDown = 0.0f, shownLevel = -1.0f;
        bool draggingLevel = false;
    };

    class ChannelStrip : public juce::Component,
                         public juce::DragAndDropTarget   // plugins dragged from the Plugin Browser
    {
    public:
        ChannelStrip (te::Edit& e, te::Track& t, MixPanel& owner); // an audio track or a Track Stack
        ~ChannelStrip() override;

        int number = 0;   // its track's number (as in the Edit window); 0 for a stack

        void paint (juce::Graphics&) override;
        void resized() override;
        void refresh();
        te::EditItemID getTrackID() const noexcept  { return track.itemID; }
        void mouseDown (const juce::MouseEvent&) override;   // right-click the fader or pan: MIDI Learn; click: select

        static constexpr int maxInsertSlots = 10;
        int numShownSlots() const;   // the track's inserts and one empty slot, at least PT's five
        void select (bool addOrRemove);   // as a click (Ctrl+click) on the strip

        bool isInterestedInDragSource (const SourceDetails&) override;
        void itemDragEnter (const SourceDetails&) override   { dropHover = true; repaint(); }
        void itemDragExit (const SourceDetails&) override    { dropHover = false; repaint(); }
        void itemDropped (const SourceDetails&) override;
        bool dropHover = false;

        // Stereo (StereoPan.h): a width bar under the pan knob, or -- in Dual Pan --
        // a knob for each side in its place (right-click the pan knob for the mode).
        juce::Slider widthSlider, leftPanKnob, rightPanKnob;
        bool laidOutDual = false;

        juce::TextButton monitorButton { "I" };   // input monitoring (audio tracks)
        juce::TextButton automationButton;        // Read / Touch / Latch / Write
        float maxPeakDb = -100.0f;                // since the readout was last clicked
        juce::Rectangle<int> peakArea;

    private:
        MixPanel& owner;
        te::Edit& edit;
        te::Track& track;
        TrackComments::Box commentsBox { track };   // PT's Comments, at the strip's foot
        ConsoleSection console { track };           // Mixbus-style trim, filters, EQ and compressor
        // Folds the console away on every strip (and back): its words at a size that reads.
        struct FoldBar : public juce::TextButton
        {
            void paintButton (juce::Graphics& g, bool over, bool down) override
            {
                getLookAndFeel().drawButtonBackground (g, *this, findColour (buttonColourId), over, down);
                g.setColour (over ? PT::textPrimary : PT::textSecondary);
                g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
                g.drawText (getButtonText(), getLocalBounds(), juce::Justification::centred, true);
            }
        };
        FoldBar consoleBar;
        te::AudioTrack* audioTrack; // nullptr for a stack (no input, can't record)
        uint64_t colourSeed;

        te::LevelMeasurer::Client meterClient;
        float displayedLevelDb = -100.0f;
        MeterPeakHold peakHold;
        juce::Rectangle<int> meterBounds, nameStripe, ioLabelArea, insertsLabelArea;
        int laidOutSlots = 0;
        void showAutomationMenu();
        juce::OwnedArray<InsertSlot> insertSlots;

        void insertSlotClicked (int slotIndex);
        void insertSlotRightClicked (int slotIndex);

        juce::TextButton inputButton;  // I/O section: shows/selects the track's input...
        juce::TextButton outputButton; // ...and where its output goes (see Routing.h)
        juce::TextButton polarityButton; // Ø, and the track delay beside it (TrackAlign.h)
        juce::TextButton delayButton;
        juce::Slider panKnob;
        juce::Slider fader;
        juce::Label panLabel;    // "C", "<32", "40>" -- PT's pan readout
        juce::Label volumeLabel; // the fader in dB; double-click to type a level
        juce::TextButton armButton  { "R" };
        juce::TextButton soloButton { "S" };
        juce::TextButton muteButton { "M" };
        juce::Label nameLabel;
        juce::Label groupLabel; // the track's group letters (TrackGroups.h)

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ChannelStrip)
    };

    // The session's master output: the Edit's own master VolumeAndPan
    // plugin, and a stereo meter reading the playback context's master
    // LevelMeasurer. That context can be torn down and recreated (e.g.
    // when the audio device changes), so the meter holds it by weak
    // reference and re-attaches -- the same pattern Tracktion's own
    // control-surface code uses for master levels.
    class MasterStrip : public juce::Component
    {
    public:
        explicit MasterStrip (te::Edit&);
        ~MasterStrip() override;

        void paint (juce::Graphics&) override;
        void resized() override;
        void refresh();

    private:
        te::Edit& edit;
        juce::Slider fader;
        juce::Label nameLabel { {}, "Master" };
        juce::Label dbLabel;
        MonitorSection::Buttons monitor { edit };   // Mono / Dim / L / R / Cut

        // The master chain's first five plugins, lined up with the channel
        // strips' insert slots (the Master tab shows the whole chain).
        juce::OwnedArray<InsertSlot> insertSlots;

        te::LevelMeasurer::Client meterClient;
        juce::WeakReference<te::LevelMeasurer> measurer;
        float displayedDb[2] = { -100.0f, -100.0f };
        MeterPeakHold peakHolds[2];
        juce::Rectangle<int> meterBounds, insertsLabelArea;

        void detachMeter();

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MasterStrip)
    };

    te::Edit& edit;
    AtijEdit::State* editState = nullptr;
    juce::OwnedArray<ChannelStrip> strips;
    MasterStrip masterStrip { edit };

    // Channel strips scroll sideways inside stripArea when there are more
    // than fit; the Master strip stays put on the right, as in PT.
    juce::Component stripArea;
    juce::TextButton addTracksButton { "+" };   // after the last strip: New Tracks
public:
    std::function<void()> onAddTracks;
private:
    juce::ScrollBar horizontalScrollBar { false };
    int scrollX = 0;

    void layoutStrips();
    int shownStripWidth() const;   // the strips' width: wider while there's room
    void scrollBarMoved (juce::ScrollBar*, double newRangeStart) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    void rebuildStrips();
    juce::String layoutSignature; // see TrackStacks::getLayoutSignature
    void timerCallback() override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MixPanel)
};
