#include "StartupProfile.h"
#include "SongKey.h"
#include "RulerBar.h"
#include "Dialogs.h"
#include "TempoMap.h"
#include "ChordTrack.h"
#include "pt/PTColours.h"

RulerBar::RulerBar (te::Edit& editToShow, TimelineMetrics::TimelineView& viewToShare)
    : edit (editToShow), view (viewToShare)
{
    // Fast enough for the playhead marker to look like continuous motion
    // during playback, not a slow-ticking clock.
    startTimerHz (25);
    edit.getMarkerManager().addChangeListener (this);
}

RulerBar::~RulerBar()
{
    edit.getMarkerManager().removeChangeListener (this);
}

//==============================================================================
juce::Rectangle<int> RulerBar::getLaneBounds (Lane lane) const
{
    auto r = getLocalBounds();
    auto bars = r.removeFromTop (barsLaneHeight);
    auto arranger = r.removeFromTop (arrangerHeight());
    auto meter = r.removeFromTop (meterHeight());
    auto tempo = r.removeFromTop (tempoHeight());
    return lane == Lane::bars ? bars : lane == Lane::arranger ? arranger : lane == Lane::meter ? meter : lane == Lane::tempo ? tempo : r;
}

RulerBar::Lane RulerBar::laneAt (int y) const
{
    if (y < barsLaneHeight)                    return Lane::bars;
    if (y < barsLaneHeight + arrangerHeight())  return Lane::arranger;
    if (y < barsLaneHeight + arrangerHeight() + meterHeight())  return Lane::meter;
    if (y < barsLaneHeight + arrangerHeight() + meterHeight() + tempoHeight())  return Lane::tempo;
    return Lane::chords;
}

juce::Rectangle<int> RulerBar::getInsertsToggleBounds() const
{
    return { 10, 4, 56, 16 };
}

// The "+" beside Inserts: add tracks, as the + over Logic's track headers.
static juce::Rectangle<int> addTracksBounds()   { return { 72, 3, 24, 18 }; }

juce::String RulerBar::getTooltip()
{
    if (addTracksBounds().contains (getMouseXYRelative()))
        return "Add tracks: New Tracks dialog (Ctrl+click: one audio track now)";

    if (const auto p = getMouseXYRelative(); laneAt (p.y) == Lane::arranger)
        return p.x < TimelineMetrics::trackHeaderWidth() ? "Add a section: the selection, or 8 bars from the playhead"
                                                         : arrangerLane.getTooltip (p, getLaneBounds (Lane::arranger));

    return {};
}

juce::Rectangle<int> RulerBar::getAddButtonBounds (Lane lane) const
{
    return getLaneBounds (lane).withWidth (TimelineMetrics::trackHeaderWidth()).removeFromRight (22).reduced (3, 1);
}

int RulerBar::nearestBarAt (double seconds) const
{
    auto bb = edit.tempoSequence.toBarsAndBeats (te::TimePosition::fromSeconds (juce::jmax (0.0, seconds)));
    return bb.bars + (bb.beats.inBeats() >= bb.numerator / 2.0 ? 1 : 0);
}

//==============================================================================
te::MarkerClip* RulerBar::findMarkerAt (int x) const
{
    for (auto* m : edit.getMarkerManager().getMarkers())
    {
        auto mx = view.timeToX (m->getPosition().getStart().inSeconds());

        // The flag and its label extend to the right of the marker line.
        if (x >= mx - 3 && x <= mx + 14)
            return m;
    }

    return nullptr;
}

int RulerBar::findTempoAt (int x) const
{
    auto& seq = edit.tempoSequence;

    for (int i = seq.getNumTempos(); --i >= 0;)
    {
        auto mx = view.timeToX (seq.getTempo (i)->getStartTime().inSeconds());

        if (x >= mx - 3 && x <= mx + 34)
            return i;
    }

    return -1;
}

int RulerBar::findMeterAt (int x) const
{
    auto& seq = edit.tempoSequence;

    for (int i = seq.getNumTimeSigs(); --i >= 0;)
    {
        auto mx = view.timeToX (seq.toTime (seq.getTimeSig (i)->getStartBeat()).inSeconds());

        if (x >= mx - 3 && x <= mx + 28)
            return i;
    }

    return -1;
}

double RulerBar::findChordAt (int x) const
{
    auto chords = ChordTrack::getChords (edit);

    for (auto it = chords.rbegin(); it != chords.rend(); ++it)
    {
        auto cx = view.timeToX (edit.tempoSequence.toTime (te::BeatPosition::fromBeats (it->beat)).inSeconds());

        if (x >= cx - 3 && x <= cx + 40)
            return it->beat;
    }

    return -1.0;
}

