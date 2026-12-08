#include "RoutingMatrix.h"
#include "EngineHelpers.h"

namespace RoutingMatrix
{
Component::Component (te::Edit& e) : edit (e)
{
    rebuild();
    startTimerHz (4);
}

void Component::rebuild()
{
    rows.clearQuick();
    columns.clearQuick();

    for (auto* t : TrackStacks::getMixerTracks (edit))
        if (! TrackStacks::isHiddenTrack (*t) && (dynamic_cast<te::AudioTrack*> (t) != nullptr || (TrackStacks::isStack (*t) && static_cast<te::FolderTrack*> (t)->isSubmixFolder())))
            rows.add (t);

    columns.add ({ Column::intoStack, nullptr, "Into its stack" });
    columns.add ({ Column::master, nullptr, "Master" });

    for (auto* t : te::getAudioTracks (edit))
        if (! t->isPartOfSubmix() && ! TrackStacks::isHiddenTrack (*t))
            columns.add ({ Column::track, t, t->getName() });

    columns.add ({ Column::none, nullptr, "No output" });

    setSize (labelWidth + columns.size() * cell + 80, headerHeight + rows.size() * cell + 12);
    signature = currentSignature();
    repaint();
}

// What the routing looks like now (redrawn when it changes).
juce::String Component::currentSignature() const
{
    juce::String s = TrackStacks::getLayoutSignature (const_cast<te::Edit&> (edit));

    for (auto* t : rows)
    {
        s << Routing::getOutputName (*t) << (t->isPartOfSubmix() ? "+" : "-");

        for (auto* p : t->pluginList)
            if (auto bus = Routing::getBus (*p); bus >= 0)
                s << bus << ",";

        s << t->getName() << ";";
    }

    return s;
}

void Component::timerCallback()
{
    if (currentSignature() != signature)
        rebuild();
}

bool Component::isOutput (int row, int column) const
{
    auto* t = rows[row];
    const auto& d = columns.getReference (column);

    if (t == nullptr)
        return false;

    const bool summed = t->isPartOfSubmix();

    if (d.kind == Column::intoStack)
        return summed;

    if (summed)
        return false;

    auto* out = Routing::getOwnOutput (*t);

    if (out == nullptr)
        return d.kind == Column::master;

    switch (d.kind)
    {
        case Column::track:   return out->getDestinationTrack() == d.track;
        case Column::none:    return out->outputsToNone();
        case Column::master:  return out->getDestinationTrack() == nullptr && ! out->outputsToNone();
        default:              return false;
    }
}

bool Component::hasSend (int row, int column) const
{
    auto* t = rows[row];
    const auto& d = columns.getReference (column);
    return t != nullptr && d.kind == Column::track && ! Routing::getSends (*t, *d.track).isEmpty();
}

bool Component::isAllowed (int row, int column) const
{
    auto* t = rows[row];
    const auto& d = columns.getReference (column);

    if (t == nullptr)
        return false;

    switch (d.kind)
    {
        case Column::intoStack:  return Routing::getSummingParent (*t) != nullptr;
        case Column::track:      return d.track != t && ! d.track->isAChildOf (*t) && ! Routing::feeds (*d.track, *t);
        default:                 return true;
    }
}

void Component::click (int row, int column, bool send)
{
    auto* t = rows[row];

    if (t == nullptr || ! isAllowed (row, column))
        return;

    const auto& d = columns.getReference (column);

    if (send)
    {
        if (d.kind != Column::track)
            return;

        edit.getUndoManager().beginNewTransaction (hasSend (row, column) ? "Remove Send" : "Add Send");

        if (hasSend (row, column))
            Routing::removeSends (*t, *d.track);
        else
            Routing::addSend (*t, *d.track, false);

        edit.restartPlayback();
    }
    else
    {
        switch (d.kind)
        {
            case Column::intoStack:  Routing::setOutput (*t, nullptr, false, true); break;
            case Column::master:     Routing::setOutput (*t, nullptr, false); break;
            case Column::none:       Routing::setOutput (*t, nullptr, true); break;
            case Column::track:      Routing::setOutput (*t, d.track, false); break;
        }
    }

    rebuild();
}

juce::Point<int> Component::cellAt (juce::Point<int> p) const
{
    if (p.x < labelWidth || p.y < headerHeight)
        return { -1, -1 };

    const int c = (p.x - labelWidth) / cell, r = (p.y - headerHeight) / cell;
    return c < columns.size() && r < rows.size() ? juce::Point<int> (c, r) : juce::Point<int> (-1, -1);
}

void Component::mouseMove (const juce::MouseEvent& e)
{
    const auto c = cellAt (e.getPosition());

    if (c != hover)
    {
        hover = c;

        if (c.x >= 0)
        {
            const auto& d = columns.getReference (c.x);
            const auto name = rows[c.y]->getName();
            setTooltip (! isAllowed (c.y, c.x) ? (d.kind == Column::intoStack ? name + " isn't in a summing stack"
                                                                              : name + " -> " + d.name + " would feed back into itself")
                        : d.kind == Column::track ? "Click: " + name + "'s output to " + d.name + ".  Right-click: " + (hasSend (c.y, c.x) ? "remove its send" : "a send") + " to it."
                                                  : "Click: " + name + "'s output -- " + d.name.toLowerCase() + ".");
        }

        repaint();
    }
}

void Component::mouseDown (const juce::MouseEvent& e)
{
    if (const auto c = cellAt (e.getPosition()); c.x >= 0)
        click (c.y, c.x, e.mods.isPopupMenu() || e.mods.isAltDown());
}

void Component::paint (juce::Graphics& g)
{
    g.fillAll (PT::panelBg);
    const auto font = juce::Font (juce::FontOptions (12.0f));
    g.setFont (font);

    // Column names, slanted up, with the grid's top.
    for (int c = 0; c < columns.size(); ++c)
    {
        const auto& d = columns.getReference (c);
        const float x = (float) (labelWidth + c * cell + cell / 2);
        juce::Graphics::ScopedSaveState s (g);
        g.addTransform (juce::AffineTransform::rotation (-juce::MathConstants<float>::halfPi * 0.6f, x, (float) headerHeight - 6.0f));
        g.setColour (d.kind == Column::track ? PT::textPrimary : PT::textSecondary);
        g.drawText (d.name, juce::Rectangle<float> (x, (float) headerHeight - 14.0f, 140.0f, 16.0f), juce::Justification::centredLeft, true);
    }

    for (int r = 0; r < rows.size(); ++r)
    {
        auto* t = rows[r];
        const int y = headerHeight + r * cell;
        const auto colour = PT::trackColourFor (t->getColour(), AtijEngine::trackColourSeed (*t));
        const int indent = TrackStacks::Tree::indentFor (*t) / 2;

        // The row's name: its colour, indented as in the tree.
        g.setColour (colour);
        g.fillRect (indent, y + 3, 5, cell - 6);
        g.setColour (TrackStacks::isStack (*t) ? PT::textPrimary : PT::textSecondary);
        g.setFont (juce::FontOptions (12.0f, TrackStacks::isStack (*t) ? juce::Font::bold : juce::Font::plain));
        g.drawText (t->getName(), juce::Rectangle<int> (indent + 10, y, labelWidth - indent - 14, cell), juce::Justification::centredLeft, true);

        for (int c = 0; c < columns.size(); ++c)
        {
            const auto area = juce::Rectangle<int> (labelWidth + c * cell, y, cell, cell).reduced (2);
            const bool allowed = isAllowed (r, c);
            const bool hot = hover == juce::Point<int> (c, r);

            g.setColour (! allowed ? PT::panelBg.darker (0.25f) : hot ? PT::recessedBg.brighter (0.25f) : PT::recessedBg);
            g.fillRect (area);

            if (! allowed)
            {
                juce::Graphics::ScopedSaveState clip (g);
                g.reduceClipRegion (area);
                g.setColour (PT::textDimmed.withAlpha (0.35f));

                for (int k = -area.getHeight(); k < area.getWidth(); k += 6)   // hatched
                    g.drawLine ((float) (area.getX() + k), (float) area.getBottom(), (float) (area.getX() + k + area.getHeight()), (float) area.getY(), 1.0f);

                continue;
            }

            if (isOutput (r, c))
            {
                g.setColour (PT::toolSelected);
                g.fillEllipse (area.toFloat().reduced (5.0f));
            }

            if (hasSend (r, c))
            {
                const juce::Rectangle<int> box (area.getRight() - 11, area.getBottom() - 11, 11, 11);
                g.setColour (PT::fxLit);
                g.fillRoundedRectangle (box.toFloat(), 2.0f);
                g.setColour (juce::Colours::black);
                g.setFont (juce::FontOptions (9.0f, juce::Font::bold));
                g.drawText ("S", box, juce::Justification::centred);
            }
        }
    }

    // The grid's lines.
    g.setColour (PT::gridLine.withAlpha (0.5f));

    for (int c = 0; c <= columns.size(); ++c)
        g.drawVerticalLine (labelWidth + c * cell, (float) headerHeight, (float) (headerHeight + rows.size() * cell));

    for (int r = 0; r <= rows.size(); ++r)
        g.drawHorizontalLine (headerHeight + r * cell, (float) labelWidth, (float) (labelWidth + columns.size() * cell));
}

//==============================================================================
Window::Window (te::Edit& edit)
    : juce::DocumentWindow ("Routing Matrix", PT::panelBg, juce::DocumentWindow::closeButton)
{
    setUsingNativeTitleBar (true);
    auto* content = new RoutingMatrix::Component (edit);
    auto* viewport = new juce::Viewport();
    viewport->setViewedComponent (content, true);
    viewport->setSize (juce::jmin (1200, content->getWidth() + 14), juce::jmin (760, content->getHeight() + 14));
    setContentOwned (viewport, true);
    setResizable (true, false);
    centreWithSize (getWidth(), getHeight());
}

//==============================================================================
juce::String test (te::Edit& edit, const juce::File& png)
{
    juce::String r;

    juce::Array<te::Track*> drums;

    for (auto* t : te::getAudioTracks (edit))
        if (t->getName() == "Kick" || t->getName() == "Snare" || t->getName() == "Hats")
            drums.add (t);

    edit.getUndoManager().beginNewTransaction ("Stack");

    if (drums.size() != 3 || TrackStacks::createStackFrom (drums, true) == nullptr)
        return juce::String ("no Kick/Snare/Hats to stack") + juce::newLine;

    Component m (edit);

    auto rowOf = [&m] (const juce::String& name) { for (int i = 0; i < m.rows.size(); ++i) if (m.rows[i]->getName() == name) return i; return -1; };
    auto columnOf = [&m] (const juce::String& name) { for (int i = 0; i < m.columns.size(); ++i) if (m.columns[i].name == name) return i; return -1; };
    auto outputOf = [&m, &rowOf] (const juce::String& name) { auto i = rowOf (name); return i < 0 ? juce::String ("(no row)") : Routing::getOutputName (*m.rows[i]); };

    for (auto* name : { "Kick", "Snare", "Bass", "Pad" })
        if (rowOf (name) < 0)
            return juce::String ("no ") + name + " row" + juce::newLine;

    r << m.rows.size() << " rows, " << m.columns.size() << " columns; Kick's output: " << outputOf ("Kick")
      << ", Kick in its stack: " << (m.isOutput (rowOf ("Kick"), columnOf ("Into its stack")) ? "yes" : "no")
      << ", Bass into a stack allowed: " << (m.isAllowed (rowOf ("Bass"), columnOf ("Into its stack")) ? "YES (wrong)" : "no") << juce::newLine;

    // Kick's output out of the stack to the Bass track; a send from Snare to the Pad track.
    m.click (rowOf ("Kick"), columnOf ("Bass"), false);
    m.click (rowOf ("Snare"), columnOf ("Pad"), true);
    r << "Kick's output: " << outputOf ("Kick") << "; Snare sends to Pad: " << (m.hasSend (rowOf ("Snare"), columnOf ("Pad")) ? "yes" : "no")
      << "; Snare's output still " << outputOf ("Snare") << juce::newLine;

    // Bass into Kick would feed back (Kick plays into Bass): refused.
    if (const auto kick = columnOf ("Kick"); kick >= 0)
    {
        r << "Bass -> Kick allowed: " << (m.isAllowed (rowOf ("Bass"), kick) ? "YES (wrong)" : "no (a loop)");
        m.click (rowOf ("Bass"), kick, false);
        r << ", Bass's output still " << outputOf ("Bass") << juce::newLine;
    }
    else
    {
        r << "no Kick column (wrong)" << juce::newLine;
    }

    // The window as it looks now.
    {
        juce::Image image (juce::Image::RGB, m.getWidth(), m.getHeight(), true, juce::SoftwareImageType());
        {
            juce::Graphics g (image);
            m.paintEntireComponent (g, true);
        }
        png.deleteFile();
        juce::FileOutputStream out (png);
        juce::PNGImageFormat().writeImageToStream (image, out);
    }

    // Undone (the send, then Kick's output): back into its stack, no send.
    edit.getUndoManager().undo();
    edit.getUndoManager().undo();
    m.rebuild();
    r << "undone: Kick -> " << outputOf ("Kick") << ", Snare send " << (m.hasSend (rowOf ("Snare"), columnOf ("Pad")) ? "still there" : "gone") << juce::newLine;
    return r;
}
}
