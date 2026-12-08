#include "Arranger.h"
#include "ChordTrack.h"
#include "pt/PTColours.h"

namespace Arranger
{
static te::ArrangerTrack* getTrack (te::Edit& edit)
{
    edit.ensureArrangerTrack();
    return edit.getArrangerTrack();
}

static te::Clip* findClip (te::Edit& edit, te::EditItemID id)
{
    if (auto* t = getTrack (edit))
        for (auto* c : t->getClips())
            if (c->itemID == id)
                return c;

    return nullptr;
}

std::vector<Section> getSections (te::Edit& edit)
{
    std::vector<Section> sections;

    if (auto* t = edit.getArrangerTrack())
        for (auto* c : t->getClips())
            sections.push_back ({ c->itemID, c->getName(), c->getEditTimeRange(), c->getColour() });

    std::sort (sections.begin(), sections.end(), [] (auto& a, auto& b) { return a.range.getStart() < b.range.getStart(); });
    return sections;
}

std::optional<Section> findSection (te::Edit& edit, te::EditItemID id)
{
    for (auto& s : getSections (edit))
        if (s.id == id)
            return s;

    return {};
}

std::optional<Section> sectionAt (te::Edit& edit, te::TimePosition t)
{
    for (auto& s : getSections (edit))
        if (s.range.contains (t))
            return s;

    return {};
}

juce::Colour colourFor (const juce::String& name)
{
    const auto n = name.toLowerCase();

    if (n.startsWith ("intro"))                          return juce::Colour (0xff5b8cc9);
    if (n.startsWith ("verse"))                          return juce::Colour (0xff4fa36b);
    if (n.startsWith ("pre"))                            return juce::Colour (0xff9aa64a);
    if (n.startsWith ("chorus") || n.startsWith ("hook")) return juce::Colour (0xffd0663e);
    if (n.startsWith ("bridge") || n.startsWith ("middle")) return juce::Colour (0xff9a62c4);
    if (n.startsWith ("solo") || n.startsWith ("break"))  return juce::Colour (0xffc9a640);
    if (n.startsWith ("outro") || n.startsWith ("end"))   return juce::Colour (0xff5b6f86);

    return juce::Colour::fromHSV ((float) (n.hashCode() & 0xff) / 255.0f, 0.45f, 0.72f, 1.0f);
}

juce::String nextName (te::Edit& edit, te::TimePosition at)
{
    static const char* song[] = { "Intro", "Verse", "Chorus", "Verse", "Chorus", "Bridge", "Chorus", "Outro" };
    int before = 0;

    for (auto& s : getSections (edit))
        if (s.range.getStart() < at)
            ++before;

    return before < (int) std::size (song) ? song[before] : "Section " + juce::String (before + 1);
}

te::EditItemID addSection (te::Edit& edit, te::TimeRange range, juce::String name)
{
    if (range.getLength() <= te::TimeDuration::fromSeconds (0.01))
        return {};

    if (name.isEmpty())
        name = nextName (edit, range.getStart());

    edit.getUndoManager().beginNewTransaction ("Add Section");

    if (auto* t = getTrack (edit))
        if (auto* c = t->insertNewClip (te::TrackItem::Type::arranger, name, range, nullptr))
        {
            c->setColour (colourFor (name));
            return c->itemID;
        }

    return {};
}

void rename (te::Edit& edit, te::EditItemID id, const juce::String& name)
{
    if (auto* c = findClip (edit, id); c != nullptr && name.isNotEmpty())
    {
        edit.getUndoManager().beginNewTransaction ("Rename Section");
        const bool autoColour = c->getColour() == colourFor (c->getName());
        c->setName (name);

        if (autoColour)
            c->setColour (colourFor (name));
    }
}

void setColour (te::Edit& edit, te::EditItemID id, juce::Colour colour)
{
    if (auto* c = findClip (edit, id))
    {
        edit.getUndoManager().beginNewTransaction ("Section Colour");
        c->setColour (colour);
    }
}

void resize (te::Edit& edit, te::EditItemID id, te::TimeRange range)
{
    if (auto* c = findClip (edit, id); c != nullptr && range.getLength() > te::TimeDuration::fromSeconds (0.05))
        c->setPosition ({ range, te::TimeDuration() });
}

void removeSectionOnly (te::Edit& edit, te::EditItemID id)
{
    if (auto* c = findClip (edit, id))
    {
        edit.getUndoManager().beginNewTransaction ("Remove Section");
        c->removeFromParent();
    }
}

//==============================================================================
// Chords are kept in beats in the session (ChordTrack.h), not as clips.
static double beatOf (te::Edit& edit, te::TimePosition t)   { return edit.tempoSequence.toBeats (t).inBeats(); }

static void shiftChords (te::Edit& edit, double fromBeat, double byBeats)
{
    for (auto v : ChordTrack::getState (edit))
        if (v.hasType (ChordTrack::chordType) && (double) v[ChordTrack::beatProp] >= fromBeat - 1.0e-6)
            v.setProperty (ChordTrack::beatProp, (double) v[ChordTrack::beatProp] + byBeats, &edit.getUndoManager());
}

void insertSpace (te::Edit& edit, te::TimeRange range)
{
    const auto fromBeat = beatOf (edit, range.getStart());
    const auto beats = beatOf (edit, range.getEnd()) - fromBeat;
    te::insertSpaceIntoEdit (edit, range);
    shiftChords (edit, fromBeat, beats);
}

void deleteMusic (te::Edit& edit, te::TimeRange range)
{
    const auto s = beatOf (edit, range.getStart()), e = beatOf (edit, range.getEnd());
    auto state = ChordTrack::getState (edit);

    for (int i = state.getNumChildren(); --i >= 0;)
        if (auto v = state.getChild (i); v.hasType (ChordTrack::chordType))
            if (const double b = v[ChordTrack::beatProp]; b >= s - 1.0e-6 && b < e - 1.0e-6)
                state.removeChild (i, &edit.getUndoManager());

    shiftChords (edit, e, -(e - s));
    te::deleteRegionOfTracks (edit, range, false, te::CloseGap::yes, nullptr);
}

void copyMusic (te::Edit& edit, te::TimeRange source, te::TimePosition destination)
{
    const auto shift = destination - source.getStart();
    const auto s = source.getStart(), e = source.getEnd();

    // Clips (and the sections themselves) on every clip track but the markers.
    for (auto* track : te::getClipTracks (edit))
    {
        if (track->isMarkerTrack())
            continue;

        juce::Array<te::Clip*> overlapping;

        for (auto* c : track->getClips())
            if (c->getPosition().getEnd() > s && c->getPosition().getStart() < e)
                overlapping.add (c);

        for (auto* c : overlapping)
        {
            const auto pos = c->getPosition();
            auto state = c->state.createCopy();
            te::EditItemID::remapIDs (state, nullptr, edit);
            auto* copy = track->insertClipWithState (state);

            if (copy == nullptr)
                continue;

            copy->setStart (pos.getStart() + shift, false, true);
            const auto keepStart = destination, keepEnd = destination + source.getLength();

            if (copy->getPosition().getStart() < keepStart)
                copy->trimAwayOverlap ({ copy->getPosition().getStart(), keepStart });

            if (copy->getPosition().getEnd() > keepEnd)
                copy->trimAwayOverlap ({ keepEnd, copy->getPosition().getEnd() });
        }
    }

    // Automation: the curve's shape over the source, laid over the destination.
    const auto tiny = te::TimeDuration::fromSeconds (0.0001);
    auto* um = &edit.getUndoManager();

    for (auto* item : te::getAllAutomatableEditItems (edit))
        for (auto* param : item->getAutomatableParameters())
        {
            auto& curve = param->getCurve();

            if (curve.getNumPoints() == 0)
                continue;

            const auto def = param->getCurrentBaseValue();
            const auto first = curve.getValueAt (s, def), last = curve.getValueAt (e - tiny, def);
            std::vector<std::pair<te::TimePosition, float>> inside;

            for (int i = 0; i < curve.getNumPoints(); ++i)
                if (const auto t = curve.getPointTime (i); t > s && t < e)
                    inside.push_back ({ t, curve.getPointValue (i) });

            curve.removePointsInRegion ({ destination, destination + source.getLength() }, um);
            curve.addPoint (destination, first, 0.0f, um);

            for (auto& [t, v] : inside)
                curve.addPoint (t + shift, v, 0.0f, um);

            curve.addPoint (destination + source.getLength() - tiny, last, 0.0f, um);
        }

    // Chords: the ones inside, and the one sounding at the start.
    const auto sb = beatOf (edit, s), eb = beatOf (edit, e), db = beatOf (edit, destination);
    std::optional<ChordTrack::Chord> sounding;

    for (auto& c : ChordTrack::getChords (edit))
    {
        if (c.beat <= sb + 1.0e-6)
            sounding = c;
        else if (c.beat < eb - 1.0e-6)
            ChordTrack::setChord (edit, { db + (c.beat - sb), c.root, c.quality });
    }

    if (sounding)
        ChordTrack::setChord (edit, { db, sounding->root, sounding->quality });
}

te::EditItemID duplicate (te::Edit& edit, te::EditItemID id)
{
    auto section = findSection (edit, id);

    if (! section)
        return {};

    edit.getUndoManager().beginNewTransaction ("Duplicate Section");
    const auto r = section->range;
    insertSpace (edit, { r.getEnd(), r.getLength() });
    copyMusic (edit, r, r.getEnd());
    edit.restartPlayback();

    if (auto copy = sectionAt (edit, r.getEnd() + te::TimeDuration::fromSeconds (0.001)))
        return copy->id;

    return {};
}

void remove (te::Edit& edit, te::EditItemID id)
{
    if (auto section = findSection (edit, id))
    {
        edit.getUndoManager().beginNewTransaction ("Delete Section");
        deleteMusic (edit, section->range);
        edit.restartPlayback();
    }
}

void moveTo (te::Edit& edit, te::EditItemID id, te::TimePosition destination, bool copy)
{
    auto section = findSection (edit, id);

    if (! section)
        return;

    auto source = section->range;

    // Onto itself (or its own end) is nowhere new to move.
    if (! copy && destination >= source.getStart() && destination <= source.getEnd())
        return;

    edit.getUndoManager().beginNewTransaction (copy ? "Copy Section" : "Move Section");
    insertSpace (edit, { destination, source.getLength() });

    if (source.getStart() >= destination)   // the space pushed it along
        source = source + source.getLength();

    copyMusic (edit, source, destination);

    if (! copy)
        deleteMusic (edit, source);

    edit.restartPlayback();
}

//==============================================================================
// Alternatives (Studio One's scratch pads, Logic's take on a part): a section's
// music kept aside under a name -- every track's clips, the automation and the
// chords inside it -- to swap back in later.
static const juce::Identifier altsType ("ALTERNATIVES"), altType ("ALTERNATIVE"), altClipType ("ALTCLIP"), altParamType ("ALTPARAM"),
                              altChordType ("ALTCHORD"), altName ("name"), altLength ("length"), altTrack ("track"), altStart ("start"),
                              altPlugin ("plugin"), altParam ("param"), altTimes ("times"), altValues ("values");

static juce::ValueTree captureMusic (te::Edit& edit, te::TimeRange range, const juce::String& name)
{
    juce::ValueTree alt (altType, { { altName, name }, { altLength, range.getLength().inSeconds() } });

    for (auto* track : te::getClipTracks (edit))
    {
        if (track->isMarkerTrack() || track->isArrangerTrack())
            continue;

        for (auto* c : track->getClips())
            if (c->getPosition().getEnd() > range.getStart() && c->getPosition().getStart() < range.getEnd())
            {
                juce::ValueTree wrap (altClipType, { { altTrack, track->itemID.toString() },
                                                     { altStart, (c->getPosition().getStart() - range.getStart()).inSeconds() } });
                wrap.appendChild (c->state.createCopy(), nullptr);
                alt.appendChild (wrap, nullptr);
            }
    }

    for (auto* t : te::getAllTracks (edit))
        for (auto* p : t->pluginList)
            for (auto* param : p->getAutomatableParameters())
            {
                auto& curve = param->getCurve();
                juce::StringArray times, values;

                for (int i = 0; i < curve.getNumPoints(); ++i)
                    if (const auto at = curve.getPointTime (i); at >= range.getStart() && at < range.getEnd())
                    {
                        times.add (juce::String ((at - range.getStart()).inSeconds(), 6));
                        values.add (juce::String (curve.getPointValue (i), 6));
                    }

                if (! times.isEmpty())
                    alt.appendChild (juce::ValueTree (altParamType, { { altPlugin, p->itemID.toString() }, { altParam, param->paramID },
                                                                      { altTimes, times.joinIntoString (",") }, { altValues, values.joinIntoString (",") } }), nullptr);
            }

    const auto sb = beatOf (edit, range.getStart()), eb = beatOf (edit, range.getEnd());

    for (auto& c : ChordTrack::getChords (edit))
        if (c.beat >= sb - 1.0e-6 && c.beat < eb - 1.0e-6)
            alt.appendChild (juce::ValueTree (altChordType, { { ChordTrack::beatProp, c.beat - sb }, { ChordTrack::rootProp, c.root },
                                                              { ChordTrack::qualityProp, c.quality } }), nullptr);

    return alt;
}

// The section's music cleared (the gap kept): clips cut at its edges, automation and chords inside removed.
static void clearMusic (te::Edit& edit, te::TimeRange range)
{
    auto* um = &edit.getUndoManager();

    for (auto* track : te::getClipTracks (edit))
        if (! track->isMarkerTrack() && ! track->isArrangerTrack())
            track->deleteRegion (range, nullptr);

    for (auto* t : te::getAllTracks (edit))
        for (auto* p : t->pluginList)
            for (auto* param : p->getAutomatableParameters())
                if (param->getCurve().getNumPoints() > 0)
                    param->getCurve().removePointsInRegion (range, um);

    const auto sb = beatOf (edit, range.getStart()), eb = beatOf (edit, range.getEnd());
    auto chords = ChordTrack::getState (edit);

    for (int i = chords.getNumChildren(); --i >= 0;)
        if (auto v = chords.getChild (i); v.hasType (ChordTrack::chordType))
            if (const double b = v[ChordTrack::beatProp]; b >= sb - 1.0e-6 && b < eb - 1.0e-6)
                chords.removeChild (i, um);
}

static void layMusic (te::Edit& edit, const juce::ValueTree& alt, te::TimeRange range)
{
    auto* um = &edit.getUndoManager();
    const auto end = range.getEnd();

    for (auto wrap : alt)
    {
        if (wrap.hasType (altClipType))
        {
            auto* track = dynamic_cast<te::ClipTrack*> (te::findTrackForID (edit, te::EditItemID::fromVar (wrap[altTrack])));

            if (track == nullptr || wrap.getNumChildren() == 0)
                continue;

            auto clipState = wrap.getChild (0).createCopy();
            te::EditItemID::remapIDs (clipState, nullptr, edit);

            if (auto* clip = track->insertClipWithState (clipState))
            {
                clip->setStart (range.getStart() + te::TimeDuration::fromSeconds ((double) wrap[altStart]), false, true);

                if (clip->getPosition().getStart() < range.getStart())
                    clip->trimAwayOverlap ({ clip->getPosition().getStart(), range.getStart() });

                if (clip->getPosition().getEnd() > end)
                    clip->trimAwayOverlap ({ end, clip->getPosition().getEnd() });
            }
        }
        else if (wrap.hasType (altParamType))
        {
            for (auto* t : te::getAllTracks (edit))
                for (auto* p : t->pluginList)
                    if (p->itemID.toString() == wrap[altPlugin].toString())
                        for (auto* param : p->getAutomatableParameters())
                            if (param->paramID == wrap[altParam].toString())
                            {
                                auto times = juce::StringArray::fromTokens (wrap[altTimes].toString(), ",", {});
                                auto values = juce::StringArray::fromTokens (wrap[altValues].toString(), ",", {});

                                for (int i = 0; i < times.size() && i < values.size(); ++i)
                                    if (const auto at = range.getStart() + te::TimeDuration::fromSeconds (times[i].getDoubleValue()); at < end)
                                        param->getCurve().addPoint (at, values[i].getFloatValue(), 0.0f, um);
                            }
        }
        else if (wrap.hasType (altChordType))
        {
            const double b = beatOf (edit, range.getStart()) + (double) wrap[ChordTrack::beatProp];

            if (b < beatOf (edit, end))
                ChordTrack::setChord (edit, { b, (int) wrap[ChordTrack::rootProp], wrap[ChordTrack::qualityProp].toString() });
        }
    }
}

juce::StringArray alternativesOf (te::Edit& edit, te::EditItemID id)
{
    juce::StringArray names;

    if (auto* c = findClip (edit, id))
        for (auto alt : c->state.getChildWithName (altsType))
            names.add (alt[altName].toString());

    return names;
}

void saveAlternative (te::Edit& edit, te::EditItemID id, const juce::String& name)
{
    auto* c = findClip (edit, id);

    if (c == nullptr)
        return;

    auto* um = &edit.getUndoManager();
    um->beginNewTransaction ("Save Section Alternative");
    c->state.getOrCreateChildWithName (altsType, um).appendChild (captureMusic (edit, c->getEditTimeRange(), name), um);
}

void swapInAlternative (te::Edit& edit, te::EditItemID id, int index)
{
    auto* c = findClip (edit, id);

    if (c == nullptr)
        return;

    auto* um = &edit.getUndoManager();
    auto list = c->state.getChildWithName (altsType);
    auto chosen = list.getChild (index);

    if (! chosen.isValid())
        return;

    um->beginNewTransaction ("Swap In Section Alternative");
    const auto range = c->getEditTimeRange();

    // What's there now becomes an alternative, so nothing is lost.
    list.appendChild (captureMusic (edit, range, c->getName() + " (before " + chosen[altName].toString() + ")"), um);
    list.removeChild (chosen, um);
    clearMusic (edit, range);
    layMusic (edit, chosen, range);
    edit.restartPlayback();
}

//==============================================================================
Lane::Lane (te::Edit& e, TimelineMetrics::TimelineView& v) : edit (e), view (v) {}

double Lane::signature() const
{
    double sig = (double) drag + dragX * 0.001;

    for (auto& s : getSections (edit))
        sig = sig * 1.3 + s.range.getStart().inSeconds() * 7.0 + s.range.getEnd().inSeconds() * 3.0 + (s.name.hashCode() % 997) + s.colour.getARGB() % 1013;

    return sig;
}

std::optional<Section> Lane::sectionAtX (int x) const
{
    return sectionAt (edit, te::TimePosition::fromSeconds (juce::jmax (0.0, view.xToTime (x))));
}

te::TimePosition Lane::barAt (double seconds) const
{
    auto& seq = edit.tempoSequence;
    auto bb = seq.toBarsAndBeats (te::TimePosition::fromSeconds (juce::jmax (0.0, seconds)));
    const auto start = seq.toTime (te::tempo::BarsAndBeats { bb.bars, {} });
    const auto next = seq.toTime (te::tempo::BarsAndBeats { bb.bars + 1, {} });
    return (seconds - start.inSeconds() < next.inSeconds() - seconds) ? start : next;
}

te::TimePosition Lane::dropTarget (int x) const
{
    const auto t = view.xToTime (x);
    auto sections = getSections (edit);
    te::TimePosition best;
    double bestDistance = 1.0e9;

    for (auto& s : sections)
        for (auto edge : { s.range.getStart(), s.range.getEnd() })
            if (const auto d = std::abs (edge.inSeconds() - t); d < bestDistance)
            {
                bestDistance = d;
                best = edge;
            }

    return best;
}

void Lane::paint (juce::Graphics& g, juce::Rectangle<int> lane, int timelineLeft)
{
    juce::Graphics::ScopedSaveState save (g);
    g.reduceClipRegion (lane.withTrimmedLeft (timelineLeft));
    g.setFont (juce::FontOptions (12.0f, juce::Font::bold));

    for (auto& s : getSections (edit))
    {
        const int x1 = view.timeToX (s.range.getStart().inSeconds()), x2 = view.timeToX (s.range.getEnd().inSeconds());

        if (x2 < timelineLeft || x1 > lane.getRight())
            continue;

        auto box = juce::Rectangle<int>::leftTopRightBottom (x1, lane.getY() + 1, x2 - 1, lane.getBottom() - 2);
        const bool lifted = drag == Drag::move && s.id == dragged;
        g.setColour (s.colour.withAlpha (lifted ? 0.3f : 0.75f));
        g.fillRoundedRectangle (box.toFloat(), 3.0f);
        g.setColour (s.colour.brighter (0.4f));
        g.drawRoundedRectangle (box.toFloat().reduced (0.5f), 3.0f, 1.0f);
        g.setColour (juce::Colours::white.withAlpha (lifted ? 0.5f : 1.0f));
        g.drawText (s.name, box.withTrimmedLeft (6).withTrimmedRight (2), juce::Justification::centredLeft, true);
    }

    // Dragging a section: a ghost under the pointer and a bar where it'll land.
    if (drag == Drag::move)
        if (auto s = findSection (edit, dragged))
        {
            const int w = juce::jmax (20, view.timeToX (s->range.getEnd().inSeconds()) - view.timeToX (s->range.getStart().inSeconds()));
            auto ghost = juce::Rectangle<int> (dragX - w / 2, lane.getY() + 1, w, lane.getHeight() - 3);
            g.setColour (s->colour.withAlpha (0.55f));
            g.fillRoundedRectangle (ghost.toFloat(), 3.0f);
            g.setColour (juce::Colours::white);
            g.drawText ((dragCopies ? "+ " : "") + s->name, ghost.withTrimmedLeft (6), juce::Justification::centredLeft, true);

            const int tx = view.timeToX (dropTarget (dragX).inSeconds());
            g.setColour (PT::toolSelected);
            g.fillRect (tx - 2, lane.getY(), 4, lane.getHeight());
        }
}

juce::String Lane::getTooltip (juce::Point<int> p, juce::Rectangle<int>)
{
    if (auto s = sectionAtX (p.x))
        return s->name + ": click to select its music, drag before another section to move it (Alt+drag copies), "
                         "drag an edge to resize, double-click to rename, right-click for Duplicate / Delete";

    return "Arranger: double-click (or the +) to add a section -- from the selection, or 8 bars here";
}

void Lane::mouseDown (const juce::MouseEvent& e, juce::Rectangle<int>)
{
    drag = Drag::none;
    const auto x = e.getPosition().x;
    auto s = sectionAtX (x);

    if (e.mods.isPopupMenu())
        return showMenu (s, barAt (view.xToTime (x)));

    if (! s)
        return;

    dragged = s->id;
    draggedRange = s->range;
    dragX = x;
    const int x1 = view.timeToX (s->range.getStart().inSeconds()), x2 = view.timeToX (s->range.getEnd().inSeconds());
    drag = x - x1 < 5 ? Drag::startEdge : x2 - x < 5 ? Drag::endEdge : Drag::pending;
    dragCopies = e.mods.isAltDown();

    if (drag != Drag::pending)
        edit.getUndoManager().beginNewTransaction ("Resize Section");
}

void Lane::mouseDrag (const juce::MouseEvent& e, juce::Rectangle<int>)
{
    dragX = e.getPosition().x;

    if (drag == Drag::pending && e.getDistanceFromDragStart() > 4)
        drag = Drag::move;

    if (drag == Drag::startEdge || drag == Drag::endEdge)
    {
        const auto t = barAt (view.xToTime (dragX));

        if (drag == Drag::startEdge && t < draggedRange.getEnd())
            resize (edit, dragged, { t, draggedRange.getEnd() });
        else if (drag == Drag::endEdge && t > draggedRange.getStart())
            resize (edit, dragged, { draggedRange.getStart(), t });
    }

    dragCopies = e.mods.isAltDown();

    if (repaint)
        repaint();
}

void Lane::mouseUp (const juce::MouseEvent&, juce::Rectangle<int>)
{
    if (drag == Drag::move)
        moveTo (edit, dragged, dropTarget (dragX), dragCopies);
    else if (drag == Drag::pending)
        if (auto s = findSection (edit, dragged); s && onSelectRange)
            onSelectRange (s->range);

    drag = Drag::none;

    if (repaint)
        repaint();
}

void Lane::mouseDoubleClick (const juce::MouseEvent& e, juce::Rectangle<int>)
{
    const auto x = e.getPosition().x;

    if (auto s = sectionAtX (x))
        return askName (s->id, s->name);

    // A new section: the selection if the click is in it, else 8 bars from this bar (up to the next section).
    auto& seq = edit.tempoSequence;
    const auto clicked = te::TimePosition::fromSeconds (juce::jmax (0.0, view.xToTime (x)));
    auto selection = getSelection ? getSelection() : te::TimeRange();

    if (! selection.isEmpty() && selection.contains (clicked))
        return (void) addSection (edit, selection);

    const auto bar = seq.toBarsAndBeats (clicked).bars;
    const auto start = seq.toTime (te::tempo::BarsAndBeats { bar, {} });
    auto end = seq.toTime (te::tempo::BarsAndBeats { bar + 8, {} });

    for (auto& s : getSections (edit))
        if (s.range.getStart() > start && s.range.getStart() < end)
            end = s.range.getStart();

    addSection (edit, { start, end });
}

void Lane::addAtPlayheadOrSelection()
{
    auto selection = getSelection ? getSelection() : te::TimeRange();

    if (! selection.isEmpty())
        return (void) addSection (edit, selection);

    auto& seq = edit.tempoSequence;
    const auto bar = seq.toBarsAndBeats (edit.getTransport().getPosition()).bars;
    addSection (edit, { seq.toTime (te::tempo::BarsAndBeats { bar, {} }), seq.toTime (te::tempo::BarsAndBeats { bar + 8, {} }) });
}

void Lane::askName (te::EditItemID id, const juce::String& current)
{
    auto* w = new juce::AlertWindow ("Section Name", "Intro, Verse, Pre-Chorus, Chorus, Bridge, Solo, Outro... (the colour follows the name)",
                                     juce::MessageBoxIconType::NoIcon);
    w->addTextEditor ("n", current);
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    auto* e = &edit;

    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, id, e] (int r)
    {
        if (r == 1)
            rename (*e, id, w->getTextEditorContents ("n").trim());
    }), true);
}

