#include "ClipAliases.h"
#include "AudioAnalysis.h"
#include "SpeechToText.h"
#include "MidiGenerators.h"
#include "VocalSynth.h"
#include "AutomationItems.h"
#include "ClipProcess.h"
#include "AlignTools.h"
#include "NoiseReduction.h"
#include "ClipRepair.h"
#include "TrackAlign.h"
#include "Routing.h"
#include "StartupProfile.h"
#include "TrackListPanel.h"
#include "PluginBrowser.h"
#include "StereoPan.h"
#include "RecordingOptions.h"
#include "Drummer.h"
#include "StemSplitter.h"
#include "ScoreView.h"
#include "SpectralEditor.h"
#include "EngineHelpers.h"
#include "pt/PTColours.h"
#include "TimelineMetrics.h"
#include "SessionFiles.h"
#include "TrackInputs.h"
#include "MidiEditor.h"
#include "StepSequencer.h"
#include "MediaBrowser.h"
#include "Dialogs.h"
#include "PluginHosting.h"
#include "TrackStacks.h"
#include "TrackGroups.h"
#include "ClipTools.h"
#include "WarpMarkers.h"
#include "SliceToSampler.h"
#include "Groove.h"
#include "ClipGainLine.h"
#include "SmartTempo.h"
#include "Playlists.h"
#include "Templates.h"
#include "GroupDialog.h"
#include "PitchEditor.h"
#include "TrackRender.h"
#include "ClipTempo.h"
#include "LiveMidiTake.h"
#include "NoteExpression.h"
#include "SessionPlayers.h"
#include "Subprojects.h"
#include "TimeFormat.h"
#include "TransportBar.h"
#include <cmath>

namespace
{
    // How close to a clip's edge (in pixels) a click has to land to start
    // a trim instead of a move.
    constexpr int edgeHitZonePixels = 6;

    // The strip along a clip's top edge where a Grab-tool drag sets a fade
    // instead of moving the clip: left half = fade in, right half = fade out.
    constexpr int fadeHandleHeight = 8;
    constexpr double minClipLengthSeconds = 0.05;

    // Whether a clip's audio file is there, without asking the disk for every
    // clip on every repaint (rows repaint 20 times a second while playing).
    // A file found is believed for 2 s; a missing one is asked again each
    // time, so relinked or restored media shows at once.
    bool audioFileExists (const juce::File& file)
    {
        static std::map<juce::String, juce::uint32> foundAt;
        const auto now = juce::Time::getMillisecondCounter();
        const auto path = file.getFullPathName();

        if (auto it = foundAt.find (path); it != foundAt.end() && now - it->second < 2000)
            return true;

        if (! file.existsAsFile())
        {
            foundAt.erase (path);
            return false;
        }

        foundAt[path] = now;
        return true;
    }
}

//==============================================================================
class TrackListPanel::TrackRow::ClipItem : public juce::Component
{
public:
    ClipItem (TrackRow& r, te::EditItemID id) : row (r), clipID (id)
    {
        setInterceptsMouseClicks (false, false);
    }

    te::EditItemID getClipID() const noexcept   { return clipID; }

    te::Clip* findClip() const
    {
        for (auto* clip : row.track.getClips())
            if (clip->itemID == clipID)
                return clip;

        return nullptr;
    }

    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override
    {
        return std::make_unique<Handler> (*this);
    }

private:
    TrackRow& row;
    const te::EditItemID clipID;

    void select (bool openMenu)
    {
        if (auto* clip = findClip())
        {
            row.state.selectedTrackID = row.track.itemID;
            row.state.selectedClipID = clipID;
            row.edit.getTransport().setPosition (clip->getPosition().getStart());

            if (openMenu)
                row.showClipMenu (*clip);
        }
    }

    struct Handler : public juce::AccessibilityHandler
    {
        explicit Handler (ClipItem& c)
            : AccessibilityHandler (c, juce::AccessibilityRole::listItem,
                                    juce::AccessibilityActions().addAction (juce::AccessibilityActionType::press, [&c] { c.select (false); })
                                                                .addAction (juce::AccessibilityActionType::showMenu, [&c] { c.select (true); })),
              item (c)
        {
        }

        juce::String getTitle() const override
        {
            auto* clip = item.findClip();
            return clip == nullptr ? juce::String() : clip->getName().isNotEmpty() ? clip->getName() : juce::String ("Untitled clip");
        }

        juce::String getDescription() const override
        {
            auto* clip = item.findClip();

            if (clip == nullptr)
                return {};

            const auto& edit = item.row.edit;
            const auto range = clip->getEditTimeRange();
            const auto format = TransportBar::counterFormat;
            return juce::String (dynamic_cast<te::MidiClip*> (clip) != nullptr ? "MIDI clip" : "Audio clip")
                   + " on " + item.row.track.getName()
                   + ", from " + spoken (TimeFormat::position (edit, range.getStart().inSeconds(), format), false)
                   + " to " + spoken (TimeFormat::position (edit, range.getEnd().inSeconds(), format), false)
                   + ", length " + spoken (TimeFormat::length (edit, range.getStart().inSeconds(), range.getLength().inSeconds(), format), true)
                   + (clip->isMuted() ? ", muted" : "");
        }

        // "5|2|480" read out as "bar 5, beat 2, tick 480" ("8|0|000" as a length: "8 bars"); other formats as they are.
        static juce::String spoken (const juce::String& text, bool isLength)
        {
            const auto parts = juce::StringArray::fromTokens (text, "|", {});

            if (parts.size() != 3)
                return text;

            const int bars = parts[0].getIntValue(), beats = parts[1].getIntValue(), ticks = parts[2].getIntValue();

            if (! isLength)
                return "bar " + juce::String (bars) + ", beat " + juce::String (beats) + (ticks != 0 ? ", tick " + juce::String (ticks) : juce::String());

            auto count = [] (int n, const char* unit) { return juce::String (n) + " " + unit + (n == 1 ? "" : "s"); };
            juce::StringArray said;

            if (bars != 0)  said.add (count (bars, "bar"));
            if (beats != 0) said.add (count (beats, "beat"));
            if (ticks != 0 || said.isEmpty()) said.add (count (ticks, "tick"));

            return said.joinIntoString (" ");
        }

        juce::AccessibleState getCurrentState() const override
        {
            auto s = AccessibilityHandler::getCurrentState().withSelectable();
            return item.row.state.selectedClipID == item.clipID ? s.withSelected() : s;
        }

        ClipItem& item;
    };
};

void TrackListPanel::TrackRow::syncClipItems()
{
    std::vector<std::unique_ptr<ClipItem>> updated;

    for (auto* clip : track.getClips())
    {
        auto existing = std::find_if (clipItems.begin(), clipItems.end(), [clip] (auto& c) { return c != nullptr && c->getClipID() == clip->itemID; });
        auto item = existing != clipItems.end() ? std::move (*existing) : std::make_unique<ClipItem> (*this, clip->itemID);

        // First among the row's children, in time order (the order a screen reader steps through them).
        if (const int index = (int) updated.size(); getChildComponent (index) != item.get())
        {
            removeChildComponent (item.get());
            addAndMakeVisible (*item, index);
        }

        item->setBounds (boundsForClip (*clip));
        updated.push_back (std::move (item));
    }

    clipItems = std::move (updated);   // (the ones whose clip is gone are deleted)
}

//==============================================================================
TrackListPanel::TrackRow::TrackRow (te::Edit& e, te::AudioTrack& t, TimelineMetrics::TimelineView& viewToShare,
                                     AtijEdit::State& editStateToShare, std::function<void()> onDeleteRequested)
    : edit (e), track (t), view (viewToShare), state (editStateToShare), colourSeed (AtijEngine::trackColourSeed (t))
{
    addChildComponent (commentsBox);
    addAndMakeVisible (nameLabel);
    addAndMakeVisible (volumeSlider);
    addAndMakeVisible (armButton);
    addAndMakeVisible (soloButton);
    addAndMakeVisible (muteButton);
    addAndMakeVisible (monitorButton);
    addAndMakeVisible (viewButton);

    viewButton.setTooltip ("Which lane this track shows (its clips, or the automation of volume, pan or any plugin "
                           "parameter) and its automation mode (Read / Touch / Latch / Write). In a lane: click to add a point, drag it, "
                           "Alt+click removes it, Ctrl+Shift+drag between points bends that segment (Ctrl+Shift+click straightens it)");
    viewButton.onClick = [this] { showLaneMenu(); };

    nameLabel.setColour (juce::Label::textColourId, PT::textPrimary);
    nameLabel.setFont (juce::Font (juce::FontOptions (13.0f)));
    nameLabel.setEditable (false, true, false); // double-click to rename

    // SoundCraft style: the name on a light field (name_field), bold and centred.
    if (PT::compactHeaders)
    {
        // (its colours, tinted with the track's, are set in refresh())
        nameLabel.setFont (juce::Font (juce::FontOptions (13.0f, juce::Font::bold)));
        nameLabel.setJustificationType (juce::Justification::centred);
    }
    nameLabel.onTextChange = [this] { track.setName (nameLabel.getText()); };

    // Drag a track by its name to reorder it, as in PT (the label still
    // handles its own double-click-to-rename).
    nameLabel.addMouseListener (this, false);

    // What a screen reader calls them (the row itself: the track's name).
    volumeSlider.setTitle ("Volume");
    armButton.setTitle ("Record enable");
    soloButton.setTitle ("Solo");
    muteButton.setTitle ("Mute");
    monitorButton.setTitle ("Input monitoring");
    viewButton.setTitle ("Show volume automation");
    inputButton.setTitle ("Input");
    outputButton.setTitle ("Output");
    fxButton.setTitle ("Plugins (inserts)");

    volumeSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    volumeSlider.setScrollWheelEnabled (false); // the wheel scrolls the track list, never nudges a level
    volumeSlider.setRange (-60.0, 6.0, 0.1);
    volumeSlider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);   // (tall rows: the dB beside it, see resized())
    volumeSlider.setNumDecimalPlacesToDisplay (1);
    volumeSlider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    volumeSlider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    volumeSlider.setColour (juce::Slider::textBoxTextColourId, PT::textSecondary);
    volumeSlider.setDoubleClickReturnValue (true, 0.0);
    // Moves the track's group with it (TrackGroups.h).
    volumeSlider.onValueChange = [this] { TrackGroups::setVolumeDb (track, (float) volumeSlider.getValue()); };

    // Touch/Latch automation needs to know when the fader is held.
    volumeSlider.onDragStart = [this] { TrackGroups::volumeGesture (track, true); };
    volumeSlider.onDragEnd   = [this] { TrackGroups::volumeGesture (track, false); };

    armButton.onClick = [this]
    {
        // Ctrl/Cmd+click: Record Safe (PT's), so it can't be armed by accident.
        if (juce::ModifierKeys::currentModifiers.isCommandDown())
        {
            RecordingOptions::setRecordSafe (track, ! RecordingOptions::isRecordSafe (track));
            refresh();
            return;
        }

        // Nothing to arm without an input -- offer to pick one instead of
        // silently doing nothing.
        if (TrackInputs::getInput (track) == nullptr)
        {
            TrackInputs::showMenu (track, inputButton, [this] { refresh(); });
            return;
        }

        AtijEngine::setTrackArmed (track, ! AtijEngine::isTrackArmed (track));
        refresh();
    };

    addAndMakeVisible (inputButton);
    inputButton.onClick = [this] { TrackInputs::showMenu (track, inputButton, [this] { refresh(); }); };

    addAndMakeVisible (fxButton);
    fxButton.onClick = [this] { showFxMenu(); };

    addChildComponent (outputButton);
    outputButton.onClick = [this] { Routing::showOutputMenu (track, outputButton, [this] { refresh(); }); };

    addAndMakeVisible (insertStrip);
    insertStrip.onClicked = [this] { state.selectedTrackID = track.itemID; repaint(); };
    insertStrip.onMoreClicked = [this] { showFxMenu(); };

    soloButton.onClick = [this]
    {
        if (AtijEngine::soloButtonClicked (track))
            TrackGroups::followSolo (track);

        refresh();
    };

    muteButton.onClick = [this]
    {
        AtijEngine::toggleMute (track);
        TrackGroups::followMute (track);
        refresh();
    };

    monitorButton.onClick = [this]
    {
        AtijEngine::toggleInputMonitoring (track);
        refresh();
    };

    deleteTrack = std::move (onDeleteRequested);   // (Delete Track on the track's menu; no header button -- it was one misclick away)

    if (auto lp = track.getLevelMeterPlugin())
        lp->measurer.addClient (meterClient);

    refresh();
}

TrackListPanel::TrackRow::~TrackRow()
{
    if (auto lp = track.getLevelMeterPlugin())
        lp->measurer.removeClient (meterClient);
}

void TrackListPanel::TrackRow::updateMeter()
{
    TONEMATIC_PROFILE_SCOPE ("TrackListPanel::TrackRow::updateMeter");
    auto latest = juce::jmax (meterClient.getAndClearAudioLevel (0).dB, meterClient.getAndClearAudioLevel (1).dB);
    auto shown = juce::jmax (latest, meterDb - 1.5f);

    if (latest >= -0.01f)
        clipped = true;

    if (std::abs (shown - meterDb) > 0.05f && ! meterArea.isEmpty())
    {
        meterDb = shown;
        repaint (meterArea);
    }
}

void TrackListPanel::TrackRow::resized()
{
    commentsBox.setVisible (false);   // the tall layouts show it
    outputButton.setVisible (false);

    // The header/timeline split is a fixed width (TimelineMetrics), not
    // however much space the header controls happen to need -- that's
    // what keeps this row's clip lane aligned with RulerBar's bar lines
    // above it, since both start their timeline at the same x.
    auto r = getLocalBounds();
    auto header = r.removeFromLeft (TimelineMetrics::trackHeaderWidth()).withHeight (TimelineMetrics::trackRowHeight);
    timelineArea = r;
    takeLanesArea = timelineArea.removeFromBottom (TakeFolders::getExtraLaneHeight (track.state));
    takeLanesArea.setLeft (0); // the lanes' names sit under the header

    header.removeFromLeft (6); // colour strip, drawn in paint()
    header.removeFromLeft (TimelineMetrics::showTrackNumbers ? TimelineMetrics::trackNumberWidth : 6);   // (the track's number, in paint())
    header.removeFromLeft (TrackStacks::Tree::indentFor (track));   // inside a stack: indented under it (its guide lines in paint())

    insertStrip.setBounds (header.removeFromRight (TimelineMetrics::insertsColumnWidth)
                             .withHeight (juce::jmax (TimelineMetrics::trackRowHeight, getHeight() - takeLanesArea.getHeight())));
    insertStrip.setVisible (insertStrip.getWidth() >= 40);

    // SoundCraft look, tall rows: the name and R/S/M/I on one line, the
    // fader and view/input/FX under it (like its, and PT's, track headers).
    if (PT::compactHeaders && getHeight() - takeLanesArea.getHeight() >= 80)
    {
        header.setHeight (getHeight() - takeLanesArea.getHeight());

        for (auto* c : std::initializer_list<juce::Component*> { &volumeSlider, &viewButton, &inputButton })
            c->setVisible (true);
        auto line1 = header.removeFromTop (30).reduced (0, 4);
        header.removeFromTop (2);
        auto line2 = header.removeFromTop (26).reduced (0, 2);

        meterArea = line1.removeFromRight (6).reduced (1, 0);
        line1.removeFromRight (4);
        nameLabel.setBounds (line1.removeFromLeft (juce::jmax (40, juce::jmin (130, line1.getWidth() - 4 * 26 - 14))));
        groupBadgeArea = line1.removeFromLeft (14);

        for (auto* b : PT::inTrackButtonOrder<juce::Component> (&armButton, &monitorButton, &soloButton, &muteButton))
            b->setBounds (line1.removeFromLeft (26).reduced (2, 0));

        // The fader with its level in dB (typed into, too).
        if (volumeSlider.getTextBoxPosition() != juce::Slider::TextBoxRight)
            volumeSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 38, line2.getHeight());

        volumeSlider.setBounds (line2.removeFromLeft (110).reduced (2, 0));
        line2.removeFromLeft (4);
        viewButton.setBounds (line2.removeFromLeft (34).reduced (2, 0));
        inputButton.setBounds (line2.removeFromLeft (34).reduced (2, 0));
        fxButton.setBounds (line2.removeFromLeft (34).reduced (2, 0));
        outputButton.setBounds (line2.reduced (2, 0));
        outputButton.setVisible (line2.getWidth() >= 30);

        // PT's Comments, in the room left under the controls -- once the track
        // has one (Comments... on its menu adds it), not an empty box on every row.
        commentsArea = header.withTrimmedTop (4).withTrimmedBottom (6).withTrimmedRight (8);
        commentsBox.setBounds (commentsArea);
        updateCommentsVisibility();
        return;
    }

    // SoundCraft look, Medium rows: its narrower header keeps the name,
    // R/I/S/M and FX; the fader is in the mixer and on taller rows.
    if (PT::compactHeaders)
    {
        for (auto* c : std::initializer_list<juce::Component*> { &volumeSlider, &viewButton, &inputButton })
            c->setVisible (false);

        if (volumeSlider.getTextBoxPosition() != juce::Slider::NoTextBox)
            volumeSlider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);

        // The same sizes and columns as the tall rows' first line.
        const int h = juce::jmin (22, header.getHeight() - 4);
        auto line = header.withSizeKeepingCentre (header.getWidth(), h);
        meterArea = line.removeFromRight (6).reduced (1, 0);
        line.removeFromRight (4);
        const int nameWidth = juce::jmax (40, juce::jmin (100, line.getWidth() - 14 - 4 * 26 - 4 - 34));   // (narrower when indented)
        nameLabel.setBounds (line.removeFromLeft (nameWidth).withSizeKeepingCentre (nameWidth, juce::jmin (20, h)));
        groupBadgeArea = line.removeFromLeft (14);

        for (auto* b : PT::inTrackButtonOrder<juce::Component> (&armButton, &monitorButton, &soloButton, &muteButton))
            b->setBounds (line.removeFromLeft (26).reduced (2, 0));

        line.removeFromLeft (4);
        fxButton.setBounds (line.removeFromLeft (34).reduced (2, 0));

        return;
    }

    nameLabel.setBounds (header.removeFromLeft (juce::jmax (36, 70 - TrackStacks::Tree::indentFor (track))).reduced (2));
    groupBadgeArea = header.removeFromLeft (14); // group letters, drawn in paint()
    header.removeFromLeft (4);
    volumeSlider.setBounds (header.removeFromLeft (64).reduced (2));
    header.removeFromLeft (2);
    viewButton.setBounds (header.removeFromLeft (30).reduced (2));
    inputButton.setBounds (header.removeFromLeft (30).reduced (2));
    fxButton.setBounds (header.removeFromLeft (30).reduced (2));

    meterArea = header.removeFromRight (6).reduced (1, 4);

    // R S M I, or (the theme's layout) M S R I; the input monitor always last.
    {
        auto buttons = header.removeFromRight (4 * 24 + 3 * 2);
        auto ordered = PT::muteSoloFirst ? std::array<juce::Component*, 4> { &muteButton, &soloButton, &armButton, &monitorButton }
                                         : std::array<juce::Component*, 4> { &armButton, &soloButton, &muteButton, &monitorButton };

        for (auto* b : ordered)
        {
            b->setBounds (buttons.removeFromLeft (24).reduced (2));
            buttons.removeFromLeft (2);
        }
    }

    // Large rows and taller: PT's Comments under the controls.
    const int rowHeight = getHeight() - takeLanesArea.getHeight();
    commentsArea = juce::Rectangle<int> (12, TimelineMetrics::trackRowHeight,
                                         TimelineMetrics::trackHeaderWidth() - TimelineMetrics::insertsColumnWidth - 20,
                                         rowHeight - TimelineMetrics::trackRowHeight - 6);
    commentsBox.setBounds (commentsArea);
    updateCommentsVisibility();
}

void TrackListPanel::TrackRow::updateCommentsVisibility()
{
    const bool show = commentsArea.getHeight() >= 18
                      && (TrackComments::get (track).isNotEmpty() || commentsBox.hasKeyboardFocus (true));

    if (commentsBox.isVisible() != show)
        commentsBox.setVisible (show);
}

