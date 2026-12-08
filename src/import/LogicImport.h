#pragma once

#include "ImportedProject.h"

namespace Import
{
    // Final Cut Pro XML (.fcpxml, or Info.fcpxml inside an .fcpxmld bundle) --
    // what Logic Pro writes with File > Export > Project to Final Cut Pro XML,
    // and the documented way to take a Logic arrangement elsewhere: each
    // audio region with its position, trim and gain, grouped into tracks by
    // role (or lane), plus markers. FCPXML has no tempo; the notes say so.
    juce::String importFcpXml (const juce::File&, Project&);

    // A Logic project package (.logicx -- a folder; pick its ProjectData or
    // MetaData.plist). Logic's arrangement data is an undocumented binary
    // format, so this reads what Logic itself publishes in MetaData.plist:
    // tempo, time signature and the project's audio files. If an FCPXML
    // export of the project sits next to the package (same name), its
    // clips are used with the package's tempo -- the complete picture.
    // Otherwise each audio file comes in on its own track at the start,
    // and the notes explain how to get exact placement.
    juce::String importLogicPackage (const juce::File&, Project&);

    // The .logicx package a file sits in, if any.
    juce::File findLogicPackage (const juce::File&);
}
