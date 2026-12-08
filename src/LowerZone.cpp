#include "LowerZone.h"
#include "pt/PTColours.h"

namespace
{
    class Zone : public juce::Component,
                 private juce::Timer
    {
    public:
        Zone()
        {
            title.setInterceptsMouseClicks (false, false);
            title.setFont (juce::FontOptions (13.0f, juce::Font::bold));
            title.setColour (juce::Label::textColourId, PT::textPrimary);
            addAndMakeVisible (title);

            floatButton.setTooltip ("Open this editor in its own window instead");
            floatButton.onClick = [this] { floatOut(); };
            addAndMakeVisible (floatButton);

            closeButton.setTooltip ("Close the editor");
            closeButton.onClick = [this] { close(); };
            addAndMakeVisible (closeButton);
        }

        void show (LowerZone::Content c)
        {
            content.view.reset();
            content = std::move (c);

            if (content.view == nullptr)
                return close();

            addAndMakeVisible (*content.view);
            title.setText (content.title, juce::dontSendNotification);
            changed();
            resized();

            if (content.afterShown)
                content.afterShown();

            focus();
            startTimerHz (4);
        }

        void close()
        {
            if (content.view == nullptr)
                return;

            stopTimer();
            content = {};
            changed();
        }

        void floatOut()
        {
            auto f = content.floatOut;
            close();

            if (f)
                f();
        }

        void focus()
        {
            if (content.view != nullptr && content.view->isShowing())
                content.view->grabKeyboardFocus();
        }

        bool isOpen() const noexcept                 { return content.view != nullptr; }
        bool isShowing (const void* key) const       { return isOpen() && key != nullptr && content.key == key; }

        int preferredHeight = 340;
        std::function<void()> onChange;

        void paint (juce::Graphics& g) override
        {
            g.fillAll (PT::panelBg);
            auto strip = getLocalBounds().removeFromTop (stripHeight);
            g.setColour (PT::panelBg.brighter (0.08f));
            g.fillRect (strip);
            g.setColour (PT::textPrimary.withAlpha (0.35f));
            g.fillRect (strip.getCentreX() - 16, 3, 32, 2);   // the grip: drag to resize
            g.setColour (juce::Colours::black.withAlpha (0.5f));
            g.drawHorizontalLine (0, 0.0f, (float) getWidth());
        }

        void resized() override
        {
            auto r = getLocalBounds();
            auto strip = r.removeFromTop (stripHeight).reduced (4, 2);
            closeButton.setBounds (strip.removeFromRight (24));
            floatButton.setBounds (strip.removeFromRight (64).withTrimmedRight (4));
            title.setBounds (strip);

            if (content.view != nullptr)
                content.view->setBounds (r);
        }

        void mouseDown (const juce::MouseEvent& e) override   { dragStartHeight = e.y < stripHeight ? preferredHeight : -1; }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (dragStartHeight < 0)
                return;

            preferredHeight = juce::jlimit (minHeight, 2000, dragStartHeight - e.getDistanceFromDragStartY());
            changed();
        }

        juce::MouseCursor getMouseCursor() override   { return juce::MouseCursor::UpDownResizeCursor; }

        static constexpr int stripHeight = 24, minHeight = 160;

    private:
        void changed()   { if (onChange) onChange(); }

        void timerCallback() override
        {
            // What it edits was deleted: nothing left to show.
            if (content.stillValid && ! content.stillValid())
                close();
        }

        juce::Label title;
        juce::TextButton floatButton { "Float" }, closeButton { juce::String::charToString (0x00d7) };
        LowerZone::Content content;
        int dragStartHeight = -1;
    };

    std::unique_ptr<Zone>& instance()
    {
        static std::unique_ptr<Zone> z;
        return z;
    }

    Zone& zone()
    {
        auto& z = instance();

        if (z == nullptr)
            z = std::make_unique<Zone>();

        return *z;
    }

    bool& dockingOn()
    {
        static bool on = true;
        return on;
    }
}

namespace LowerZone
{
    bool canDock()                       { return dockingOn() && instance() != nullptr && instance()->onChange != nullptr; }
    void show (Content c)                { zone().show (std::move (c)); }
    void close()                         { if (auto& z = instance()) z->close(); }
    void floatOut()                      { if (auto& z = instance()) z->floatOut(); }
    bool isOpen()                        { return instance() != nullptr && instance()->isOpen(); }
    bool isShowing (const void* key)     { return instance() != nullptr && instance()->isShowing (key); }
    void focus()                         { if (auto& z = instance()) z->focus(); }
    juce::Component& getComponent()      { return zone(); }
    int getHeight()                      { return zone().preferredHeight; }
    void setHeight (int h)               { zone().preferredHeight = juce::jmax (Zone::minHeight, h); }
    bool isDockingOn()                   { return dockingOn(); }
    void setDockingOn (bool on)          { dockingOn() = on; }

    void setHost (std::function<void()> f)
    {
        if (f == nullptr)
            instance().reset();   // the host is going: so is the zone (before JUCE shuts down)
        else
            zone().onChange = std::move (f);
    }
}