void Lane::showMenu (std::optional<Section> s, te::TimePosition at)
{
    juce::PopupMenu menu;
    auto* e = &edit;
    auto selection = getSelection ? getSelection() : te::TimeRange();

    if (s)
    {
        const auto id = s->id;
        menu.addSectionHeader (s->name);
        menu.addItem ("Rename...", [this, id, name = s->name] { askName (id, name); });

        juce::PopupMenu colourMenu;
        int i = 0;

        for (auto* n : { "Intro", "Verse", "Pre-Chorus", "Chorus", "Bridge", "Solo", "Outro" })
        {
            juce::PopupMenu::Item item (juce::String ("Like ") + n);
            item.colour = colourFor (n);
            item.isTicked = s->colour == colourFor (n);
            item.action = [e, id, c = colourFor (n)] { setColour (*e, id, c); };
            item.itemID = 1000 + i++;
            colourMenu.addItem (std::move (item));
        }

        menu.addSubMenu ("Colour", colourMenu);
        menu.addSeparator();
        menu.addItem ("Select Its Music", [this, r = s->range] { if (onSelectRange) onSelectRange (r); });
        menu.addItem ("Loop It", [e, r = s->range] { e->getTransport().setLoopRange (r); e->getTransport().looping = true; e->getTransport().setPosition (r.getStart()); });
        menu.addSeparator();
        menu.addItem ("Duplicate (a copy straight after it)", [e, id] { duplicate (*e, id); });
        menu.addItem ("Delete (and its music -- the song closes up)", [e, id] { remove (*e, id); });
        menu.addItem ("Remove Section Only (keep the music)", [e, id] { removeSectionOnly (*e, id); });

        // Alternatives: other versions of this section's music, kept aside.
        menu.addSeparator();
        menu.addItem ("Save the Music as an Alternative...", [e, id, name = s->name]
        {
            auto* w = new juce::AlertWindow ("Section Alternative", "A name for this version of the " + name + ":", juce::MessageBoxIconType::NoIcon);
            w->addTextEditor ("n", name + " " + juce::String (alternativesOf (*e, id).size() + 1));
            w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
            w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
            w->enterModalState (true, juce::ModalCallbackFunction::create ([w, e, id] (int r)
            {
                if (r == 1)
                    saveAlternative (*e, id, w->getTextEditorContents ("n").trim());
            }), true);
        });

        const auto alts = alternativesOf (edit, id);
        juce::PopupMenu swap;

        for (int i = 0; i < alts.size(); ++i)
            swap.addItem (alts[i], [e, id, i] { swapInAlternative (*e, id, i); });

        menu.addSubMenu ("Swap In an Alternative (" + juce::String (alts.size()) + ")", swap, ! alts.isEmpty());
    }
    else
    {
        menu.addSectionHeader ("Arranger");

        if (! selection.isEmpty())
            menu.addItem ("Add Section from Selection", [e, selection] { addSection (*e, selection); });

        auto& seq = edit.tempoSequence;
        const auto bar = seq.toBarsAndBeats (at).bars;
        menu.addItem ("Add Section Here (8 bars)", [e, &seq, bar]
        {
            addSection (*e, { seq.toTime (te::tempo::BarsAndBeats { bar, {} }), seq.toTime (te::tempo::BarsAndBeats { bar + 8, {} }) });
        });
    }

    menu.showMenuAsync ({});
}