//==============================================================================
void RulerBar::showChordMenu (double beat)
{
    auto chord = ChordTrack::getChordAt (edit, beat);

    if (! chord)
        return;

    juce::PopupMenu menu;
    menu.addSectionHeader ("Chord " + chord->getName());
    menu.addItem (1, "Change Chord...");
    menu.addItem (2, "Delete Chord");

    juce::Component::SafePointer<RulerBar> sp (this);
    auto name = chord->getName();

    menu.showMenuAsync (juce::PopupMenu::Options(), [sp, beat, name] (int result)
    {
        if (sp == nullptr)
            return;

        if (result == 1)
        {
            sp->askForChord (beat, name, true);
        }
        else if (result == 2)
        {
            sp->edit.getUndoManager().beginNewTransaction ("Delete Chord");
            ChordTrack::removeChord (sp->edit, beat);
        }
    });
}

void RulerBar::askForChord (double beat, const juce::String& initial, bool existing)
{
    auto& seq = edit.tempoSequence;
    auto bb = seq.toBarsAndBeats (seq.toTime (te::BeatPosition::fromBeats (beat)));
    auto where = "Bar " + juce::String (bb.bars + 1) + ", beat " + juce::String (bb.getWholeBeats() + 1);

    auto* w = new juce::AlertWindow (existing ? "Change Chord" : "Add Chord",
                                     where + " -- chord (e.g. C, Am7, F#m, Bbmaj7, Gsus4, Ddim):",
                                     juce::MessageBoxIconType::NoIcon);
    w->addTextEditor ("chord", initial);
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    juce::Component::SafePointer<RulerBar> sp (this);

    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, sp, beat] (int r)
    {
        if (r != 1 || sp == nullptr)
            return;

        int root = 0;
        juce::String quality;
        auto text = w->getTextEditorContents ("chord");

        if (! ChordTrack::parse (text, root, quality))
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Chord",
                                                    "\"" + text + "\" isn't a chord ToneMatic knows.");
            return;
        }

        sp->edit.getUndoManager().beginNewTransaction ("Set Chord");
        ChordTrack::setChord (sp->edit, { beat, root, quality });
    }), true);

    focusAlertTextField (*w, "chord");
}

void RulerBar::addChordAtPlayhead()
{
    auto beat = std::round (edit.tempoSequence.toBeats (edit.getTransport().getPosition()).inBeats());
    auto current = ChordTrack::getChordAt (edit, beat);
    askForChord (beat, current ? current->getName() : juce::String ("C"), current && std::abs (current->beat - beat) < 1.0e-6);
}

//==============================================================================
void RulerBar::showMarkerMenu (te::MarkerClip& marker)
{
    juce::PopupMenu menu;
    menu.addSectionHeader (marker.getName());
    menu.addItem (1, "Rename...");
    menu.addItem (2, "Delete Marker");

    te::Clip::Ptr markerPtr (&marker);

    menu.showMenuAsync (juce::PopupMenu::Options(), // at the mouse, next to the marker
                        [markerPtr] (int result)
    {
        if (result == 2)
        {
            markerPtr->removeFromParent();
        }
        else if (result == 1)
        {
            auto* w = new juce::AlertWindow ("Rename Marker", {}, juce::MessageBoxIconType::NoIcon);
            w->addTextEditor ("name", markerPtr->getName());
            w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

            w->enterModalState (true, juce::ModalCallbackFunction::create ([w, markerPtr] (int r)
            {
                if (r == 1 && w->getTextEditorContents ("name").isNotEmpty())
                    markerPtr->setName (w->getTextEditorContents ("name"));
            }), true);

            focusAlertTextField (*w, "name");
        }
    });
}

void RulerBar::showTempoMenu (int index)
{
    auto* tempo = edit.tempoSequence.getTempo (index);

    if (tempo == nullptr)
        return;

    juce::PopupMenu menu;
    menu.addSectionHeader ("Tempo " + TempoMap::formatBpm (tempo->getBpm()) + " BPM");
    menu.addItem (1, "Edit Tempo...");
    menu.addItem (3, "Ramp to Next Tempo", index + 1 < edit.tempoSequence.getNumTempos(), TempoMap::isRamp (*tempo));
    menu.addItem (2, "Delete Tempo Change", index > 0);

    juce::Component::SafePointer<RulerBar> sp (this);

    menu.showMenuAsync (juce::PopupMenu::Options(), [sp, index] (int result)
    {
        if (sp == nullptr)
            return;

        if (auto* t = sp->edit.tempoSequence.getTempo (index))
        {
            if (result == 1)
            {
                sp->askForTempo (t->getStartBeat(), t->getBpm(), index);
            }
            else if (result == 2)
            {
                TempoMap::removeTempoChange (sp->edit, index);
            }
            else if (result == 3)
            {
                sp->edit.getUndoManager().beginNewTransaction ("Tempo Ramp");
                TempoMap::setRamp (sp->edit, index, ! TempoMap::isRamp (*t));
            }
        }
    });
}

