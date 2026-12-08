#pragma once

#include <JuceHeader.h>
#include "LinkSession.h"

namespace te = tracktion;

// Ableton Link (Live, Bitwig, Reason, Traktor, Serato, phone apps...):
// every app on the network in time, without cables or a master. Transport >
// Ableton Link: on, ToneMatic joins the session -- its tempo becomes the
// shared tempo (change either and both follow), its bars line up with the
// others' (the playhead is kept on the shared beat, a bar being 4 beats), and
// with Start / Stop Sync pressing play in any of them starts them all. The
// transport shows how many apps are linked. On or off is remembered.
namespace LinkSync
{
    class Controller : private juce::Timer
    {
    public:
        Controller (te::Engine&, std::function<te::Edit*()> getEdit);
        ~Controller() override;

        void setEnabled (bool);
        bool isEnabled() const          { return session.isEnabled(); }
        void setStartStopSync (bool);
        bool isStartStopSync() const    { return startStopSync; }
        std::size_t peers() const       { return session.peers(); }
        juce::String describe() const;  // "Link: 2 apps, 124.0 BPM"

        LinkSession session;
        te::Engine& engine;
        void update()   { timerCallback(); }   // (tests)

    private:
        std::function<te::Edit*()> getEdit;
        bool startStopSync = true, wasPlaying = false, linkWasPlaying = false;
        double lastTempo = 0.0;

        void timerCallback() override;
    };

    void showMenu (Controller&, juce::Component* target);

    // --batch link: two Link sessions in this app find each other; the session's tempo follows and leads.
    juce::String test (te::Edit&);
}
