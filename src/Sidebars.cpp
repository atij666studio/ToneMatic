#include "Sidebars.h"
#include "TrackStacks.h"
#include "TrackGroups.h"
#include "GroupDialog.h"
#include "EngineHelpers.h"
#include "pt/PTColours.h"
#include <map>

namespace
{
    void drawHeader (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& title)
    {
        g.setColour (PT::textSecondary);
        g.setFont (juce::FontOptions (12.5f, juce::Font::bold));
        g.drawText (title, r.withTrimmedLeft (10), juce::Justification::centredLeft);
        g.setColour (PT::barLine.withAlpha (0.6f));
        g.drawHorizontalLine (r.getBottom() - 1, (float) r.getX(), (float) r.getRight());
    }

    // The header's close cross (hides the list; View menu brings it back).
    juce::Rectangle<int> closeBounds (int width)   { return { width - 22, 4, 16, 16 }; }

    void drawClose (juce::Graphics& g, int width)
    {
        auto b = closeBounds (width).toFloat().reduced (4.0f);
        g.setColour (PT::textDimmed);
        g.drawLine ({ b.getTopLeft(), b.getBottomRight() }, 1.4f);
        g.drawLine ({ b.getTopRight(), b.getBottomLeft() }, 1.4f);
    }
}

//==============================================================================
TracksSidebar::TracksSidebar (te::Edit& e, AtijEdit::State& s) : edit (e), state (s)
{
    search.setTextToShowWhenEmpty ("Find a track...", PT::textDimmed);
    search.setTitle ("Find a track");
    search.setFont (juce::FontOptions (13.0f));
    search.setColour (juce::TextEditor::backgroundColourId, PT::recessedBg);
    search.setColour (juce::TextEditor::textColourId, PT::textPrimary);
    search.setColour (juce::TextEditor::outlineColourId, PT::barLine.withAlpha (0.5f));
    search.setColour (juce::TextEditor::focusedOutlineColourId, PT::toolSelected);
    search.setEscapeAndReturnKeysConsumed (true);
    search.onTextChange = [this] { repaint(); };
    search.onEscapeKey = [this] { search.clear(); repaint(); unfocusAllComponents(); };
    search.onReturnKey = [this]
    {
        // Enter: the first match, selected and brought into view.
        if (auto list = tracks(); ! list.isEmpty())
        {
            state.selectOnlyTrack (list[0]->itemID);

            if (onTrackPicked) onTrackPicked (*list[0]);
            if (onSelectionChanged) onSelectionChanged();
        }
    };
    addAndMakeVisible (search);
    startTimerHz (5);
}

void TracksSidebar::resized()
{
    search.setBounds (6, headerHeight + 2, getWidth() - 12, searchHeight - 4);
}

void TracksSidebar::setSearchText (const juce::String& text)
{
    search.setText (text, true);
    repaint();
}

juce::StringArray TracksSidebar::getListedNames() const
{
    juce::StringArray names;

    for (auto* t : tracks())
        names.add (t->getName());

    return names;
}

juce::Array<te::Track*> TracksSidebar::tracks() const
{
    auto all = TrackStacks::getMixerTracks (edit);
    const auto query = search.getText().trim();

    if (query.isEmpty())
        return all;

    juce::Array<te::Track*> matches;

    for (auto* t : all)
        if (t->getName().containsIgnoreCase (query))
            matches.add (t);

    return matches;
}

int TracksSidebar::groupsTop() const
{
    return juce::jmax (listTop() + tracks().size() * rowHeight + 20, getHeight() * 2 / 3);
}

juce::String TracksSidebar::makeSignature() const
{
    juce::String s;

    for (auto* t : tracks())
        s << t->getName() << t->getColour().toString() << (TrackStacks::isHiddenTrack (*t) ? "h" : "") << ";";

    for (auto& g : TrackGroups::getGroups (edit))
        s << g[TrackGroups::nameProp].toString() << ((bool) g[TrackGroups::activeProp] ? "+" : "-") << ";";

    return s << state.selectedTrackID.toString() << "|" << search.getText();
}

void TracksSidebar::timerCallback()
{
    if (auto s = makeSignature(); s != signature)
    {
        signature = s;
        repaint();
    }
}

