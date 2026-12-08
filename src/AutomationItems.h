#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Automation items (Reaper's automation items, Bitwig 6's automation clips):
// automation shapes you keep and reuse. Save a stretch of a lane as a named
// item; stamp an item -- or a ready-made shape (sine, triangle, ramps, square,
// S-curve) at a chosen cycle length and depth -- over the time selection,
// repeated to fill it. Items are kept in the session. The lane's menu (the
// track's view button) has them while a lane shows automation.
namespace AutomationItems
{
    struct Point { double time; float value, curve; };   // time from the item's start, value normalised 0..1
    struct Item { juce::String name; double length; std::vector<Point> points; };

    enum class Shape { sine, triangle, rampUp, rampDown, square, sCurve };
    juce::StringArray shapeNames();

    juce::Array<Item> getItems (te::Edit&);
    void save (te::AutomatableParameter&, te::TimeRange, const juce::String& name);
    Item makeShape (Shape, double length, float centre, float depth);

    // The item over the range (repeated to fill it): the lane's points there are replaced. One undo step.
    void stamp (te::AutomatableParameter&, const Item&, te::TimeRange);

    // The lane menu's "Automation Items" submenu (`range`: the time selection).
    void addMenu (juce::PopupMenu&, te::AutomatableParameter&, te::TimeRange range);

    // --batch automation-items
    juce::String test (te::AutomatableParameter&);
}
