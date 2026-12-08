#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// SMPTE timecode (hours:minutes:seconds:frames) for the counter -- what
// film, TV and video work counts in. Each session keeps its frame rate and
// the timecode its start is at (01:00:00:00 is the usual convention, so
// pre-roll before the programme isn't negative). 29.97 and 59.94 drop-frame
// skip frame numbers 00 and 01 each minute except every tenth, as the
// standard has it, so the count stays with the clock.
namespace Timecode
{
    struct Rate { const char* name; double fps; bool dropFrame; };

    inline const Rate rates[] = { { "23.976", 24000.0 / 1001.0, false }, { "24", 24.0, false }, { "25", 25.0, false },
                                  { "29.97 DF", 30000.0 / 1001.0, true }, { "29.97", 30000.0 / 1001.0, false }, { "30", 30.0, false },
                                  { "50", 50.0, false }, { "59.94 DF", 60000.0 / 1001.0, true }, { "60", 60.0, false } };

    inline const juce::Identifier rateProperty { "tonematicTimecodeRate" }, startProperty { "tonematicTimecodeStart" };

    inline int getRateIndex (const te::Edit& edit)
    {
        return juce::jlimit (0, (int) std::size (rates) - 1, (int) edit.state.getProperty (rateProperty, 2));   // 25 by default
    }

    inline const Rate& getRate (const te::Edit& edit)   { return rates[getRateIndex (edit)]; }
    inline bool parse (const juce::String& text, const Rate& rate, double& seconds);

    // The session start's timecode, kept as its label ("01:00:00:00") so it means the same at any rate.
    inline juce::String getStartLabel (const te::Edit& edit)   { return edit.state.getProperty (startProperty, "01:00:00:00").toString(); }

    inline double getStartSeconds (const te::Edit& edit)
    {
        double seconds = 0.0;
        return parse (getStartLabel (edit), getRate (edit), seconds) ? seconds : 0.0;
    }

    // The timecode at a session time.
    inline juce::String format (const te::Edit& edit, te::TimePosition pos)
    {
        const auto& rate = getRate (edit);
        const int nominal = juce::roundToInt (rate.fps);   // 24, 25, 30, 60
        const double seconds = pos.inSeconds() + getStartSeconds (edit);
        const bool negative = seconds < 0.0;
        auto frames = (juce::int64) std::floor (std::abs (seconds) * rate.fps + 1.0e-6);

        if (rate.dropFrame)
        {
            // Frame numbers skipped: 2 (4 at 59.94) a minute, except every tenth minute.
            const int drop = nominal / 15;
            const juce::int64 perTenMinutes = (juce::int64) nominal * 600 - drop * 9;
            const juce::int64 perMinute = (juce::int64) nominal * 60 - drop;
            const auto tens = frames / perTenMinutes, rest = frames % perTenMinutes;
            frames += drop * 9 * tens + (rest > drop ? drop * ((rest - drop) / perMinute) : 0);
        }

        const int ff = (int) (frames % nominal);
        const auto totalSeconds = frames / nominal;
        const int ss = (int) (totalSeconds % 60), mm = (int) ((totalSeconds / 60) % 60), hh = (int) (totalSeconds / 3600);
        auto two = [] (int v) { return juce::String (v).paddedLeft ('0', 2); };
        return (negative ? "-" : "") + two (hh) + ":" + two (mm) + ":" + two (ss) + (rate.dropFrame ? ";" : ":") + two (ff);
    }

    // hh:mm:ss:ff (any separators) -> seconds at this rate; false if it doesn't parse.
    inline bool parse (const juce::String& text, const Rate& rate, double& seconds)
    {
        auto parts = juce::StringArray::fromTokens (text, ":;.", {});
        parts.removeEmptyStrings();

        if (parts.size() != 4)
            return false;

        // The frame count the label stands for (labels count nominal frames; drop-frame skips some), then real time.
        const int nominal = juce::roundToInt (rate.fps);
        const juce::int64 minutes = parts[0].getIntValue() * 60 + parts[1].getIntValue();
        auto frames = (minutes * 60 + parts[2].getIntValue()) * nominal + parts[3].getIntValue();

        if (rate.dropFrame)
            frames -= (nominal / 15) * (minutes - minutes / 10);

        seconds = (double) frames / rate.fps;
        return true;
    }

    // The counter's settings: rate and the session start's timecode.
    inline void showSettings (te::Edit& edit, std::function<void()> changed)
    {
        auto* w = new juce::AlertWindow ("Timecode", "The session's frame rate, and the timecode its start (0:00) is at.",
                                         juce::MessageBoxIconType::NoIcon);
        juce::StringArray names;

        for (auto& r : rates)
            names.add (r.name);

        w->addComboBox ("rate", names, "Frame rate");
        w->getComboBoxComponent ("rate")->setSelectedItemIndex (getRateIndex (edit));
        w->addTextEditor ("start", getStartLabel (edit), "Session start");
        w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        auto* e = &edit;

        w->enterModalState (true, juce::ModalCallbackFunction::create ([w, e, changed] (int r)
        {
            if (r == 0)
                return;

            const int index = w->getComboBoxComponent ("rate")->getSelectedItemIndex();
            double start = 0.0;
            const auto label = w->getTextEditorContents ("start").trim();
            e->getUndoManager().beginNewTransaction ("Timecode Settings");
            e->state.setProperty (rateProperty, index, &e->getUndoManager());

            if (parse (label, rates[juce::jlimit (0, (int) std::size (rates) - 1, index)], start))
                e->state.setProperty (startProperty, label, &e->getUndoManager());

            if (changed)
                changed();
        }), true);
    }
}
