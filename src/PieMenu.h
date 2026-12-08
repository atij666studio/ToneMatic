#pragma once

#include <JuceHeader.h>
#include "Actions.h"

// Pie menus (Bitwig's and Blender's, Maya's marking menus): hold Q and a ring
// of eight commands opens round the pointer -- flick toward one and let go to
// run it, without looking. A quick tap leaves the ring open to click instead.
// What's in it follows where you are: the Edit window's ring holds the tools
// and modes, the Mix window's the mixer's commands. Right-click a slice to put
// any action from the action list there (kept in the settings, per ring).
namespace PieMenu
{
    constexpr int numSlices = 8;   // N, NE, E, SE, S, SW, W, NW

    juce::StringArray getDefaults (const juce::String& context);
    juce::StringArray getSlices (juce::PropertiesFile&, const juce::String& context);   // action ids ("" = empty)
    void setSlice (juce::PropertiesFile&, const juce::String& context, int slice, const juce::String& actionId);
    void resetSlices (juce::PropertiesFile&, const juce::String& context);

    // An action's name, short enough for a slice ("Smart Tool (Trim + ...)" -> "Smart").
    juce::String shortName (const juce::String& actionName);

    // The ring, laid over the whole window (MainComponent owns it).
    class Ring : public juce::Component,
                 private juce::Timer
    {
    public:
        Ring (ActionList&, juce::PropertiesFile&, const juce::String& context, juce::Point<int> centre, int heldKeyCode,
              std::function<bool (const juce::String&)> isActive, std::function<void()> onClose);

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress&) override;
        void parentSizeChanged() override   { setBounds (getParentComponent()->getLocalBounds()); }

        // The slice toward a point (-1: the dead centre), and choosing one.
        int sliceAt (juce::Point<int>) const;
        void choose (int slice);
        void customise (int slice);

        const juce::String context;
        juce::StringArray slices;
        int hover = -1;

        static constexpr float deadZone = 28.0f, outer = 140.0f, labelRadius = 96.0f;

    private:
        ActionList& actions;
        juce::PropertiesFile& settings;
        juce::Point<int> centre;
        int heldKey;
        const juce::uint32 openedAt = juce::Time::getMillisecondCounter();
        std::function<bool (const juce::String&)> isActive;
        std::function<void()> onClose;
        bool closing = false;

        void timerCallback() override;
        void close();
        juce::Point<float> sliceCentre (int slice, float radius) const;
    };

    // --batch pie-menu: slices aimed at, a tool chosen, a slice customised, the ring drawn.
    juce::String test (ActionList&, juce::PropertiesFile&, std::function<bool (const juce::String&)> isActive, const juce::File& png);
}