void TracksSidebar::paint (juce::Graphics& g)
{
    g.fillAll (PT::panelBg);
    auto r = getLocalBounds();
    drawHeader (g, r.removeFromTop (headerHeight), "TRACKS");
    drawClose (g, getWidth());
    r.removeFromTop (searchHeight);

    if (tracks().isEmpty() && search.getText().trim().isNotEmpty())
    {
        g.setColour (PT::textDimmed);
        g.setFont (juce::FontOptions (12.5f));
        g.drawText ("No track has \"" + search.getText().trim() + "\" in its name", r.removeFromTop (rowHeight).withTrimmedLeft (10), juce::Justification::centredLeft, true);
    }

    for (auto* t : tracks())
    {
        auto row = r.removeFromTop (rowHeight);
        const bool hidden = TrackStacks::isHiddenTrack (*t);

        if (t->itemID == state.selectedTrackID)
        {
            g.setColour (PT::toolSelected.withAlpha (0.35f));
            g.fillRect (row);
        }

        // The show/hide dot.
        auto dot = juce::Rectangle<float> (8.0f, (float) row.getCentreY() - 5.0f, 10.0f, 10.0f);
        g.setColour (PT::textPrimary.withAlpha (0.8f));
        if (hidden) g.drawEllipse (dot.reduced (0.5f), 1.0f);
        else        g.fillEllipse (dot);

        const int indent = TrackStacks::getStack (*t) != nullptr ? 12 : 0;
        g.setColour (PT::trackColourFor (t->getColour(), AtijEngine::trackColourSeed (*t)));
        g.fillRect (26 + indent, row.getY() + 4, 4, rowHeight - 8);
        g.setColour (hidden ? PT::textDimmed : PT::textPrimary);
        g.setFont (juce::FontOptions (13.5f, TrackStacks::isStack (*t) ? juce::Font::bold : juce::Font::plain));
        g.drawText (t->getName(), row.withTrimmedLeft (36 + indent).withTrimmedRight (4), juce::Justification::centredLeft, true);
    }

    // GROUPS.
    auto groups = getLocalBounds().withTrimmedTop (groupsTop());
    drawHeader (g, groups.removeFromTop (headerHeight), "GROUPS");
    g.setFont (juce::FontOptions (13.0f));
    g.setColour (PT::textPrimary);
    g.drawText ("<ALL>", groups.removeFromTop (rowHeight).withTrimmedLeft (36), juce::Justification::centredLeft);

    for (auto& grp : TrackGroups::getGroups (edit))
    {
        auto row = groups.removeFromTop (rowHeight);

        // Active groups lit, as PT shows them.
        if ((bool) grp[TrackGroups::activeProp])
        {
            g.setColour (PT::toolSelected.withAlpha (0.35f));
            g.fillRect (row);
        }

        g.setColour (PT::textSecondary);
        g.drawText (TrackGroups::getLetter (edit, grp), row.withX (14).withWidth (18), juce::Justification::centredLeft);
        g.setColour (PT::textPrimary);
        g.drawText (grp[TrackGroups::nameProp].toString(), row.withTrimmedLeft (36), juce::Justification::centredLeft, true);
    }
}

void TracksSidebar::mouseDown (const juce::MouseEvent& e)
{
    if (closeBounds (getWidth()).contains (e.getPosition()))
    {
        if (onClose) onClose();
        return;
    }

    const int index = (e.y - listTop()) / rowHeight;
    auto list = tracks();

    // A group: click switches it on or off.
    if (e.y >= groupsTop())
    {
        const int g = (e.y - groupsTop() - headerHeight - rowHeight) / rowHeight;
        auto groups = TrackGroups::getGroups (edit);

        if (e.y - groupsTop() - headerHeight - rowHeight >= 0 && juce::isPositiveAndBelow (g, groups.size()))
            groups[g].setProperty (TrackGroups::activeProp, ! (bool) groups[g][TrackGroups::activeProp], &edit.getUndoManager());

        return timerCallback();
    }

    if (e.y < listTop() || ! juce::isPositiveAndBelow (index, list.size()))
        return;

    auto* t = list[index];

    if (e.x < 22)
    {
        TrackStacks::setHiddenTrack (*t, ! TrackStacks::isHiddenTrack (*t));
    }
    else
    {
        state.selectedTrackID = t->itemID;

        if (onTrackPicked)
            onTrackPicked (*t);

        if (onSelectionChanged)
            onSelectionChanged();
    }

    timerCallback();
}

