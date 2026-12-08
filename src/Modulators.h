#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Modulators (Cubase 14/15's, Bitwig's, Live's LFO / Envelope Follower
// devices, Reaper's parameter modulation): an LFO, a step sequence, an
// envelope follower or a random source on a track, moving any parameters --
// a filter's cutoff, a pad's volume, a plugin's mix -- without drawing
// automation. Tracktion's own modifiers do the work; Window > Modulators lists
// the selected track's, with each one's settings and the parameters it moves
// (and how far, -100 to +100 %). One undo step per change.
namespace Modulators
{
    enum class Kind { lfo, step, envelope, random };

    te::Modifier* add (te::Track&, Kind);
    void remove (te::Track&, te::Modifier&);
    juce::String nameOf (te::Track&, te::Modifier&);   // "LFO 1"

    // Every parameter the modulator moves, anywhere in the session.
    juce::Array<te::AutomatableParameter*> targetsOf (te::Edit&, te::Modifier&);
    void assign (te::Modifier&, te::AutomatableParameter&, float amount);   // amount -1..1
    void unassign (te::Modifier&, te::AutomatableParameter&);
    float amountOf (te::Modifier&, te::AutomatableParameter&);
    void setAmount (te::Modifier&, te::AutomatableParameter&, float);

    class Window : public juce::DocumentWindow
    {
    public:
        Window (te::Edit&, std::function<te::Track*()> selectedTrack);
        void closeButtonPressed() override   { setVisible (false); }
    };
}
