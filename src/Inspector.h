#pragma once

#include <JuceHeader.h>
#include "EditState.h"

namespace te = tracktion;

// The Inspector (Cubase's Inspector, Logic's and Studio One's Inspector,
// Ableton's Clip View): one panel, left of the tracks, for what's selected --
//  - Selection: the time selection's Start / End / Length (PT's Edit window
//    counters), typed in the main counter's format to set it exactly.
//  - Track: name, volume, pan, mute, solo.
//  - Clip: name, Start / End / Length (typing moves or resizes it), mute;
//    audio clips also gain, pitch, fade in / out and reverse; MIDI clips the
//    note count and a button to edit them.
// Every change is one undo step. It follows the selection on a timer, and
// leaves a field alone while it's being typed in.
class Inspector : public juce::Component,
                  private juce::Timer
{
public:
    Inspector (te::Edit&, AtijEdit::State&);
    ~Inspector() override;

    std::function<void()> onChanged;   // something it changed needs a repaint elsewhere
    std::function<void()> onClose;     // the header's x

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

    static constexpr int preferredWidth = 236;

    // --batch inspector: sets fields as typing would, and reports what each did.
    juce::String runTest();

private:
    struct Field;
    struct Section;

    te::Edit& edit;
    AtijEdit::State& state;

    juce::OwnedArray<Field> fields;
    std::unique_ptr<Section> selection, track, clip, session;   // (session: when nothing's selected)
    juce::Viewport viewport;
    juce::Component content;
    juce::String shownSignature;

    void timerCallback() override;
    void refresh (bool force);
    juce::String signature() const;
    void layoutContent();

    te::AudioTrack* selectedTrack() const;
    te::Clip* selectedClip() const;
    void changed();
};
