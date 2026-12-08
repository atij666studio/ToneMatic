#include "ChannelStrip.h"
#include "PluginHosting.h"
#include "TrackStacks.h"
#include "pt/PTColours.h"
#include <map>

namespace
{
    const juce::Identifier slotProperty ("tonematicStripSlot");
    const juce::String collectionName ("Analog Obsession");

    struct Slot
    {
        const char* id;
        const char* title;
        const char* category;      // the folder under Analog Obsession/
        const char* extraCategory; // a second folder also offered here, listed after the first ("" = none)
        const char* defaultModel;  // filled in on a new strip ("" = left empty)
    };

    // In signal order.
    const Slot slots[] =
    {
        { "preamp",   "PREAMP",    "Preamp",          "",              "MythPre" },
        { "eq",       "EQUALIZER", "EQ",              "",              "Rare" },
        { "dynamics", "DYNAMICS",  "Dynamics",        "",              "FETish" },
        // All-in-one console strips have no slot of their own; they colour the end of the chain.
        { "color",    "COLOR",     "Color & Special", "Channel Strip", "" },
    };

    int slotIndex (const juce::String& id)
    {
        for (int i = 0; i < (int) std::size (slots); ++i)
            if (id == slots[i].id)
                return i;

        return -1;
    }

    // The plugins the user's Analog Obsession folder offers for a slot, by name.
    juce::Array<juce::PluginDescription> modelsFor (te::Engine& engine, const Slot& slot)
    {
        juce::Array<juce::PluginDescription> models;

        for (auto* category : { slot.category, slot.extraCategory })
        {
            if (juce::String (category).isEmpty())
                continue;

            juce::Array<juce::PluginDescription> inFolder;

            for (auto& d : engine.getPluginManager().knownPluginList.getTypes())
                if (PluginHosting::getBundledCollection (d) == collectionName && PluginHosting::getCollectionCategory (d) == category)
                    inFolder.add (d);

            std::sort (inFolder.begin(), inFolder.end(), [] (auto& a, auto& b) { return a.name.compareIgnoreCase (b.name) < 0; });
            models.addArray (inFolder);
        }

        return models;
    }

    te::Plugin* findSlotPlugin (te::AudioTrack& track, const juce::String& id)
    {
        for (auto* p : PluginHosting::getInserts (track))
            if (p->state[slotProperty].toString() == id)
                return p;

        return nullptr;
    }

    // Puts a new plugin into a slot: after the earlier slots' modules,
    // before the later ones' (or before the fader if none follow).
    void placeInSlot (te::AudioTrack& track, te::Plugin::Ptr plugin, int index)
    {
        plugin->state.setProperty (slotProperty, slots[index].id, nullptr);
        auto& list = track.pluginList;
        int at = list.indexOf (TrackStacks::getVolumePlugin (track));

        for (int later = index + 1; later < (int) std::size (slots); ++later)
            if (auto* p = findSlotPlugin (track, slots[later].id))
            {
                at = list.indexOf (p);
                break;
            }

        list.insertPlugin (plugin, at < 0 ? list.size() : at, nullptr);
    }

    te::Plugin::Ptr createModel (te::Edit& edit, const juce::PluginDescription& desc)
    {
        return PluginHosting::createFromCatalogue (edit, "ext:" + desc.createIdentifierString());
    }