void TrackListPanel::TrackRow::paint (juce::Graphics& g)
{
    TONEMATIC_PROFILE_SCOPE ("TrackListPanel::TrackRow::paint");
    const bool isSelected = state.isTrackSelected (track.itemID);

    // Header cluster background, then the per-track colour strip on top.
    g.setColour (isSelected ? PT::headerBg.brighter (0.15f) : PT::headerBg);
    g.fillRect (getLocalBounds().withWidth (timelineArea.getX()));
    const auto trackColour = PT::trackColourFor (track.getColour(), colourSeed);
    const int indent = TrackStacks::Tree::indentFor (track);

    // Inside a Track Stack: its tinted header, the tree's rails, and the
    // track's own colour strip moved in to where its controls start.
    if (auto* stack = TrackStacks::getStack (track))
    {
        auto colourOf = [] (te::FolderTrack& s) { return PT::trackColourFor (s.getColour(), AtijEngine::trackColourSeed (s)); };
        g.setColour (colourOf (*stack).withAlpha (0.14f));
        g.fillRect (juce::Rectangle<int>::leftTopRightBottom (indent, 0, timelineArea.getX(), getHeight()));
        TrackStacks::Tree::paintGuides (g, track, getHeight(), colourOf);
    }

    g.setColour (trackColour);
    g.fillRect (juce::Rectangle<int> (indent == 0 ? 0 : indent + 5, 0, 6, getHeight()));

    // Its number (Logic, Cubase, PT), level with its name.
    if (TimelineMetrics::showTrackNumbers)
    {
        g.setColour (PT::textSecondary);
        g.setFont (juce::FontOptions (11.5f, juce::Font::bold));
        g.drawText (juce::String (rowIndex + 1),
                    juce::Rectangle<int> ((indent == 0 ? 0 : indent + 5) + 6, nameLabel.getY(), TimelineMetrics::trackNumberWidth, juce::jmax (12, nameLabel.getHeight())),
                    juce::Justification::centred, false);
    }

    if (isSelected)
    {
        g.setColour (PT::toolSelected);
        g.drawRect (getLocalBounds().withWidth (timelineArea.getX()), 2);
    }

    // Level meter: green -> yellow -> red over -60..0 dB, clip light on top.
    if (! meterArea.isEmpty())
    {
        g.setColour (PT::recessedBg);
        g.fillRect (meterArea);

        auto level = juce::jlimit (0.0f, 1.0f, (meterDb + 60.0f) / 60.0f);
        auto fill = meterArea.withTrimmedTop (3);
        auto h = juce::roundToInt (fill.getHeight() * level);

        if (h > 0)
        {
            juce::ColourGradient grad (juce::Colours::limegreen, fill.getBottomLeft().toFloat(),
                                       juce::Colours::red, fill.getTopLeft().toFloat(), false);
            grad.addColour (0.75, juce::Colours::yellow);
            g.setGradientFill (grad);
            g.fillRect (fill.withTop (fill.getBottom() - h));
        }

        g.setColour (clipped ? juce::Colours::red : PT::recessedBg.brighter (0.2f));
        g.fillRect (meterArea.withHeight (2));
    }

    // Frozen: a snowflake-blue FRZ tag in the header's corner.
    if (track.isFrozen (te::Track::individualFreeze))
    {
        auto tag = juce::Rectangle<int> (14, getHeight() - 15, 28, 12);
        g.setColour (juce::Colour (0xff4fa3e0));
        g.fillRoundedRectangle (tag.toFloat(), 2.0f);
        g.setColour (juce::Colours::white);
        g.setFont (juce::Font (juce::FontOptions (9.0f, juce::Font::bold)));
        g.drawText ("FRZ", tag, juce::Justification::centred);
    }

    // The track's groups, by letter (PT shows them next to the name);
    // dim when the group is switched off.
    if (auto groups = TrackGroups::getGroupsOf (track); ! groups.isEmpty())
    {
        juce::String letters;
        bool anyActive = false;

        for (auto& grp : groups)
        {
            letters << TrackGroups::getLetter (edit, grp);
            anyActive = anyActive || (bool) grp[TrackGroups::activeProp];
        }

        g.setColour (anyActive ? PT::toolSelected : PT::textSecondary.withAlpha (0.5f));
        g.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
        g.drawFittedText (letters, groupBadgeArea, juce::Justification::centred, 1, 0.5f);
    }

    g.setColour (PT::timelineBg);
    g.fillRect (timelineArea);

    if (! takeLanesArea.isEmpty())
        paintTakeLanes (g);

    juce::Graphics::ScopedSaveState clipToTimeline (g);
    g.reduceClipRegion (timelineArea);

    for (auto* clip : track.getClips())
    {
        auto clipBounds = boundsForClip (*clip);

        if (! clipBounds.intersects (timelineArea))
            continue;

        // A clip whose audio file can't be found is "offline", as PT
        // calls it: drawn dark red with no waveform instead of looking
        // like a normal (silent) clip, so missing media is obvious.
        auto* audioClip = dynamic_cast<te::AudioClipBase*> (clip);
        const bool offline = audioClip != nullptr
                              && ! audioFileExists (audioClip->getSourceFileReference().getFile());

        if (offline)
        {
            g.setColour (PT::clipOffline);
            g.fillRoundedRectangle (clipBounds.toFloat(), 3.0f);
            g.setColour (PT::textPrimary);
            g.setFont (juce::Font (juce::FontOptions (11.0f)));
            g.drawText ("(offline) " + clip->getName(), clipBounds.reduced (4, 0), juce::Justification::centredLeft, true);
            continue;
        }

        // The theme's clip look (pale, dark or solid; the last two under a name bar).
        const auto colours = PT::clipColoursFor (trackColour, clip->itemID == state.selectedClipID);
        const int nameBarHeight = PT::clipHasNameBar() && clipBounds.getHeight() > 30 ? 14 : 0;
        const auto contentBounds = clipBounds.withTrimmedTop (nameBarHeight);
        const auto drawColour = colours.wave;

        g.setColour (colours.body);
        g.fillRoundedRectangle (clipBounds.toFloat(), juce::jmin (PT::cornerRadius + 1.0f, 6.0f));

        if (nameBarHeight > 0)
        {
            g.setColour (colours.bar);
            g.fillRoundedRectangle (clipBounds.withHeight (nameBarHeight).toFloat(), 2.0f);
            g.fillRect (clipBounds.withHeight (nameBarHeight).withTrimmedTop (nameBarHeight / 2).toFloat());
        }

        // MIDI clips: each note as a small bar, pitch mapped over the
        // clip's own note range (a mini piano roll, as PT draws them).
        if (auto* midiClip = dynamic_cast<te::MidiClip*> (clip))
        {
            auto& notes = midiClip->getSequence().getNotes();
            int lo = 127, hi = 0;

            for (auto* n : notes)
            {
                lo = juce::jmin (lo, n->getNoteNumber());
                hi = juce::jmax (hi, n->getNoteNumber());
            }

            auto area = contentBounds.reduced (2, 3).withTrimmedTop (nameBarHeight > 0 ? 0 : 12);
            auto range = juce::jmax (1, hi - lo + 1);
            auto noteHeight = juce::jlimit (1.0f, 12.0f, (float) area.getHeight() / (float) range);

            g.setColour (drawColour);

            for (auto* n : notes)
            {
                auto t1 = midiClip->getTimeOfContentBeat (n->getStartBeat()).inSeconds();
                auto t2 = midiClip->getTimeOfContentBeat (n->getEndBeat()).inSeconds();
                auto x1 = (float) view.timeToX (t1);
                auto x2 = juce::jmax (x1 + 1.0f, (float) view.timeToX (t2));
                auto y = (float) area.getBottom() - (float) (n->getNoteNumber() - lo + 1) * ((float) area.getHeight() / (float) range);

                juce::Rectangle<float> r (x1, y, x2 - x1, noteHeight);
                r = r.getIntersection (clipBounds.toFloat());

                if (! r.isEmpty())
                    g.fillRect (r);
            }
        }

        // Real waveform, not a solid block, once the thumbnail's ready.
        if (auto it = thumbnails.find (clip); it != thumbnails.end())
        {
            auto& thumb = *it->second;

            if (thumb.getTotalLength() > 0.0)
            {
                // The portion of the *source file* this clip currently
                // shows -- not always the whole file, once it's been
                // trimmed (offset moves, and/or the visible length changes).
                auto pos = clip->getPosition();
                auto sourceStart = pos.offset.inSeconds();
                auto sourceEnd = sourceStart + pos.time.getLength().inSeconds();

                g.setColour (drawColour);
                // Scaled by the clip's gain, so clip-gain changes show.
                // And by the waveform zoom (View: taller waveforms, the audio untouched).
                auto zoom = (audioClip != nullptr ? juce::jlimit (0.0f, 4.0f, audioClip->getGain()) : 1.0f) * TimelineMetrics::waveformZoom;

                // With a clip gain line, the waveform follows it (4 px columns).
                std::vector<ClipGainLine::Point> gainPoints;

                if (audioClip != nullptr)
                    if (auto* line = ClipGainLine::find (*audioClip))
                        gainPoints = line->getPoints();

                if (! gainPoints.empty())
                {
                    const auto area = contentBounds.reduced (1);
                    const auto perPixel = (sourceEnd - sourceStart) / juce::jmax (1, area.getWidth());

                    for (int x = area.getX(); x < area.getRight(); x += 4)
                    {
                        const int w = juce::jmin (4, area.getRight() - x);
                        const auto s0 = sourceStart + (x - area.getX()) * perPixel, s1 = s0 + w * perPixel;
                        const auto lineGain = juce::Decibels::decibelsToGain (ClipGainLine::Plugin::dbAt (gainPoints, (s0 + s1) * 0.5));
                        thumb.drawChannels (g, area.withX (x).withWidth (w),
                                            te::TimeRange (te::TimePosition::fromSeconds (s0), te::TimePosition::fromSeconds (s1)),
                                            juce::jlimit (0.0f, 4.0f * TimelineMetrics::maxWaveformZoom, zoom * lineGain));
                    }
                }
                else
                {
                    thumb.drawChannels (g, contentBounds.reduced (1),
                                         te::TimeRange (te::TimePosition::fromSeconds (sourceStart),
                                                         te::TimePosition::fromSeconds (sourceEnd)),
                                         zoom);
                }
            }
        }

        // Clip gain line: the clip's gain over time (flat at 0 dB until it has points).
        if (audioClip != nullptr && state.showClipGainLines)
        {
            const auto area = contentBounds.toFloat().reduced (1.0f, 3.0f);
            auto dbToY = [&] (float db)
            {
                return area.getBottom() - (db - ClipGainLine::minDb) / (ClipGainLine::maxDb - ClipGainLine::minDb) * area.getHeight();
            };

            std::vector<ClipGainLine::Point> points;

            if (auto* line = ClipGainLine::find (*audioClip))
                points = line->getPoints();

            juce::Path path;
            path.startNewSubPath (area.getX(), dbToY (ClipGainLine::Plugin::dbAt (points, ClipGainLine::editToSource (*audioClip, view.xToTime ((int) area.getX())))));

            for (auto& p : points)
                path.lineTo ((float) view.timeToX (ClipGainLine::sourceToEdit (*audioClip, p.time)), dbToY (p.db));

            path.lineTo (area.getRight(), dbToY (ClipGainLine::Plugin::dbAt (points, ClipGainLine::editToSource (*audioClip, view.xToTime ((int) area.getRight())))));

            juce::Graphics::ScopedSaveState clipToClip (g);
            g.reduceClipRegion (contentBounds);
            g.setColour (juce::Colour (0xff7fe0a0));
            g.strokePath (path, juce::PathStrokeType (1.5f));

            for (auto& p : points)
                g.fillRect (juce::Rectangle<float> (6.0f, 6.0f).withCentre ({ (float) view.timeToX (ClipGainLine::sourceToEdit (*audioClip, p.time)), dbToY (p.db) }));
        }

        // Warp markers: amber lines with a handle under the name bar (the
        // ends, which hold the file's start and end, aren't drawn).
        if (audioClip != nullptr && WarpMarkers::isOn (*audioClip))
        {
            const auto markers = WarpMarkers::getMarkers (*audioClip);
            g.setColour (juce::Colour (0xffffb24a));

            // The clip plays the copy its markers want (after an undo, say).
            if (WarpMarkers::getRenderFile (*audioClip).getFileName() != audioClip->getSourceFileReference().getFile().getFileName())
                juce::MessageManager::callAsync ([cp = te::Clip::Ptr (audioClip)]
                {
                    if (auto* ac = dynamic_cast<te::AudioClipBase*> (cp.get()); ac != nullptr && ac->getTrack() != nullptr)
                        WarpMarkers::sync (*ac);
                });

            for (int m = 1; m < (int) markers.size() - 1; ++m)
            {
                const auto x = (float) view.timeToX (WarpMarkers::warpToEditTime (*audioClip, markers[(size_t) m].warp));

                if (x < (float) contentBounds.getX() || x > (float) contentBounds.getRight())
                    continue;

                g.fillRect (x - 0.5f, (float) contentBounds.getY(), 1.0f, (float) contentBounds.getHeight());
                juce::Path handle;
                handle.addTriangle (x - 4.0f, (float) contentBounds.getY(), x + 4.0f, (float) contentBounds.getY(), x, (float) contentBounds.getY() + 6.0f);
                g.fillPath (handle);
            }

            g.setFont (juce::Font (juce::FontOptions (9.0f, juce::Font::bold)));
            g.drawText (WarpMarkers::isRendering (*audioClip) ? "WARPING..." : "WARP", contentBounds.reduced (4, 2).removeFromBottom (11),
                        juce::Justification::bottomRight);

            if (WarpMarkers::isRendering (*audioClip))
                juce::Timer::callAfterDelay (300, [sp = juce::Component::SafePointer<TrackRow> (this)] { if (sp != nullptr) sp->repaint(); });
        }

        // Fades: a shaded ramp over the part of the clip being faded, with
        // the fade line on top -- how PT shows a clip fade.
        if (audioClip != nullptr)
        {
            auto area = clipBounds.toFloat().reduced (1.0f);
            auto fadeInPx  = (float) (audioClip->getFadeIn().inSeconds()  * view.pixelsPerSecond);
            auto fadeOutPx = (float) (audioClip->getFadeOut().inSeconds() * view.pixelsPerSecond);

            if (fadeInPx > 1.0f)
            {
                juce::Path p;
                p.addTriangle (area.getX(), area.getY(), area.getX(), area.getBottom(), area.getX() + fadeInPx, area.getY());
                g.setColour (juce::Colours::black.withAlpha (0.35f));
                g.fillPath (p);
                g.setColour (juce::Colours::white.withAlpha (0.8f));
                g.drawLine (area.getX(), area.getBottom(), area.getX() + fadeInPx, area.getY(), 1.5f);
            }

            if (fadeOutPx > 1.0f)
            {
                juce::Path p;
                p.addTriangle (area.getRight(), area.getY(), area.getRight(), area.getBottom(), area.getRight() - fadeOutPx, area.getY());
                g.setColour (juce::Colours::black.withAlpha (0.35f));
                g.fillPath (p);
                g.setColour (juce::Colours::white.withAlpha (0.8f));
                g.drawLine (area.getRight() - fadeOutPx, area.getY(), area.getRight(), area.getBottom(), 1.5f);
            }
        }

        if (audioClip != nullptr)
        {
            auto badge = gainBadgeBounds (*clip);
            auto db = audioClip->getGainDB();

            // At 0 dB only while the mouse is over the clip (it's the handle to drag
            // its gain), rather than "0.0 dB" on every clip.
            if (! badge.isEmpty() && (std::abs (db) >= 0.05f || clip->itemID == hoveredClip))
            {
                g.setColour (juce::Colours::black.withAlpha (0.55f));
                g.fillRoundedRectangle (badge.toFloat(), 2.0f);
                g.setColour (std::abs (db) < 0.05f ? juce::Colours::white.withAlpha (0.6f) : juce::Colours::white);
                g.setFont (juce::Font (juce::FontOptions (9.5f)));
                g.drawText ((db > 0.0f ? "+" : "") + juce::String (db, 1) + " dB", badge, juce::Justification::centred);
            }
        }

        // A clip group's members: a light frame and a corner tab.
        if (TrackGroups::getClipGroup (*clip).isNotEmpty())
        {
            g.setColour (juce::Colours::white.withAlpha (0.55f));
            g.drawRoundedRectangle (clipBounds.toFloat().reduced (1.5f), 3.0f, 1.0f);
            auto tab = juce::Rectangle<float> ((float) clipBounds.getRight() - 14.0f, (float) clipBounds.getBottom() - 12.0f, 12.0f, 10.0f);
            g.fillRoundedRectangle (tab, 2.0f);
            g.setColour (juce::Colours::black);
            g.setFont (juce::Font (juce::FontOptions (8.5f, juce::Font::bold)));
            g.drawText ("G", tab, juce::Justification::centred);
        }

        if (clip->itemID == state.selectedClipID)
        {
            g.setColour (juce::Colours::white);
            g.drawRoundedRectangle (clipBounds.toFloat().reduced (1.0f), 3.0f, 2.0f);
        }
        else
        {
            g.setColour (juce::Colours::black.withAlpha (0.3f));
            g.drawRoundedRectangle (clipBounds.toFloat().reduced (0.5f), 3.0f, 1.0f);
        }

        // A small dark name badge in the top-left corner, like PT's clips --
        // or, SoundCraft style, the name in bold on the clip's own name bar.
        if (nameBarHeight > 0)
        {
            g.setColour (juce::Colour (0xff0c0c0c));
            g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)));
            // (An alias -- its edits shared with its copies -- is marked.)
            g.drawText ((clip->isLinked() ? juce::String (juce::CharPointer_UTF8 ("\xe2\x87\x84 ")) : juce::String()) + clip->getName(),
                        clipBounds.withHeight (nameBarHeight).reduced (4, 0), juce::Justification::centredLeft, true);
        }

        auto badge = nameBarHeight > 0 ? juce::Rectangle<int>()
                                       : clipBounds.withHeight (14).withWidth (juce::jmin (clipBounds.getWidth() - 4, 110)).translated (2, 2);

        if (badge.getWidth() > 10)
        {
            g.setColour (juce::Colours::black.withAlpha (0.55f));
            g.fillRoundedRectangle (badge.toFloat(), 2.0f);
            g.setColour (juce::Colours::white);
            g.setFont (juce::Font (juce::FontOptions (10.0f)));
            g.drawText (clip->getName(), badge.reduced (3, 0), juce::Justification::centredLeft, true);
        }

        // Clip FX: an "FX" tag in the top-right corner (dim when all bypassed).
        if (auto* fxList = clip->getPluginList(); fxList != nullptr && fxList->size() > 0 && clipBounds.getWidth() > 40)
        {
            bool anyOn = false;

            for (auto* p : *fxList)
                anyOn = anyOn || p->isEnabled();

            auto tag = juce::Rectangle<int> (clipBounds.getRight() - 22, clipBounds.getY() + 2, 20, 14);
            g.setColour (anyOn ? PT::insertActive : PT::insertBypassed);
            g.fillRoundedRectangle (tag.toFloat(), 2.0f);
            g.setColour (juce::Colours::white);
            g.setFont (juce::Font (juce::FontOptions (9.5f, juce::Font::bold)));
            g.drawText ("FX", tag, juce::Justification::centred);
        }
    }

    if (state.isShowingAutomation (track.itemID))
        paintVolumeAutomation (g);

    // While recording: the take forming as it comes in -- a red region from
    // where it started, the waveform drawn from Tracktion's recording
    // thumbnail (MIDI: the region alone), as every DAW shows it.
    if (auto& transport = edit.getTransport(); transport.isRecording())
    {
        for (auto* input : edit.getAllInputDevices())
        {
            if (! input->isRecording (track.itemID))
                continue;

            const auto file = input->getRecordingFile (track.itemID);
            auto thumb = file != juce::File() ? edit.engine.getRecordingThumbnailManager().getThumbnailFor (file) : nullptr;
            const double start = thumb != nullptr ? thumb->punchInTime.inSeconds() : transport.getTimeWhenStarted().inSeconds();
            const double length = thumb != nullptr ? thumb->thumb->getTotalLength() : 0.0;
            double end = juce::jmax (start + length, transport.getPosition().inSeconds());

            if (transport.looping.get())   // (loop recording: the pass in progress, inside the loop)
                end = juce::jmin (end, transport.getLoopRange().getEnd().inSeconds());

            const int x1 = juce::jmax (timelineArea.getX(), view.timeToX (start));
            const int x2 = juce::jmin (timelineArea.getRight(), view.timeToX (end));

            if (x2 <= x1)
                continue;

            auto region = juce::Rectangle<int>::leftTopRightBottom (x1, timelineArea.getY() + 1, x2, timelineArea.getBottom() - 1);
            g.setColour (juce::Colour (0xff7a1d18).withAlpha (0.92f));
            g.fillRect (region);
            g.setColour (juce::Colour (0xffff5a4a));
            g.drawRect (region, 1);
            g.fillRect (region.withHeight (juce::jmin (14, region.getHeight())));
            g.setColour (juce::Colours::white);
            g.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)));
            g.drawText ("Recording", region.withHeight (14).reduced (4, 0), juce::Justification::centredLeft, true);

            // MIDI: the notes as they're played, each back from the playhead by
            // how long ago it arrived (held notes reach the playhead).
            if (auto* midiIn = dynamic_cast<te::MidiInputDevice*> (&input->owner))
            {
                const auto notes = LiveMidiTake::get().notesFrom (*midiIn);
                int lo = 127, hi = 0;

                for (auto& n : notes)
                {
                    lo = juce::jmin (lo, n.number);
                    hi = juce::jmax (hi, n.number);
                }

                if (! notes.empty())
                {
                    if (hi - lo < 12)   // (a few notes: not each the lane's full height)
                    {
                        lo = juce::jmax (0, (lo + hi) / 2 - 6);
                        hi = lo + 12;
                    }

                    const auto lane = region.withTrimmedTop (16).reduced (0, 2).toFloat();
                    const float rowHeight = lane.getHeight() / (float) (hi - lo + 1);
                    const double nowMs = juce::Time::getMillisecondCounterHiRes(), position = transport.getPosition().inSeconds();
                    juce::Graphics::ScopedSaveState s (g);
                    g.reduceClipRegion (region);

                    for (auto& n : notes)
                    {
                        const double t1 = position - (nowMs - n.onMs) / 1000.0;
                        const double t2 = n.offMs < 0.0 ? position : position - (nowMs - n.offMs) / 1000.0;
                        const float nx1 = (float) view.timeToX (t1);
                        const float nx2 = juce::jmax (nx1 + 2.0f, (float) view.timeToX (t2));
                        const float ny = lane.getY() + (float) (hi - n.number) * rowHeight;
                        g.setColour (juce::Colour (0xffffd2c8).withAlpha (0.55f + 0.45f * n.velocity));
                        g.fillRoundedRectangle ({ nx1, ny, nx2 - nx1, juce::jmax (2.0f, rowHeight - 1.0f) }, 1.0f);
                    }
                }
            }

            if (thumb != nullptr && length > 0.0)
            {
                // The thumbnail runs from the punch-in; drawn at the timeline's scale.
                const int tx1 = view.timeToX (start), tx2 = view.timeToX (start + length);
                juce::Graphics::ScopedSaveState s (g);
                g.reduceClipRegion (region);
                g.setColour (juce::Colours::white.withAlpha (0.9f));
                thumb->thumb->drawChannels (g, juce::Rectangle<int>::leftTopRightBottom (tx1, region.getY() + 15, tx2, region.getBottom() - 1),
                                            0.0, length, 1.0f);
            }
        }
    }

    // Time selection (Select tool) -- a translucent band across the tracks
    // it covers, like PT's selection highlight.
    if (! state.timeSelection.isEmpty() && state.selectionCovers (track.itemID))
    {
        auto x1 = view.timeToX (state.timeSelection.getStart().inSeconds());
        auto x2 = view.timeToX (state.timeSelection.getEnd().inSeconds());
        g.setColour (PT::selectionFill);
        g.fillRect (juce::Rectangle<int>::leftTopRightBottom (x1, timelineArea.getY(), x2, timelineArea.getBottom()));
    }

    // Playhead -- RulerBar draws a small flag marker at the top; this is
    // the full vertical line through every track's clip lane. Drawn per
    // row (rather than as one line owned by the parent panel) so it
    // paints on top of this row's own clips without fighting JUCE's
    // parent-then-children paint order.
    auto playheadX = view.timeToX (edit.getTransport().getPosition().inSeconds());

    if (playheadX >= timelineArea.getX() && playheadX <= timelineArea.getRight())
    {
        g.setColour (juce::Colours::yellow.withAlpha (0.8f));
        g.drawVerticalLine (playheadX, (float) timelineArea.getY(), (float) timelineArea.getBottom());
    }
}

juce::Rectangle<int> TrackListPanel::TrackRow::boundsForClip (te::Clip& clip) const
{
    auto range = clip.getEditTimeRange();
    auto x = view.timeToX (range.getStart().inSeconds());
    auto w = juce::jmax (2, juce::roundToInt (range.getLength().inSeconds() * view.pixelsPerSecond));
    return { x, timelineArea.getY() + 2, w, timelineArea.getHeight() - 4 };
}

te::Clip* TrackListPanel::TrackRow::findClipAt (juce::Point<int> localPos) const
{
    for (auto* clip : track.getClips())
        if (boundsForClip (*clip).contains (localPos))
            return clip;

    return nullptr;
}

juce::Rectangle<int> TrackListPanel::TrackRow::gainBadgeBounds (te::Clip& clip) const
{
    auto bounds = boundsForClip (clip);

    if (bounds.getWidth() < 60 || dynamic_cast<te::AudioClipBase*> (&clip) == nullptr)
        return {};

    return { bounds.getX() + edgeHitZonePixels + 2, bounds.getBottom() - 14, 46, 12 };
}

void TrackListPanel::mouseDoubleClick (const juce::MouseEvent&)
{
    // Only empty space reaches the panel itself -- rows take their own clicks.
    if (onAddTracks)
        onAddTracks();
}