void RulerBar::showMeterMenu (int index)
{
    auto* sig = edit.tempoSequence.getTimeSig (index);

    if (sig == nullptr)
        return;

    juce::PopupMenu menu;
    menu.addSectionHeader ("Meter " + sig->getStringTimeSig());
    menu.addItem (1, "Edit Meter...");
    menu.addItem (2, "Delete Meter Change", index > 0);

    juce::Component::SafePointer<RulerBar> sp (this);

    menu.showMenuAsync (juce::PopupMenu::Options(), [sp, index] (int result)
    {
        if (sp == nullptr)
            return;

        if (auto* s = sp->edit.tempoSequence.getTimeSig (index))
        {
            if (result == 1)
                sp->askForMeter (sp->edit.tempoSequence.toBarsAndBeats (sp->edit.tempoSequence.toTime (s->getStartBeat())).bars,
                                 s->getStringTimeSig(), index);
            else if (result == 2)
                TempoMap::removeMeterChange (sp->edit, index);
        }
    });
}

//==============================================================================
void RulerBar::askForTempo (te::BeatPosition beat, double initialBpm, int existingIndex)
{
    auto& seq = edit.tempoSequence;
    beat = te::BeatPosition::fromBeats (std::round (beat.inBeats()));
    auto bb = seq.toBarsAndBeats (seq.toTime (beat));
    auto where = "Bar " + juce::String (bb.bars + 1) + ", beat " + juce::String (bb.getWholeBeats() + 1);

    auto* w = new juce::AlertWindow (existingIndex >= 0 ? "Edit Tempo" : "Add Tempo Change",
                                     where + " -- new BPM (" + juce::String ((int) TempoMap::minBpm) + "-"
                                       + juce::String ((int) TempoMap::maxBpm) + "):",
                                     juce::MessageBoxIconType::NoIcon);
    w->addTextEditor ("bpm", TempoMap::formatBpm (initialBpm));
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    juce::Component::SafePointer<RulerBar> sp (this);

    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, sp, beat, existingIndex] (int r)
    {
        if (r != 1 || sp == nullptr)
            return;

        auto bpm = w->getTextEditorContents ("bpm").getDoubleValue();

        if (existingIndex >= 0)
        {
            if (auto* t = sp->edit.tempoSequence.getTempo (existingIndex))
                TempoMap::setBpm (*t, bpm);
        }
        else
        {
            TempoMap::addTempoChange (sp->edit, beat, bpm);
        }
    }), true);

    focusAlertTextField (*w, "bpm");
}

void RulerBar::askForMeter (int barIndex, const juce::String& initial, int existingIndex)
{
    auto* w = new juce::AlertWindow (existingIndex >= 0 ? "Edit Meter" : "Add Meter Change",
                                     "From bar " + juce::String (barIndex + 1) + " -- time signature (e.g. 3/4, 6/8, 7/8):",
                                     juce::MessageBoxIconType::NoIcon);
    w->addTextEditor ("meter", initial);
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    juce::Component::SafePointer<RulerBar> sp (this);

    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, sp, barIndex, existingIndex] (int r)
    {
        if (r != 1 || sp == nullptr)
            return;

        auto [num, den] = TempoMap::parseMeter (w->getTextEditorContents ("meter"));

        if (num <= 0)
            return;

        if (existingIndex >= 0)
        {
            if (auto* s = sp->edit.tempoSequence.getTimeSig (existingIndex))
                TempoMap::setMeter (sp->edit, *s, num, den);
        }
        else
        {
            TempoMap::addMeterChange (sp->edit, barIndex, num, den);
        }
    }), true);

    focusAlertTextField (*w, "meter");
}

void RulerBar::addTempoChangeAtPlayhead()
{
    auto pos = edit.getTransport().getPosition();
    askForTempo (edit.tempoSequence.toBeats (pos), edit.tempoSequence.getTempoAt (pos).getBpm(), -1);
}

void RulerBar::addMeterChangeAtPlayhead()
{
    auto pos = edit.getTransport().getPosition();
    askForMeter (nearestBarAt (pos.inSeconds()), edit.tempoSequence.getTimeSigAt (pos).getStringTimeSig(), -1);
}

