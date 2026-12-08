#include "PieMenu.h"
#include "pt/PTColours.h"

namespace PieMenu
{
juce::StringArray getDefaults (const juce::String& context)
{
    if (context == "mix")
        return { "showEdit", "routingMatrix", "newTrack", "newStack", "undo", "redo", "smartControls", "mixViewInserts" };

    return { "toolSmart", "toolTrim", "toolSelect", "toolGrab", "separate", "toolZoom", "modeSlip", "modeGrid" };
}

static juce::String settingFor (const juce::String& context)   { return "pieMenu_" + context; }

juce::StringArray getSlices (juce::PropertiesFile& settings, const juce::String& context)
{
    auto s = settings.containsKey (settingFor (context)) ? juce::StringArray::fromTokens (settings.getValue (settingFor (context)), ",", {})
                                                          : getDefaults (context);
    while (s.size() < numSlices)
        s.add ({});

    s.removeRange (numSlices, s.size());
    return s;
}

void setSlice (juce::PropertiesFile& settings, const juce::String& context, int slice, const juce::String& actionId)
{
    auto s = getSlices (settings, context);
    s.set (slice, actionId);
    settings.setValue (settingFor (context), s.joinIntoString (","));
}

void resetSlices (juce::PropertiesFile& settings, const juce::String& context)
{
    settings.removeValue (settingFor (context));
}

juce::String shortName (const juce::String& actionName)
{
    auto s = actionName.upToFirstOccurrenceOf (" (", false, false).trim();
    s = s.upToFirstOccurrenceOf ("...", false, false);

    for (auto* suffix : { " Tool", " Mode", " Window", " Session" })
        if (s.endsWith (suffix))
            s = s.dropLastCharacters ((int) strlen (suffix));

    if (s.startsWith ("Show "))
        s = s.substring (5);

    return s;
}

//==============================================================================
Ring::Ring (ActionList& a, juce::PropertiesFile& s, const juce::String& c, juce::Point<int> where, int key,
            std::function<bool (const juce::String&)> active, std::function<void()> closed)
    : context (c), slices (getSlices (s, c)), actions (a), settings (s), centre (where), heldKey (key),
      isActive (std::move (active)), onClose (std::move (closed))
{
    setWantsKeyboardFocus (true);
    startTimerHz (60);
}

juce::Point<float> Ring::sliceCentre (int slice, float radius) const
{
    const auto angle = slice * juce::MathConstants<float>::twoPi / numSlices;   // clockwise from the top
    return centre.toFloat() + juce::Point<float> (std::sin (angle), -std::cos (angle)) * radius;
}

int Ring::sliceAt (juce::Point<int> p) const
{
    const auto d = (p - centre).toFloat();

    if (d.getDistanceFromOrigin() < deadZone)
        return -1;

    auto angle = std::atan2 (d.x, -d.y);   // clockwise from the top
    if (angle < 0) angle += juce::MathConstants<float>::twoPi;

    return juce::roundToInt (angle / (juce::MathConstants<float>::twoPi / numSlices)) % numSlices;
}

void Ring::timerCallback()
{
    if (closing)
        return;

    // Aimed at by where the pointer is, however far out (a flick needn't land on the ring).
    const auto h = sliceAt (getMouseXYRelative());

    if (h != hover)
    {
        hover = h;
        repaint();
    }

    // Let go of the key: what's aimed at runs; a quick tap leaves the ring open to click.
    if (heldKey != 0 && ! juce::KeyPress::isKeyCurrentlyDown (heldKey))
    {
        heldKey = 0;

        if (hover >= 0 && slices[hover].isNotEmpty())
            choose (hover);
        else if (juce::Time::getMillisecondCounter() - openedAt > 350)
            close();
    }
}

void Ring::close()
{
    if (closing)
        return;

    closing = true;
    stopTimer();

    juce::MessageManager::callAsync ([f = onClose] { if (f) f(); });   // (deletes this)
}

void Ring::choose (int slice)
{
    const auto id = slices[slice];
    close();

    if (id.isNotEmpty())
        actions.run (id);
}

void Ring::mouseDown (const juce::MouseEvent& e)
{
    const auto slice = sliceAt (e.getPosition());

    if (e.mods.isPopupMenu() && slice >= 0)
        return customise (slice);

    if (slice >= 0 && e.position.getDistanceFrom (centre.toFloat()) <= outer + 20.0f)
        choose (slice);
    else
        close();
}

bool Ring::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
        close();

    return true;   // (and the held key's repeats go nowhere)
}

// Right-click a slice: any action can go there.
void Ring::customise (int slice)
{
    heldKey = 0;   // (stays open while the menu's up)

    juce::PopupMenu menu, empty;
    std::map<juce::String, juce::PopupMenu> byCategory;
    juce::StringArray ids;

    for (auto& a : actions.getAll())
    {
        ids.add (a.id);
        byCategory[a.category].addItem (ids.size(), a.name, true, a.id == slices[slice]);
    }

    menu.addSectionHeader ("Slice: " + (slices[slice].isEmpty() ? juce::String ("(empty)") : slices[slice]));

    for (auto& [category, sub] : byCategory)
        menu.addSubMenu (category, sub);

    menu.addSeparator();
    menu.addItem (-1, "Empty This Slice");
    menu.addItem (-2, "Reset This Ring");

    juce::Component::SafePointer<Ring> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition(), [safe, slice, ids] (int r)
    {
        if (safe == nullptr || r == 0)
            return;

        if (r == -2)
            resetSlices (safe->settings, safe->context);
        else
            setSlice (safe->settings, safe->context, slice, r == -1 ? juce::String() : ids[r - 1]);

        safe->slices = getSlices (safe->settings, safe->context);
        safe->repaint();
    });
}