void TrackListPanel::TrackRow::mouseDoubleClick (const juce::MouseEvent& e)
{
    // Double-click a MIDI clip to edit its notes (a Drummer region: the Drummer).
    if (auto* midiClip = dynamic_cast<te::MidiClip*> (findClipAt (e.getPosition())))
    {
        if (Drummer::isDrummerClip (*midiClip))
            Drummer::showEditor (*midiClip);
        else if (SessionPlayers::isPlayerClip (*midiClip))
            SessionPlayers::showEditor (*midiClip);
        else
            MidiEditor::open (*midiClip);

        return;
    }

    if (auto* clip = findClipAt (e.getPosition()))
    {
        if (Subprojects::isSubproject (*clip) && ! gainBadgeBounds (*clip).contains (e.getPosition()))
        {
            if (auto& open = Subprojects::openHandler())
                open (Subprojects::sourceOf (*clip));   // (its session, in a tab)

            return;
        }

        if (gainBadgeBounds (*clip).contains (e.getPosition()))
        {
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (clip))
                ac->setGainDB (0.0f);
        }
        else if (auto* ac = dynamic_cast<te::AudioClipBase*> (clip);
                 ac != nullptr && WarpMarkers::isOn (*ac) && state.tool == AtijEdit::Tool::grab)
        {
            // Warped clip: a double-click drops a warp marker there.
            edit.getUndoManager().beginNewTransaction ("Add Warp Marker");
            WarpMarkers::addAt (*ac, view.xToTime (e.getPosition().x));
            WarpMarkers::sync (*ac);
            repaint();
        }
    }
}

// The parameter the track's automation lane shows: volume, pan, or any
// plugin parameter (see AtijEdit::State::laneKeys).
te::AutomatableParameter* TrackListPanel::TrackRow::getVolumeParam() const
{
    auto key = state.getLaneKey (track.itemID);

    if (auto vp = track.getVolumePlugin())
    {
        if (key == "vol") return vp->volParam.get();
        if (key == "pan") return vp->panParam.get();
    }

    if (key.containsChar ('/'))
    {
        auto pluginID = key.upToFirstOccurrenceOf ("/", false, false);
        auto paramID = key.fromFirstOccurrenceOf ("/", false, false);

        for (auto* p : track.pluginList)
            if (p->itemID.toString() == pluginID)
                for (auto* param : p->getAutomatableParameters())
                    if (param->paramID == paramID)
                        return param;
    }

    return nullptr;
}

juce::String TrackListPanel::TrackRow::getLaneName() const
{
    auto key = state.getLaneKey (track.itemID);

    if (key == "vol") return "Volume";
    if (key == "pan") return "Pan";

    if (auto* param = getVolumeParam())
        return param->getParameterName() + "  (" + param->getPlugin()->getName() + ")";

    return {};
}

void TrackListPanel::TrackRow::showFxMenu()
{
    auto inserts = PluginHosting::getInserts (track);

    if (inserts.isEmpty())
    {
        PluginHosting::browseForInsert (track);
        return;
    }

    enum { addId = 1, bypassAllId, insertMenuId, openBase = 100, bypassBase = 200, removeBase = 300 };

    juce::PopupMenu menu;
    menu.addSectionHeader ("Inserts on \"" + track.getName() + "\"");

    bool allBypassed = true;

    for (int i = 0; i < inserts.size(); ++i)
    {
        auto* p = inserts.getUnchecked (i);
        allBypassed = allBypassed && ! p->isEnabled();

        juce::PopupMenu sub;
        sub.addItem (openBase + i, "Open Plugin Window");
        sub.addItem (bypassBase + i, "Bypass", true, ! p->isEnabled());
        sub.addSeparator();
        sub.addItem (removeBase + i, "Remove");
        menu.addSubMenu (juce::String (i + 1) + ".  " + p->getName() + (p->isEnabled() ? "" : "   (bypassed)"), sub);
    }

    menu.addSeparator();
    menu.addItem (addId, "Add FX  (search / browse)...");
    menu.addItem (insertMenuId, "Insert Menu  (plugins, sends, busses)...");
    menu.addItem (bypassAllId, "Bypass All", true, allBypassed);

    juce::Array<te::Plugin::Ptr> held;

    for (auto* p : inserts)
        held.add (p);

    juce::Component::SafePointer<TrackRow> safeThis (this);

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&fxButton),
                        [safeThis, held, allBypassed] (int result)
    {
        if (safeThis == nullptr || result == 0)
            return;

        auto& row = *safeThis;

        if (result == addId)
        {
            PluginHosting::browseForInsert (row.track);
        }
        else if (result == insertMenuId)
        {
            PluginHosting::showInsertMenu (row.track, row.fxButton);
        }
        else if (result == bypassAllId)
        {
            row.edit.getUndoManager().beginNewTransaction (allBypassed ? "Enable All Inserts" : "Bypass All Inserts");

            for (auto& p : held)
                p->setEnabled (allBypassed);
        }
        else if (result >= removeBase && result < removeBase + held.size())
        {
            PluginHosting::remove (*held[result - removeBase]);
        }
        else if (result >= bypassBase && result < bypassBase + held.size())
        {
            auto& p = *held[result - bypassBase];
            row.edit.getUndoManager().beginNewTransaction (p.isEnabled() ? "Bypass " + p.getName() : "Enable " + p.getName());
            p.setEnabled (! p.isEnabled());
        }
        else if (result >= openBase && result < openBase + held.size())
        {
            PluginHosting::toggleWindow (*held[result - openBase]);
        }

        row.refresh();
    });
}

void TrackListPanel::TrackRow::showLaneMenu()
{
    auto current = state.getLaneKey (track.itemID);
    juce::StringArray keys { "", "vol", "pan" };

    juce::PopupMenu menu;
    menu.addSectionHeader ("Track view");
    menu.addItem (1, "Clips", true, current.isEmpty());
    menu.addItem (2, "Volume automation", true, current == "vol");
    menu.addItem (3, "Pan automation", true, current == "pan");

    // Stereo width and the dual pan knobs (StereoPan.h) -- made when first picked.
    if (track.getVolumePlugin() != nullptr)
    {
        auto* stereo = StereoPan::find (track);
        auto stereoKey = [stereo] (te::AutomatableParameter::Ptr p, const char* placeholder)
        {
            return stereo != nullptr && p != nullptr ? stereo->itemID.toString() + "/" + p->paramID : juce::String (placeholder);
        };

        const juce::String widthKey = stereoKey (stereo != nullptr ? stereo->widthParam : nullptr, "stereo:width"),
                           leftKey  = stereoKey (stereo != nullptr ? stereo->leftParam  : nullptr, "stereo:left"),
                           rightKey = stereoKey (stereo != nullptr ? stereo->rightParam : nullptr, "stereo:right");
        keys.add (widthKey);  menu.addItem (keys.size(), "Stereo Width automation", true, current == widthKey);
        keys.add (leftKey);   menu.addItem (keys.size(), "Left Pan automation (Dual Pan)", true, current == leftKey);
        keys.add (rightKey);  menu.addItem (keys.size(), "Right Pan automation (Dual Pan)", true, current == rightKey);
    }

    // Every insert's parameters -- the ones that already have automation
    // are marked, so they're easy to find again.
    bool anyInserts = false;

    for (auto* plugin : PluginHosting::getInserts (track))
    {
        juce::PopupMenu params;

        for (auto* param : plugin->getAutomatableParameters())
        {
            auto key = plugin->itemID.toString() + "/" + param->paramID;
            keys.add (key);
            params.addItem (keys.size(), param->getParameterName() + (param->getCurve().getNumPoints() > 0 ? "   *" : ""),
                            true, key == current);
        }

        if (params.getNumItems() > 0)
        {
            if (! anyInserts)
                menu.addSeparator();

            anyInserts = true;
            menu.addSubMenu (plugin->getName(), params);
        }
    }

    // PT's automation modes, per track.
    enum { modeBase = 10000 };
    const std::pair<te::AutomationMode, const char*> modes[] =
    {
        { te::AutomationMode::read,  "Read  (play automation back)" },
        { te::AutomationMode::touch, "Touch  (write while a control is held)" },
        { te::AutomationMode::latch, "Latch  (write from the first touch until stop)" },
        { te::AutomationMode::write, "Write  (write everything from play)" },
    };

    // Reusable shapes for the lane on show (AutomationItems.h).
    if (auto* shown = getVolumeParam())
    {
        menu.addSeparator();
        AutomationItems::addMenu (menu, *shown, state.timeSelection);
    }

    menu.addSeparator();
    menu.addSectionHeader ("Automation mode");

    for (int i = 0; i < (int) std::size (modes); ++i)
        menu.addItem (modeBase + i, modes[i].second, true, track.automationMode.get() == modes[i].first);

    juce::Component::SafePointer<TrackRow> sp (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (viewButton), [sp, keys, modes] (int result)
    {
        if (sp == nullptr || result == 0)
            return;

        if (result >= modeBase)
            sp->track.automationMode.setValue (modes[result - modeBase].first, nullptr);
        else if (juce::isPositiveAndBelow (result - 1, keys.size()))
        {
            auto key = keys[result - 1];

            // A stereo lane on a track that has no stereo stage yet: make it (Dual
            // Pan for its knobs' lanes), then show the real parameter's lane.
            if (key.startsWith ("stereo:"))
            {
                sp->track.edit.getUndoManager().beginNewTransaction ("Stereo Automation");

                if (key != "stereo:width")
                    StereoPan::setMode (sp->track, StereoPan::Mode::dualPan, false);

                if (auto* stereo = StereoPan::findOrCreate (sp->track))
                {
                    auto param = key == "stereo:width" ? stereo->widthParam : key == "stereo:left" ? stereo->leftParam : stereo->rightParam;
                    key = stereo->itemID.toString() + "/" + param->paramID;
                }
            }

            sp->state.setLaneKey (sp->track.itemID, key);
        }

        sp->refresh();
        sp->repaint();
    });
}

float TrackListPanel::TrackRow::yToParamValue (int y) const
{
    auto* param = getVolumeParam();
    auto range = param != nullptr ? param->getValueRange() : juce::Range<float> (0.0f, 1.0f);
    auto lane = timelineArea.reduced (0, 4);
    auto proportion = 1.0f - juce::jlimit (0.0f, 1.0f, (float) (y - lane.getY()) / (float) juce::jmax (1, lane.getHeight()));
    return range.getStart() + proportion * range.getLength();
}

int TrackListPanel::TrackRow::paramValueToY (float value) const
{
    auto* param = getVolumeParam();
    auto range = param != nullptr ? param->getValueRange() : juce::Range<float> (0.0f, 1.0f);
    auto lane = timelineArea.reduced (0, 4);
    auto proportion = (value - range.getStart()) / juce::jmax (0.0001f, range.getLength());
    return lane.getBottom() - juce::roundToInt (proportion * lane.getHeight());
}

int TrackListPanel::TrackRow::findAutomationPointAt (juce::Point<int> pos) const
{
    if (auto* param = getVolumeParam())
    {
        auto& curve = param->getCurve();

        for (int i = 0; i < curve.getNumPoints(); ++i)
        {
            auto p = curve.getPoint (i);
            auto x = view.timeToX (te::toTime (p.time, edit.tempoSequence).inSeconds());

            if (std::abs (x - pos.x) <= 5 && std::abs (paramValueToY (p.value) - pos.y) <= 5)
                return i;
        }
    }

    return -1;
}

void TrackListPanel::TrackRow::paintVolumeAutomation (juce::Graphics& g)
{
    auto* param = getVolumeParam();

    if (param == nullptr)
        return;

    // Dim the clips so the automation line reads clearly on top of them.
    g.setColour (PT::timelineBg.withAlpha (0.55f));
    g.fillRect (timelineArea);

    // Lane label (and the track's automation mode when it records), and for
    // pan a faint centre line with L / R at the edges.
    const bool isPan = state.getLaneKey (track.itemID) == "pan";
    auto mode = track.automationMode.get();
    g.setColour (PT::textDimmed);
    g.setFont (juce::Font (juce::FontOptions (10.0f)));
    g.drawText (getLaneName(), timelineArea.reduced (4, 2).removeFromTop (12), juce::Justification::topRight);

    if (mode != te::AutomationMode::read)
    {
        g.setColour (PT::recordLit);
        g.drawText (mode == te::AutomationMode::touch ? "TOUCH" : mode == te::AutomationMode::latch ? "LATCH" : "WRITE",
                    timelineArea.reduced (4, 2).removeFromTop (12).translated (0, 12), juce::Justification::topRight);
    }

    if (isPan)
    {
        g.setColour (PT::gridLine);
        g.drawHorizontalLine (paramValueToY (0.0f), (float) timelineArea.getX(), (float) timelineArea.getRight());
        g.setColour (PT::textDimmed);
        g.drawText ("L", timelineArea.getX() + 4, timelineArea.getBottom() - 14, 12, 12, juce::Justification::centredLeft);
        g.drawText ("R", timelineArea.getX() + 4, timelineArea.getY() + 2, 12, 12, juce::Justification::centredLeft);
    }

    auto& curve = param->getCurve();
    g.setColour (PT::automationLine);

    if (curve.getNumPoints() == 0)
    {
        // No automation yet: a flat line at the fader's current value.
        auto y = (float) paramValueToY (param->getCurrentValue());
        g.drawHorizontalLine ((int) y, (float) timelineArea.getX(), (float) timelineArea.getRight());
        return;
    }

    juce::Path line;
    auto firstX = (float) view.timeToX (te::toTime (curve.getPoint (0).time, edit.tempoSequence).inSeconds());
    line.startNewSubPath ((float) timelineArea.getX(), (float) paramValueToY (curve.getPoint (0).value));
    line.lineTo (firstX, (float) paramValueToY (curve.getPoint (0).value));

    for (int i = 0; i < curve.getNumPoints(); ++i)
    {
        auto p = curve.getPoint (i);
        const auto x = (float) view.timeToX (te::toTime (p.time, edit.tempoSequence).inSeconds());

        // A bent segment (its start point's curve): drawn from the curve itself, so it matches playback.
        if (i > 0 && curve.getPointCurve (i - 1) != 0.0f)
        {
            const auto t1 = te::toTime (curve.getPoint (i - 1).time, edit.tempoSequence).inSeconds();
            const auto t2 = te::toTime (p.time, edit.tempoSequence).inSeconds();
            const int steps = juce::jlimit (4, 64, (int) (x - line.getCurrentPosition().x) / 3);

            for (int k = 1; k < steps; ++k)
            {
                const auto t = t1 + (t2 - t1) * k / steps;
                line.lineTo ((float) view.timeToX (t), (float) paramValueToY (curve.getValueAt (te::TimePosition::fromSeconds (t), p.value)));
            }
        }

        line.lineTo (x, (float) paramValueToY (p.value));
    }

    line.lineTo ((float) timelineArea.getRight(), (float) paramValueToY (curve.getPoint (curve.getNumPoints() - 1).value));
    g.strokePath (line, juce::PathStrokeType (1.5f));

    for (int i = 0; i < curve.getNumPoints(); ++i)
    {
        auto p = curve.getPoint (i);
        auto x = (float) view.timeToX (te::toTime (p.time, edit.tempoSequence).inSeconds());
        g.fillRect (juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ x, (float) paramValueToY (p.value) }));
    }
}

bool TrackListPanel::TrackRow::automationMouseDown (const juce::MouseEvent& e)
{
    auto* param = getVolumeParam();

    if (param == nullptr)
        return false;

    auto& curve = param->getCurve();
    auto& um = edit.getUndoManager();
    auto index = findAutomationPointAt (e.getPosition());
    um.beginNewTransaction (e.mods.isAltDown() ? "Delete Automation Point" : "Automation");

    if (index >= 0 && e.mods.isAltDown())
    {
        curve.removePoint (index, &um);
        repaint();
        return true;
    }

    // Ctrl+Shift+drag between two points bends that segment (drag up or down);
    // a Ctrl+Shift+click straightens it.
    if (index < 0 && e.mods.isCommandDown() && e.mods.isShiftDown())
    {
        const auto t = view.xToTime (e.getPosition().x);

        for (int i = 0; i + 1 < curve.getNumPoints(); ++i)
        {
            const auto t1 = te::toTime (curve.getPoint (i).time, edit.tempoSequence).inSeconds();
            const auto t2 = te::toTime (curve.getPoint (i + 1).time, edit.tempoSequence).inSeconds();

            if (t >= t1 && t < t2)
            {
                const auto v1 = curve.getPoint (i).value, v2 = curve.getPoint (i + 1).value;
                const auto bend = te::getBezierPoint (t1, v1, t2, v2, 1.0);   // where a positive curve pulls it
                um.beginNewTransaction ("Automation Curve");
                bentSegment = i;
                curveAtDown = curve.getPointCurve (i);
                curveSign = bend.second >= (v1 + v2) * 0.5 ? 1.0f : -1.0f;
                dragMode = DragMode::automationCurve;
                dragStartMouseX = e.x;
                return true;
            }
        }

        return true;
    }

    if (index < 0)
    {
        auto t = juce::jmax (0.0, state.maybeSnap (edit, view.xToTime (e.getPosition().x)));
        index = curve.addPoint (te::EditPosition (te::TimePosition::fromSeconds (t)),
                                yToParamValue (e.getPosition().y), 0.0f, &um);
    }

    draggedPointIndex = index;
    dragMode = DragMode::automationPoint;
    repaint();
    return true;
}

TrackListPanel::TrackRow::DragMode TrackListPanel::TrackRow::hitTestEdge (te::Clip& clip, juce::Point<int> localPos) const
{
    auto bounds = boundsForClip (clip);

    if (! bounds.contains (localPos))
        return DragMode::none;

    if (dynamic_cast<te::AudioClipBase*> (&clip) != nullptr && localPos.y < bounds.getY() + fadeHandleHeight)
        return localPos.x < bounds.getCentreX() ? DragMode::fadeIn : DragMode::fadeOut;

    if (localPos.x <= bounds.getX() + edgeHitZonePixels)
        return DragMode::trimLeft;

    if (localPos.x >= bounds.getRight() - edgeHitZonePixels)
        return DragMode::trimRight;

    return DragMode::move;
}

void TrackListPanel::TrackRow::mouseDown (const juce::MouseEvent& e)
{
    if (meterArea.expanded (2).contains (e.getPosition()))
    {
        clipped = false; // clear the clip light
        repaint (meterArea);
        return;
    }

    if (takeLaneMouseDown (e))
        return;

    draggedClip = nullptr;
    dragMode = DragMode::none;
    dragTransactionNamed = false;

    // Any click on this row's own background -- header gaps or the
    // timeline lane, clip or empty space -- selects the track. Clicks on
    // an actual button/label/slider never reach here at all (those child
    // components intercept them first), so this can't misfire on a
    // button press.
    // On the header: Ctrl+click adds or removes the track, Shift+click picks
    // the run from the last one picked (Logic, Reaper). A plain click (or a
    // right-click) on a track that's already picked keeps the others -- to
    // drag them together or use the menu on them all; the click alone (no
    // drag) then picks just it, in mouseUp.
    const bool onHeader = ! timelineArea.contains (e.getPosition());
    keepSelectionUntilUp = false;

    if (onHeader && ! e.mods.isPopupMenu() && e.mods.isCommandDown())
    {
        auto& picked = state.selectedTracks;

        if (picked.isEmpty() && state.selectedTrackID.isValid())
            picked.add (state.selectedTrackID);

        if (picked.contains (track.itemID))
        {
            picked.removeFirstMatchingValue (track.itemID);

            if (state.selectedTrackID == track.itemID)
                state.selectedTrackID = picked.isEmpty() ? te::EditItemID() : picked.getLast();
        }
        else
        {
            picked.add (track.itemID);
            state.selectedTrackID = track.itemID;
        }

        getParentComponent()->repaint();
        return;
    }

    if (onHeader && ! e.mods.isPopupMenu() && e.mods.isShiftDown() && state.selectedTrackID.isValid())
    {
        auto order = te::getAudioTracks (edit);
        const int from = order.indexOf (dynamic_cast<te::AudioTrack*> (te::findTrackForID (edit, state.selectedTrackID)));
        const int to = order.indexOf (&track);

        if (from >= 0 && to >= 0)
        {
            state.selectedTracks.clearQuick();

            for (int i = juce::jmin (from, to); i <= juce::jmax (from, to); ++i)
                state.selectedTracks.add (order[i]->itemID);

            getParentComponent()->repaint();
            return;
        }
    }

    if (state.numSelectedTracks() > 1 && state.isTrackSelected (track.itemID) && (onHeader || e.mods.isPopupMenu()))
    {
        state.selectedTrackID = track.itemID;
        keepSelectionUntilUp = onHeader && ! e.mods.isPopupMenu();
    }
    else
    {
        state.selectOnlyTrack (track.itemID);
    }

    getParentComponent()->repaint();

    if (! timelineArea.contains (e.getPosition()) && e.mods.isPopupMenu())
    {
        showTrackMenu();
        return;
    }

    if (! timelineArea.contains (e.getPosition()))
    {
        // A drag on the header background or the name (buttons/sliders take
        // their own clicks) moves the track: reorders it, or into a stack.
        dragMode = DragMode::reorderTrack;
        return;
    }

    auto pos = e.getPosition();

    if (e.mods.isPopupMenu())
    {
        if (auto* clip = findClipAt (pos))
        {
            state.selectedClipID = clip->itemID;
            showClipMenu (*clip);
        }
        return;
    }

    if (state.isShowingAutomation (track.itemID)
         && state.tool != AtijEdit::Tool::zoom && state.tool != AtijEdit::Tool::select && state.tool != AtijEdit::Tool::scrub
         && automationMouseDown (e))
        return;

    const auto tool = smartToolAt (pos);

    switch (tool)
    {
        case AtijEdit::Tool::zoom:
            view.zoomAroundX (pos.x, e.mods.isAltDown() ? 0.5 : 2.0);
            return;

        case AtijEdit::Tool::select:
        {
            // Click = place the playhead (PT's edit cursor); drag = select
            // a time range. Clears any clip selection, like PT.
            auto t = juce::jmax (0.0, state.maybeSnap (edit, view.xToTime (pos.x)));
            selectAnchorSeconds = t;
            selectAnchorY = e.getEventRelativeTo (getParentComponent()).y;
            state.timeSelection = {};
            state.selectionTracks = { track.itemID };
            state.selectedClipID = {};
            dragMode = DragMode::selectRange;
            edit.getTransport().setPosition (te::TimePosition::fromSeconds (t));
            return;
        }

        case AtijEdit::Tool::grab:
        case AtijEdit::Tool::trim:
        {
            auto* clip = findClipAt (pos);
            state.selectedClipID = clip != nullptr ? clip->itemID : te::EditItemID();

            if (clip == nullptr)
                return;

            // Clip gain line: click on (or near) it to add a point and drag it,
            // drag a point, Alt+click a point to remove it.
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (clip); ac != nullptr && state.showClipGainLines && tool == AtijEdit::Tool::grab)
            {
                const auto bounds = boundsForClip (*clip);
                const auto area = bounds.toFloat().reduced (1.0f, 3.0f).withTrimmedTop (PT::clipHasNameBar() && bounds.getHeight() > 30 ? 14.0f : 0.0f);
                auto dbToY = [&] (float db) { return area.getBottom() - (db - ClipGainLine::minDb) / (ClipGainLine::maxDb - ClipGainLine::minDb) * area.getHeight(); };
                auto yToDb = [&] (float y) { return juce::jlimit (ClipGainLine::minDb, ClipGainLine::maxDb, ClipGainLine::minDb + (area.getBottom() - y) / area.getHeight() * (ClipGainLine::maxDb - ClipGainLine::minDb)); };

                std::vector<ClipGainLine::Point> points;
                auto* line = ClipGainLine::find (*ac);

                if (line != nullptr)
                    points = line->getPoints();

                // A point under the mouse?
                if (line != nullptr)
                    for (auto p : line->state)
                    {
                        const auto px = (float) view.timeToX (ClipGainLine::sourceToEdit (*ac, (double) p[ClipGainLine::timeProp]));
                        const auto py = dbToY ((float) p[ClipGainLine::dbProp]);

                        if (std::abs (px - (float) pos.x) <= 5.0f && std::abs (py - (float) pos.y) <= 5.0f)
                        {
                            edit.getUndoManager().beginNewTransaction (e.mods.isAltDown() ? "Remove Clip Gain Point" : "Clip Gain Line");

                            if (e.mods.isAltDown())
                            {
                                line->state.removeChild (p, &edit.getUndoManager());
                                repaint();
                                return;
                            }

                            draggedClip = clip;
                            draggedGainPoint = p;
                            dragMode = DragMode::gainPoint;
                            dragTransactionNamed = true;
                            return;
                        }
                    }

                // On the line: a new point there.
                const auto lineY = dbToY (ClipGainLine::Plugin::dbAt (points, ClipGainLine::editToSource (*ac, view.xToTime (pos.x))));

                if (std::abs (lineY - (float) pos.y) <= 5.0f && ! e.mods.isAltDown())
                {
                    edit.getUndoManager().beginNewTransaction ("Clip Gain Line");
                    draggedGainPoint = ClipGainLine::addPoint (*ac, view.xToTime (pos.x), yToDb ((float) pos.y));
                    draggedClip = clip;
                    dragMode = DragMode::gainPoint;
                    dragTransactionNamed = true;
                    repaint();
                    return;
                }
            }

            // A warped clip's marker: drag it to stretch the audio around it
            // (snaps to the grid in Grid mode), Alt+click removes it.
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (clip); ac != nullptr && tool == AtijEdit::Tool::grab)
            {
                if (auto index = WarpMarkers::markerNear (*ac, view.xToTime (pos.x), 1.0 / view.pixelsPerSecond); index >= 0)
                {
                    edit.getUndoManager().beginNewTransaction (e.mods.isAltDown() ? "Remove Warp Marker" : "Move Warp Marker");

                    if (e.mods.isAltDown())
                    {
                        WarpMarkers::remove (*ac, index);
                        WarpMarkers::sync (*ac);
                        repaint();
                        return;
                    }

                    draggedClip = clip;
                    warpMarkerIndex = index;
                    dragMode = DragMode::warpMarker;
                    dragTransactionNamed = true;
                    return;
                }
            }

            // Spot mode: a click asks where the clip should go.
            if (state.mode == AtijEdit::Mode::spot)
            {
                repaint();
                showSpotDialog (*clip);
                return;
            }

            draggedClip = clip;
            dragStartMouseX = pos.x;

            auto range = clip->getEditTimeRange();
            dragStartClipStart = range.getStart();
            dragStartClipOffset = clip->getPosition().getOffset();
            dragStartClipEnd = range.getEnd();

            // Edit groups: the matching clips on the group's other tracks
            // move / trim / change gain along with this one.
            dragPartners.clear();

            for (auto* p : TrackGroups::getEditPartners (*clip))
            {
                auto pr = p->getEditTimeRange();
                auto* pac = dynamic_cast<te::AudioClipBase*> (p);
                dragPartners.push_back ({ p, pr.getStart(), pr.getEnd(), p->getPosition().getOffset(),
                                          pac != nullptr ? pac->getGainDB() : 0.0f });
            }

            if (gainBadgeBounds (*clip).contains (pos))
            {
                if (auto* ac = dynamic_cast<te::AudioClipBase*> (clip))
                {
                    dragStartGainDb = ac->getGainDB();
                    dragMode = DragMode::clipGain;
                    return;
                }
            }

            if (tool == AtijEdit::Tool::grab)
            {
                dragMode = hitTestEdge (*clip, pos);
            }
            else
            {
                // Trim tool: anywhere in the clip trims whichever edge is nearer.
                auto bounds = boundsForClip (*clip);
                dragMode = pos.x < bounds.getCentreX() ? DragMode::trimLeft : DragMode::trimRight;
            }

            // Alt on an edge: TCE -- the audio stretches to the new length (pitch kept).
            tceTrim = e.mods.isAltDown() && dynamic_cast<te::WaveAudioClip*> (clip) != nullptr
                       && (dragMode == DragMode::trimLeft || dragMode == DragMode::trimRight);
            return;
        }

        case AtijEdit::Tool::scrub:
        {
            // Tracktion loops a short slice at the playhead while the user
            // is "dragging" it, so moving the playhead with the mouse is
            // heard as a scrub.
            auto& transport = edit.getTransport();
            transport.setUserDragging (true);
            transport.setPosition (te::TimePosition::fromSeconds (juce::jmax (0.0, view.xToTime (pos.x))));
            dragMode = DragMode::scrub;
            return;
        }
    }
}