//==============================================================================
void RulerBar::paint (juce::Graphics& g)
{
    TONEMATIC_PROFILE_SCOPE ("RulerBar::paint");
    g.fillAll (PT::rulerBg);

    auto& seq = edit.tempoSequence;
    const int left = TimelineMetrics::trackHeaderWidth();

    // The rulers' names (and "+" buttons) in the header column, PT-style.
    g.setColour (PT::headerBg);
    g.fillRect (0, 0, left, getHeight());

    g.setFont (juce::Font (juce::FontOptions (10.5f)));

    {
        auto r = getInsertsToggleBounds();
        const bool on = TimelineMetrics::insertsColumnOn;
        g.setColour (on ? PT::fxLit : PT::buttonFace);
        g.fillRoundedRectangle (r.toFloat(), 3.0f);
        g.setColour (on ? juce::Colours::black : PT::textPrimary);
        g.drawText ("Inserts", r, juce::Justification::centred);

        // "+": add tracks.
        auto plus = addTracksBounds().toFloat();
        const bool over = isMouseOver() && plus.contains (getMouseXYRelative().toFloat());
        g.setColour (over ? PT::toolSelected.brighter (0.15f) : PT::toolSelected);
        g.fillRoundedRectangle (plus, 3.0f);
        g.setColour (juce::Colours::white);
        const auto c = plus.getCentre();
        g.fillRect (juce::Rectangle<float> (10.0f, 2.0f).withCentre (c));
        g.fillRect (juce::Rectangle<float> (2.0f, 10.0f).withCentre (c));
        g.setFont (juce::Font (juce::FontOptions (10.5f)));

        // Switched on but squeezed out by a narrow window: say so.
        if (on && TimelineMetrics::insertsColumnWidth == 0)
        {
            g.setColour (PT::textDimmed);
            g.drawText ("(window too narrow)", r.withX (r.getRight() + 6).withWidth (120), juce::Justification::centredLeft);
        }
    }

    for (auto [lane, name] : { std::pair { Lane::bars, "Bars|Beats" }, std::pair { Lane::arranger, "Arrange" }, std::pair { Lane::meter, "Meter" }, std::pair { Lane::tempo, "Tempo" },
                                std::pair { Lane::chords, "Chords" } })
    {
        auto r = getLaneBounds (lane);

        if (r.isEmpty())   // switched off in View > Rulers
            continue;

        g.setColour (PT::barLine.withAlpha (0.6f));
        g.drawHorizontalLine (r.getBottom() - 1, 0.0f, (float) getWidth());

        g.setColour (PT::textSecondary);
        // (The Chords ruler's name also shows the song key -- click it to change it.)
        const auto label = lane == Lane::chords ? juce::String ("Chords   Key: ") + (SongKey::get (edit).isSet() ? SongKey::get (edit).getName (true) : juce::String ("none")) : juce::String (name);
        g.drawText (label, r.withWidth (left).withTrimmedRight (28), juce::Justification::centredRight);

        if (lane != Lane::bars)
        {
            auto plus = getAddButtonBounds (lane);
            g.setColour (PT::buttonFace);
            g.fillRoundedRectangle (plus.toFloat(), 2.0f);
            g.setColour (PT::textPrimary);
            g.drawText ("+", plus, juce::Justification::centred);
        }
    }

    juce::Graphics::ScopedSaveState clipToTimeline (g);
    g.reduceClipRegion (getLocalBounds().withTrimmedLeft (left));

    // Loop range (Loop Playback on) -- a band across the bottom of the bar
    // ruler, the way PT marks its loop.
    auto& transport = edit.getTransport();
    auto bars = getLaneBounds (Lane::bars);

    if (transport.getLoopRange().getLength().inSeconds() > 0.01)
    {
        // Lit while looping; greyed (but still there to switch back on) when not.
        auto loop = transport.getLoopRange();
        auto x1 = juce::jmax (left, view.timeToX (loop.getStart().inSeconds()));
        auto x2 = view.timeToX (loop.getEnd().inSeconds());
        const auto colour = transport.looping.get() ? PT::loopRange : juce::Colour (0xff6a6d72);

        if (x2 > x1)
        {
            g.setColour (colour.withAlpha (transport.looping.get() ? 0.22f : 0.14f));
            g.fillRect (x1, bars.getY(), x2 - x1, bars.getHeight());
            g.setColour (colour);
            g.fillRect (x1, bars.getBottom() - 6, x2 - x1, 6);
            g.fillRect (x1, bars.getY(), 2, bars.getHeight());        // its ends, to grab
            g.fillRect (x2 - 2, bars.getY(), 2, bars.getHeight());
        }
    }

    g.setFont (juce::Font (juce::FontOptions (11.0f)));

    for (int bar = 1; bar < 5000; ++bar)
    {
        auto time = seq.toTime (te::tempo::BarsAndBeats { bar - 1 });
        auto x = view.timeToX (time.inSeconds());

        if (x > getWidth())
            break;

        if (x < left)
            continue;

        g.setColour (PT::barLine);
        g.drawVerticalLine (x, 4.0f, (float) bars.getBottom());

        g.setColour (PT::textSecondary);
        g.drawText (juce::String (bar), x + 3, bars.getY(), 40, bars.getHeight(), juce::Justification::centredLeft);
    }

    // Meter and tempo changes: a tick and the value, like PT's rulers.
    g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)));

    auto meterLane = getLaneBounds (Lane::meter);

    for (int i = 0; i < seq.getNumTimeSigs(); ++i)
    {
        auto* sig = seq.getTimeSig (i);
        auto x = view.timeToX (seq.toTime (sig->getStartBeat()).inSeconds());

        // SoundCraft style: each meter fills its stretch of the row (meter_ruler blue).
        if (PT::compactHeaders)
        {
            auto x2 = i + 1 < seq.getNumTimeSigs() ? view.timeToX (seq.toTime (seq.getTimeSig (i + 1)->getStartBeat()).inSeconds()) : getWidth();
            g.setColour (juce::Colour (0xff2c6c8c));
            g.fillRect (juce::Rectangle<int>::leftTopRightBottom (x, meterLane.getY() + 1, x2, meterLane.getBottom() - 1));
            g.setColour (juce::Colours::white);
            g.drawText (sig->getStringTimeSig(), x + 4, meterLane.getY(), 40, meterLane.getHeight(), juce::Justification::centredLeft);
            continue;
        }

        g.setColour (PT::meterColour);
        g.fillRect (x, meterLane.getY() + 2, 2, meterLane.getHeight() - 4);
        g.drawText (sig->getStringTimeSig(), x + 4, meterLane.getY(), 40, meterLane.getHeight(), juce::Justification::centredLeft);
    }

    auto tempoLane = getLaneBounds (Lane::tempo);

    for (int i = 0; i < seq.getNumTempos(); ++i)
    {
        auto* tempo = seq.getTempo (i);
        auto x = view.timeToX (tempo->getStartTime().inSeconds());

        // SoundCraft style: each tempo fills its stretch of the row.
        if (PT::compactHeaders)
        {
            auto x2 = i + 1 < seq.getNumTempos() ? view.timeToX (seq.getTempo (i + 1)->getStartTime().inSeconds()) : getWidth();
            g.setColour (i == draggedTempoIndex ? PT::toolSelected : PT::tempoColour);
            g.fillRect (juce::Rectangle<int>::leftTopRightBottom (x, tempoLane.getY() + 1, x2, tempoLane.getBottom() - 1));
            g.setColour (juce::Colours::white);
            g.drawText (TempoMap::formatBpm (tempo->getBpm()), x + 4, tempoLane.getY(), 48, tempoLane.getHeight(), juce::Justification::centredLeft);
            continue;
        }

        g.setColour (i == draggedTempoIndex ? PT::toolSelected : PT::tempoColour);
        g.fillRect (x, tempoLane.getY() + 2, 2, tempoLane.getHeight() - 4);

        // A ramp: a line rising or falling to the next change.
        if (TempoMap::isRamp (*tempo) && i + 1 < seq.getNumTempos())
        {
            auto* next = seq.getTempo (i + 1);
            auto x2 = view.timeToX (next->getStartTime().inSeconds());
            auto up = next->getBpm() >= tempo->getBpm();
            auto yLow = (float) tempoLane.getBottom() - 3.0f, yHigh = (float) tempoLane.getY() + 3.0f;
            g.setColour (PT::tempoColour.withAlpha (0.6f));
            g.drawLine ((float) x, up ? yLow : yHigh, (float) x2, up ? yHigh : yLow, 1.5f);
        }
        g.drawText (TempoMap::formatBpm (tempo->getBpm()), x + 4, tempoLane.getY(), 48, tempoLane.getHeight(), juce::Justification::centredLeft);
    }

    // Song sections.
    if (TimelineMetrics::showArrangerRuler)
        arrangerLane.paint (g, getLaneBounds (Lane::arranger), left);

    // Chords: a label from each change to the next.
    auto chordLane = getLaneBounds (Lane::chords);
    auto chords = ChordTrack::getChords (edit);

    for (size_t i = 0; i < chords.size(); ++i)
    {
        auto x = view.timeToX (seq.toTime (te::BeatPosition::fromBeats (chords[i].beat)).inSeconds());
        auto nextX = i + 1 < chords.size() ? view.timeToX (seq.toTime (te::BeatPosition::fromBeats (chords[i + 1].beat)).inSeconds())
                                           : x + 60;

        if (nextX < left || x > getWidth())
            continue;

        auto box = juce::Rectangle<int> (x, chordLane.getY() + 1, juce::jmax (4, nextX - x - 1), chordLane.getHeight() - 2);
        auto selected = std::abs (chords[i].beat - draggedChordBeat) < 1.0e-6;
        g.setColour ((selected ? PT::toolSelected : PT::chordColour).withAlpha (0.35f));
        g.fillRect (box);
        g.setColour (selected ? PT::toolSelected : PT::chordColour);
        g.fillRect (box.withWidth (2));
        g.setColour (PT::textPrimary);
        g.drawText (chords[i].getName(), box.withTrimmedLeft (4), juce::Justification::centredLeft, true);
    }

    // Markers: an orange line with a small numbered flag.
    g.setFont (juce::Font (juce::FontOptions (11.0f)));

    for (auto* m : edit.getMarkerManager().getMarkers())
    {
        auto mx = view.timeToX (m->getPosition().getStart().inSeconds());

        if (mx < left || mx > getWidth())
            continue;

        g.setColour (PT::markerColour);
        g.drawVerticalLine (mx, 0.0f, (float) bars.getBottom());

        auto label = m->getName().isNotEmpty() ? m->getName() : juce::String (m->getMarkerID());
        auto flag = juce::Rectangle<int> (mx, 1, juce::jmax (14, juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), label) + 6), 11);
        g.fillRect (flag);
        g.setColour (juce::Colours::black);
        g.setFont (juce::Font (juce::FontOptions (9.5f, juce::Font::bold)));
        g.drawText (label, flag.reduced (2, 0), juce::Justification::centredLeft, false);
        g.setFont (juce::Font (juce::FontOptions (11.0f)));
    }

    // Playhead marker -- a small downward flag here; TrackListPanel draws
    // the full vertical line through the tracks themselves so it isn't
    // hidden behind each row's own painting.
    auto playheadX = view.timeToX (transport.getPosition().inSeconds());

    if (playheadX >= left && playheadX <= getWidth())
    {
        juce::Path flag;
        flag.addTriangle ((float) playheadX - 5.0f, 0.0f, (float) playheadX + 5.0f, 0.0f, (float) playheadX, 7.0f);
        g.setColour (juce::Colours::yellow);
        g.fillPath (flag);
        g.drawVerticalLine (playheadX, 7.0f, (float) getHeight());
    }
}

