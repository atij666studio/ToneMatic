#pragma once

#include <JuceHeader.h>

// If ToneMatic crashes, what it was doing goes to crash.log in its settings
// folder (and stderr): the exception, and each stack frame as module +
// offset -- resolved to function names with the linker's map
// (build-win/Tonematic_artefacts/Release/Tonematic.map, tools/crashmap.py)
// even though a release build has no symbols. Something for users of a free
// app to send in.
namespace CrashLog
{
    void install();
    juce::File getFile();
}
