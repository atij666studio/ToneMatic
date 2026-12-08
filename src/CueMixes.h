#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Cue (headphone) mixes -- PT's cue sends, Logic's headphone mixes: each
// player gets their own mix (more of themselves, less of everyone else) on an
// output of the interface. A cue mix is an aux track marked as a cue, its
// output set to a hardware output, fed by a pre-fader send from every track
// (so moving the main faders doesn't change what they hear). Window > Cue
// Mixes: pick a cue, its output and level, and each track's send fader and
// mute; Copy Main Mix starts it from the main faders.
namespace CueMixes
{
    bool isCue (const te::Track&);
    juce::Array<te::AudioTrack*> getCues (te::Edit&);
    juce::Array<te::AudioTrack*> getSources (te::Edit&);   // every track that can feed a cue

    // A new cue mix (one undo step): every track sends to it, at its main fader's level.
    te::AudioTrack* addCue (te::Edit&, const juce::String& name);
    void removeCue (te::AudioTrack& cue);

    te::AuxSendPlugin* getSend (te::Track& source, te::AudioTrack& cue);
    te::AuxSendPlugin* getOrCreateSend (te::Track& source, te::AudioTrack& cue);
    void copyMainMix (te::AudioTrack& cue);

    juce::StringArray getOutputNames (te::Engine&);
    juce::String getOutputName (te::AudioTrack& cue);
    void setOutput (te::AudioTrack& cue, const juce::String& deviceName);

    class Window : public juce::DocumentWindow
    {
    public:
        explicit Window (te::Edit&);
        void closeButtonPressed() override   { setVisible (false); }
    };

    // --batch cue-mix: a cue made, its sends pre-fader; with every main fader
    // down the cue still plays, a send muted takes that track out of it.
    juce::String test (te::Edit&, std::function<float()> renderRmsDb);
}
