#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// File > Export Video: the session's mix as an MP4 (H.264 video, AAC audio,
// with Windows' own Media Foundation encoders) -- either on the imported
// video (File > Import Video), lined up where it sits in the session, or on a
// still picture (cover art) for the whole song, the usual way music goes on
// YouTube and the like. Encoded on a background thread with a progress bar.
namespace VideoExport
{
    // The session to `output`: on its video if it has one and `picture` is
    // none, otherwise on the picture. `progress` (0..1) returning false
    // cancels. An error, or empty. The mix is rendered first, here; the rest
    // can be any thread (encode).
    juce::String exportSession (te::Edit&, const juce::File& output, const juce::File& picture, std::function<bool (float)> progress = {});

    // `mixWav` with frames from `video` (from `videoStart` seconds into it) or,
    // if that's none, `picture` (fitted into 1920 x 1080 on black). Any thread.
    juce::String encode (const juce::File& mixWav, const juce::File& video, double videoStart, const juce::File& picture,
                         const juce::File& output, std::function<bool (float)> progress = {});

    void showDialog (te::Edit&);

    // --batch video-export: a picture video and then one on that video, decoded back and checked.
    juce::String test (te::Edit&, const juce::File& folder);
}