    //==============================================================================
    // One slot: a header (title, model chooser, IN/bypass) over the plugin's panel.
    class Module : public juce::Component, private juce::ComponentListener
    {
    public:
        Module (te::AudioTrack& t, int index, std::function<void()> onLayoutChanged)
            : track (&t), slotIdx (index), layoutChanged (std::move (onLayoutChanged))
        {
            title.setText (slots[index].title, juce::dontSendNotification);
            title.setFont (juce::Font (juce::FontOptions (15.0f, juce::Font::bold)));
            title.setColour (juce::Label::textColourId, PT::textPrimary);
            addAndMakeVisible (title);

            models = modelsFor (t.edit.engine, slots[index]);
            chooser.addItem ("(empty)", 1);

            juce::String heading;

            for (int i = 0; i < models.size(); ++i)
            {
                const auto folder = PluginHosting::getCollectionCategory (models[i]);

                if (folder != heading && juce::String (slots[index].extraCategory).isNotEmpty())
                {
                    chooser.addSectionHeading (folder);
                    heading = folder;
                }

                chooser.addItem (models[i].name, i + 2);
            }

            chooser.setTooltip ("Which Analog Obsession plugin fills the " + juce::String (slots[index].title).toLowerCase()
                                + " slot (" + juce::String (slots[index].category) + " folder)");
            chooser.onChange = [this] { modelChosen(); };
            addAndMakeVisible (chooser);

            inButton.setClickingTogglesState (true);
            inButton.setTooltip ("In: the module is in the signal path (off = bypassed)");
            inButton.setColour (juce::TextButton::buttonOnColourId, PT::toolSelected);
            inButton.onClick = [this]
            {
                if (plugin != nullptr)
                    plugin->setEnabled (inButton.getToggleState());
            };
            addAndMakeVisible (inButton);

            refresh();
        }

        ~Module() override { dropEditor(); }

        int getPreferredWidth() const   { return editor != nullptr ? juce::jmax (minWidth, editor->getWidth()) : minWidth; }
        int getPreferredHeight() const  { return headerHeight + (editor != nullptr ? editor->getHeight() : emptyHeight); }

