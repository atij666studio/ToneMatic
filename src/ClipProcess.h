#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// The everyday clip operations every DAW has (each one undo step, the file
// never changed): Reverse; Normalize (the clip's gain set so its loudest peak
// reaches a level) and Clip Gain by an amount; Transpose by semitones and
// cents, timing kept; Stretch to a length (the time selection, or a
// percentage), pitch kept.
namespace ClipProcess
{
    void setReversed (te::AudioClipBase&, bool);
    float peakDb (te::AudioClipBase&);                       // the clip's part of its file, before clip gain
    void normalize (te::AudioClipBase&, float targetDb = -0.1f);
    void setGainDb (te::AudioClipBase&, float db);
    void transpose (te::AudioClipBase&, float semitones, bool ownUndoStep = true);     // (semitones + cents / 100)
    void stretchTo (te::AudioClipBase&, te::TimeDuration newLength);

    // Options > Snap Edits to Zero Crossings (Reaper, Cubase): splits land where
    // the wave crosses zero, within 10 ms, so they never click.
    inline bool snapToZeroCrossings = false;
    te::TimePosition nearestZeroCrossing (te::Clip&, te::TimePosition, double windowSeconds = 0.01);

    // Reversed, transposed and stretched clips play from a copy Tracktion makes
    // in the background (a "proxy"). Calls `then` once every clip's copy is
    // ready (straight away if none is needed), so a render never catches one
    // half made. Needs the message loop running.
    void whenProxiesReady (te::Edit&, std::function<void()> then, int timeoutMs = 120000);
    bool proxiesReady (te::Edit&);

    // For processes that write a new file (Reduce Noise, Repair): the clip's
    // part of its file and the file's rate; then the result written beside
    // the session's audio as "<file> (<suffix>).wav" and the clip pointed at
    // it (one undo step; the original file is never changed). Error text, or empty.
    bool readAudio (te::AudioClipBase&, juce::AudioBuffer<float>&, double& rate);
    juce::String replaceAudio (te::AudioClipBase&, const juce::AudioBuffer<float>&, double rate,
                               const juce::String& suffix, const juce::String& undoName);

    // The dialogs on the clip menu.
    void askGain (te::AudioClipBase&);
    void askTranspose (te::AudioClipBase&);
    void askStretch (te::AudioClipBase&);

    // Clip menu items for one audio clip (selection: the Edit window's time selection).
    void addMenuItems (juce::PopupMenu&, te::AudioClipBase&, te::TimeRange selection);
}