void RulerBar::timerCallback()
{
    TONEMATIC_PROFILE_SCOPE ("RulerBar::timerCallback");
    auto& transport = edit.getTransport();
    auto loop = transport.getLoopRange();
    auto& seq = edit.tempoSequence;

    // Every tempo/meter change, so edits (and undo) redraw.
    double tempoMap = 0.0;

    for (int i = 0; i < seq.getNumTempos(); ++i)
        tempoMap = tempoMap * 1.3 + seq.getTempo (i)->getStartBeat().inBeats() * 7.0 + seq.getTempo (i)->getBpm()
                     + seq.getTempo (i)->getCurve() * 0.37;

    for (auto& c : ChordTrack::getChords (edit))
        tempoMap = tempoMap * 1.1 + c.beat * 13.0 + c.root * 3.0 + c.quality.hashCode() % 1000;

    for (int i = 0; i < seq.getNumTimeSigs(); ++i)
        tempoMap = tempoMap * 1.7 + seq.getTimeSig (i)->getStartBeat().inBeats() * 11.0
                     + seq.getTimeSig (i)->numerator.get() * 100 + seq.getTimeSig (i)->denominator.get();

    if (changeDetector.changed ({ transport.getPosition().inSeconds(), view.scrollSeconds, view.pixelsPerSecond,
                                  transport.looping.get() ? 1.0 : 0.0, loop.getStart().inSeconds(), loop.getEnd().inSeconds(),
                                  tempoMap, (double) seq.getNumTempos(), (double) seq.getNumTimeSigs(),
                                  (double) draggedTempoIndex, draggedChordBeat, (double) getWidth(), arrangerLane.signature() }))
        repaint();
}