void TracksSidebar::mouseDoubleClick (const juce::MouseEvent& e)
{
    const int y = e.y - groupsTop() - headerHeight - rowHeight;   // past "<ALL>"
    auto groups = TrackGroups::getGroups (edit);

    if (y >= 0 && juce::isPositiveAndBelow (y / rowHeight, groups.size()))
        GroupDialog::show (edit, groups[y / rowHeight], {});
}

//==============================================================================
ClipsSidebar::ClipsSidebar (te::Edit& e, AtijEdit::State& s) : edit (e), state (s)
{
    startTimerHz (4);
}

std::vector<ClipsSidebar::Row> ClipsSidebar::rows() const
{
    std::vector<Row> result;
    std::map<juce::String, int> files;   // file name -> channels

    for (auto* t : te::getAudioTracks (edit))
        for (auto* c : t->getClips())
            if (auto* wave = dynamic_cast<te::WaveAudioClip*> (c))
                files[wave->getAudioFile().getFile().getFileNameWithoutExtension()] = wave->getAudioFile().getInfo().numChannels;

    for (auto& [name, channels] : files)
        result.push_back ({ name + " (" + juce::String (channels) + "ch)", PT::textPrimary, {}, {}, true });

    for (auto* t : te::getAudioTracks (edit))
        for (auto* c : t->getClips())
            result.push_back ({ c->getName(), PT::trackColourFor (t->getColour(), AtijEngine::trackColourSeed (*t)), c->itemID, t->itemID, false });

    return result;
}

juce::String ClipsSidebar::makeSignature() const
{
    juce::String s;

    for (auto& r : rows())
        s << r.text << r.colour.toString() << ";";

    return s << state.selectedClipID.toString() << scroll;
}

void ClipsSidebar::timerCallback()
{
    if (auto s = makeSignature(); s != signature)
    {
        signature = s;
        repaint();
    }
}

void ClipsSidebar::paint (juce::Graphics& g)
{
    g.fillAll (PT::panelBg);
    auto r = getLocalBounds();
    drawHeader (g, r.removeFromTop (headerHeight), "CLIPS");
    drawClose (g, getWidth());
    juce::Graphics::ScopedSaveState save (g);
    g.reduceClipRegion (r);
    r.translate (0, -scroll);
    const auto all = rows();

    if (all.empty())
    {
        g.setColour (PT::textDimmed);
        g.setFont (juce::FontOptions (12.0f));
        g.drawFittedText ("No clips yet: record, or drag audio and MIDI files onto a track.",
                          r.reduced (10, 6).removeFromTop (70), juce::Justification::topLeft, 5, 1.0f);
    }

    for (auto& row : all)
    {
        auto line = r.removeFromTop (rowHeight);

        if (! row.isFile && row.clipID == state.selectedClipID)
        {
            g.setColour (PT::toolSelected.withAlpha (0.35f));
            g.fillRect (line);
        }

        g.setColour (row.isFile ? PT::textSecondary : row.colour);
        g.fillRect (juce::Rectangle<int> (10, line.getCentreY() - 5, 10, 10));
        g.setColour (PT::textPrimary);
        g.setFont (juce::FontOptions (13.0f, row.isFile ? juce::Font::bold : juce::Font::plain));
        g.drawText (row.text, line.withTrimmedLeft (28).withTrimmedRight (4), juce::Justification::centredLeft, true);
    }
}

void ClipsSidebar::mouseDown (const juce::MouseEvent& e)
{
    if (closeBounds (getWidth()).contains (e.getPosition()))
    {
        if (onClose) onClose();
        return;
    }

    const int index = (e.y - headerHeight + scroll) / rowHeight;
    auto list = rows();

    if (e.y < headerHeight || ! juce::isPositiveAndBelow (index, (int) list.size()) || list[(size_t) index].isFile)
        return;

    state.selectedClipID = list[(size_t) index].clipID;
    state.selectedTrackID = list[(size_t) index].trackID;

    if (onSelectionChanged)
        onSelectionChanged();

    timerCallback();
}

void ClipsSidebar::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
{
    const int content = (int) rows().size() * rowHeight + headerHeight;
    scroll = juce::jlimit (0, juce::jmax (0, content - getHeight()), scroll - juce::roundToInt (w.deltaY * 120.0f));
    timerCallback();
}