void TrackListPanel::TrackRow::showTrackMenu()
{
    enum { renameId = 1, commentsId = 50, hideId = 51, duplicateId, insertBelowId, deleteId, defaultColourId, newStackId, leaveStackId, newGroupId, freezeId, saveTemplateId, bounceInPlaceId, newVcaId, polarityId, trackDelayId,
           colourBase = 100, heightBase = 200, moveToStackBase = 300, groupToggleBase = 400 };

    juce::PopupMenu colours;
    colours.addItem (defaultColourId, "Automatic", true, track.getColour().getAlpha() == 0);

    for (int i = 0; i < (int) std::size (PT::pickableTrackColours); ++i)
    {
        // A named entry with a colour swatch as its icon.
        auto swatch = std::make_unique<juce::DrawableRectangle>();
        swatch->setRectangle (juce::Rectangle<float> (0.0f, 0.0f, 14.0f, 14.0f));
        swatch->setFill (PT::pickableTrackColours[i]);

        juce::PopupMenu::Item item (PT::pickableTrackColourNames[i]);
        item.itemID = colourBase + i;
        item.image = std::move (swatch);
        item.isTicked = track.getColour() == PT::pickableTrackColours[i];
        colours.addItem (std::move (item));
    }

    juce::PopupMenu heights;
    auto currentHeight = TimelineMetrics::getTrackHeight (track.state);

    for (int i = 0; i < (int) std::size (TimelineMetrics::trackHeights); ++i)
        heights.addItem (heightBase + i, TimelineMetrics::trackHeights[i].name, true,
                         TimelineMetrics::trackHeights[i].pixels == currentHeight);

    juce::PopupMenu menu;
    menu.addSectionHeader (track.getName());
    menu.addItem (renameId, "Rename...");
    menu.addItem (commentsId, "Comments...");
    menu.addItem (hideId, "Hide Track (View > Show All Tracks brings it back)");
    menu.addSubMenu ("Colour", colours);
    menu.addSubMenu ("Height  (Ctrl+Up/Down)", heights);
    menu.addSeparator();
    // PT/Logic/Reaper's freeze: the track's audio through its inserts is
    // rendered to a file that plays instead, and the inserts stop using CPU.
    menu.addItem (freezeId, track.isFrozen (te::Track::individualFreeze) ? "Unfreeze Track" : "Freeze Track (render inserts, save CPU)");
    menu.addItem (bounceInPlaceId, "Bounce in Place (to a new track, this one muted)", ! track.getClips().isEmpty());
    menu.addSeparator();
    menu.addItem ("Pin Track (stays at the top while the others scroll)", true, TimelineMetrics::isPinned (track.state), [t = te::Track::Ptr (&track)]
    {
        t->edit.getUndoManager().beginNewTransaction (TimelineMetrics::isPinned (t->state) ? "Unpin Track" : "Pin Track");
        t->state.setProperty (TimelineMetrics::pinnedProperty, ! TimelineMetrics::isPinned (t->state), &t->edit.getUndoManager());
    });
    menu.addItem ("Spacer Below", true, TimelineMetrics::hasSpacerBelow (track.state), [t = te::Track::Ptr (&track)]
    {
        t->edit.getUndoManager().beginNewTransaction ("Track Spacer");
        t->state.setProperty (TimelineMetrics::spacerProperty, ! TimelineMetrics::hasSpacerBelow (t->state), &t->edit.getUndoManager());
    });
    menu.addSeparator();
    menu.addItem (polarityId, "Polarity Invert", true, TrackAlign::isInverted (track));
    menu.addItem (trackDelayId, "Track Delay... (" + TrackAlign::describeDelay (TrackAlign::getDelayMs (track)) + ")");
    menu.addSeparator();

    // Playlists (PT) / track alternatives (Logic): other versions of this track's clips.
    {
        te::AudioTrack::Ptr tp (&track);
        juce::PopupMenu lists, deleteMenu;
        const auto current = Playlists::getCurrentName (track);
        auto names = Playlists::getNames (track);

        for (auto& name : names)
        {
            lists.addItem (name, true, name == current, [tp, name]
            {
                tp->edit.getUndoManager().beginNewTransaction ("Switch Playlist");
                Playlists::switchTo (*tp, name);
            });

            if (name != current)
                deleteMenu.addItem (name, [tp, name]
                {
                    tp->edit.getUndoManager().beginNewTransaction ("Delete Playlist");
                    Playlists::remove (*tp, name);
                });
        }

        lists.addSeparator();
        lists.addItem ("New Playlist (empty)", [tp]
        {
            tp->edit.getUndoManager().beginNewTransaction ("New Playlist");
            Playlists::createNew (*tp, false);
        });
        lists.addItem ("Duplicate Playlist", [tp]
        {
            tp->edit.getUndoManager().beginNewTransaction ("Duplicate Playlist");
            Playlists::createNew (*tp, true);
        });
        lists.addItem ("Rename Playlist...", [tp, current]
        {
            auto* w = new juce::AlertWindow ("Rename Playlist", {}, juce::MessageBoxIconType::NoIcon);
            w->addTextEditor ("name", current);
            w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            w->enterModalState (true, juce::ModalCallbackFunction::create ([w, tp] (int r)
            {
                if (r == 1)
                {
                    tp->edit.getUndoManager().beginNewTransaction ("Rename Playlist");
                    Playlists::renameCurrent (*tp, w->getTextEditorContents ("name").trim());
                }
            }), true);
            focusAlertTextField (*w, "name");
        });
        lists.addSubMenu ("Delete Playlist", deleteMenu, deleteMenu.getNumItems() > 0);
        menu.addSubMenu ("Playlists (" + current + ")", lists);
        menu.addSeparator();
    }
    menu.addItem (saveTemplateId, "Save Track as Template...");
    menu.addItem (duplicateId, "Duplicate Track");
    menu.addItem (insertBelowId, "New Track Below");
    menu.addSeparator();

    // Track Stacks (Logic's summing / folder stacks, Reaper's folders): on
    // every picked track if this is one of them, else on this one.
    auto stacks = TrackStacks::getStacks (edit);
    juce::PopupMenu moveTo;
    juce::Array<te::Track*> targets;

    if (state.numSelectedTracks() > 1 && state.isTrackSelected (track.itemID))
        targets = TrackStacks::getTracks (edit, state.getSelectedTrackIDs());

    if (targets.isEmpty())
        targets.add (&track);

    const auto which = targets.size() > 1 ? juce::String (targets.size()) + " Selected Tracks" : juce::String ("Track");
    const bool anyStacked = std::any_of (targets.begin(), targets.end(), [] (te::Track* t) { return TrackStacks::getStack (*t) != nullptr; });

    for (int i = 0; i < stacks.size(); ++i)
        moveTo.addItem (moveToStackBase + i, stacks[i]->getName(), targets.size() > 1 || TrackStacks::getStack (track) != stacks[i]);

    // Groups (PT's mix groups): tick = this track is in it.
    auto groups = TrackGroups::getGroups (edit);
    juce::PopupMenu groupMenu;
    groupMenu.addItem (newGroupId, "New Group with This Track...");

    if (! groups.isEmpty())
        groupMenu.addSeparator();

    for (int i = 0; i < groups.size(); ++i)
        groupMenu.addItem (groupToggleBase + i, TrackGroups::getLetter (edit, groups[i]) + "  " + groups[i][TrackGroups::nameProp].toString(),
                           true, TrackGroups::contains (groups[i], track));

    menu.addSubMenu ("Groups", groupMenu);
    menu.addSeparator();
    menu.addItem (newStackId, "New Summing Stack from " + which + " (one bus: inserts, fader)");
    menu.addItem (newVcaId, "New Folder Stack from " + which + " (organise; a VCA fader, no summing)");
    menu.addSubMenu ("Move " + which + " to Stack", moveTo, ! stacks.isEmpty());
    menu.addItem (leaveStackId, "Remove " + which + " from Stack", anyStacked);
    menu.addSeparator();
    menu.addItem (deleteId, "Delete Track");

    juce::Component::SafePointer<TrackRow> sp (this);
    te::AudioTrack::Ptr trackPtr (&track);
    auto& ed = edit;
    juce::Array<te::Track::Ptr> targetPtrs;

    for (auto* t : targets)
        targetPtrs.add (t);

    // Align (AlignTools.h): the picked tracks against this one.
    {
        juce::Array<te::Track::Ptr> others;

        for (auto& t : targetPtrs)
            if (t.get() != &track && dynamic_cast<te::AudioTrack*> (t.get()) != nullptr)
                others.add (t);

        juce::PopupMenu align;
        te::Track::Ptr self (&track);
        align.addItem ("Phase Align " + (others.isEmpty() ? juce::String ("Selected Tracks") : juce::String (others.size()) + " Selected Track(s)")
                         + " to " + track.getName() + " (multi-mic drums, DI + amp)", ! others.isEmpty(), false, [self, others]
        {
            auto* reference = dynamic_cast<te::AudioTrack*> (self.get());
            juce::Array<te::AudioTrack*> list;

            for (auto& t : others)
                if (auto* at = dynamic_cast<te::AudioTrack*> (t.get()))
                    list.add (at);

            if (reference != nullptr)
                AlignTools::showPhaseAlignResult (reference->getName(), AlignTools::phaseAlign (*reference, list));
        });

        auto all = others;
        all.insert (0, self);

        for (auto [label, strength] : { std::pair { "Quantize Selected Tracks Together (drums, mics kept in phase)", 1.0 },
                                         std::pair { "Quantize Selected Tracks Together (50%)", 0.5 } })
            align.addItem (label, ! others.isEmpty(), false, [all, strength, &st = state, &ed = edit]
            {
                juce::Array<te::AudioTrack*> list;

                for (auto& t : all)
                    if (auto* at = dynamic_cast<te::AudioTrack*> (t.get()))
                        list.add (at);

                AlignTools::quantizeTogether (list, [&st, &ed] (double t) { return st.snap (ed, t); }, strength);
            });

        align.addSeparator();
        align.addItem (-1, "Ctrl+click track names to pick the others; Align to Guide is on a clip's menu", false);
        menu.addSeparator();
        menu.addSubMenu ("Align", align);
    }

    juce::Array<te::FolderTrack::Ptr> stackPtrs;

    for (auto* s : stacks)
        stackPtrs.add (s);

    menu.showMenuAsync (juce::PopupMenu::Options(), [sp, trackPtr, stackPtrs, groups, targetPtrs, &ed] (int result)
    {
        if (result == 0)
            return;

        if (result == saveTemplateId)
        {
            auto* w = new juce::AlertWindow ("Save Track as Template",
                                             "Its inserts and their settings, sends and output -- without the clips.\nTemplate name:",
                                             juce::MessageBoxIconType::NoIcon);
            w->addTextEditor ("name", trackPtr->getName());
            w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            w->enterModalState (true, juce::ModalCallbackFunction::create ([w, trackPtr] (int r)
            {
                auto name = w->getTextEditorContents ("name").trim();

                if (r == 1 && name.isNotEmpty())
                    if (auto res = Templates::saveTrack (*trackPtr, name); res.failed())
                        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Template", res.getErrorMessage());
            }), true);
            focusAlertTextField (*w, "name");
            return;
        }

        if (result == hideId)
        {
            TrackStacks::setHiddenTrack (*trackPtr, true);
            return;
        }

        if (result == commentsId)
        {
            TrackComments::showDialog (*trackPtr);
            return;
        }

        if (result == bounceInPlaceId)
        {
            if (auto error = TrackRender::bounceInPlace (*trackPtr); error.isNotEmpty())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Bounce in Place", error);

            return;
        }

        if (result == polarityId)
        {
            TrackAlign::setInverted (*trackPtr, ! TrackAlign::isInverted (*trackPtr));
            return;
        }

        if (result == trackDelayId)
        {
            TrackAlign::showDelayDialog (*trackPtr);
            return;
        }

        if (result == freezeId)
        {
            trackPtr->setFrozen (! trackPtr->isFrozen (te::Track::individualFreeze), te::Track::individualFreeze);
            return;
        }

        if (result == newGroupId)
        {
            GroupDialog::show (ed, {}, { trackPtr.get() });
            return;
        }

        if (result >= groupToggleBase && result < groupToggleBase + groups.size())
        {
            auto grp = groups[result - groupToggleBase];
            ed.getUndoManager().beginNewTransaction ("Group Membership");

            if (TrackGroups::contains (grp, *trackPtr)) TrackGroups::removeTrack (grp, *trackPtr);
            else                                        TrackGroups::addTrack (grp, *trackPtr);

            return;
        }

        juce::Array<te::Track*> picked;

        for (auto& t : targetPtrs)
            picked.add (t.get());

        if (result >= moveToStackBase && result < moveToStackBase + stackPtrs.size())
        {
            ed.getUndoManager().beginNewTransaction ("Move to Stack");
            TrackStacks::moveIntoStack (picked, *stackPtrs[result - moveToStackBase]);
            TrackStacks::setCollapsed (*stackPtrs[result - moveToStackBase], false);
        }
        else if (result == newStackId || result == newVcaId)
        {
            ed.getUndoManager().beginNewTransaction (result == newStackId ? "New Summing Stack" : "New Folder Stack");
            AtijEngine::freezeTrackNames (ed);
            TrackStacks::createStackFrom (picked, result == newStackId);
        }
        else if (result == leaveStackId)
        {
            ed.getUndoManager().beginNewTransaction ("Remove from Stack");

            for (int i = picked.size(); --i >= 0;)   // (each lands just after its stack: last first keeps their order)
                TrackStacks::removeFromStack (*picked[i]);
        }
        else if (result == renameId && sp != nullptr)
            sp->nameLabel.showEditor();
        else if (result == defaultColourId)
            trackPtr->setColour ({});
        else if (result >= heightBase)
            trackPtr->state.setProperty (TimelineMetrics::trackHeightProperty,
                                         TimelineMetrics::trackHeights[juce::jlimit (0, (int) std::size (TimelineMetrics::trackHeights) - 1, result - heightBase)].pixels,
                                         nullptr);
        else if (result >= colourBase)
            trackPtr->setColour (PT::pickableTrackColours[result - colourBase]);
        else if (result == duplicateId)
        {
            AtijEngine::freezeTrackNames (ed);

            if (auto copy = ed.copyTrack (trackPtr, te::TrackInsertPoint (trackPtr->getParentTrack(), trackPtr.get())))
                copy->setName (trackPtr->getName() + ".dup1"); // PT's naming for duplicates
        }
        else if (result == insertBelowId)
        {
            AtijEngine::freezeTrackNames (ed);
            if (auto t = ed.insertNewAudioTrack (te::TrackInsertPoint (trackPtr->getParentTrack(), trackPtr.get()), nullptr))
                TrackInputs::assignDefaultInput (*t);

            AtijEngine::freezeTrackNames (ed);
        }
        else if (result == deleteId && sp != nullptr && sp->deleteTrack)
            sp->deleteTrack();
        // (the panel's timer notices the changed track list and rebuilds)
    });
}

namespace
{
    // Playback quantize choices, as note values, and Tracktion's names (in beats).
    struct PlaybackQuantise { const char* label; const char* type; };
    constexpr PlaybackQuantise playbackQuantise[] =
    {
        { "Off", "(none)" }, { "1/4", "1 beat" }, { "1/8", "1/2 beat" }, { "1/8 T", "1/3 beat" },
        { "1/16", "1/4 beat" }, { "1/16 T", "1/6 beat" }, { "1/32", "1/8 beat" }
    };
}