void Ring::paint (juce::Graphics& g)
{
    const auto c = centre.toFloat();

    // A faint ring with a wedge toward the slice aimed at.
    g.setColour (juce::Colours::black.withAlpha (0.6f));
    g.fillEllipse (juce::Rectangle<float> (outer * 2, outer * 2).withCentre (c));

    if (hover >= 0)
    {
        const auto half = juce::MathConstants<float>::pi / numSlices, angle = hover * 2 * half;
        juce::Path wedge;
        wedge.addPieSegment (juce::Rectangle<float> (outer * 2, outer * 2).withCentre (c), angle - half, angle + half, deadZone / outer);
        g.setColour (PT::toolSelected.withAlpha (0.35f));
        g.fillPath (wedge);
    }

    g.setColour (PT::panelBg.brighter (0.2f));
    g.drawEllipse (juce::Rectangle<float> (deadZone * 2, deadZone * 2).withCentre (c), 2.0f);

    // The pointer's direction, from the centre.
    if (hover >= 0)
    {
        g.setColour (PT::toolSelected);
        g.drawLine (juce::Line<float> (c, sliceCentre (hover, deadZone)), 3.0f);
    }

    for (int i = 0; i < numSlices; ++i)
    {
        const auto* a = actions.find (slices[i]);
        const auto name = a != nullptr ? shortName (a->name) : juce::String ("-");
        const auto keys = a != nullptr ? actions.getKeysDescription (a->id) : juce::String();
        const bool on = a != nullptr && isActive != nullptr && isActive (a->id);

        const auto font = juce::Font (juce::FontOptions (13.0f, juce::Font::bold));
        const auto width = juce::jmax (64.0f, juce::GlyphArrangement::getStringWidth (font, name) + 18.0f);
        const auto box = juce::Rectangle<float> (width, keys.isEmpty() ? 26.0f : 36.0f).withCentre (sliceCentre (i, labelRadius));

        g.setColour (i == hover ? PT::toolSelected : on ? PT::recessedBg.interpolatedWith (PT::toolSelected, 0.4f) : PT::recessedBg);
        g.fillRoundedRectangle (box, 6.0f);
        g.setColour (i == hover ? juce::Colours::white : PT::gridLine.brighter (0.6f));
        g.drawRoundedRectangle (box, 6.0f, i == hover ? 2.0f : 1.0f);

        g.setColour (a == nullptr ? PT::textDimmed : PT::textPrimary);
        g.setFont (font);
        g.drawText (name, box.withHeight (26.0f).translated (0, keys.isEmpty() ? 0.0f : 1.0f), juce::Justification::centred);

        if (keys.isNotEmpty())
        {
            g.setColour (i == hover ? juce::Colours::white.withAlpha (0.8f) : PT::textSecondary);
            g.setFont (juce::FontOptions (10.0f));
            g.drawText (keys, box.withTrimmedTop (21.0f).withTrimmedBottom (3.0f), juce::Justification::centred);
        }
    }
}

//==============================================================================
juce::String test (ActionList& actions, juce::PropertiesFile& settings, std::function<bool (const juce::String&)> isActive, const juce::File& png)
{
    juce::String r;
    const auto saved = settings.getValue ("pieMenu_edit");
    const bool hadSaved = settings.containsKey ("pieMenu_edit");
    resetSlices (settings, "edit");

    Ring ring (actions, settings, "edit", { 200, 200 }, 0, isActive, {});
    ring.setBounds (0, 0, 400, 400);

    // Aimed at: straight up, right, down-left, a hair off the centre.
    r << "up " << ring.sliceAt ({ 200, 60 }) << ", right " << ring.sliceAt ({ 380, 205 }) << ", down-left " << ring.sliceAt ({ 120, 280 })
      << ", far up-right " << ring.sliceAt ({ 900, -500 }) << ", centre " << ring.sliceAt ({ 210, 195 }) << juce::newLine;

    // The Trim tool chosen from its slice (NE).
    ring.choose (1);
    r << "chose " << ring.slices[1] << ": trim active " << (isActive ("toolTrim") ? "yes" : "no") << ", grab active " << (isActive ("toolGrab") ? "yes" : "no") << juce::newLine;

    // A slice customised, kept, then the ring reset.
    setSlice (settings, "edit", 4, "routingMatrix");
    r << "slice S now " << getSlices (settings, "edit")[4] << " (" << shortName (actions.find ("routingMatrix")->name) << "); ";
    resetSlices (settings, "edit");
    r << "reset: " << getSlices (settings, "edit")[4] << juce::newLine;
    r << "short names: " << shortName ("Smart Tool (Trim + Select + Grab)") << ", " << shortName ("Show Mix Window") << ", "
      << shortName ("New Tracks...") << ", " << shortName ("Slip Mode") << juce::newLine;

    // The ring, aimed east (Select).
    {
        Ring shown (actions, settings, "edit", { 200, 200 }, 0, isActive, {});
        shown.setBounds (0, 0, 400, 400);
        shown.hover = 2;

        juce::Image image (juce::Image::RGB, 400, 400, true, juce::SoftwareImageType());
        {
            juce::Graphics g (image);
            g.fillAll (PT::panelBg);
            shown.paintEntireComponent (g, true);
        }
        png.deleteFile();
        juce::FileOutputStream out (png);
        juce::PNGImageFormat().writeImageToStream (image, out);
    }

    if (hadSaved)
        settings.setValue ("pieMenu_edit", saved);

    return r;
}
}