        // Picks up the slot's plugin as it is on the track now (it may have
        // been removed, swapped or bypassed elsewhere).
        void refresh()
        {
            auto* current = findSlotPlugin (*track, slots[slotIdx].id);

            if (current != plugin.get())
            {
                dropEditor();
                plugin = current;

                if (plugin != nullptr)
                {
                    // One editor per plugin at a time: its own window closes.
                    if (plugin->windowState != nullptr)
                        plugin->windowState->closeWindowExplicitly();

                    // Tracktion's own editor wrapper -- what ToneMatic's plugin
                    // windows use, which sizes and attaches a hosted VST3's
                    // panel properly (the bare AudioProcessorEditor stayed blank).
                    editor = plugin->createEditor();

                    if (editor != nullptr)
                    {
                        addAndMakeVisible (*editor);
                        editor->addComponentListener (this);
                    }
                }

                layoutChanged();
            }

            int id = 1;

            if (plugin != nullptr)
                for (int i = 0; i < models.size(); ++i)
                    if (auto* ext = dynamic_cast<te::ExternalPlugin*> (plugin.get()))
                        if (models[i].fileOrIdentifier == ext->desc.fileOrIdentifier && models[i].name == ext->desc.name)
                            id = i + 2;

            chooser.setSelectedId (id, juce::dontSendNotification);
            inButton.setToggleState (plugin != nullptr && plugin->isEnabled(), juce::dontSendNotification);
            inButton.setEnabled (plugin != nullptr);
            inButton.setButtonText (plugin != nullptr && ! plugin->isEnabled() ? "BYPASSED" : "IN");
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            auto header = getLocalBounds().removeFromTop (headerHeight);
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff3a3a3a), 0.0f, 0.0f, juce::Colour (0xff222222), 0.0f,
                                                     (float) headerHeight, false));
            g.fillRect (header);
            g.setColour (juce::Colours::black);
            g.drawHorizontalLine (headerHeight - 1, 0.0f, (float) getWidth());

            // Rack ears: a screw each side of the header.
            for (auto x : { 10.0f, (float) getWidth() - 10.0f })
            {
                const juce::Rectangle<float> screw (x - 4.0f, (float) headerHeight * 0.5f - 4.0f, 8.0f, 8.0f);
                g.setColour (juce::Colour (0xff8a8a8a));
                g.fillEllipse (screw);
                g.setColour (juce::Colour (0xff2a2a2a));
                g.drawLine (screw.getX() + 1.5f, screw.getCentreY(), screw.getRight() - 1.5f, screw.getCentreY(), 1.2f);
            }

            if (editor == nullptr)
            {
                auto body = getLocalBounds().withTrimmedTop (headerHeight);
                g.setColour (juce::Colour (0xff1a1a1a));
                g.fillRect (body);
                g.setColour (PT::textSecondary);
                g.setFont (juce::Font (juce::FontOptions (13.0f)));
                g.drawText (plugin != nullptr ? juce::String (plugin->getName() + " has no panel")
                                              : models.isEmpty() ? juce::String ("No plugins in Analog Obsession/") + slots[slotIdx].category
                                                                 : juce::String ("Empty -- choose a ") + juce::String (slots[slotIdx].title).toLowerCase()
                                                                       + " above",
                            body, juce::Justification::centred);
            }
        }

        void resized() override
        {
            auto header = getLocalBounds().removeFromTop (headerHeight).reduced (24, 6);
            title.setBounds (header.removeFromLeft (110));
            inButton.setBounds (header.removeFromRight (84));
            header.removeFromRight (8);
            chooser.setBounds (header.removeFromLeft (juce::jmin (260, header.getWidth())));

            if (editor != nullptr)
                editor->setTopLeftPosition ((getWidth() - editor->getWidth()) / 2, headerHeight);
        }

    private:
        static constexpr int headerHeight = 36, emptyHeight = 54, minWidth = 560;

        te::AudioTrack::Ptr track;
        int slotIdx;
        std::function<void()> layoutChanged;
        juce::Array<juce::PluginDescription> models;
        te::Plugin::Ptr plugin;
        std::unique_ptr<te::Plugin::EditorComponent> editor;

        juce::Label title;
        juce::ComboBox chooser;
        juce::TextButton inButton { "IN" };

        void dropEditor()
        {
            if (editor != nullptr)
            {
                editor->removeComponentListener (this);
                editor.reset(); // tells the plugin its editor is gone
            }
        }

        void componentMovedOrResized (juce::Component&, bool, bool wasResized) override
        {
            if (wasResized)
                layoutChanged();
        }

        void modelChosen()
        {
            const int id = chooser.getSelectedId();
            auto& edit = track->edit;

            dropEditor();

            if (plugin != nullptr)
            {
                plugin->deleteFromParent();
                plugin = nullptr;
            }

            if (id >= 2 && id - 2 < models.size())
                if (auto p = createModel (edit, models[id - 2]))
                    placeInSlot (*track, p, slotIdx);

            refresh();
            layoutChanged();
        }

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Module)
    };

    //==============================================================================
    class StripWindow : public juce::DocumentWindow, private juce::Timer
    {
    public:
        explicit StripWindow (te::AudioTrack& t)
            : juce::DocumentWindow ("Channel Strip - " + t.getName(), juce::Colour (0xff141414), juce::DocumentWindow::closeButton),
              track (&t)
        {
            setUsingNativeTitleBar (true);

            // The window goes on screen first and the modules (with their
            // plugins' panels) are made in it after, so a hosted VST3 panel
            // has a window to attach to; on closing they go first, while it's
            // still up (see dropModules). The modules scroll when the strip
            // is taller than the screen.
            viewport.setViewedComponent (&content, false);
            viewport.setScrollBarsShown (true, false);
            setContentNonOwned (&viewport, false);
            setContentComponentSize (600, 200);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);

            for (int i = 0; i < (int) std::size (slots); ++i)
                content.addAndMakeVisible (modules.add (new Module (t, i, [this] { layoutSoon(); })));

            layout();
            setTopLeftPosition (juce::jmax (0, getX() - (getWidth() - 600) / 2), 40);
            startTimerHz (4);
        }

        ~StripWindow() override
        {
            stopTimer();
            modules.clear(); // the plugins' panels go before the window
        }

        // The panels are removed while the window is still on screen (see the constructor).
        void dropModules()
        {
            stopTimer();
            modules.clear();
        }

        void closeButtonPressed() override;

        void layout()
        {
            int w = 0, h = 0;

            for (auto* m : modules)
            {
                w = juce::jmax (w, m->getPreferredWidth());
                h += m->getPreferredHeight() + gap;
            }

            int y = 0;

            for (auto* m : modules)
            {
                m->setBounds (0, y, w, m->getPreferredHeight());
                y += m->getPreferredHeight() + gap;
            }

            content.setSize (juce::jmax (w, 200), juce::jmax (1, h - gap));

            const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
            const auto screen = display != nullptr ? display->userBounds.toNearestInt() : juce::Rectangle<int> (0, 0, 1280, 800);
            const int maxH = screen.getHeight() - 80;
            const int scroll = content.getHeight() > maxH ? viewport.getScrollBarThickness() : 0;
            setContentComponentSize (content.getWidth() + scroll, juce::jmin (content.getHeight(), maxH));

            if (getY() + getHeight() > screen.getBottom())
                setTopLeftPosition (getX(), juce::jmax (screen.getY(), screen.getBottom() - getHeight()));
        }

    private:
        static constexpr int gap = 4;

        te::AudioTrack::Ptr track;
        juce::OwnedArray<Module> modules;
        juce::Component content;
        juce::Viewport viewport;
        bool layoutPending = false;

        void layoutSoon()
        {
            if (! layoutPending)
            {
                layoutPending = true;
                juce::MessageManager::callAsync ([sp = juce::Component::SafePointer<StripWindow> (this)]
                {
                    if (sp != nullptr)
                    {
                        sp->layoutPending = false;
                        sp->layout();
                    }
                });
            }
        }

        // Follows the track: renamed, a module removed or bypassed from the
        // insert chain, or the track deleted (the window closes).
        void timerCallback() override
        {
            PluginHosting::useGdiForEmbeddedPluginWindows(); // see PluginHosting.h

            if (te::findTrackForID (track->edit, track->itemID) == nullptr)
            {
                closeButtonPressed();
                return;
            }

            setName ("Channel Strip - " + track->getName());

            for (auto* m : modules)
                m->refresh();
        }

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StripWindow)
    };

    std::map<juce::String, std::unique_ptr<StripWindow>>& windows()
    {
        static std::map<juce::String, std::unique_ptr<StripWindow>> w;
        return w;
    }

    void StripWindow::closeButtonPressed()
    {
        const auto key = track->itemID.toString();

        // The plugins' panels first, while the window is still up; then the
        // window itself, once this callback has returned.
        dropModules();
        juce::MessageManager::callAsync ([key] { windows().erase (key); });
        setVisible (false);
    }
}