void TrackListPanel::TrackRow::showClipMenu (te::Clip& clip)
{
    enum { drummerId = 9901, stemsId = 9902, scoreId = 9903, spectralId = 9904, denoiseId = 9905, repairId = 9906, deleteId = 1, renameId, makeFolderId, toggleLanesId, flattenId, addFxId, renderFxId, stripSilenceId, splitTransientsId, pitchEditorId, midiEditorId, stepSequencerId,
           repeatBase = 50, takeBase = 100, fxOpenBase = 400, fxBypassBase = 500, fxRemoveBase = 600 };

    // Loop recording leaves every pass as a TAKE under the clip. Tracktion's
    // own setCurrentTake() only works with its Project system (and drops
    // takes it can't find there), so a take is chosen here by pointing the
    // clip's source at that take's file -- an ordinary, undoable edit.
    juce::StringArray takeSources;

    for (auto take : clip.state.getChildWithName (te::IDs::TAKES))
        takeSources.addIfNotAlreadyThere (take.getProperty (te::IDs::source).toString());

    takeSources.removeEmptyStrings();

    auto current = clip.state.getProperty (te::IDs::source).toString();

    juce::PopupMenu takes;

    for (int i = 0; i < takeSources.size(); ++i)
        takes.addItem (takeBase + i,
                       "Take " + juce::String (i + 1) + "  (" + takeSources[i].fromLastOccurrenceOf ("/", false, false)
                                                                               .fromLastOccurrenceOf ("\\", false, false) + ")",
                       true, takeSources[i] == current);

    juce::PopupMenu menu;
    menu.addSectionHeader (clip.getName());

    auto folder = TakeFolders::findFolder (track.state, TakeFolders::getFolderOf (clip));

    if (folder.isValid())
    {
        menu.addItem (toggleLanesId, (bool) folder[TakeFolders::expandedProp] ? "Hide Take Lanes" : "Show Take Lanes (comp)");
        menu.addItem (flattenId, "Flatten Comp (keep the clips, close the take folder)");
    }
    else if (takeSources.size() > 1)
    {
        menu.addItem (makeFolderId, "Comp Takes (open a take folder)");
        menu.addSubMenu ("Takes", takes);
    }
    else if (dynamic_cast<te::WaveAudioClip*> (&clip) != nullptr)
        menu.addItem (-1, "No alternate takes", false);

    juce::PopupMenu repeats;

    for (int n : { 1, 2, 3, 4, 8, 16 })
        repeats.addItem (repeatBase + n, juce::String (n) + (n == 1 ? " time" : " times"));

    // Clip FX (Reaper's item FX) and rendering them in (PT's AudioSuite).
    juce::Array<te::Plugin::Ptr> clipFx;

    if (auto* list = clip.getPluginList())
    {
        for (auto* p : *list)
            clipFx.add (p);

        juce::PopupMenu fx;

        for (int i = 0; i < clipFx.size(); ++i)
        {
            juce::PopupMenu one;
            one.addItem (fxOpenBase + i, "Open Window");
            one.addItem (fxBypassBase + i, "Bypass", true, ! clipFx[i]->isEnabled());
            one.addItem (fxRemoveBase + i, "Remove");
            fx.addSubMenu (clipFx[i]->getName(), one);
        }

        if (! clipFx.isEmpty())
            fx.addSeparator();

        fx.addItem (addFxId, "Add Clip FX...");
        fx.addItem (renderFxId, "Render Clip FX into the Audio (AudioSuite)", ! clipFx.isEmpty()
                                                                               && dynamic_cast<te::AudioClipBase*> (&clip) != nullptr);
        menu.addSeparator();
        menu.addSubMenu (clipFx.isEmpty() ? "Clip FX" : "Clip FX (" + juce::String (clipFx.size()) + ")", fx);
    }

    // Aliases: copies that stay the same (ClipAliases.h).
    menu.addSeparator();
    menu.addItem ("Duplicate as Alias (edits follow each other)", [cp = te::Clip::Ptr (&clip)] { ClipAliases::duplicateAsAlias (*cp); });

    if (const int aliases = ClipAliases::countInGroup (clip); aliases > 0)
        menu.addItem ("Make Independent (one of " + juce::String (aliases) + " aliases)", [cp = te::Clip::Ptr (&clip)] { ClipAliases::makeIndependent (*cp); });

    if (auto* processed = dynamic_cast<te::AudioClipBase*> (&clip))
    {
        menu.addSeparator();
        ClipProcess::addMenuItems (menu, *processed, state.timeSelection);
        AudioAnalysis::addMenuItems (menu, *processed, [] (const juce::String& text)
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Analyze", text);
        });
        menu.addItem (stripSilenceId, "Strip Silence...");
        menu.addItem (stemsId, "Split into Stems (drums, bass, other, vocals)...");
        menu.addItem ("Transcribe (speech to text)...", [cp = te::Clip::Ptr (&clip)]
        {
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (cp.get()))
                SpeechToText::transcribeAndShow (*ac);
        });

        if (! SpeechToText::getTranscript (clip).empty())
            menu.addItem ("Show Transcript...", [cp = te::Clip::Ptr (&clip)]
            {
                if (auto* ac = dynamic_cast<te::AudioClipBase*> (cp.get()))
                    SpeechToText::showTranscript (*ac);
            });

        menu.addItem ("Split into 6 Stems (adds guitar and piano)...", [cp = te::Clip::Ptr (&clip)]
        {
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (cp.get()))
                StemSplitter::splitClip (*ac, 6);
        });
        menu.addItem (spectralId, "Spectral Edit...");
        menu.addItem (denoiseId, "Reduce Noise... (select a stretch of noise alone first)");
        menu.addItem (repairId, "Repair Clicks and Clipping...");
        menu.addItem ("Align to Guide... (a double or backing vocal to the lead)", [cp = te::Clip::Ptr (&clip)]
        {
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (cp.get()))
                AlignTools::showAlignToGuideDialog (*ac);
        });
        juce::PopupMenu hits;
        hits.addItem (splitTransientsId, "Split at Transients");
        hits.addItem ("Make Groove Template (MIDI editor: Quantize > To groove)", [cp = te::Clip::Ptr (&clip)]
        {
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (cp.get()))
            {
                auto groove = Groove::makeFromClip (*ac);
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Groove Template",
                    groove ? "\"" + ac->getName() + "\"'s feel, per 16th of a bar (ms, + = late):" + juce::newLine + juce::newLine
                               + Groove::describe (*groove, ac->edit.tempoSequence.getTempoAt (ac->getPosition().getStart()).getBpm())
                               + juce::newLine + juce::newLine + "Apply it in the MIDI editor: Ops > Quantize > To groove."
                           : "Too few hits in \"" + ac->getName() + "\" to make a groove from.");
            }
        });
        hits.addItem ("Drum Replacement (hits -> MIDI on a Drum Kit track)", [cp = te::Clip::Ptr (&clip)]
        {
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (cp.get()))
            {
                juce::String error;

                if (SliceToSampler::drumReplace (*ac, error) == nullptr)
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Drum Replacement", error);
            }
        });
        hits.addItem ("Slice to Sampler Track (pads from C1, played by MIDI)", [cp = te::Clip::Ptr (&clip)]
        {
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (cp.get()))
            {
                juce::String error;

                if (SliceToSampler::run (*ac, error) == nullptr)
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Slice to Sampler Track", error);
            }
        });
        menu.addSubMenu ("Beats & Hits", hits);

        // Warp markers (Elastic Audio / Flex Time / stretch markers).
        if (auto* ac = dynamic_cast<te::AudioClipBase*> (&clip))
        {
            te::Clip::Ptr cp (&clip);
            const bool on = WarpMarkers::isOn (*ac);
            const int count = on ? (int) WarpMarkers::getMarkers (*ac).size() - 2 : 0;
            juce::PopupMenu warp;

            warp.addItem ("Warp On (Elastic Audio)", true, on, [cp, on]
            {
                if (auto* a = dynamic_cast<te::AudioClipBase*> (cp.get()))
                {
                    a->edit.getUndoManager().beginNewTransaction (on ? "Warp Off" : "Warp On");
                    WarpMarkers::setOn (*a, ! on);
                }
            });
            warp.addItem ("Add Warp Markers at Transients", true, false, [cp]
            {
                if (auto* a = dynamic_cast<te::AudioClipBase*> (cp.get()))
                {
                    a->edit.getUndoManager().beginNewTransaction ("Warp Markers at Transients");
                    WarpMarkers::setOn (*a, true);
                    WarpMarkers::addAtTransients (*a);
                    WarpMarkers::sync (*a);
                }
            });
            warp.addItem ("Clear Warp Markers" + (count > 0 ? "  (" + juce::String (count) + ")" : juce::String()), count > 0, false, [cp]
            {
                if (auto* a = dynamic_cast<te::AudioClipBase*> (cp.get()))
                {
                    a->edit.getUndoManager().beginNewTransaction ("Clear Warp Markers");
                    WarpMarkers::clear (*a);
                    WarpMarkers::sync (*a);
                }
            });
            for (auto [label, strength] : { std::pair { "Quantize Audio to Grid", 1.0 }, { "Quantize Audio to Grid (50%)", 0.5 } })
                warp.addItem (label, [cp, strength, this]
                {
                    if (auto* a = dynamic_cast<te::AudioClipBase*> (cp.get()))
                    {
                        a->edit.getUndoManager().beginNewTransaction ("Quantize Audio");
                        WarpMarkers::quantize (*a, [this] (double t) { return state.snap (edit, t); }, strength);
                        WarpMarkers::sync (*a);
                    }
                });

            warp.addSeparator();
            warp.addItem (-1, "Double-click the clip to add a marker, drag one to stretch, Alt+click removes", false);
            menu.addSubMenu (on ? "Warp (" + juce::String (count) + " markers)" : juce::String ("Warp"), warp);
        }
        menu.addItem (pitchEditorId, "Edit Pitch (notes, like Melodyne)...", dynamic_cast<te::WaveAudioClip*> (&clip) != nullptr);

        // ARA: an ARA plugin (Melodyne, SpectraLayers, VocAlign, RePitch...)
        // working on this clip's audio directly, its edits kept with the clip.
        if (auto* wave = dynamic_cast<te::WaveAudioClip*> (&clip))
        {
            te::Clip::Ptr cp (&clip);
            juce::PopupMenu ara;
            const bool using_ = wave->isUsingARA();

            if (using_)
            {
                ara.addItem ("Open " + wave->araPluginDescription.get().name + " Window", [cp]
                {
                    if (auto* w = dynamic_cast<te::WaveAudioClip*> (cp.get()))
                        te::showARAWindow (*w);
                });
                ara.addItem ("Stop Using ARA (keeps its edits in the clip)", [cp]
                {
                    if (auto* w = dynamic_cast<te::WaveAudioClip*> (cp.get()))
                    {
                        w->edit.getUndoManager().beginNewTransaction ("ARA Off");
                        w->captureARAStateToValueTree();
                        te::hideARAWindow (*w);
                        w->setTimeStretchMode (te::TimeStretcher::defaultMode);
                    }
                });
                ara.addSeparator();
            }

            auto descs = edit.engine.getPluginManager().getARACompatiblePlugDescriptions();

            for (auto& d : descs)
                ara.addItem ((using_ ? "Switch to " : "Edit with ") + d.name, [cp, d]
                {
                    if (auto* w = dynamic_cast<te::WaveAudioClip*> (cp.get()))
                    {
                        w->edit.getUndoManager().beginNewTransaction ("ARA: " + d.name);
                        w->araPluginDescription = d;
                        w->setTimeStretchMode (te::TimeStretcher::ara);

                        if (w->setupARA (false))
                            te::showARAWindow (*w);
                        else
                            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "ARA",
                                                                    d.name + " couldn't be set up on \"" + w->getName() + "\".");
                    }
                });

            if (descs.isEmpty())
                ara.addItem (-1, "No ARA plugins found -- install one (Melodyne, SpectraLayers...) and rescan in Plugin Manager", false);

            menu.addSubMenu (using_ ? "ARA (" + wave->araPluginDescription.get().name + ")" : juce::String ("ARA (Melodyne etc.)"), ara);
        }

        // Tempo and stretching (ClipTempo.h), all keeping the pitch.
        if (auto* wave = dynamic_cast<te::WaveAudioClip*> (&clip))
        {
            te::Clip::Ptr cp (&clip);
            auto withWave = [cp] (std::function<juce::String (te::WaveAudioClip&)> f, const char* undoName)
            {
                return [cp, f, undoName]
                {
                    if (auto* w = dynamic_cast<te::WaveAudioClip*> (cp.get()))
                    {
                        w->edit.getUndoManager().beginNewTransaction (undoName);

                        if (auto error = f (*w); error.isNotEmpty())
                            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Tempo & Stretch", error);
                    }
                };
            };

            const auto bpm = ClipTempo::getBpm (*wave);
            juce::PopupMenu tempo;
            tempo.addItem ("Follow Session Tempo (keeps pitch)", true, wave->getAutoTempo(),
                           withWave ([] (te::WaveAudioClip& w) { return ClipTempo::setFollowsTempo (w, ! w.getAutoTempo()); }, "Follow Session Tempo"));
            tempo.addItem ("Set Session Tempo from This Clip", withWave (ClipTempo::setSessionTempoFromClip, "Session Tempo from Clip"));
            tempo.addItem ("Smart Tempo: Follow This Recording (tempo map from its playing)", [cp]
            {
                if (auto* w = dynamic_cast<te::WaveAudioClip*> (cp.get()))
                {
                    auto result = SmartTempo::apply (*w);
                    juce::AlertWindow::showMessageBoxAsync (result.startsWith ("!") ? juce::MessageBoxIconType::WarningIcon : juce::MessageBoxIconType::InfoIcon,
                                                            "Smart Tempo", result.startsWith ("!") ? result.substring (1)
                                                                                                   : "Tempo map made: " + result + ". The audio didn't move; Undo takes it back.");
                }
            });
            tempo.addItem ("Stretch to Time Selection (TCE)", ! state.timeSelection.isEmpty(), false,
                           withWave ([range = state.timeSelection] (te::WaveAudioClip& w) { return ClipTempo::stretchTo (w, range); }, "Stretch Clip"));
            tempo.addSeparator();
            tempo.addItem ("Detect Clip Tempo" + (bpm > 0.0 ? "  (now " + juce::String (bpm, 1) + " BPM)" : juce::String()),
                           withWave ([] (te::WaveAudioClip& w) -> juce::String
                           {
                               const auto found = ClipTempo::detectBpm (w.edit.engine, w.getAudioFile().getFile());
                               if (found <= 0.0) return "No steady tempo found in \"" + w.getName() + "\".";
                               ClipTempo::setBpm (w, found);
                               return {};
                           }, "Detect Clip Tempo"));
            tempo.addItem ("Set Clip Tempo...", [cp, bpm]
            {
                auto* w = new juce::AlertWindow ("Clip Tempo", "The tempo the clip was recorded at (BPM):", juce::MessageBoxIconType::NoIcon);
                w->addTextEditor ("bpm", bpm > 0.0 ? juce::String (bpm, 2) : juce::String ("120"));
                w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
                w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
                w->enterModalState (true, juce::ModalCallbackFunction::create ([w, cp] (int r)
                {
                    const auto value = w->getTextEditorContents ("bpm").getDoubleValue();

                    if (auto* wave = dynamic_cast<te::WaveAudioClip*> (cp.get()); r == 1 && wave != nullptr && value >= 20.0 && value <= 400.0)
                    {
                        wave->edit.getUndoManager().beginNewTransaction ("Clip Tempo");
                        ClipTempo::setBpm (*wave, value);
                    }
                }), true);
                focusAlertTextField (*w, "bpm");
            });
            menu.addSubMenu ("Tempo & Stretch", tempo);
        }
    }

    if (dynamic_cast<te::MidiClip*> (&clip) != nullptr)
    {
        menu.addSeparator();
        menu.addItem (midiEditorId, "MIDI Editor...");

        if (Drummer::isDrummerClip (clip))
            menu.addItem (drummerId, "Drummer...");

        if (SessionPlayers::isPlayerClip (clip))
            menu.addItem (drummerId, "Session Player...");
        menu.addItem (stepSequencerId, "Step Sequencer...");
        menu.addItem (scoreId, "Score (notation)...");
        menu.addItem ("Sing Lyrics (vocal synth)...", [cp = te::Clip::Ptr (&clip)]
        {
            if (auto* mc = dynamic_cast<te::MidiClip*> (cp.get()))
                VocalSynth::showDialog (*mc);
        });
        menu.addItem ("Generate (melody, rhythm, drums, chords, arpeggio)...", [cp = te::Clip::Ptr (&clip)]
        {
            if (auto* mc = dynamic_cast<te::MidiClip*> (cp.get()))
                MidiGenerators::showDialog (*mc);
        });
    }

    // Playback quantize (PT's Real-Time Properties, Logic's region quantize):
    // the notes play on the grid; the clip's notes themselves don't move.
    if (auto* mc = dynamic_cast<te::MidiClip*> (&clip))
    {
        juce::PopupMenu q;
        const auto current = mc->getQuantisation().getType (false);

        for (int i = 0; i < (int) std::size (playbackQuantise); ++i)
            q.addItem (800 + i, playbackQuantise[i].label, true, current == playbackQuantise[i].type);

        q.addSeparator();
        const float strength = mc->getQuantisation().getProportion();

        for (int i = 0; i < 3; ++i)
            q.addItem (820 + i, "Strength " + juce::String ((int) (100 - 25 * i)) + "%", current != "(none)",
                       std::abs (strength - (1.0f - 0.25f * (float) i)) < 0.01f);

        menu.addSeparator();
        menu.addSubMenu ("Playback Quantize (notes stay put)", q);
    }

    // Fade shapes (PT's fade dialog): linear, equal power, slow, S-curve.
    if (auto* ac = dynamic_cast<te::AudioClipBase*> (&clip))
    {
        const char* shapes[] = { "Linear", "Equal Power", "Slow (concave)", "S-Curve" };
        juce::PopupMenu fadeIn, fadeOut;

        for (int i = 0; i < 4; ++i)
        {
            fadeIn.addItem (700 + i, shapes[i], true, (int) ac->getFadeInType() == i + 1);
            fadeOut.addItem (710 + i, shapes[i], true, (int) ac->getFadeOutType() == i + 1);
        }

        menu.addSeparator();
        menu.addSubMenu ("Fade In Shape", fadeIn);
        menu.addSubMenu ("Fade Out Shape", fadeOut);
    }

    menu.addSeparator();
    menu.addItem (renameId, "Rename Clip...");
    menu.addSubMenu ("Repeat", repeats);
    menu.addSeparator();
    menu.addItem (deleteId, "Delete Clip");

    te::Clip::Ptr clipPtr (&clip);

    te::AudioTrack::Ptr trackPtr (&track);

    menu.showMenuAsync (juce::PopupMenu::Options(), [clipPtr, trackPtr, folder, takeSources, clipFx, &st = state] (int result)
    {
        if (result >= 800 && result < 830)
        {
            if (auto* mc = dynamic_cast<te::MidiClip*> (clipPtr.get()))
            {
                mc->edit.getUndoManager().beginNewTransaction ("Playback Quantize");

                if (result < 820) mc->getQuantisation().setType (playbackQuantise[result - 800].type);
                else              mc->getQuantisation().setProportion (1.0f - 0.25f * (float) (result - 820));
            }

            return;
        }

        if (result >= 700 && result < 720)
        {
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (clipPtr.get()))
            {
                ac->edit.getUndoManager().beginNewTransaction ("Fade Shape");
                const auto type = (te::AudioFadeCurve::Type) ((result % 10) + 1);

                if (result < 710) ac->setFadeInType (type);
                else              ac->setFadeOutType (type);
            }

            return;
        }

        if (result == drummerId)
        {
            if (auto* mc = dynamic_cast<te::MidiClip*> (clipPtr.get()))
            {
                if (SessionPlayers::isPlayerClip (*mc))
                    SessionPlayers::showEditor (*mc);
                else
                    Drummer::showEditor (*mc);
            }

            return;
        }

        if (result == midiEditorId || result == stepSequencerId)
        {
            if (auto* mc = dynamic_cast<te::MidiClip*> (clipPtr.get()))
            {
                if (result == midiEditorId) MidiEditor::open (*mc);
                else                        StepSequencer::open (*mc);
            }

            return;
        }

        if (result == pitchEditorId)
        {
            if (auto* wave = dynamic_cast<te::WaveAudioClip*> (clipPtr.get()))
                PitchEditor::open (*wave);

            return;
        }

        if (result == scoreId)
        {
            if (auto* mc = dynamic_cast<te::MidiClip*> (clipPtr.get()))
                ScoreView::show (*mc);

            return;
        }

        if (result == denoiseId)
        {
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (clipPtr.get()))
                NoiseReduction::showDialog (*ac, st.timeSelection);

            return;
        }

        if (result == repairId)
        {
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (clipPtr.get()))
                ClipRepair::showDialog (*ac);

            return;
        }

        if (result == spectralId)
        {
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (clipPtr.get()))
                SpectralEditor::show (*ac);

            return;
        }

        if (result == stemsId)
        {
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (clipPtr.get()))
                StemSplitter::splitClip (*ac);

            return;
        }

        if (result == stripSilenceId || result == splitTransientsId)
        {
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (clipPtr.get()))
            {
                if (result == stripSilenceId)
                {
                    ClipTools::showStripSilenceDialog (*ac);
                }
                else
                {
                    clipPtr->edit.getUndoManager().beginNewTransaction ("Split at Transients");
                    ClipTools::splitAtTransients (*ac);
                }
            }

            return;
        }

        if (result == addFxId)
        {
            PluginHosting::chooseEffect (clipPtr->edit, "Add Clip FX to \"" + clipPtr->getName() + "\"",
                                         [clipPtr] (te::Plugin::Ptr p) { PluginHosting::addClipEffect (*clipPtr, p); });
            return;
        }

        if (result == renderFxId)
        {
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (clipPtr.get()))
            {
                clipPtr->edit.getUndoManager().beginNewTransaction ("AudioSuite");

                if (auto error = PluginHosting::renderClipEffects (*ac); error.isNotEmpty())
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Render Clip FX", error);
            }

            return;
        }

        if (result >= fxOpenBase && result < fxOpenBase + clipFx.size())
        {
            clipFx[result - fxOpenBase]->showWindowExplicitly();
            return;
        }

        if (result >= fxBypassBase && result < fxBypassBase + clipFx.size())
        {
            auto& p = *clipFx[result - fxBypassBase];
            p.setEnabled (! p.isEnabled());
            return;
        }

        if (result >= fxRemoveBase && result < fxRemoveBase + clipFx.size())
        {
            PluginHosting::remove (*clipFx[result - fxRemoveBase]);
            return;
        }

        if (result == makeFolderId)
        {
            if (auto* wc = dynamic_cast<te::WaveAudioClip*> (clipPtr.get()))
            {
                clipPtr->edit.getUndoManager().beginNewTransaction ("Comp Takes");
                TakeFolders::createFromClip (*wc);
            }

            return;
        }

        if (result == toggleLanesId)
        {
            juce::ValueTree (folder).setProperty (TakeFolders::expandedProp, ! (bool) folder[TakeFolders::expandedProp], nullptr);
            return;
        }

        if (result == flattenId)
        {
            clipPtr->edit.getUndoManager().beginNewTransaction ("Flatten Comp");
            TakeFolders::flatten (*trackPtr, folder);
            return;
        }

        if (result == renameId)
        {
            auto* window = new juce::AlertWindow ("Rename Clip", "Name:", juce::MessageBoxIconType::NoIcon);
            window->addTextEditor ("name", clipPtr->getName());
            window->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
            window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            juce::Component::SafePointer<juce::AlertWindow> sw (window);

            window->enterModalState (true, juce::ModalCallbackFunction::create ([sw, clipPtr] (int r)
            {
                if (r == 1 && sw != nullptr)
                    if (auto name = sw->getTextEditorContents ("name").trim(); name.isNotEmpty())
                        clipPtr->setName (name);
            }), true);

            focusAlertTextField (*window, "name");
            return;
        }

        if (result > repeatBase && result < takeBase)
        {
            clipPtr->edit.getUndoManager().beginNewTransaction ("Repeat Clip");

            if (auto* last = AtijEdit::repeatClip (*clipPtr, result - repeatBase, st.mode))
                st.selectedClipID = last->itemID;
            return;
        }

        if (result == deleteId)
        {
            auto range = clipPtr->getPosition().time;
            auto* track = clipPtr->getClipTrack();
            clipPtr->removeFromParent();

            if (st.mode == AtijEdit::Mode::shuffle && track != nullptr)
                AtijEdit::rippleClips (*track, range.getEnd(), -range.getLength());
        }
        else if (result >= takeBase && result - takeBase < takeSources.size())
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (clipPtr.get()))
                ac->getSourceFileReference().source = takeSources[result - takeBase];
    });
}

// PT's Spot dialog: type the clip's new start as bars|beats|ticks (2|3|240)
// or minutes:seconds (0:12.5). One undo step.
void TrackListPanel::TrackRow::showSpotDialog (te::Clip& clip)
{
    auto& ts = edit.tempoSequence;
    auto start = clip.getPosition().getStart();
    auto bb = ts.toBarsAndBeats (start);
    auto current = juce::String (bb.bars + 1) + "|" + juce::String (bb.getWholeBeats() + 1) + "|"
                   + juce::String (juce::roundToInt (bb.getFractionalBeats().inBeats() * 960.0)).paddedLeft ('0', 3);

    auto* window = new juce::AlertWindow ("Spot", "Move \"" + clip.getName() + "\" to start at\n(bars|beats|ticks, or minutes:seconds such as 0:12.5)",
                                          juce::MessageBoxIconType::NoIcon);
    window->addTextEditor ("start", current);
    window->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    juce::Component::SafePointer<juce::AlertWindow> sw (window);
    te::Clip::Ptr clipPtr (&clip);
    auto* editPtr = &edit;

    window->enterModalState (true, juce::ModalCallbackFunction::create ([sw, clipPtr, editPtr] (int result)
    {
        if (result != 1 || sw == nullptr)
            return;

        auto text = sw->getTextEditorContents ("start").trim();
        auto& tempo = editPtr->tempoSequence;
        std::optional<te::TimePosition> target;

        if (text.containsChar (':'))
        {
            auto minutes = text.upToFirstOccurrenceOf (":", false, false).trim();
            auto seconds = text.fromFirstOccurrenceOf (":", false, false).trim();

            if (minutes.containsOnly ("0123456789") && seconds.containsOnly ("0123456789."))
                target = te::TimePosition::fromSeconds (minutes.getIntValue() * 60.0 + seconds.getDoubleValue());
        }
        else
        {
            auto parts = juce::StringArray::fromTokens (text, "|. ", {});
            parts.removeEmptyStrings();
            bool numeric = ! parts.isEmpty() && parts.size() <= 3;

            for (auto& p : parts)
                numeric = numeric && p.containsOnly ("0123456789");

            if (numeric && parts[0].getIntValue() >= 1)
            {
                auto bars = parts[0].getIntValue();
                auto beats = parts.size() > 1 ? juce::jmax (1, parts[1].getIntValue()) : 1;
                auto ticks = parts.size() > 2 ? parts[2].getIntValue() : 0;
                te::tempo::BarsAndBeats where { bars - 1, te::BeatDuration::fromBeats ((beats - 1) + ticks / 960.0), 0 };
                target = tempo.toTime (where);
            }
        }

        if (! target)
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Spot",
                                                    "\"" + text + "\" isn't a position -- use bars|beats|ticks (2|3|240) or minutes:seconds (0:12.5).");
            return;
        }

        editPtr->getUndoManager().beginNewTransaction ("Spot Clip");
        clipPtr->setStart (*target, false, true);
    }), true);

    focusAlertTextField (*window, "start");
}