//==============================================================================
void RulerBar::mouseDown (const juce::MouseEvent& e)
{
    draggedTempoIndex = -1;
    draggedChordBeat = -1.0;
    auto x = e.getPosition().x;
    auto lane = laneAt (e.getPosition().y);

    if (x < TimelineMetrics::trackHeaderWidth())
    {
        if (e.mods.isPopupMenu())
        {
            if (onRulersMenu)
                onRulersMenu();

            return;
        }

        if (addTracksBounds().contains (e.getPosition()))
        {
            if (onAddTracks)
                onAddTracks (e.mods.isCommandDown());
        }
        else if (getInsertsToggleBounds().contains (e.getPosition()))
        {
            if (onToggleInserts)
                onToggleInserts();
        }
        else if (lane == Lane::tempo && getAddButtonBounds (lane).contains (e.getPosition()))
            addTempoChangeAtPlayhead();
        else if (lane == Lane::meter && getAddButtonBounds (lane).contains (e.getPosition()))
            addMeterChangeAtPlayhead();
        else if (lane == Lane::chords && getAddButtonBounds (lane).contains (e.getPosition()))
            addChordAtPlayhead();
        else if (lane == Lane::arranger && getAddButtonBounds (lane).contains (e.getPosition()))
            arrangerLane.addAtPlayheadOrSelection();
        else if (lane == Lane::chords)
            SongKey::showMenu (edit, nullptr, [this] { repaint(); });

        return;
    }

    arrangerMouse = lane == Lane::arranger;

    if (arrangerMouse)
        return arrangerLane.mouseDown (e, getLaneBounds (lane));

    if (lane == Lane::tempo)
    {
        if (auto i = findTempoAt (x); i >= 0)
        {
            if (e.mods.isPopupMenu())
                showTempoMenu (i);
            else if (i > 0)
                draggedTempoIndex = i; // drag to move it

            return;
        }
    }
    else if (lane == Lane::chords)
    {
        if (auto beat = findChordAt (x); beat >= 0.0)
        {
            if (e.mods.isPopupMenu())
            {
                showChordMenu (beat);
            }
            else
            {
                edit.getTransport().setPosition (edit.tempoSequence.toTime (te::BeatPosition::fromBeats (beat)));
                edit.getUndoManager().beginNewTransaction ("Move Chord");
                draggedChordBeat = beat; // drag to move it
            }

            return;
        }
    }
    else if (lane == Lane::meter)
    {
        if (auto i = findMeterAt (x); i >= 0)
        {
            if (e.mods.isPopupMenu())
                showMeterMenu (i);

            return;
        }
    }
    else if (auto* marker = findMarkerAt (x))
    {
        if (e.mods.isPopupMenu())
            showMarkerMenu (*marker);
        else
            edit.getTransport().setPosition (marker->getPosition().getStart());

        return;
    }

    if (e.mods.isPopupMenu())
        return;

    if (lane == Lane::bars)
    {
        // Near an end of the loop: drag that end. Otherwise a drag sets a new
        // loop and a plain click (on release) moves the playhead.
        auto& transport = edit.getTransport();
        const auto loop = transport.getLoopRange();
        const bool hasLoop = loop.getLength().inSeconds() > 0.01;
        const int lx1 = view.timeToX (loop.getStart().inSeconds()), lx2 = view.timeToX (loop.getEnd().inSeconds());

        if (hasLoop && std::abs (x - lx1) <= 5)
            cycleDrag = CycleDrag::start;
        else if (hasLoop && std::abs (x - lx2) <= 5)
            cycleDrag = CycleDrag::end;
        else if (hasLoop && x > lx1 && x < lx2)
        {
            // Inside the zone: a drag moves it (Logic); a click still moves the playhead.
            cycleDrag = CycleDrag::pendingMove;
            moveStartRange = loop;
            moveGrabSeconds = juce::jmax (0.0, view.xToTime (x));
        }
        else
            cycleDrag = CycleDrag::pending;

        cycleAnchorSeconds = cycleTimeAt (x, ! e.mods.isAltDown());
        pendingClickSeconds = juce::jmax (0.0, view.xToTime (x));
        return;
    }

    edit.getTransport().setPosition (te::TimePosition::fromSeconds (juce::jmax (0.0, view.xToTime (x))));
}