//==============================================================================
juce::String test (te::Edit& edit)
{
    juce::String r;
    auto& seq = edit.tempoSequence;
    auto barTime = [&seq] (int bar) { return seq.toTime (te::tempo::BarsAndBeats { bar, {} }); };   // (0-based)
    auto describe = [&edit, &seq]
    {
        juce::StringArray parts;

        for (auto& s : getSections (edit))
            parts.add (s.name + " " + juce::String (seq.toBarsAndBeats (s.range.getStart()).bars + 1) + "-"
                       + juce::String (seq.toBarsAndBeats (s.range.getEnd()).bars + 1));

        return parts.joinIntoString (", ");
    };

    // What plays where: the Kick's clip starts, and its last clip's end.
    te::AudioTrack* kick = nullptr;

    for (auto* t : te::getAudioTracks (edit))
        if (t->getName() == "Kick")
            kick = t;

    auto kickClips = [kick, &seq]
    {
        juce::StringArray s;

        for (auto* c : kick->getClips())
            s.add (juce::String (seq.toBeats (c->getPosition().getStart()).inBeats() / 4.0 + 1.0, 2) + "-"
                   + juce::String (seq.toBeats (c->getPosition().getEnd()).inBeats() / 4.0 + 1.0, 2));

        return s.joinIntoString (" ");
    };

    if (kick == nullptr)
        return "no Kick track\n";

    // Mark the Kick's first bars as A (bar 1-2) and B (bar 3-4), with a chord in each.
    const auto a = addSection (edit, { barTime (0), barTime (2) }, "Verse");
    const auto b = addSection (edit, { barTime (2), barTime (4) }, "Chorus");
    ChordTrack::setChord (edit, { 0.0, 9, "m" });   // Am at bar 1
    ChordTrack::setChord (edit, { 8.0, 5, "" });    // F at bar 3
    r << "sections: " << describe() << "; nameFor next at bar 5: " << nextName (edit, barTime (4)) << juce::newLine;
    r << "kick before: " << kickClips() << juce::newLine;

    auto chords = [&edit]
    {
        juce::StringArray s;

        for (auto& c : ChordTrack::getChords (edit))
            s.add (c.getName() + "@" + juce::String (c.beat / 4.0 + 1.0, 2));

        return s.joinIntoString (" ");
    };

    duplicate (edit, a);
    r << "Verse duplicated: " << describe() << " | chords " << chords() << juce::newLine << "  kick: " << kickClips() << juce::newLine;

    // The Chorus (now bars 5-6) moved to the very start.
    auto chorus = getSections (edit)[2].id;
    moveTo (edit, chorus, barTime (0), false);
    r << "Chorus moved to the start: " << describe() << " | chords " << chords() << juce::newLine << "  kick: " << kickClips() << juce::newLine;

    // The first Verse removed: the song closes up.
    remove (edit, getSections (edit)[1].id);
    r << "a Verse deleted: " << describe() << " | chords " << chords() << juce::newLine;

    // Undo all four (duplicate, move, delete -- and the two adds and chords stay).
    for (int i = 0; i < 3; ++i)
        edit.getUndoManager().undo();

    r << "3 undone: " << describe() << " | chords " << chords() << juce::newLine << "  kick: " << kickClips() << juce::newLine;
    juce::ignoreUnused (b);
    return r;
}
}