//==============================================================================
juce::String ChannelStrip::getSlot (const te::Plugin& plugin)
{
    return plugin.state[slotProperty].toString();
}

bool ChannelStrip::isAvailable (te::Engine& engine)
{
    for (auto& slot : slots)
        if (! modelsFor (engine, slot).isEmpty())
            return true;

    return false;
}

void ChannelStrip::show (te::AudioTrack& track)
{
    auto& engine = track.edit.engine;

    if (! isAvailable (engine))
    {
        engine.getUIBehaviour().showWarningAlert ("Channel Strip",
            "No Analog Obsession plugins found. Put their VST3s in\n"
            + PluginHosting::getUserPluginsFolder().getChildFile (collectionName).getFullPathName()
            + "\\<Preamp | EQ | Dynamics | Color & Special | Channel Strip>\\ and restart ToneMatic.");
        return;
    }

    const auto key = track.itemID.toString();

    if (auto it = windows().find (key); it != windows().end() && it->second->isVisible())
    {
        it->second->toFront (true);
        return;
    }

    // A new strip: the default modules, in slot order, as one undo step.
    bool anyModule = false;

    for (auto& slot : slots)
        anyModule = anyModule || findSlotPlugin (track, slot.id) != nullptr;

    if (! anyModule)
    {
        track.edit.getUndoManager().beginNewTransaction ("New Channel Strip");

        for (int i = 0; i < (int) std::size (slots); ++i)
        {
            if (juce::String (slots[i].defaultModel).isEmpty())
                continue;

            for (auto& d : modelsFor (engine, slots[i]))
                if (d.name.equalsIgnoreCase (slots[i].defaultModel))
                {
                    if (auto p = createModel (track.edit, d))
                        placeInSlot (track, p, i);

                    break;
                }
        }
    }

    windows()[key] = std::make_unique<StripWindow> (track);
}

void ChannelStrip::closeAll()
{
    for (auto& [key, window] : windows())
        window->dropModules(); // panels before their windows (see StripWindow)

    windows().clear();
}