double RulerBar::cycleTimeAt (int x, bool snap) const
{
    const auto seconds = juce::jmax (0.0, view.xToTime (x));

    if (! snap)
        return seconds;

    auto& seq = edit.tempoSequence;
    const auto beat = std::round (seq.toBeats (te::TimePosition::fromSeconds (seconds)).inBeats());
    return seq.toTime (te::BeatPosition::fromBeats (juce::jmax (0.0, beat))).inSeconds();
}

void RulerBar::mouseUp (const juce::MouseEvent& e)
{
    if (arrangerMouse)
    {
        arrangerMouse = false;
        return arrangerLane.mouseUp (e, getLaneBounds (Lane::arranger));
    }

    if (cycleDrag == CycleDrag::pending || cycleDrag == CycleDrag::pendingMove)   // a click: the playhead goes there
        edit.getTransport().setPosition (te::TimePosition::fromSeconds (pendingClickSeconds));

    cycleDrag = CycleDrag::none;
    draggedTempoIndex = -1;
    draggedChordBeat = -1.0;
}

void RulerBar::mouseDrag (const juce::MouseEvent& e)
{
    if (arrangerMouse)
        return arrangerLane.mouseDrag (e, getLaneBounds (Lane::arranger));

    if (cycleDrag != CycleDrag::none)
    {
        if ((cycleDrag == CycleDrag::pending || cycleDrag == CycleDrag::pendingMove) && e.getDistanceFromDragStart() < 4)
            return;

        if (cycleDrag == CycleDrag::pending)
            cycleDrag = CycleDrag::range;

        if (cycleDrag == CycleDrag::pendingMove)
            cycleDrag = CycleDrag::move;

        auto& transport = edit.getTransport();

        if (cycleDrag == CycleDrag::move)
        {
            // The whole zone, by whole beats (Alt: freely), never before the start.
            auto& seq = edit.tempoSequence;
            const double grab = moveGrabSeconds, now = juce::jmax (0.0, view.xToTime (e.getPosition().x));
            double startBeat = seq.toBeats (moveStartRange.getStart()).inBeats();
            const double lengthBeats = seq.toBeats (moveStartRange.getEnd()).inBeats() - startBeat;
            double delta = seq.toBeats (te::TimePosition::fromSeconds (now)).inBeats() - seq.toBeats (te::TimePosition::fromSeconds (grab)).inBeats();

            if (! e.mods.isAltDown())
                delta = std::round (delta);

            startBeat = juce::jmax (0.0, startBeat + delta);
            transport.setLoopRange ({ seq.toTime (te::BeatPosition::fromBeats (startBeat)), seq.toTime (te::BeatPosition::fromBeats (startBeat + lengthBeats)) });
            repaint();
            return;
        }
        const auto now = cycleTimeAt (e.getPosition().x, ! e.mods.isAltDown());
        auto loop = transport.getLoopRange();
        double start = loop.getStart().inSeconds(), end = loop.getEnd().inSeconds();

        if (cycleDrag == CycleDrag::range) { start = juce::jmin (cycleAnchorSeconds, now); end = juce::jmax (cycleAnchorSeconds, now); }
        else if (cycleDrag == CycleDrag::start) start = now;
        else if (cycleDrag == CycleDrag::end)   end = now;

        if (end < start)
            std::swap (start, end);

        if (end - start > 0.01)
        {
            transport.setLoopRange ({ te::TimePosition::fromSeconds (start), te::TimePosition::fromSeconds (end) });
            transport.looping = true;
        }

        repaint();
        return;
    }

    if (draggedChordBeat >= 0.0)
    {
        auto seconds = juce::jmax (0.0, view.xToTime (e.getPosition().x));
        auto beat = std::round (edit.tempoSequence.toBeats (te::TimePosition::fromSeconds (seconds)).inBeats());

        if (std::abs (beat - draggedChordBeat) > 1.0e-6)
        {
            ChordTrack::moveChord (edit, draggedChordBeat, beat);
            draggedChordBeat = beat;
        }

        return;
    }

    if (draggedTempoIndex > 0)
    {
        auto seconds = juce::jmax (0.0, view.xToTime (e.getPosition().x));
        TempoMap::moveTempoChange (edit, draggedTempoIndex, edit.tempoSequence.toBeats (te::TimePosition::fromSeconds (seconds)));
    }
}