void TrackListPanel::TrackRow::mouseUp (const juce::MouseEvent& e)
{
    if (dragMode == DragMode::gainPoint)
    {
        dragMode = DragMode::none;
        draggedGainPoint = {};
        draggedClip = nullptr;
        repaint();
        return;
    }

    if (dragMode == DragMode::warpMarker)
    {
        dragMode = DragMode::none;

        if (auto* ac = dynamic_cast<te::AudioClipBase*> (draggedClip))
            WarpMarkers::sync (*ac);   // renders the stretched audio in the background

        draggedClip = nullptr;
        repaint();
        return;
    }

    if (dragMode == DragMode::automationCurve)
    {
        dragMode = DragMode::none;

        if (auto* param = getVolumeParam(); param != nullptr && ! e.mouseWasDraggedSinceMouseDown()
                                              && bentSegment + 1 < param->getCurve().getNumPoints())
            param->getCurve().setCurveValue (bentSegment, 0.0f, &edit.getUndoManager());   // a click: straight again

        bentSegment = -1;
        repaint();
        return;
    }

    if (dragMode == DragMode::takeSwipe)
    {
        dragMode = DragMode::none;
        auto folder = swipeFolder;
        swipeFolder = {};

        if (folder.isValid())
        {
            edit.getUndoManager().beginNewTransaction ("Comp");

            // A click (no swipe) takes the whole take, as in Logic.
            if (std::abs (e.x - dragStartMouseX) < 3)
                TakeFolders::swipe (track, folder, swipeTake, (double) folder[TakeFolders::startProp], (double) folder[TakeFolders::endProp]);
            else
                TakeFolders::swipe (track, folder, swipeTake, juce::jmin (swipeFrom, swipeTo), juce::jmax (swipeFrom, swipeTo));
        }

        repaint();
        return;
    }

    if (dragMode == DragMode::scrub)
    {
        edit.getTransport().setUserDragging (false);
        dragMode = DragMode::none;
        return;
    }

    if (dragMode == DragMode::reorderTrack)
    {
        dragMode = DragMode::none;
        if (onTrackDragOver) onTrackDragOver (track, std::nullopt);

        // Just a click on one of several picked tracks: now only it.
        if (! e.mouseWasDraggedSinceMouseDown() && e.getDistanceFromDragStart() <= 4)
        {
            if (keepSelectionUntilUp)
            {
                state.selectOnlyTrack (track.itemID);
                getParentComponent()->repaint();
            }

            return;
        }

        if (onTrackDrop)
            onTrackDrop (track, e.getScreenPosition()); // may rebuild the rows -- nothing after this
    }
}

void TrackListPanel::TrackRow::mouseDrag (const juce::MouseEvent& e)
{
    // Name the undo step after what the drag does (Tracktion's own steps,
    // started on a timer, have no name).
    if (! dragTransactionNamed)
    {
        dragTransactionNamed = true;
        const char* name = nullptr;

        switch (dragMode)
        {
            case DragMode::move:      name = dragPartners.empty() ? "Move Clip" : "Move Clips (edit group)"; break;
            case DragMode::trimLeft:  name = tceTrim ? "Stretch Clip (TCE)" : "Trim Clip Start"; break;
            case DragMode::trimRight: name = tceTrim ? "Stretch Clip (TCE)" : "Trim Clip End"; break;
            case DragMode::clipGain:  name = "Clip Gain"; break;
            case DragMode::fadeIn:    name = "Fade In"; break;
            case DragMode::fadeOut:   name = "Fade Out"; break;
            case DragMode::takeSwipe: name = "Comp"; break;
            default: break;
        }

        if (name != nullptr && dragMode != DragMode::takeSwipe)
            edit.getUndoManager().beginNewTransaction (name);
    }

    if (dragMode == DragMode::takeSwipe)
    {
        swipeTo = state.maybeSnap (edit, juce::jmax (0.0, view.xToTime (e.x)));
        repaint();
        return;
    }

    if (dragMode == DragMode::scrub)
    {
        edit.getTransport().setPosition (te::TimePosition::fromSeconds (juce::jmax (0.0, view.xToTime (e.getPosition().x))));
        return;
    }

    if (dragMode == DragMode::reorderTrack)
    {
        if (std::abs (e.getDistanceFromDragStartY()) > 4)
        {
            setMouseCursor (juce::MouseCursor::DraggingHandCursor);

            if (onTrackDragOver)
                onTrackDragOver (track, e.getScreenPosition());
        }
        return;
    }

    if (dragMode == DragMode::selectRange)
    {
        auto t = juce::jmax (0.0, state.maybeSnap (edit, view.xToTime (e.getPosition().x)));
        state.timeSelection = te::TimeRange (te::TimePosition::fromSeconds (juce::jmin (t, selectAnchorSeconds)),
                                             te::TimePosition::fromSeconds (juce::jmax (t, selectAnchorSeconds)));

        // Dragged up or down: every track row between here and where it began.
        auto* parent = getParentComponent();
        const int y = e.getEventRelativeTo (parent).y;
        const auto span = juce::Range<int> (juce::jmin (y, selectAnchorY), juce::jmax (y, selectAnchorY) + 1);
        state.selectionTracks.clearQuick();

        for (auto* c : parent->getChildren())
            if (auto* row = dynamic_cast<TrackRow*> (c); row != nullptr && row->isVisible()
                  && span.intersects ({ row->getY(), row->getBottom() }))
                state.selectionTracks.add (row->getTrackID());

        if (state.selectionTracks.isEmpty())
            state.selectionTracks.add (track.itemID);

        parent->repaint();
        return;
    }

    if (dragMode == DragMode::automationCurve)
    {
        if (auto* param = getVolumeParam(); param != nullptr && bentSegment + 1 < param->getCurve().getNumPoints())
        {
            const auto c = juce::jlimit (-1.0f, 1.0f, curveAtDown - curveSign * e.getDistanceFromDragStartY() / 80.0f);
            param->getCurve().setCurveValue (bentSegment, c, &edit.getUndoManager());
            repaint();
        }
        return;
    }

    if (dragMode == DragMode::automationPoint)
    {
        if (auto* param = getVolumeParam())
        {
            auto t = juce::jmax (0.0, state.maybeSnap (edit, view.xToTime (e.getPosition().x)));
            draggedPointIndex = param->getCurve().movePoint (draggedPointIndex, te::EditPosition (te::TimePosition::fromSeconds (t)),
                                                             yToParamValue (e.getPosition().y), param->getValueRange(),
                                                             false, &edit.getUndoManager());
            repaint();
        }
        return;
    }

    if (dragMode == DragMode::gainPoint)
    {
        if (auto* ac = dynamic_cast<te::AudioClipBase*> (draggedClip); ac != nullptr && draggedGainPoint.isValid())
        {
            const auto bounds = boundsForClip (*ac);
            const auto area = bounds.toFloat().reduced (1.0f, 3.0f).withTrimmedTop (PT::clipHasNameBar() && bounds.getHeight() > 30 ? 14.0f : 0.0f);
            const auto range = ac->getEditTimeRange();
            const auto t = juce::jlimit (range.getStart().inSeconds(), range.getEnd().inSeconds(), view.xToTime (e.getPosition().x));
            const auto db = juce::jlimit (ClipGainLine::minDb, ClipGainLine::maxDb,
                                          ClipGainLine::minDb + (area.getBottom() - (float) e.getPosition().y) / area.getHeight() * (ClipGainLine::maxDb - ClipGainLine::minDb));
            draggedGainPoint.setProperty (ClipGainLine::timeProp, ClipGainLine::editToSource (*ac, t), &edit.getUndoManager());
            draggedGainPoint.setProperty (ClipGainLine::dbProp, db, &edit.getUndoManager());
            repaint();
        }
        return;
    }

    if (dragMode == DragMode::warpMarker)
    {
        if (auto* ac = dynamic_cast<te::AudioClipBase*> (draggedClip))
        {
            WarpMarkers::moveTo (*ac, warpMarkerIndex, state.maybeSnap (edit, view.xToTime (e.getPosition().x)));
            repaint();
        }
        return;
    }

    if (draggedClip == nullptr || dragMode == DragMode::none)
        return;

    switch (dragMode)
    {
        case DragMode::move:
        {
            // Shuffle keeps clips butted together, so they don't slide
            // sideways (delete/trim them instead).
            if (state.mode == AtijEdit::Mode::shuffle)
                break;

            // In Grid mode the clip's *start* lands on the grid, rather
            // than the whole drag distance being rounded.
            auto deltaSeconds = (e.getPosition().x - dragStartMouseX) / view.pixelsPerSecond;
            auto newStart = juce::jmax (0.0, dragStartClipStart.inSeconds() + deltaSeconds);

            // Magnetic: whichever of the clip's edges is nearer a clip edge or marker
            // lands on it (never on the clips moving with it); else the grid, by its start.
            juce::Array<te::EditItemID> moving { draggedClip->itemID };

            for (auto& p : dragPartners)
                if (p.clip != nullptr)
                    moving.add (p.clip->itemID);

            const auto length = draggedClip->getPosition().getLength().inSeconds();
            const auto startEdge = state.findEdge (edit, newStart, moving);
            const auto endEdge = state.findEdge (edit, newStart + length, moving);

            if (startEdge >= 0.0 && (endEdge < 0.0 || std::abs (startEdge - newStart) <= std::abs (endEdge - (newStart + length))))
                newStart = startEdge;
            else if (endEdge >= 0.0)
                newStart = juce::jmax (0.0, endEdge - length);
            else
                newStart = juce::jmax (0.0, state.shouldSnap() ? state.snap (edit, newStart) : newStart);

            draggedClip->setStart (te::TimePosition::fromSeconds (newStart), false, true);

            auto moved = newStart - dragStartClipStart.inSeconds();

            for (auto& p : dragPartners)
                if (p.clip != nullptr)
                    p.clip->setStart (te::TimePosition::fromSeconds (juce::jmax (0.0, p.start.inSeconds() + moved)), false, true);
            break;
        }

        case DragMode::trimLeft:
        {
            if (tceTrim)
            {
                if (auto* wave = dynamic_cast<te::WaveAudioClip*> (draggedClip))
                {
                    auto newStart = juce::jlimit (0.0, dragStartClipEnd.inSeconds() - minClipLengthSeconds,
                                                  state.maybeSnap (edit, view.xToTime (e.getPosition().x)));
                    ClipTempo::stretchTo (*wave, { te::TimePosition::fromSeconds (newStart), dragStartClipEnd });
                }
                break;
            }

            if (state.mode == AtijEdit::Mode::shuffle)
            {
                // Shuffle: the clip stays where it starts, the trimmed-off
                // (or revealed) audio comes off its front, and everything
                // after it slides by the change in length.
                auto prevEnd = draggedClip->getPosition().getEnd();
                auto trim = juce::jlimit (-dragStartClipOffset.inSeconds(),
                                          (dragStartClipEnd - dragStartClipStart).inSeconds() - minClipLengthSeconds,
                                          view.xToTime (e.getPosition().x) - dragStartClipStart.inSeconds());
                auto length = te::TimeDuration::fromSeconds ((dragStartClipEnd - dragStartClipStart).inSeconds() - trim);

                draggedClip->setPosition ({ { dragStartClipStart, dragStartClipStart + length },
                                            dragStartClipOffset + te::TimeDuration::fromSeconds (trim) });

                if (auto* ct = draggedClip->getClipTrack())
                    AtijEdit::rippleClips (*ct, prevEnd, draggedClip->getPosition().getEnd() - prevEnd, draggedClip);
                break;
            }

            // keepLength=false -- the end stays put, the start moves, so the
            // length adapts; preserveSync=true moves the offset with it so
            // the audio stays where it is. That's a trim, not the
            // whole-clip shift setStart(..., true) does for a move. It can't
            // reveal audio from before the start of the file.
            auto earliest = juce::jmax (0.0, (dragStartClipStart - dragStartClipOffset).inSeconds());
            auto newStart = juce::jlimit (earliest, dragStartClipEnd.inSeconds() - minClipLengthSeconds,
                                          state.maybeSnap (edit, view.xToTime (e.getPosition().x)));
            draggedClip->setStart (te::TimePosition::fromSeconds (newStart), true, false);

            auto moved = newStart - dragStartClipStart.inSeconds();

            for (auto& p : dragPartners)
                if (p.clip != nullptr)
                    p.clip->setStart (te::TimePosition::fromSeconds (juce::jlimit (juce::jmax (0.0, (p.start - p.offset).inSeconds()),
                                                                                   p.end.inSeconds() - minClipLengthSeconds,
                                                                                   p.start.inSeconds() + moved)), true, false);
            break;
        }

        case DragMode::trimRight:
        {
            auto newEnd = juce::jmax (dragStartClipStart.inSeconds() + minClipLengthSeconds,
                                      state.maybeSnap (edit, view.xToTime (e.getPosition().x)));

            if (tceTrim)
            {
                if (auto* wave = dynamic_cast<te::WaveAudioClip*> (draggedClip))
                    ClipTempo::stretchTo (*wave, { dragStartClipStart, te::TimePosition::fromSeconds (newEnd) });
                break;
            }

            auto prevEnd = draggedClip->getPosition().getEnd();
            // preserveSync=true keeps the offset: the audio stays put and
            // only the end moves. (false would also shift the offset,
            // sliding the audio under the clip.)
            draggedClip->setEnd (te::TimePosition::fromSeconds (newEnd), true);

            for (auto& p : dragPartners)
                if (p.clip != nullptr)
                    p.clip->setEnd (te::TimePosition::fromSeconds (juce::jmax (p.start.inSeconds() + minClipLengthSeconds,
                                                                               p.end.inSeconds() + newEnd - dragStartClipEnd.inSeconds())), true);

            if (state.mode == AtijEdit::Mode::shuffle)
                if (auto* ct = draggedClip->getClipTrack())
                    AtijEdit::rippleClips (*ct, prevEnd, draggedClip->getPosition().getEnd() - prevEnd, draggedClip);
            break;
        }

        case DragMode::clipGain:
        {
            // Up = louder, 0.25 dB per pixel, within -60..+24 dB.
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (draggedClip))
            {
                auto delta = -e.getDistanceFromDragStartY() * 0.25f;
                ac->setGainDB (juce::jlimit (-60.0f, 24.0f, dragStartGainDb + delta));

                for (auto& p : dragPartners)
                    if (auto* pac = dynamic_cast<te::AudioClipBase*> (p.clip.get()))
                        pac->setGainDB (juce::jlimit (-60.0f, 24.0f, p.gainDb + delta));
            }
            break;
        }

        case DragMode::fadeIn:
        case DragMode::fadeOut:
        {
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (draggedClip))
            {
                // Fade length = distance from the clip's edge to the mouse,
                // limited to the clip's length (minus the other fade).
                auto mouseTime = view.xToTime (e.getPosition().x);
                auto length = (dragStartClipEnd - dragStartClipStart).inSeconds();

                if (dragMode == DragMode::fadeIn)
                {
                    auto maxLen = juce::jmax (0.0, length - ac->getFadeOut().inSeconds());
                    ac->setFadeIn (te::TimeDuration::fromSeconds (juce::jlimit (0.0, maxLen, mouseTime - dragStartClipStart.inSeconds())));
                }
                else
                {
                    auto maxLen = juce::jmax (0.0, length - ac->getFadeIn().inSeconds());
                    ac->setFadeOut (te::TimeDuration::fromSeconds (juce::jlimit (0.0, maxLen, dragStartClipEnd.inSeconds() - mouseTime)));
                }
            }
            break;
        }

        case DragMode::selectRange:
        case DragMode::automationPoint:
        case DragMode::automationCurve:
        case DragMode::warpMarker:
        case DragMode::gainPoint:
        case DragMode::reorderTrack:
        case DragMode::scrub:
        case DragMode::none:
            break;
    }

    repaint();
}

AtijEdit::Tool TrackListPanel::TrackRow::smartToolAt (juce::Point<int> pos) const
{
    if (! state.smartTool)
        return state.tool;

    auto* clip = findClipAt (pos);

    if (clip == nullptr)
        return AtijEdit::Tool::select;   // empty space: the Selector

    // Edges and fade corners: the Grabber's own trims and fades; the gain
    // badge too. Otherwise the upper half selects, the lower half grabs.
    if (hitTestEdge (*clip, pos) != DragMode::move || gainBadgeBounds (*clip).contains (pos))
        return AtijEdit::Tool::grab;

    return pos.y < boundsForClip (*clip).getCentreY() ? AtijEdit::Tool::select : AtijEdit::Tool::grab;
}

void TrackListPanel::TrackRow::setHoveredClip (te::EditItemID id)
{
    if (hoveredClip != id)
    {
        hoveredClip = id;
        repaint (timelineArea);   // (its gain badge shows while the mouse is over it)
    }
}

void TrackListPanel::TrackRow::mouseExit (const juce::MouseEvent&)
{
    setHoveredClip ({});
}

void TrackListPanel::TrackRow::mouseMove (const juce::MouseEvent& e)
{
    {
        auto* over = e.eventComponent == this && timelineArea.contains (e.getPosition()) ? findClipAt (e.getPosition()) : nullptr;
        setHoveredClip (over != nullptr ? over->itemID : te::EditItemID());
    }

    if (! timelineArea.contains (e.getPosition()))
    {
        setMouseCursor (juce::MouseCursor::NormalCursor);
        return;
    }

    const auto tool = smartToolAt (e.getPosition());

    if (tool == AtijEdit::Tool::select)
    {
        setMouseCursor (juce::MouseCursor::IBeamCursor);
        return;
    }

    if (tool == AtijEdit::Tool::zoom)
    {
        setMouseCursor (juce::MouseCursor::CrosshairCursor);
        return;
    }

    if (tool == AtijEdit::Tool::trim)
    {
        setMouseCursor (findClipAt (e.getPosition()) != nullptr ? juce::MouseCursor::LeftRightResizeCursor
                                                                : juce::MouseCursor::NormalCursor);
        return;
    }

    if (auto* clip = findClipAt (e.getPosition()); clip != nullptr && gainBadgeBounds (*clip).contains (e.getPosition()))
    {
        setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
        return;
    }

    if (auto* clip = findClipAt (e.getPosition()))
    {
        auto mode = hitTestEdge (*clip, e.getPosition());
        setMouseCursor (mode == DragMode::move    ? juce::MouseCursor::DraggingHandCursor
                      : mode == DragMode::fadeIn  ? juce::MouseCursor::TopLeftCornerResizeCursor
                      : mode == DragMode::fadeOut ? juce::MouseCursor::TopRightCornerResizeCursor
                                                  : juce::MouseCursor::LeftRightResizeCursor);
    }
    else
    {
        setMouseCursor (juce::MouseCursor::NormalCursor);
    }
}

void TrackListPanel::TrackRow::syncThumbnails()
{
    auto clips = track.getClips();
    std::unordered_map<te::Clip*, std::unique_ptr<te::SmartThumbnail>> updated;

    for (auto* clip : clips)
    {
        auto it = thumbnails.find (clip);

        if (it != thumbnails.end())
        {
            // The clip can be repointed at another file (a different take).
            if (auto* audioClip = dynamic_cast<te::AudioClipBase*> (clip))
                if (auto file = audioClip->getAudioFile(); ! (file == it->second->file))
                    it->second->setNewFile (file);

            updated.emplace (clip, std::move (it->second));
        }
        else if (auto* audioClip = dynamic_cast<te::AudioClipBase*> (clip))
        {
            updated.emplace (clip, std::make_unique<te::SmartThumbnail> (
                edit.engine, audioClip->getAudioFile(), *this, &edit));
        }
    }

    thumbnails = std::move (updated);

    // One per take file of every open take folder.
    std::map<juce::String, std::unique_ptr<te::SmartThumbnail>> takeThumbs;

    for (auto folder : TakeFolders::getFolders (track.state))
        if ((bool) folder[TakeFolders::expandedProp])
            for (int i = 0; i < TakeFolders::getNumTakes (folder); ++i)
            {
                auto source = TakeFolders::getTake (folder, i)[TakeFolders::sourceProp].toString();

                if (takeThumbs.count (source) > 0)
                    continue;

                if (auto it = takeThumbnails.find (source); it != takeThumbnails.end())
                    takeThumbs[source] = std::move (it->second);
                else
                    takeThumbs[source] = std::make_unique<te::SmartThumbnail> (
                        edit.engine, te::AudioFile (edit.engine, te::SourceFileReference::findFileFromString (edit, source)), *this, &edit);
            }

    takeThumbnails = std::move (takeThumbs);
}

void TrackListPanel::TrackRow::paintTakeLanes (juce::Graphics& g)
{
    const auto trackColour = PT::trackColourFor (track.getColour(), colourSeed);
    const int lanesTop = takeLanesArea.getY();

    for (auto folder : TakeFolders::getFolders (track.state))
    {
        if (! (bool) folder[TakeFolders::expandedProp])
            continue;

        auto start = (double) folder[TakeFolders::startProp];
        auto end = (double) folder[TakeFolders::endProp];
        auto offset = (double) folder[TakeFolders::offsetProp];
        auto comp = TakeFolders::getComp (folder);
        const bool swiping = dragMode == DragMode::takeSwipe && swipeFolder == folder;

        for (int i = 0; i < TakeFolders::getNumTakes (folder); ++i)
        {
            auto lane = juce::Rectangle<int> (0, lanesTop + i * TakeFolders::laneHeight, getWidth(), TakeFolders::laneHeight);
            auto take = TakeFolders::getTake (folder, i);

            // The lane's name, under the track header.
            g.setColour (PT::headerBg.darker (0.15f));
            g.fillRect (lane.withRight (timelineArea.getX()));
            g.setColour (PT::textSecondary);
            g.setFont (juce::Font (juce::FontOptions (11.0f)));
            g.drawText ("Take " + juce::String (i + 1), lane.withRight (timelineArea.getX()).withTrimmedLeft (24),
                        juce::Justification::centredLeft);

            g.setColour (PT::timelineBg.darker (i % 2 == 0 ? 0.25f : 0.35f));
            g.fillRect (lane.withLeft (timelineArea.getX()));

            juce::Graphics::ScopedSaveState clipToLane (g);
            g.reduceClipRegion (lane.withLeft (timelineArea.getX()));

            auto x1 = view.timeToX (start), x2 = view.timeToX (end);
            auto takeArea = juce::Rectangle<int>::leftTopRightBottom (x1, lane.getY() + 1, x2, lane.getBottom() - 1);

            // Parts of this take in the comp: bright; the rest: dim.
            g.setColour (trackColour.withAlpha (0.18f));
            g.fillRect (takeArea);

            for (auto& s : comp)
                if (s.take == i)
                {
                    g.setColour (PT::clipColoursFor (trackColour, false).body);
                    g.fillRect (juce::Rectangle<int>::leftTopRightBottom (view.timeToX (s.start), takeArea.getY(),
                                                                         view.timeToX (s.end), takeArea.getBottom()));
                }

            if (auto it = takeThumbnails.find (take[TakeFolders::sourceProp].toString());
                it != takeThumbnails.end() && it->second->getTotalLength() > 0.0)
            {
                g.setColour (trackColour.darker (0.7f));
                it->second->drawChannels (g, takeArea, te::TimeRange (te::TimePosition::fromSeconds (offset),
                                                                      te::TimePosition::fromSeconds (offset + end - start)), TimelineMetrics::waveformZoom);
            }

            if (swiping && swipeTake == i)
            {
                g.setColour (juce::Colours::white.withAlpha (0.3f));
                g.fillRect (juce::Rectangle<int>::leftTopRightBottom (view.timeToX (juce::jmin (swipeFrom, swipeTo)), takeArea.getY(),
                                                                     view.timeToX (juce::jmax (swipeFrom, swipeTo)), takeArea.getBottom()));
            }

            g.setColour (trackColour);
            g.drawRect (takeArea, 1);
        }
    }
}

