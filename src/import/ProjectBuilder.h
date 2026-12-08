#pragma once

#include "ImportedProject.h"

namespace te = tracktion;

namespace Import
{
    // Adds the project's tempo, meter, markers, tracks and clips to an
    // (empty) Edit. Returns a short summary for the import report; anything
    // that couldn't be placed is appended to project.notes.
    juce::String buildIntoEdit (Project&, te::Edit&);

    // Every format ToneMatic can open, for the file chooser ("*.rpp;...").
    juce::String getSupportedWildcard();

    // Parses `file` with the importer for its extension.
    juce::String parseProjectFile (const juce::File&, Project&);

    // --batch import-formats: hand-made projects (DAWproject with tempo
    // changes, a ramp, sends, a bus output and fader automation) imported and
    // checked clip by clip, and the session exported to DAWproject and back.
    // Lines with "FAIL" mark what's wrong.
    juce::String test (te::Edit& session, const juce::File& folder);
}