void RulerBar::mouseDoubleClick (const juce::MouseEvent& e)
{
    auto x = e.getPosition().x;

    if (x < TimelineMetrics::trackHeaderWidth())
        return;

    auto seconds = juce::jmax (0.0, view.xToTime (x));
    auto& seq = edit.tempoSequence;

    if (laneAt (e.getPosition().y) == Lane::arranger)
        return arrangerLane.mouseDoubleClick (e, getLaneBounds (Lane::arranger));

    switch (laneAt (e.getPosition().y))
    {
        case Lane::tempo:
            if (auto i = findTempoAt (x); i >= 0)
                askForTempo (seq.getTempo (i)->getStartBeat(), seq.getTempo (i)->getBpm(), i);
            else
                askForTempo (seq.toBeats (te::TimePosition::fromSeconds (seconds)), seq.getBpmAt (te::TimePosition::fromSeconds (seconds)), -1);
            break;

        case Lane::meter:
            if (auto i = findMeterAt (x); i >= 0)
                askForMeter (seq.toBarsAndBeats (seq.toTime (seq.getTimeSig (i)->getStartBeat())).bars,
                             seq.getTimeSig (i)->getStringTimeSig(), i);
            else
                askForMeter (nearestBarAt (seconds), seq.getTimeSigAt (te::TimePosition::fromSeconds (seconds)).getStringTimeSig(), -1);
            break;

        case Lane::chords:
            if (auto beat = findChordAt (x); beat >= 0.0)
            {
                askForChord (beat, ChordTrack::getChordAt (edit, beat)->getName(), true);
            }
            else
            {
                auto b = std::round (seq.toBeats (te::TimePosition::fromSeconds (seconds)).inBeats());
                auto current = ChordTrack::getChordAt (edit, b);
                askForChord (b, current ? current->getName() : juce::String ("C"), false);
            }
            break;

        case Lane::bars:
        {
            // Double-click the loop zone: switch looping off (greyed) or on again.
            auto& transport = edit.getTransport();
            const auto loop = transport.getLoopRange();

            if (loop.getLength().inSeconds() > 0.01 && x >= view.timeToX (loop.getStart().inSeconds()) && x <= view.timeToX (loop.getEnd().inSeconds()))
            {
                transport.looping = ! transport.looping.get();
                repaint();
            }

            break;
        }
    }
}

void RulerBar::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (e.mods.isCommandDown())
    {
        // Ctrl/Cmd+wheel zooms, keeping the time under the cursor fixed.
        auto factor = wheel.deltaY > 0.0f ? 1.15 : 1.0 / 1.15;
        view.zoomAroundX (e.getPosition().x, factor);
    }
    else
    {
        auto absX = wheel.deltaX < 0.0f ? -wheel.deltaX : wheel.deltaX;
        auto absY = wheel.deltaY < 0.0f ? -wheel.deltaY : wheel.deltaY;
        auto delta = (absX > absY) ? wheel.deltaX : wheel.deltaY;
        view.scrollSeconds = juce::jmax (0.0, view.scrollSeconds - delta * 4.0);
    }

    repaint();
}
