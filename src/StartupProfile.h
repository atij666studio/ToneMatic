#pragma once

#include <JuceHeader.h>
#include <map>

// Where startup time goes: with TONEMATIC_PROFILE set in the environment,
// each mark() appends "<ms since the first mark> <what>" to
// %TEMP%/tonematic_startup.log. Costs nothing otherwise.
namespace StartupProfile
{
    inline bool enabled()
    {
        static const bool on = juce::SystemStats::getEnvironmentVariable ("TONEMATIC_PROFILE", {}).isNotEmpty();
        return on;
    }

    // Told about every mark, profiling or not (the splash screen shows them).
    inline std::function<void (const char*)>& listener()
    {
        static std::function<void (const char*)> f;
        return f;
    }

    inline void mark (const char* what)
    {
        if (auto& f = listener())
            f (what);

        if (! enabled())
            return;

        static const double start = juce::Time::getMillisecondCounterHiRes();
        const auto ms = juce::Time::getMillisecondCounterHiRes() - start;
        juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tonematic_startup.log")
            .appendText (juce::String (ms, 1) + " ms  " + what + "\n");
    }
}

// Where UI time goes: TONEMATIC_PROFILE_SCOPE ("name") at the top of a
// function adds its run time to a counter; with TONEMATIC_PROFILE set, the
// totals since the last report go to %TEMP%/tonematic_startup.log every
// 10 seconds (StartupProfile::reportIfDue, called from a UI timer).
namespace StartupProfile
{
    struct Counter { double ms = 0.0; int calls = 0; };

    inline std::map<juce::String, Counter>& counters()
    {
        static std::map<juce::String, Counter> c;
        return c;
    }

    struct Scope
    {
        explicit Scope (const char* n) : name (n), start (enabled() ? juce::Time::getMillisecondCounterHiRes() : 0.0) {}

        ~Scope()
        {
            if (enabled())
            {
                auto& c = counters()[name];
                c.ms += juce::Time::getMillisecondCounterHiRes() - start;
                ++c.calls;
            }
        }

        const char* name;
        double start;
    };

    inline void reportIfDue()
    {
        if (! enabled())
            return;

        static double last = juce::Time::getMillisecondCounterHiRes();
        const auto now = juce::Time::getMillisecondCounterHiRes();

        if (now - last < 10000.0)
            return;

        juce::String text;
        text << "--- UI time over the last " << juce::String ((now - last) / 1000.0, 1) << " s\n";

        for (auto& [name, c] : counters())
            text << "  " << name << ": " << juce::String (c.ms, 1) << " ms in " << c.calls << " calls ("
                 << juce::String (c.ms / (now - last) * 100.0, 2) << "% of a core)\n";

        juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tonematic_startup.log").appendText (text);
        counters().clear();
        last = now;
    }
}

#define TONEMATIC_PROFILE_SCOPE(name) StartupProfile::Scope tonematicProfileScope_ (name)
