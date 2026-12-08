#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// The guitar amp player built into ToneMatic, if this build has one: ATIJ 666
// STUDIO's AtiNAMatiC Player and its TONE3000 browser (AtiNAMatiCAmpPlayer.cpp),
// which are closed source and so only in ATIJ 666 STUDIO's own copy. Without
// it (AmpPlayer.cpp; the open-source build) there's no amp: no amp tracks, the
// guitar and bass patches have none, and TONE3000 isn't offered -- any amp
// plugin can be inserted instead. CMake picks the file.
namespace AmpPlayer
{
    bool isAvailable();
    void registerType (te::Engine&);

    const char* getTypeName();                     // its plugin xmlType ("" without one)
    te::Plugin::Ptr create (te::Edit&);            // nullptr without one
    bool isAmp (const te::Plugin&);

    // TONE3000's amps, pedals and cab IRs, into `target` (nullptr: chosen in the window).
    void openBrowser (te::Edit&, te::Plugin* target, std::function<te::Plugin*()> addAmpTrack);
    void setDefaultAmpTrackMaker (std::function<te::Plugin*()>);
    void closeBrowser();
}
