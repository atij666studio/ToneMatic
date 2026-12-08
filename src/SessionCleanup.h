#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// File > Clean Up Session (PT's Compact / Remove Unused, Reaper's "Clean
// current project directory"): the files in the session's Audio Files folder
// that nothing uses any more -- old takes, deleted clips, abandoned imports --
// listed with their sizes and moved to the Recycle Bin (so nothing is lost
// for good). A file counts as used if its name appears anywhere in the
// session (clips, playlists, take folders, warp originals, samplers...) or in
// any other session file in the same folder, which may share Audio Files.
// Bounced Files and backups are never touched.
namespace SessionCleanup
{
    struct Unused
    {
        juce::Array<juce::File> files;
        juce::int64 bytes = 0;
        int filesInFolder = 0;
    };

    Unused findUnused (te::Edit&, const juce::File& sessionFile);

    // To the Recycle Bin (or deleted for good when `toTrash` is false); how many went.
    int remove (const juce::Array<juce::File>&, bool toTrash = true);

    void showDialog (te::Edit&, const juce::File& sessionFile, std::function<void (const juce::String&)> showStatus);

    // --batch clean-up: an unused take found, used ones (and a name with "&") kept, another session's file kept.
    juce::String test (te::Edit&, const juce::File& sessionFile);
}