bool TrackListPanel::TrackRow::takeLaneMouseDown (const juce::MouseEvent& e)
{
    if (! takeLanesArea.contains (e.getPosition()) || e.x < timelineArea.getX() || e.mods.isPopupMenu())
        return false;

    auto laneIndex = (e.y - takeLanesArea.getY()) / TakeFolders::laneHeight;
    auto t = view.xToTime (e.x);

    for (auto folder : TakeFolders::getFolders (track.state))
    {
        if ((bool) folder[TakeFolders::expandedProp] && laneIndex < TakeFolders::getNumTakes (folder)
             && t >= (double) folder[TakeFolders::startProp] && t <= (double) folder[TakeFolders::endProp])
        {
            swipeFolder = folder;
            swipeTake = laneIndex;
            swipeFrom = swipeTo = state.maybeSnap (edit, t);
            dragMode = DragMode::takeSwipe;
            dragStartMouseX = e.x;
            repaint();
            return true;
        }
    }

    return true; // a click on an empty bit of a lane does nothing
}

void TrackListPanel::TrackRow::refresh()
{
    TONEMATIC_PROFILE_SCOPE ("TrackListPanel::TrackRow::refresh");
    commentsBox.follow();
    updateCommentsVisibility();

    if (PT::compactHeaders)
    {
        const auto field = PT::nameFieldFor (PT::trackColourFor (track.getColour(), colourSeed));

        if (nameLabel.findColour (juce::Label::backgroundColourId) != field)
        {
            nameLabel.setColour (juce::Label::backgroundColourId, field);
            nameLabel.setColour (juce::Label::textColourId, PT::textPrimary);
        }
    }

    if (auto out = Routing::getOutputName (track); outputButton.getButtonText() != out)
    {
        outputButton.setButtonText (out);
        outputButton.setTooltip ("Output: " + out + " -- click to send this track to the master, a bus or another track");
    }
    const bool armed   = AtijEngine::isTrackArmed (track);
    const bool monitor = AtijEngine::isInputMonitoringEnabled (track);
    const bool muted   = track.isMuted (false);
    const bool soloed  = track.isSolo (false);

    {
        auto* in = TrackInputs::getInput (track);
        inputButton.setTooltip ("Input: " + TrackInputs::getInputName (track) + " -- click to change");
        inputButton.setColour (juce::TextButton::buttonColourId, in != nullptr ? PT::monitorDim : PT::buttonFace);
    }

    {
        auto lane = state.getLaneKey (track.itemID);
        const bool writing = track.automationMode.get() != te::AutomationMode::read;
        viewButton.setButtonText (lane == "pan" ? "Pan" : lane.containsChar ('/') ? "Fx" : "Vol");
        viewButton.setColour (juce::TextButton::buttonColourId,
                              writing ? PT::recordDim
                                      : lane.isNotEmpty() ? PT::automationLine.darker (0.3f) : PT::buttonFace);
    }

    {
        auto inserts = PluginHosting::getInserts (track);
        juce::StringArray names;
        bool anyActive = false;

        for (auto* p : inserts)
        {
            names.add (p->getName() + (p->isEnabled() ? "" : " (bypassed)"));
            anyActive = anyActive || p->isEnabled();
        }

        insertStrip.refresh();

        fxButton.setTooltip (inserts.isEmpty() ? juce::String ("No plugins on this track -- click to add one")
                                               : "Inserts: " + names.joinIntoString (", ") + " -- click to open, bypass or add");
        fxButton.setColour (juce::TextButton::buttonColourId,
                            inserts.isEmpty() ? PT::buttonFace : anyActive ? PT::fxLit : PT::insertBypassed);
        fxButton.setColour (juce::TextButton::textColourOffId, inserts.isEmpty() || ! anyActive ? PT::textPrimary : juce::Colours::black);
    }

    armButton.setColour (juce::TextButton::buttonColourId, armed ? PT::recordLit : PT::recordDim);
    RecordingOptions::styleArmButton (armButton, track);
    monitorButton.setColour (juce::TextButton::buttonColourId, monitor ? PT::monitorLit : PT::monitorDim);
    muteButton.setColour (juce::TextButton::buttonColourId, muted ? PT::muteLit : PT::muteDim);
    juce::ignoreUnused (soloed);

    for (auto* b : { &armButton, &soloButton, &muteButton, &monitorButton })
    {
        b->setColour (juce::TextButton::textColourOnId, juce::Colours::black);
        b->setColour (juce::TextButton::textColourOffId, PT::textPrimary);
    }

    AtijEngine::styleSoloButton (soloButton, track, PT::soloLit, PT::soloDim);

    if (! nameLabel.isBeingEdited())
        nameLabel.setText (track.getName(), juce::dontSendNotification);

    setTitle (track.getName());   // (what a screen reader calls the row)

    if (auto vp = track.getVolumePlugin())
        if (! volumeSlider.isMouseButtonDown())
            volumeSlider.setValue (vp->getVolumeDb(), juce::dontSendNotification);

    // No repaint() here: the buttons/labels repaint themselves when they
    // change, SmartThumbnail repaints this row as waveforms load, and the
    // panel repaints rows when the Edit or the view changes.
    syncThumbnails();
    syncClipItems();
}

//==============================================================================
TrackListPanel::StackRow::StackRow (te::Edit& e, te::FolderTrack& s, TimelineMetrics::TimelineView& viewToShare,
                                     AtijEdit::State& editStateToShare)
    : edit (e), stack (s), view (viewToShare), state (editStateToShare)
{
    for (auto* c : std::initializer_list<juce::Component*> { &foldButton, &nameLabel, &volumeSlider, &soloButton, &muteButton, &insertStrip })
        addAndMakeVisible (c);

    insertStrip.onClicked = [this] { state.selectedTrackID = stack.itemID; };
    insertStrip.onMoreClicked = [this] { PluginHosting::showInsertMenu (stack, insertStrip); };

    foldButton.setTooltip ("Fold or unfold this Track Stack");
    foldButton.onClick = [this]
    {
        TrackStacks::setCollapsed (stack, ! TrackStacks::isCollapsed (stack));
        if (onLayoutChanged) onLayoutChanged();
    };

    nameLabel.setColour (juce::Label::textColourId, PT::textPrimary);
    nameLabel.setFont (juce::Font (juce::FontOptions (13.0f, juce::Font::bold)));
    nameLabel.setMinimumHorizontalScale (0.65f);   // (long names squeeze rather than cut, indented ones too)
    nameLabel.setEditable (false, true, false);
    nameLabel.onTextChange = [this] { stack.setName (nameLabel.getText()); };
    nameLabel.setTooltip ("Track Stack -- drag tracks onto this header to put them in (several picked ones go together); "
                          "the triangle folds it; double-click to rename; right-click for more");
    nameLabel.addMouseListener (this, false);

    volumeSlider.setTitle ("Stack volume");
    soloButton.setTitle ("Solo stack");
    muteButton.setTitle ("Mute stack");
    foldButton.setTitle ("Fold or unfold the stack");

    volumeSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    volumeSlider.setScrollWheelEnabled (false);
    volumeSlider.setRange (-60.0, 6.0, 0.1);
    volumeSlider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    volumeSlider.setDoubleClickReturnValue (true, 0.0);
    volumeSlider.setTooltip ("The whole stack's volume");
    volumeSlider.onValueChange = [this] { TrackGroups::setVolumeDb (stack, (float) volumeSlider.getValue()); };
    volumeSlider.onDragStart = [this] { TrackGroups::volumeGesture (stack, true); };
    volumeSlider.onDragEnd   = [this] { TrackGroups::volumeGesture (stack, false); };

    soloButton.onClick = [this] { if (AtijEngine::soloButtonClicked (stack)) TrackGroups::followSolo (stack); refresh(); };
    muteButton.onClick = [this] { AtijEngine::toggleMute (stack); TrackGroups::followMute (stack); refresh(); };

    refresh();
}

void TrackListPanel::StackRow::resized()
{
    // Lined up with TrackRow's header so the controls sit in the same columns.
    auto r = getLocalBounds();
    auto header = r.removeFromLeft (TimelineMetrics::trackHeaderWidth()).withHeight (TimelineMetrics::trackRowHeight);
    timelineArea = r;

    // A stack inside another stack is indented, in the tree (TrackStacks::Tree).
    const int indent = TrackStacks::Tree::indentFor (stack);

    header.removeFromLeft (6 + indent);
    foldButton.setBounds (header.removeFromLeft (18).withSizeKeepingCentre (18, 24));   // (tall: a bigger triangle)
    {
        auto nameArea = header.removeFromLeft (juce::jmax (56, 100 - indent));
        nameLabel.setBounds (nameArea.withHeight (24).translated (0, 3).reduced (2, 0));   // (the kind and count under it, in paint())
    }
    header.removeFromLeft (4);
    volumeSlider.setBounds (header.removeFromLeft (48).reduced (2));

    insertStrip.setBounds (header.removeFromRight (TimelineMetrics::insertsColumnWidth));
    insertStrip.setVisible (insertStrip.getWidth() >= 40);
    // Under the tracks' S and M: their columns are R S M I, or M S R I (the theme's layout).
    header.removeFromRight (6 + 24 + 2); // the meter and I columns

    if (PT::muteSoloFirst)
    {
        header.removeFromRight (24 + 2);  // and R
        soloButton.setBounds (header.removeFromRight (24).reduced (2));
        header.removeFromRight (2);
        muteButton.setBounds (header.removeFromRight (24).reduced (2));
    }
    else
    {
        muteButton.setBounds (header.removeFromRight (24).reduced (2));
        header.removeFromRight (2);
        soloButton.setBounds (header.removeFromRight (24).reduced (2));
    }
}

void TrackListPanel::StackRow::refresh()
{
    insertStrip.refresh();

    foldButton.setButtonText (TrackStacks::isCollapsed (stack) ? juce::String (juce::CharPointer_UTF8 ("\xe2\x96\xb6"))
                                                               : juce::String (juce::CharPointer_UTF8 ("\xe2\x96\xbc")));

    AtijEngine::styleSoloButton (soloButton, stack, PT::soloLit, PT::soloDim);
    muteButton.setColour (juce::TextButton::buttonColourId, stack.isMuted (false) ? PT::muteLit : PT::muteDim);

    for (auto* b : { &soloButton, &muteButton })
    {
        b->setColour (juce::TextButton::textColourOnId, juce::Colours::black);
        b->setColour (juce::TextButton::textColourOffId, PT::textPrimary);
    }

    if (! nameLabel.isBeingEdited())
        nameLabel.setText (stack.getName(), juce::dontSendNotification);

    setTitle (stack.getName());

    if (auto vp = stack.getVolumePlugin())
    {
        if (! volumeSlider.isMouseButtonDown())
            volumeSlider.setValue (vp->getVolumeDb(), juce::dontSendNotification);
    }
    else if (auto vca = TrackStacks::getVcaPlugin (stack))
    {
        if (! volumeSlider.isMouseButtonDown())
            volumeSlider.setValue (vca->getVolumeDb(), juce::dontSendNotification);
    }
}

void TrackListPanel::StackRow::paint (juce::Graphics& g)
{
    TONEMATIC_PROFILE_SCOPE ("TrackListPanel::StackRow::paint");
    const auto colour = PT::trackColourFor (stack.getColour(), AtijEngine::trackColourSeed (stack));

    g.setColour (PT::headerBg.brighter (0.06f));
    g.fillRect (getLocalBounds().withWidth (timelineArea.getX()));
    g.setColour (colour);
    if (TrackStacks::getStack (stack) == nullptr)   // (nested: the outer stack's rail is there)
        g.fillRect (getLocalBounds().removeFromLeft (6));
    g.fillRect (getLocalBounds().withWidth (timelineArea.getX()).removeFromBottom (2));

    auto colourOf = [] (te::FolderTrack& s) { return PT::trackColourFor (s.getColour(), AtijEngine::trackColourSeed (s)); };
    TrackStacks::Tree::paintGuides (g, stack, getHeight(), colourOf);

    // The stack's own header: a bar in its colour (Logic's stack main track).
    const int depth = juce::jmin (TrackStacks::getDepth (stack), TrackStacks::Tree::maxLevels);
    const int barLeft = depth == 0 ? 0 : TrackStacks::Tree::railX (depth) - TrackStacks::Tree::indentPerLevel / 2;
    g.setColour (colour.withAlpha (0.30f));
    g.fillRect (juce::Rectangle<int>::leftTopRightBottom (barLeft, 0, timelineArea.getX(), getHeight()));

    // Unfolded with tracks inside: its rail starts under the triangle.
    if (! TrackStacks::isCollapsed (stack) && ! stack.getAllSubTracks (false).isEmpty())
    {
        const int x = TrackStacks::Tree::railX (depth);
        const auto fold = foldButton.getBounds();
        g.setColour (colour.brighter (0.5f));
        g.fillRect (juce::Rectangle<int>::leftTopRightBottom (x - 1, fold.getBottom(), x + TrackStacks::Tree::railWidth - 1, getHeight()));
    }

    // What it is and how many tracks, under the name.
    {
        const auto n = stack.getAllSubTracks (false).size();
        const auto name = nameLabel.getBounds();
        g.setColour (PT::textSecondary);
        g.setFont (juce::FontOptions (10.0f));
        auto out = Routing::getOutputName (stack);
        g.drawText (juce::String (stack.isSubmixFolder() ? "Summing" : "Folder") + " - " + juce::String (n) + (n == 1 ? " track" : " tracks")
                      + (stack.isSubmixFolder() && out != "Master" && ! stack.isPartOfSubmix() ? "  " + out : juce::String()),
                    juce::Rectangle<int> (name.getX() + 3, name.getBottom(), 150, 13), juce::Justification::centredLeft, false);
    }

    g.setColour (PT::timelineBg.darker (0.15f));
    g.fillRect (timelineArea);

    juce::Graphics::ScopedSaveState clipToTimeline (g);
    g.reduceClipRegion (timelineArea);

    // Every clip of every track inside, as a flat block -- Logic's stack
    // summary regions.
    auto lane = timelineArea.reduced (0, 4);

    for (auto* t : stack.getAllAudioSubTracks (true))
    {
        for (auto* clip : t->getClips())
        {
            auto range = clip->getEditTimeRange();
            auto x = view.timeToX (range.getStart().inSeconds());
            auto w = juce::jmax (2, juce::roundToInt (range.getLength().inSeconds() * view.pixelsPerSecond));
            auto block = juce::Rectangle<int> (x, lane.getY(), w, lane.getHeight());

            if (block.intersects (timelineArea))
            {
                g.setColour (PT::clipColoursFor (colour, false).body.withAlpha (0.45f));
                g.fillRect (block);
                g.setColour (colour);
                g.drawRect (block, 1);
            }
        }
    }

    if (! state.timeSelection.isEmpty() && state.selectionTracks.isEmpty())
    {
        auto x1 = view.timeToX (state.timeSelection.getStart().inSeconds());
        auto x2 = view.timeToX (state.timeSelection.getEnd().inSeconds());
        g.setColour (PT::selectionFill);
        g.fillRect (juce::Rectangle<int>::leftTopRightBottom (x1, timelineArea.getY(), x2, timelineArea.getBottom()));
    }

    auto playheadX = view.timeToX (edit.getTransport().getPosition().inSeconds());

    if (playheadX >= timelineArea.getX() && playheadX <= timelineArea.getRight())
    {
        g.setColour (juce::Colours::yellow.withAlpha (0.8f));
        g.drawVerticalLine (playheadX, (float) timelineArea.getY(), (float) timelineArea.getBottom());
    }
}

void TrackListPanel::StackRow::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
        showStackMenu();
    else if (e.eventComponent == this && e.x < timelineArea.getX())
        foldButton.triggerClick(); // a click on the header's background folds too
}

void TrackListPanel::StackRow::showStackMenu()
{
    enum { renameId = 1, foldId, newTrackId, unstackId, deleteId, defaultColourId, outputId, colourBase = 100 };

    juce::PopupMenu colours;
    colours.addItem (defaultColourId, "Automatic", true, stack.getColour().getAlpha() == 0);

    for (int i = 0; i < (int) std::size (PT::pickableTrackColours); ++i)
        colours.addItem (colourBase + i, PT::pickableTrackColourNames[i], true, stack.getColour() == PT::pickableTrackColours[i]);

    juce::PopupMenu menu;
    menu.addSectionHeader ("Track Stack: " + stack.getName());
    menu.addItem (renameId, "Rename...");
    menu.addSubMenu ("Colour", colours);
    menu.addItem (foldId, TrackStacks::isCollapsed (stack) ? "Unfold" : "Fold");

    if (stack.isSubmixFolder())
        menu.addItem (outputId, "Output: " + Routing::getOutputName (stack) + "...");

    menu.addSeparator();
    menu.addItem (newTrackId, "New Track in Stack");
    menu.addSeparator();
    menu.addItem (unstackId, "Unstack (keep the tracks)");
    menu.addItem (deleteId, "Delete Stack and Its Tracks");

    juce::Component::SafePointer<StackRow> sp (this);
    te::FolderTrack::Ptr stackPtr (&stack);
    auto& ed = edit;

    menu.showMenuAsync (juce::PopupMenu::Options(), [sp, stackPtr, &ed] (int result)
    {
        if (result == 0)
            return;

        auto layoutChanged = [sp]
        {
            if (sp != nullptr && sp->onLayoutChanged)
                sp->onLayoutChanged(); // may delete this row -- nothing after it
        };

        if (result == renameId && sp != nullptr)
            sp->nameLabel.showEditor();
        else if (result == defaultColourId)
            stackPtr->setColour ({});
        else if (result >= colourBase)
            stackPtr->setColour (PT::pickableTrackColours[result - colourBase]);
        else if (result == foldId && sp != nullptr)
            sp->foldButton.triggerClick();
        else if (result == outputId && sp != nullptr)
            Routing::showOutputMenu (*stackPtr, *sp, [sp] { if (sp != nullptr) sp->repaint(); });
        else if (result == newTrackId)
        {
            AtijEngine::freezeTrackNames (ed);
            auto children = stackPtr->getAllSubTracks (false);
            if (auto t = ed.insertNewAudioTrack (te::TrackInsertPoint (stackPtr.get(), children.isEmpty() ? nullptr : children.getLast()), nullptr))
                TrackInputs::assignDefaultInput (*t);

            AtijEngine::freezeTrackNames (ed);
            TrackStacks::setCollapsed (*stackPtr, false);
            layoutChanged();
        }
        else if (result == unstackId)
        {
            AtijEngine::freezeTrackNames (ed);
            TrackStacks::unstack (*stackPtr);
            layoutChanged();
        }
        else if (result == deleteId)
        {
            AtijEngine::freezeTrackNames (ed);
            ed.deleteTrack (stackPtr.get());
            layoutChanged();
        }
    });
}

//==============================================================================
TrackListPanel::TrackListPanel (te::Edit& editToShow, TimelineMetrics::TimelineView& viewToShare,
                                AtijEdit::State& editStateToShare)
    : edit (editToShow), view (viewToShare), state (editStateToShare)
{
    addAndMakeVisible (addTrackButton);
    addAndMakeVisible (autoRouteButton);
    addAndMakeVisible (rowArea);
    edit.state.addListener (this);
    addAndMakeVisible (horizontalScrollBar);
    horizontalScrollBar.addListener (this);
    horizontalScrollBar.setAutoHide (false);
    addChildComponent (verticalScrollBar);
    verticalScrollBar.addListener (this);
    verticalScrollBar.setAutoHide (false);

    addTrackButton.onClick = [this]
    {
        if (onAddTracks)
            return onAddTracks();

        if (auto* track = AtijEngine::getOrAddAudioTrack (edit, (int) te::getAudioTracks (edit).size()))
            TrackInputs::assignDefaultInput (*track); // the next free input, as in Pro Tools

        rebuildRows();
    };

    autoRouteButton.onClick = [this]
    {
        edit.getUndoManager().beginNewTransaction ("Auto-Route Inputs");
        auto failures = AtijEngine::routeAllInputsToNewTracks (edit);
        rebuildRows();

        if (! failures.isEmpty())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Auto-Route Inputs",
                                                    "Some inputs couldn't be given a track:\n\n" + failures.joinIntoString ("\n"));
    };

    rebuildRows();
    startTimerHz (20);
}

TrackListPanel::~TrackListPanel()
{
    if (wasRecording)   // (closed mid-take: let go of the MIDI inputs while the engine's still here)
        LiveMidiTake::get().end();

    edit.state.removeListener (this);
    verticalScrollBar.removeListener (this);
}

void TrackListPanel::rebuildRows()
{
    entries.clear();
    rows.clear();
    stackRows.clear();
    AtijEngine::defaultAutomationModesToRead (edit); // new tracks start in Read
    layoutSignature = getLayoutSignature();

    for (auto* t : TrackStacks::getMixerTracks (edit))
    {
        // Hidden inside a folded stack (at any level)?
        bool hidden = false;

        for (auto* s = TrackStacks::getStack (*t); s != nullptr; s = TrackStacks::getStack (*s))
            hidden = hidden || TrackStacks::isCollapsed (*s);

        // Hidden from the Tracks list (PT's show/hide).
        hidden = hidden || TrackStacks::isHiddenTrack (*t);

        if (TrackStacks::isStack (*t))
        {
            auto* stackRow = stackRows.add (new StackRow (edit, *static_cast<te::FolderTrack*> (t), view, state));
            stackRow->onLayoutChanged = [this]
            {
                // Deferred: this rebuild deletes the row that asked for it.
                juce::Component::SafePointer<TrackListPanel> sp (this);
                juce::MessageManager::callAsync ([sp] { if (sp != nullptr) sp->rebuildRows(); });
            };
            rowArea.addChildComponent (stackRow);
            stackRow->setVisible (! hidden);
            entries.push_back ({ stackRow, t, hidden });
            continue;
        }

        auto* track = dynamic_cast<te::AudioTrack*> (t);

        if (track == nullptr)
            continue;

        auto* row = rows.add (new TrackRow (edit, *track, view, state, [this, track]
        {
            AtijEngine::freezeTrackNames (edit);
            edit.deleteTrack (track);
            rebuildRows();
        }));

        row->rowIndex = rows.size() - 1;
        row->onTrackDragOver = [this] (te::AudioTrack& t, std::optional<juce::Point<int>> screenPos)
        {
            if (! screenPos.has_value())
            {
                dropTarget = {};
                dragging.clearQuick();
            }
            else
            {
                dragging = tracksToMoveWith (t);
                dropTarget = findDropTarget (*screenPos, dragging);
                dropPointer = getLocalPoint (nullptr, *screenPos);
            }

            repaint();
        };
        row->onTrackDrop = [this] (te::AudioTrack& t, juce::Point<int> screenPos)
        {
            const auto moving = tracksToMoveWith (t);
            const auto target = findDropTarget (screenPos, moving);

            if (target.kind == DropTarget::none)
                return;

            // Deferred: the move rebuilds the rows, including the one whose
            // mouseUp called this.
            juce::Component::SafePointer<TrackListPanel> sp (this);
            juce::Array<te::AudioTrack::Ptr> movingPtrs;
            te::Track::Ptr targetPtr (target.target);
            const auto kind = target.kind;

            for (auto* m : moving)
                movingPtrs.add (m);

            juce::MessageManager::callAsync ([sp, movingPtrs, targetPtr, kind]
            {
                if (sp == nullptr)
                    return;

                juce::Array<te::AudioTrack*> tracks;

                for (auto& m : movingPtrs)
                    tracks.add (m.get());

                sp->applyDrop ({ kind, targetPtr.get(), nullptr }, tracks);
            });
        };

        rowArea.addChildComponent (row);
        row->setVisible (! hidden);
        entries.push_back ({ row, track, hidden });
    }

    resized();
}

