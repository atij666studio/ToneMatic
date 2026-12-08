#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Clip aliases (Logic's aliases, Cubase's and Studio One's shared copies,
// Bitwig 6's clip aliases): copies of a clip that stay the same -- edit the
// notes (or the audio clip's gain, fades, warp...) in any one and the others
// follow. Tracktion's clip link groups hold them together; its own update
// only runs on some changes (not note edits), so Sync watches the session and
// copies an edited alias into the rest of its group. The clip menu has
// Duplicate as Alias and Make Independent; aliases show a link mark.
namespace ClipAliases
{
    te::Clip* duplicateAsAlias (te::Clip&);
    void makeIndependent (te::Clip&);
    int countInGroup (te::Clip&);   // 0 if not an alias

    class Sync : private juce::ValueTree::Listener, private juce::AsyncUpdater
    {
    public:
        explicit Sync (te::Edit&);
        ~Sync() override;

        te::Edit& edit;
        void syncNow()   { handleUpdateNowIfNeeded(); }   // (tests)

    private:
        juce::ValueTree state;
        std::set<te::EditItemID> dirty;
        bool copying = false;

        void changedUnder (juce::ValueTree);
        void valueTreePropertyChanged (juce::ValueTree& v, const juce::Identifier&) override   { changedUnder (v); }
        void valueTreeChildAdded (juce::ValueTree& p, juce::ValueTree&) override               { changedUnder (p); }
        void valueTreeChildRemoved (juce::ValueTree& p, juce::ValueTree&, int) override         { changedUnder (p); }
        void handleAsyncUpdate() override;
    };
}
