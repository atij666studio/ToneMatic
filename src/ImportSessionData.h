#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Pro Tools' Import Session Data (File > Import Session Data...): tracks
// from another session -- or another DAW's project, converted off-screen
// first -- brought into this one with their clips, inserts, sends, fades,
// automation and take folders. Each copy gets new IDs; its audio files are
// found where the other session keeps them, and can be copied into this
// session's Audio Files folder.
namespace ImportSessionData
{
    // The session file read as data -- nothing in it is loaded (its plugins
    // open only once their tracks are in this session).
    struct Source
    {
        juce::File file;
        juce::ValueTree edit;
        juce::Array<juce::ValueTree> tracks;   // its audio tracks, in order (inside folders too)
    };

    Source read (const juce::File& sessionFile);

    // Copies the chosen tracks (indexes into source.tracks) to the end of
    // `target`, as one undoable step. `copyAudioTo`: a folder to copy their
    // audio into (none: they play it from where it is). A short report.
    juce::String importTracks (te::Edit& target, const Source&, const juce::Array<int>& trackIndexes,
                               const juce::File& copyAudioTo);

    // The chooser: the source's tracks as checkboxes (all ticked), Copy Audio
    // Files, Import. `done` gets the report (message thread).
    void showDialog (te::Edit& target, Source, const juce::String& sourceName,
                     const juce::File& audioFolder, std::function<void (const juce::String&)> done);
}