juce::String TrackListPanel::getLayoutSignature() const
{
    auto s = TrackStacks::getLayoutSignature (edit);

    for (auto* stack : TrackStacks::getStacks (edit))
        s << (TrackStacks::isCollapsed (*stack) ? "f" : "u");

    for (auto* t : TrackStacks::getMixerTracks (edit))
        s << (TrackStacks::isHiddenTrack (*t) ? "h" : "") << (TimelineMetrics::isPinned (t->state) ? "p" : "")
          << (TimelineMetrics::hasSpacerBelow (t->state) ? "_" : "");

    return s;
}

int TrackListPanel::getEntryHeight (const Entry& entry) const
{
    return entry.hidden ? 0 : TimelineMetrics::getRowHeight (entry.track->state);
}

// The spacer below a row (none when it's folded away).
static int entryGap (bool hidden, const juce::ValueTree& trackState)
{
    return ! hidden && TimelineMetrics::hasSpacerBelow (trackState) ? TimelineMetrics::spacerHeight : 0;
}

juce::Array<te::AudioTrack*> TrackListPanel::tracksToMoveWith (te::AudioTrack& track) const
{
    juce::Array<te::AudioTrack*> result;

    if (state.numSelectedTracks() > 1 && state.isTrackSelected (track.itemID))
        for (auto* t : TrackStacks::getTracks (edit, state.getSelectedTrackIDs()))
            if (auto* at = dynamic_cast<te::AudioTrack*> (t))
                result.add (at);

    if (result.isEmpty())
        result.add (&track);

    return result;
}

TrackListPanel::DropTarget TrackListPanel::findDropTarget (juce::Point<int> screenPos, const juce::Array<te::AudioTrack*>& moving) const
{
    const auto area = rowArea.getScreenBounds();

    if (screenPos.y < area.getY() || screenPos.y >= area.getBottom())
        return {};

    int lastBottom = area.getY();

    for (auto& entry : entries)
    {
        if (entry.hidden)
            continue;

        auto* c = entry.component;
        const auto b = c->getScreenBounds();
        lastBottom = juce::jmax (lastBottom, b.getBottom());

        if (screenPos.y < b.getY() || screenPos.y >= b.getBottom())
            continue;

        const float f = (float) (screenPos.y - b.getY()) / (float) juce::jmax (1, b.getHeight());

        if (auto* stackRow = dynamic_cast<StackRow*> (c))
            return { f < 0.25f ? DropTarget::before : DropTarget::intoStack, &stackRow->getStack(), c };

        if (auto* trackRow = dynamic_cast<TrackRow*> (c))
        {
            if (moving.contains (&trackRow->getTrack()))
                return {};   // (over itself: nothing)

            return { f < 0.28f ? DropTarget::before : f > 0.72f ? DropTarget::after : DropTarget::onto, &trackRow->getTrack(), c };
        }
    }

    return screenPos.y >= lastBottom ? DropTarget { DropTarget::atEnd, nullptr, nullptr } : DropTarget {};
}

juce::String TrackListPanel::describe (const DropTarget& d, const juce::Array<te::AudioTrack*>& moving) const
{
    const auto what = moving.size() == 1 ? moving.getFirst()->getName() : juce::String (moving.size()) + " tracks";

    switch (d.kind)
    {
        case DropTarget::before:
        case DropTarget::after:
            if (auto* stack = TrackStacks::getStack (*d.target))
                return "Into " + stack->getName();

            return "Move " + what;

        case DropTarget::onto:
            if (auto* stack = TrackStacks::getStack (*d.target))
                return "Add to " + stack->getName();

            return "New Summing Stack with " + d.target->getName();

        case DropTarget::intoStack:  return "Into " + d.target->getName();
        case DropTarget::atEnd:      return "Move " + what + " to the end";
        case DropTarget::none:       break;
    }

    return {};
}

void TrackListPanel::applyDrop (const DropTarget& d, juce::Array<te::AudioTrack*> moving)
{
    moving.removeAllInstancesOf (nullptr);

    if (moving.isEmpty() || d.kind == DropTarget::none || (d.target == nullptr && d.kind != DropTarget::atEnd))
        return;

    const auto order = te::getAllTracks (edit);
    std::sort (moving.begin(), moving.end(), [&order] (te::AudioTrack* a, te::AudioTrack* b) { return order.indexOf (a) < order.indexOf (b); });

    auto& um = edit.getUndoManager();
    AtijEngine::freezeTrackNames (edit);

    // In `parent`, one after another after `preceding` (never after one of themselves).
    auto placeAfter = [&] (te::Track* parent, te::Track* preceding)
    {
        while (preceding != nullptr && moving.contains (dynamic_cast<te::AudioTrack*> (preceding)))
            preceding = preceding->getSiblingTrack (-1, true);

        for (auto* t : moving)
        {
            edit.moveTrack (t, te::TrackInsertPoint (parent, preceding));
            preceding = t;
        }
    };

    switch (d.kind)
    {
        case DropTarget::before:
            um.beginNewTransaction ("Move Track");
            placeAfter (d.target->getParentTrack(), d.target->getSiblingTrack (-1, true));
            break;

        case DropTarget::after:
            um.beginNewTransaction ("Move Track");
            placeAfter (d.target->getParentTrack(), d.target);
            break;

        case DropTarget::onto:
            if (auto* stack = TrackStacks::getStack (*d.target))
            {
                um.beginNewTransaction ("Add to Stack");
                placeAfter (stack, d.target);
                TrackStacks::setCollapsed (*stack, false);
            }
            else
            {
                um.beginNewTransaction ("New Summing Stack");
                juce::Array<te::Track*> tracks { d.target };

                for (auto* t : moving)
                    tracks.add (t);

                if (auto* stack = TrackStacks::createStackFrom (tracks, true))
                    TrackStacks::setCollapsed (*stack, false);
            }
            break;

        case DropTarget::intoStack:
            if (auto* stack = dynamic_cast<te::FolderTrack*> (d.target))
            {
                um.beginNewTransaction ("Move into Stack");
                juce::Array<te::Track*> tracks;

                for (auto* t : moving)
                    tracks.add (t);

                TrackStacks::moveIntoStack (tracks, *stack);
                TrackStacks::setCollapsed (*stack, false);
            }
            break;

        case DropTarget::atEnd:
        {
            um.beginNewTransaction ("Move Track");
            te::Track* last = nullptr;

            for (auto* t : te::getAllTracks (edit))
                if (t->getParentTrack() == nullptr)
                    last = t;

            placeAfter (nullptr, last);
            break;
        }

        case DropTarget::none:
            break;
    }

    rebuildRows();
}

void TrackListPanel::paintOverChildren (juce::Graphics& g)
{
    if (dropTarget.kind == DropTarget::none)
        return;

    const auto accent = PT::toolSelected;
    auto boundsOf = [this] (juce::Component* c) { return getLocalArea (c->getParentComponent(), c->getBounds()); };

    switch (dropTarget.kind)
    {
        case DropTarget::before:
        case DropTarget::after:
        {
            // A line where it lands, starting at the level it lands at.
            const auto b = boundsOf (dropTarget.row);
            const int y = dropTarget.kind == DropTarget::before ? b.getY() : b.getBottom();
            const int x = b.getX() + 12 + TrackStacks::Tree::indentFor (*dropTarget.target);
            g.setColour (accent);
            g.fillRect (x, y - 2, b.getRight() - x, 4);
            g.fillEllipse ((float) x - 6.0f, (float) y - 6.0f, 12.0f, 12.0f);
            break;
        }

        case DropTarget::onto:
        case DropTarget::intoStack:
        {
            const auto b = boundsOf (dropTarget.row);
            g.setColour (accent.withAlpha (0.18f));
            g.fillRect (b);
            g.setColour (accent);
            g.drawRect (b, 3);
            break;
        }

        case DropTarget::atEnd:
        {
            const int y = rowArea.getY() + getRowTop (rows.size()) - scrollY;   // (pinned rows are counted in getRowTop)
            g.setColour (accent);
            g.fillRect (12, y - 2, rowArea.getWidth() - 12, 4);
            break;
        }

        case DropTarget::none:
            break;
    }

    // What the drop will do, by the pointer.
    if (auto text = describe (dropTarget, dragging); text.isNotEmpty())
    {
        const juce::Font font (juce::FontOptions (13.0f, juce::Font::bold));
        const int w = juce::GlyphArrangement::getStringWidthInt (font, text) + 20;
        auto label = juce::Rectangle<int> (dropPointer.x + 18, dropPointer.y - 13, w, 26)
                         .constrainedWithin (getLocalBounds().reduced (4));
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.fillRoundedRectangle (label.toFloat().translated (2.0f, 2.0f), 6.0f);
        g.setColour (accent);
        g.fillRoundedRectangle (label.toFloat(), 6.0f);
        g.setColour (juce::Colours::white);
        g.setFont (font);
        g.drawText (text, label, juce::Justification::centred, false);
    }
}

void TrackListPanel::deleteSelectedTrack()
{
    if (auto* track = te::findTrackForID (edit, state.selectedTrackID))
    {
        AtijEngine::freezeTrackNames (edit);
        edit.deleteTrack (track);
        state.selectedTrackID = {};
        rebuildRows();
    }
}

void TrackListPanel::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (e.mods.isCommandDown())
    {
        // Ctrl/Cmd+wheel zooms, keeping the time under the cursor fixed.
        auto factor = wheel.deltaY > 0.0f ? 1.15 : 1.0 / 1.15;
        view.zoomAroundX (e.getEventRelativeTo (this).getPosition().x, factor);
        return;
    }

    auto absX = wheel.deltaX < 0.0f ? -wheel.deltaX : wheel.deltaX;
    auto absY = wheel.deltaY < 0.0f ? -wheel.deltaY : wheel.deltaY;

    // A plain wheel scrolls the track list vertically, as in PT -- but
    // only when there's anything to scroll; otherwise (and for Shift+wheel
    // or a sideways trackpad swipe) it pans the timeline, as before.
    const bool canScrollVertically = verticalScrollBar.isVisible();

    if (absY >= absX && ! e.mods.isShiftDown() && canScrollVertically)
    {
        scrollY = juce::roundToInt (scrollY - wheel.deltaY * 200.0f);
        layoutRows();
        return;
    }

    auto delta = (absX > absY) ? wheel.deltaX : wheel.deltaY;
    view.scrollSeconds = juce::jmax (0.0, view.scrollSeconds - delta * 4.0);
    followSuspended = wasRunning;   // (looking elsewhere while it plays)
}

void TrackListPanel::scrollBarMoved (juce::ScrollBar* bar, double newRangeStart)
{
    if (bar == &horizontalScrollBar)
    {
        view.scrollSeconds = juce::jmax (0.0, newRangeStart); // the timer repaints the rows and ruler follow
        followSuspended = wasRunning;   // (looking elsewhere while it plays)
        return;
    }

    scrollY = juce::roundToInt (newRangeStart);
    layoutRows();
}

void TrackListPanel::updateHorizontalScrollBar()
{
    auto visibleSeconds = juce::jmax (1, horizontalScrollBar.getWidth()) / view.pixelsPerSecond;
    auto total = juce::jmax (edit.getLength().inSeconds() + 30.0, view.scrollSeconds + visibleSeconds);

    horizontalScrollBar.setRangeLimits (0.0, total, juce::dontSendNotification);
    horizontalScrollBar.setCurrentRange (view.scrollSeconds, visibleSeconds, juce::dontSendNotification);
}

// Row indices here are into `rows` (audio tracks only) -- stack headers
// take up space but aren't drop targets of their own.
int TrackListPanel::getRowTop (int index) const
{
    int y = 0;

    for (auto& entry : entries)
    {
        if (index < rows.size() && entry.component == rows[index])
            return y;

        y += getEntryHeight (entry) + entryGap (entry.hidden, entry.track->state);
    }

    return y;
}

int TrackListPanel::getContentHeight() const
{
    return getRowTop (rows.size());
}

juce::Rectangle<int> TrackListPanel::rowBoundsOf (const te::Track& track) const
{
    for (auto& entry : entries)
        if (entry.track == &track)
            return entry.component->getBounds();

    return {};
}

void TrackListPanel::headerWidthChanged()
{
    for (auto& entry : entries)
        entry.component->resized();

    resized();
    repaint();
}

bool TrackListPanel::scrollToTrack (te::EditItemID id)
{
    int y = 0;

    for (auto& entry : entries)
    {
        if (entry.track->itemID == id)
        {
            if (entry.hidden)
                return false;

            if (! TimelineMetrics::isPinned (entry.track->state))   // (pinned ones are always in view)
            {
                const int h = getEntryHeight (entry);
                const int visible = rowArea.getHeight() - pinnedArea;

                if (y < scrollY || y + h > scrollY + visible)
                    scrollToY (juce::jmax (0, y - juce::jmax (0, (visible - h) / 3)));
            }

            return true;
        }

        if (! TimelineMetrics::isPinned (entry.track->state))
            y += getEntryHeight (entry) + entryGap (entry.hidden, entry.track->state);
    }

    return false;
}

int TrackListPanel::fitTracksToWindow()
{
    int count = 0, fixed = 0;

    for (auto& entry : entries)
    {
        if (entry.hidden)
            continue;

        ++count;
        fixed += entryGap (false, entry.track->state) + TakeFolders::getExtraLaneHeight (entry.track->state);
    }

    if (count == 0)
        return 0;

    constexpr auto& presets = TimelineMetrics::trackHeights;
    const int h = juce::jlimit (presets[0].pixels, presets[std::size (presets) - 1].pixels, (rowArea.getHeight() - fixed) / count);

    for (auto& entry : entries)
        if (! entry.hidden)
            entry.track->state.setProperty (TimelineMetrics::trackHeightProperty, h, nullptr);   // (a view setting: not undoable)

    scrollY = 0;
    resized();
    return h;
}

void TrackListPanel::layoutRows()
{
    // Pinned tracks first, fixed at the top; the rest scroll in the room below them.
    int pinnedHeight = 0;

    for (auto& entry : entries)
        if (! entry.hidden && TimelineMetrics::isPinned (entry.track->state))
            pinnedHeight += getEntryHeight (entry) + entryGap (entry.hidden, entry.track->state);

    pinnedHeight = juce::jmin (pinnedHeight, rowArea.getHeight() / 2);   // (always some room to scroll)
    auto contentHeight = getContentHeight() - pinnedHeight;
    auto visibleHeight = rowArea.getHeight() - pinnedHeight;

    scrollY = juce::jlimit (0, juce::jmax (0, contentHeight - visibleHeight), scrollY);

    int top = 0, pinnedTop = 0;

    for (auto& entry : entries)
    {
        auto h = getEntryHeight (entry);
        const int gap = entryGap (entry.hidden, entry.track->state);

        if (! entry.hidden && TimelineMetrics::isPinned (entry.track->state))
        {
            entry.component->setBounds (0, pinnedTop, rowArea.getWidth(), juce::jmax (1, h));
            entry.component->toFront (false);
            pinnedTop += h + gap;
            continue;
        }

        entry.component->setBounds (0, pinnedHeight + top - scrollY, rowArea.getWidth(), juce::jmax (1, h));
        top += h + gap;
    }

    pinnedArea = pinnedHeight;

    verticalScrollBar.setRangeLimits (0.0, (double) juce::jmax (contentHeight, visibleHeight), juce::dontSendNotification);
    verticalScrollBar.setCurrentRange ((double) scrollY, (double) visibleHeight, juce::dontSendNotification);
}

bool TrackListPanel::isInterestedInFileDrag (const juce::StringArray& files)
{
    auto wildcard = SessionFiles::getImportWildcard (edit.engine);

    for (auto& f : files)
        for (auto& pattern : juce::StringArray::fromTokens (wildcard, ";", {}))
            if (juce::File (f).getFileName().matchesWildcard (pattern.trim(), true))
                return true;

    return false;
}

bool TrackListPanel::isInterestedInDragSource (const SourceDetails& details)
{
    return ! MediaBrowser::getDraggedFiles (details).isEmpty() || ! PluginBrowser::getDraggedPlugins (details).isEmpty();
}

void TrackListPanel::itemDropped (const SourceDetails& details)
{
    // Plugins from the Plugin Browser: onto the track under the drop.
    if (auto keys = PluginBrowser::getDraggedPlugins (details); ! keys.isEmpty())
    {
        if (auto* track = trackAt (details.localPosition))
            PluginBrowser::insertDragged (*track, keys);

        return;
    }

    filesDropped (MediaBrowser::getDraggedFiles (details), details.localPosition.x, details.localPosition.y);
}

te::AudioTrack* TrackListPanel::trackAt (juce::Point<int> p) const
{
    for (auto* row : rows)
        if (row->isVisible() && row->getBounds().translated (rowArea.getX(), rowArea.getY()).contains (p))
            return &row->getTrack();

    return nullptr;
}

void TrackListPanel::filesDropped (const juce::StringArray& files, int x, int y)
{
    auto start = juce::jmax (0.0, x >= TimelineMetrics::trackHeaderWidth() ? state.maybeSnap (edit, view.xToTime (x))
                                                                          : edit.getTransport().getPosition().inSeconds());

    // Which existing track the drop landed on (or past the end = new tracks).
    int trackIndex = (int) te::getAudioTracks (edit).size();

    for (int i = 0; i < rows.size(); ++i)
        if (rows[i]->isVisible() && rows[i]->getBounds().translated (rowArea.getX(), rowArea.getY()).contains (x, y))
            trackIndex = i;

    juce::StringArray errors;

    for (auto& path : files)
    {
        juce::File f (path);
        const bool isNewTrack = trackIndex >= (int) te::getAudioTracks (edit).size();
        auto* track = AtijEngine::getOrAddAudioTrack (edit, trackIndex);

        if (isNewTrack)
            track->setName (f.getFileNameWithoutExtension());

        if (auto error = SessionFiles::importAudio (*track, f, start); error.isNotEmpty())
        {
            errors.add (error);

            if (isNewTrack)
                edit.deleteTrack (track);

            continue;
        }

        ++trackIndex;
    }

    rebuildRows();

    if (! errors.isEmpty())
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                "Import Audio", errors.joinIntoString ("\n"));
}

void TrackListPanel::paint (juce::Graphics& g)
{
    TONEMATIC_PROFILE_SCOPE ("TrackListPanel::paint");
    g.fillAll (PT::panelBg);
}

void TrackListPanel::resized()
{
    auto r = getLocalBounds();
    auto bottom = r.removeFromBottom (32);
    horizontalScrollBar.setBounds (bottom.withTrimmedLeft (TimelineMetrics::trackHeaderWidth()).reduced (0, 9));
    addTrackButton.setBounds (bottom.removeFromLeft (120).reduced (2));
    autoRouteButton.setBounds (bottom.removeFromLeft (160).reduced (2));
    updateHorizontalScrollBar();

    // Only take room for the scrollbar when the rows don't all fit.
    const bool needsScroll = getContentHeight() > r.getHeight();
    verticalScrollBar.setVisible (needsScroll);

    if (needsScroll)
        verticalScrollBar.setBounds (r.removeFromRight (12));

    rowArea.setBounds (r);
    layoutRows();
}

void TrackListPanel::timerCallback()
{
    TONEMATIC_PROFILE_SCOPE ("TrackListPanel::timerCallback");
    if (heightsChanged)
    {
        heightsChanged = false;
        resized();
    }

    // The track list can change underneath this view (undo/redo, the
    // menu bar) -- catch up, the same way MixPanel does.
    if (getLayoutSignature() != layoutSignature)
        rebuildRows();

    auto& transport = edit.getTransport();
    auto& sel = state.timeSelection;

    // A MIDI take is drawn as it's played (LiveMidiTake listens while recording).
    if (const bool recording = transport.isRecording(); recording != wasRecording)
    {
        wasRecording = recording;

        if (recording)
        {
            LiveMidiTake::get().begin (edit.engine);
        }
        else
        {
            LiveMidiTake::get().end();

            // Takes from an MPE controller play their per-note expression (once
            // Tracktion has made the clips, a moment after Stop).
            juce::Component::SafePointer<TrackListPanel> sp (this);
            juce::Timer::callAfterDelay (600, [sp] { if (sp != nullptr) NoteExpression::useMpeWhereThereIsExpression (sp->edit); });
        }
    }

    // Page scrolling: when the playhead runs off the right edge (or loops
    // back before the left), the view turns to the next page with it.
    if (const bool running = transport.isPlaying() || transport.isRecording(); running != wasRunning)
    {
        wasRunning = running;
        followSuspended = false;
    }

    if (wasRunning && ! followSuspended && horizontalScrollBar.getWidth() > 0)
    {
        const double visible = horizontalScrollBar.getWidth() / view.pixelsPerSecond;
        const double position = transport.getPosition().inSeconds();

        if (position > view.scrollSeconds + visible * 0.98 || position < view.scrollSeconds)
            view.scrollSeconds = juce::jmax (0.0, position - visible * 0.02);
    }

    updateHorizontalScrollBar();

    const bool viewChanged = changeDetector.changed ({ transport.getPosition().inSeconds(),
                                                       view.scrollSeconds, view.pixelsPerSecond,
                                                       (double) state.selectedClipID.getRawID(),
                                                       (double) state.selectedTrackID.getRawID(),
                                                       sel.getStart().inSeconds(), sel.getEnd().inSeconds(),
                                                       (double) state.selectionTracks.size() });

    if (viewChanged || editChanged || transport.isRecording())
    {
        editChanged = false;

        for (auto& entry : entries)
            if (! entry.hidden)
                entry.component->repaint(); // keeps the playhead line moving smoothly
    }

    for (auto* row : rows)
        if (row->isVisible())
            row->updateMeter();

    if (++refreshCounter >= 5)
    {
        refreshCounter = 0;

        for (auto* row : rows)
            if (row->isVisible())
                row->refresh(); // repaints again itself, on top of the above

        for (auto* stackRow : stackRows)
            stackRow->refresh();
    }
}

void TrackListPanel::visibilityChanged()
{
    // Only while on screen: hidden (Edit/Mix/Master switch), the timer
    // kept refreshing for nothing -- the Mix window alone was 2% of a core
    // at idle with 27 tracks.
    if (isVisible())
        startTimerHz (20);
    else
        stopTimer();
}
