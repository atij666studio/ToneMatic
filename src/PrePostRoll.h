#pragma once

#include <JuceHeader.h>
#include "EditState.h"
#include "EngineHelpers.h"

namespace te = tracktion;

// PT's pre-roll / post-roll (Logic and Reaper have the same): with a time
// selection and Pre/Post on, Play starts `pre` seconds before the
// selection, stops `post` seconds after it, and puts the playhead back at
// the selection's start ready for another pass. Saved with the session.
namespace PrePostRoll
{
    inline const juce::Identifier onProp { "tonematicPrePostRoll" }, preProp { "tonematicPreRoll" }, postProp { "tonematicPostRoll" };

    inline bool isOn (te::Edit& e)           { return (bool) e.state.getProperty (onProp, false); }
    inline double getPre (te::Edit& e)       { return (double) e.state.getProperty (preProp, 1.0); }
    inline double getPost (te::Edit& e)      { return (double) e.state.getProperty (postProp, 1.0); }
    inline void setOn (te::Edit& e, bool on) { e.state.setProperty (onProp, on, nullptr); }
    inline void setPre (te::Edit& e, double s)  { e.state.setProperty (preProp, juce::jmax (0.0, s), nullptr); }
    inline void setPost (te::Edit& e, double s) { e.state.setProperty (postProp, juce::jmax (0.0, s), nullptr); }

    // Play / Stop, with pre/post-roll when it applies.
    inline void togglePlayback (te::Edit& edit, AtijEdit::State& state)
    {
        auto& transport = edit.getTransport();

        if (transport.isPlaying() || ! isOn (edit) || state.timeSelection.isEmpty())
        {
            state.playStopAt = -1.0;
            AtijEngine::togglePlayback (edit);
            return;
        }

        auto start = juce::jmax (0.0, state.timeSelection.getStart().inSeconds() - getPre (edit));
        state.playStopAt = state.timeSelection.getEnd().inSeconds() + getPost (edit);
        transport.setPosition (te::TimePosition::fromSeconds (start));
        transport.play (false);
    }

    // Called often while playing (TransportBar's timer): ends a pre/post-roll pass.
    inline void checkForEnd (te::Edit& edit, AtijEdit::State& state)
    {
        auto& transport = edit.getTransport();

        if (state.playStopAt < 0.0)
            return;

        if (! transport.isPlaying())
        {
            state.playStopAt = -1.0;
            return;
        }

        if (transport.getPosition().inSeconds() >= state.playStopAt)
        {
            state.playStopAt = -1.0;
            transport.stop (false, false);
            transport.setPosition (state.timeSelection.isEmpty() ? transport.getPosition() : state.timeSelection.getStart());
        }
    }
}
