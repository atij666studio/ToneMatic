#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// The session's video (PT / Logic / Reaper's video track, for scoring and
// editing to picture): File > Import Video picks a file, saved with the
// session; a floating window plays it in step with the playhead -- along
// with playback (re-synced if it drifts), at the Varispeed speed, and the
// matching frame when the playhead moves while stopped. The video's own
// sound is muted (the session's audio is what plays).
namespace VideoWindow
{
    inline const juce::Identifier fileProp { "tonematicVideo" }, offsetProp { "tonematicVideoOffset" };

    inline juce::File getVideoFile (te::Edit& e)   { return juce::File (e.state.getProperty (fileProp).toString()); }
    inline double getOffset (te::Edit& e)           { return (double) e.state.getProperty (offsetProp, 0.0); }

    void show (te::Edit&);
    void close();
    bool isShowing();
    void chooseAndImport (te::Edit&);
    void remove (te::Edit&);

    // The video's soundtrack as a WAV in the session's Audio folder (blocking;
    // can run on any thread). Returns the file, or an empty File and an error.
    juce::File extractSoundtrack (te::Edit&, juce::String& error);

    // Extracts it in the background, then puts it on a new track lined up with
    // the video. Calls back (message thread) with an error, or {}.
    void importSoundtrack (te::Edit&, std::function<void (juce::String)> done);

    // For tests: whether a video is open, its length and where it is now.
    juce::String describeState();
    bool saveShownFrame (const juce::File& png);
}
