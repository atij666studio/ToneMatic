#pragma once

#include <JuceHeader.h>

// Decodes video files with Windows Media Foundation (MP4/H.264, MOV, M4V, WMV,
// AVI -- whatever Windows itself can play), which JUCE's DirectShow-based
// VideoComponent can't open on current Windows. Frames come out as images at a
// requested time; the soundtrack can be written out as a WAV.
// One decoder per thread: open, read and close it on the same thread.
class VideoDecoder
{
public:
    VideoDecoder();
    ~VideoDecoder();

    bool open (const juce::File&, juce::String& error);
    void close();
    bool isOpen() const noexcept            { return reader != nullptr; }

    double getDuration() const noexcept      { return duration; }
    int getWidth() const noexcept            { return width; }
    int getHeight() const noexcept           { return height; }
    double getFrameRate() const noexcept     { return frameRate; }

    // The frame showing at `seconds` (decoding forward from the last one when
    // it can, seeking when it must). Returns false at the end or on an error.
    bool readFrameAt (double seconds, juce::Image& frame);

    // The file's audio as a 24-bit WAV (stereo or mono as in the file).
    static bool extractAudio (const juce::File& video, const juce::File& wav, juce::String& error,
                              std::function<bool (float)> progress = {});

private:
    struct Impl;
    void* reader = nullptr;          // IMFSourceReader*
    double duration = 0.0, frameRate = 30.0;
    int width = 0, height = 0, stride = 0;
    double lastFrameTime = -1.0;     // the frame last decoded
    juce::Image lastFrame;
    bool comInitialised = false;
};
