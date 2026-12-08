#pragma once

#include <JuceHeader.h>
#include "Routing.h"
#include "pt/PTColours.h"

namespace te = tracktion;

// Window > Routing Matrix (Reaper's routing matrix, Logic's I/O overview):
// every track and stack down the side, every place audio can go across the
// top -- into its stack, the master, each track, nowhere. A dot is where a
// row's main output goes, an "S" a send. Click a cell to send the output
// there; right-click (or Alt+click) to add or remove a send. Cells that would
// feed back into the row are hatched and can't be picked. The same routing as
// the output menus and sends -- just all of it at once.
namespace RoutingMatrix
{
    class Component : public juce::Component,
                      public juce::SettableTooltipClient,
                      private juce::Timer
    {
    public:
        explicit Component (te::Edit&);

        void paint (juce::Graphics&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override   { hover = {}; repaint(); }

        // The cells, for the window and tests.
        enum class Column { intoStack, master, track, none };
        struct Destination { Column kind; te::AudioTrack* track = nullptr; juce::String name; };
        juce::Array<te::Track*> rows;
        juce::Array<Destination> columns;

        void rebuild();
        bool isOutput (int row, int column) const;
        bool hasSend (int row, int column) const;
        bool isAllowed (int row, int column) const;
        void click (int row, int column, bool send);   // what a click does

        static constexpr int labelWidth = 150, headerHeight = 110, cell = 26;

    private:
        te::Edit& edit;
        juce::Point<int> hover { -1, -1 };
        juce::String signature;

        juce::String currentSignature() const;
        juce::Point<int> cellAt (juce::Point<int>) const;
        void timerCallback() override;
    };

    // The window (one per session, made by MainComponent).
    class Window : public juce::DocumentWindow
    {
    public:
        explicit Window (te::Edit&);
        void closeButtonPressed() override   { setVisible (false); }
    };

    // --batch routing-matrix: cells clicked, loops refused, the window drawn.
    juce::String test (te::Edit&, const juce::File& png);
}
