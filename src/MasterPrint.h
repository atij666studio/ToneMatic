#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Record the master (Reaper's "record output", Studio One's and Bitwig's
// resampling of the main bus): Transport > Print Master Output arms it; the
// next time the transport plays (or now, if it is), everything heard --
// after the master inserts and fader, live plugins and all -- is recorded,
// and when it stops the take lands on a "Master Print" track where it was
// played. That track is muted (unmute it to hear the print and mute the
// rest) so it never doubles the mix. Arm again for another take.
namespace MasterPrint
{
    class Recorder : private juce::Timer
    {
    public:
        explicit Recorder (std::function<te::Edit*()> getEdit, std::function<juce::File()> getAudioFolder);
        ~Recorder() override;

        void setArmed (bool);
        bool isArmed() const       { return armed; }
        bool isRecording() const   { return writing; }

        // Starts / finishes a take now (what the timer does when the transport starts and stops).
        juce::String begin (te::Edit&, double rate);
        te::Clip* finish (te::Edit&);

    private:
        std::function<te::Edit*()> getEdit;
        std::function<juce::File()> getAudioFolder;
        bool armed = false, writing = false;
        juce::File file;
        te::TimePosition start;
        juce::TimeSliceThread writerThread { "Master Print" };

        void timerCallback() override;
    };

    // --batch master-print: a take written while the mix renders, landing on the Master Print track.
    juce::String test (te::Edit&, const juce::File& folder, std::function<float (const juce::File&)> renderRmsDb);   // (renders the mix into the file)
}
