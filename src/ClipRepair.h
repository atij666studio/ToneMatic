#pragma once

#include <JuceHeader.h>
#include "dsp/AudioRepair.h"

namespace te = tracktion;

// Clip menu > Repair Clicks and Clipping... (RX's De-click and De-clip on a
// clip): the clip's audio repaired by dsp/AudioRepair.h into a new file the
// clip then plays (one undo step; the original file is never changed). The
// same processing live, as an insert: the "ToneMatic Repair" plugin.
namespace ClipRepair
{
    // Error text, or empty; what was fixed in `clicks` and `clips`.
    juce::String apply (te::AudioClipBase&, const tonematic::dsp::AudioRepair::Settings&, int* clicks = nullptr, int* clips = nullptr);

    void showDialog (te::AudioClipBase&);

    // --batch audio-repair: clicks in music found and rebuilt, clean music and
    // a drum hit left alone, a clipped wave's peaks restored.
    juce::String test (bool& ok);
}
