#include "AutomationItems.h"

namespace AutomationItems
{
static const juce::Identifier listType ("AUTOMATION_ITEMS"), itemType ("ITEM"), pointType ("P"),
                              nameProp ("name"), lengthProp ("length"), tProp ("t"), vProp ("v"), cProp ("c");

juce::StringArray shapeNames()   { return { "Sine", "Triangle", "Ramp Up", "Ramp Down", "Square", "S-Curve (rise)" }; }

static float normalise (te::AutomatableParameter& p, float value)
{
    const auto r = p.getValueRange();
    return r.getLength() > 0.0f ? (value - r.getStart()) / r.getLength() : 0.0f;
}

static float denormalise (te::AutomatableParameter& p, float v)
{
    const auto r = p.getValueRange();
    return r.getStart() + juce::jlimit (0.0f, 1.0f, v) * r.getLength();
}

juce::Array<Item> getItems (te::Edit& edit)
{
    juce::Array<Item> items;

    for (auto v : edit.state.getChildWithName (listType))
    {
        Item item { v[nameProp].toString(), (double) v[lengthProp], {} };

        for (auto p : v)
            item.points.push_back ({ (double) p[tProp], (float) p[vProp], (float) p[cProp] });

        items.add (item);
    }

    return items;
}

void save (te::AutomatableParameter& param, te::TimeRange range, const juce::String& name)
{
    auto& edit = param.getEdit();
    auto& curve = param.getCurve();
    juce::ValueTree item (itemType, { { nameProp, name }, { lengthProp, range.getLength().inSeconds() } });

    // The shape: the value at each end, and the points in between.
    auto add = [&] (te::TimePosition t, float value, float c)
    {
        item.appendChild (juce::ValueTree (pointType, { { tProp, (t - range.getStart()).inSeconds() }, { vProp, normalise (param, value) }, { cProp, c } }), nullptr);
    };

    const auto def = param.getCurrentBaseValue();
    add (range.getStart(), curve.getValueAt (range.getStart(), def), 0.0f);

    for (int i = 0; i < curve.getNumPoints(); ++i)
        if (const auto t = curve.getPointTime (i); t > range.getStart() && t < range.getEnd())
            add (t, curve.getPointValue (i), curve.getPointCurve (i));

    add (range.getEnd() - te::TimeDuration::fromSeconds (0.0001), curve.getValueAt (range.getEnd() - te::TimeDuration::fromSeconds (0.0001), def), 0.0f);

    edit.getUndoManager().beginNewTransaction ("Save Automation Item");
    edit.state.getOrCreateChildWithName (listType, &edit.getUndoManager()).appendChild (item, &edit.getUndoManager());
}

Item makeShape (Shape shape, double length, float centre, float depth)
{
    Item item { shapeNames()[(int) shape], length, {} };
    const float lo = juce::jlimit (0.0f, 1.0f, centre - depth * 0.5f), hi = juce::jlimit (0.0f, 1.0f, centre + depth * 0.5f);
    auto at = [&] (double fraction, float v, float curve = 0.0f) { item.points.push_back ({ fraction * length, v, curve }); };

    switch (shape)
    {
        case Shape::sine:
            for (int i = 0; i <= 16; ++i)
                at (i / 16.0, lo + (hi - lo) * (0.5f + 0.5f * std::sin (juce::MathConstants<float>::twoPi * (float) i / 16.0f)));
            break;
        case Shape::triangle:  at (0.0, lo); at (0.5, hi); at (0.9999, lo); break;
        case Shape::rampUp:    at (0.0, lo); at (0.9999, hi); break;
        case Shape::rampDown:  at (0.0, hi); at (0.9999, lo); break;
        case Shape::square:    at (0.0, hi); at (0.4999, hi); at (0.5, lo); at (0.9999, lo); break;
        case Shape::sCurve:
            for (int i = 0; i <= 8; ++i)
            {
                const float x = (float) i / 8.0f;
                at (x * 0.9999, lo + (hi - lo) * (x * x * (3.0f - 2.0f * x)));
            }
            break;
    }

    return item;
}

void stamp (te::AutomatableParameter& param, const Item& item, te::TimeRange range)
{
    if (item.length <= 0.001 || item.points.empty() || range.getLength().inSeconds() <= 0.0)
        return;

    auto& edit = param.getEdit();
    auto* um = &edit.getUndoManager();
    auto& curve = param.getCurve();
    um->beginNewTransaction ("Stamp Automation Item");

    // The value either side, kept, so the lane doesn't jump outside the range.
    const auto def = param.getCurrentBaseValue();
    const auto before = curve.getValueAt (range.getStart() - te::TimeDuration::fromSeconds (0.0001), def);
    const auto after = curve.getValueAt (range.getEnd(), def);
    curve.removePointsInRegion (range, um);

    if (curve.getNumPoints() > 0 || range.getStart().inSeconds() > 0.0)
        curve.addPoint (range.getStart() - te::TimeDuration::fromSeconds (0.0005), before, 0.0f, um);

    for (double start = 0.0; start < range.getLength().inSeconds() - 1.0e-6; start += item.length)
        for (auto& p : item.points)
            if (const double t = start + p.time; t < range.getLength().inSeconds())
                curve.addPoint (range.getStart() + te::TimeDuration::fromSeconds (t), denormalise (param, p.value), p.curve, um);

    curve.addPoint (range.getEnd(), after, 0.0f, um);
}

void addMenu (juce::PopupMenu& menu, te::AutomatableParameter& param, te::TimeRange range)
{
    juce::PopupMenu sub;
    const bool hasRange = range.getLength().inSeconds() > 0.01;
    te::AutomatableParameter::Ptr pp (&param);

    sub.addItem ("Save the Selection as an Item...", hasRange, false, [pp, range]
    {
        auto* w = new juce::AlertWindow ("Save Automation Item", "A name for this shape:", juce::MessageBoxIconType::NoIcon);
        w->addTextEditor ("n", pp->getParameterName() + " " + juce::String (getItems (pp->getEdit()).size() + 1));
        w->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        w->enterModalState (true, juce::ModalCallbackFunction::create ([w, pp, range] (int r)
        {
            if (r == 1)
                save (*pp, range, w->getTextEditorContents ("n").trim());
        }), true);
    });

    const auto items = getItems (param.getEdit());

    if (! items.isEmpty())
    {
        sub.addSeparator();

        for (auto& item : items)
            sub.addItem ("Stamp \"" + item.name + "\" over the Selection", hasRange, false, [pp, item, range] { stamp (*pp, item, range); });
    }

    // Ready-made shapes: a cycle length, around the lane's value at the selection's start.
    sub.addSeparator();
    auto& ts = param.getEdit().tempoSequence;
    const double beat = ts.getTempoAt (range.getStart()).getApproxBeatLength().inSeconds();
    const double barLength = beat * ts.getTimeSigAt (range.getStart()).numerator;
    const float centre = normalise (param, param.getCurve().getNumPoints() > 0 ? param.getCurve().getValueAt (range.getStart(), param.getCurrentBaseValue())
                                                                               : param.getCurrentBaseValue());

    for (int s = 0; s < shapeNames().size(); ++s)
    {
        juce::PopupMenu lengths;

        for (auto [name, seconds] : { std::pair { "Every 1/4 note", beat }, std::pair { "Every 1/2 note", beat * 2.0 }, std::pair { "Every bar", barLength },
                                      std::pair { "Every 2 bars", barLength * 2.0 }, std::pair { "Every 4 bars", barLength * 4.0 },
                                      std::pair { "Once over the selection", range.getLength().inSeconds() } })
        {
            juce::PopupMenu depths;

            for (int depth : { 25, 50, 100 })
                depths.addItem (juce::String (depth) + "% of the range", hasRange, false, [pp, s, seconds, centre, depth, range]
                {
                    stamp (*pp, makeShape ((Shape) s, seconds, depth == 100 ? 0.5f : centre, depth / 100.0f), range);
                });

            lengths.addSubMenu (name, depths, hasRange);
        }

        sub.addSubMenu (shapeNames()[s], lengths, hasRange);
    }

    if (! hasRange)
        sub.addItem ("(Select a range on this track first)", false, false, nullptr);

    menu.addSubMenu ("Automation Items", sub);
}

//==============================================================================
juce::String test (te::AutomatableParameter& param)
{
    juce::String r;
    auto& curve = param.getCurve();
    auto* um = &param.getEdit().getUndoManager();
    curve.clear (um);
    const auto range = param.getValueRange();
    r << param.getParameterName() << " (" << juce::String (range.getStart(), 1) << " to " << juce::String (range.getEnd(), 1) << ")" << juce::newLine;

    // A ramp from 25% to 75% over 0-1 s, saved, then stamped over 4-8 s (four times).
    curve.addPoint (te::TimePosition(), denormalise (param, 0.25f), 0.0f, um);
    curve.addPoint (te::TimePosition::fromSeconds (1.0), denormalise (param, 0.75f), 0.0f, um);
    save (param, { te::TimePosition(), te::TimePosition::fromSeconds (1.0) }, "Ramp");
    auto items = getItems (param.getEdit());
    r << "saved \"" << items.getLast().name << "\": " << (int) items.getLast().points.size() << " points over " << juce::String (items.getLast().length, 2) << " s" << juce::newLine;

    stamp (param, items.getLast(), { te::TimePosition::fromSeconds (4.0), te::TimePosition::fromSeconds (8.0) });
    auto at = [&] (double s) { return juce::String (normalise (param, curve.getValueAt (te::TimePosition::fromSeconds (s), 0.0f)) * 100.0f, 0) + "%"; };
    r << "stamped over 4-8 s: at 4.0 " << at (4.0) << ", 4.5 " << at (4.5) << ", 5.0 " << at (5.0) << ", 6.5 " << at (6.5) << ", 7.9 " << at (7.9)
      << "; after 8 s " << at (9.0) << juce::newLine;

    // A sine at 50% depth every second over 10-12 s.
    stamp (param, makeShape (Shape::sine, 1.0, 0.5f, 0.5f), { te::TimePosition::fromSeconds (10.0), te::TimePosition::fromSeconds (12.0) });
    r << "sine 1 s, 50% depth over 10-12 s: at 10.25 " << at (10.25) << ", 10.75 " << at (10.75) << ", 11.25 " << at (11.25) << juce::newLine;
    return r;
}
}
