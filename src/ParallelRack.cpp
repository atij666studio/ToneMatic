#include "ParallelRack.h"
#include "PluginHosting.h"
#include "pt/PTColours.h"

namespace
{
    const juce::Identifier parallelID ("tonematicParallel"),  // on the RACK
                           chainID ("tonematicChain"),         // on each PLUGININSTANCE
                           orderID ("tonematicOrder"),
                           faderID ("tonematicFader"),         // the chain's volume/pan
                           nameID ("tonematicChainName"),      // on the fader's PLUGININSTANCE
                           mutedID ("tonematicMuted");

    juce::ValueTree instanceNode (te::Plugin& p)   { return p.state.getParent(); }

    int chainOf (te::Plugin& p)       { return instanceNode (p)[chainID]; }
    double orderOf (te::Plugin& p)    { return instanceNode (p)[orderID]; }
    bool isFader (te::Plugin& p)      { return instanceNode (p)[faderID]; }

    juce::UndoManager* um (te::RackType& rack)   { return rack.getUndoManager(); }

    void tag (te::RackType& rack, te::Plugin& p, int chain, double order)
    {
        auto node = instanceNode (p);
        node.setProperty (chainID, chain, um (rack));
        node.setProperty (orderID, order, um (rack));
    }

    juce::StringArray channelNames (te::Plugin& p, bool inputs)
    {
        juce::StringArray ins, outs;
        p.getChannelNames (&ins, &outs);
        return inputs ? ins : outs;
    }

    // Audio pins from one thing to the next; a mono output feeds every input.
    void connect (te::RackType& rack, te::EditItemID src, int srcChans, te::EditItemID dst, int dstChans)
    {
        if (srcChans <= 0 || dstChans <= 0)
            return;

        if (srcChans == 1)
        {
            for (int j = 0; j < dstChans; ++j)
                rack.addConnection (src, 1, dst, j + 1);

            return;
        }

        for (int j = 0; j < juce::jmin (srcChans, dstChans); ++j)
            rack.addConnection (src, j + 1, dst, j + 1);
    }
}

//==============================================================================
te::RackType* ParallelRack::getRackType (te::Plugin& p)
{
    if (auto* ri = dynamic_cast<te::RackInstance*> (&p))
        if (ri->type != nullptr && (bool) ri->type->state[parallelID])
            return ri->type.get();

    return nullptr;
}

te::Plugin::Ptr ParallelRack::create (te::Edit& edit)
{
    auto rack = edit.getRackList().addNewRack();

    if (rack == nullptr)
        return {};

    int n = 0;

    for (auto* r : edit.getRackList().getTypes())
        if ((bool) r->state[parallelID])
            ++n;

    rack->state.setProperty (te::IDs::name, "Parallel Rack " + juce::String (n + 1), nullptr);
    rack->state.setProperty (parallelID, true, nullptr);

    addChain (*rack, "Dry");
    addChain (*rack, "Chain 2");

    return edit.getPluginCache().createNewPlugin (te::RackInstance::create (*rack));
}

std::vector<ParallelRack::Chain> ParallelRack::getChains (te::RackType& rack)
{
    std::map<int, Chain> chains;
    std::map<int, std::vector<std::pair<double, te::Plugin*>>> members;

    for (auto* p : rack.getPlugins())
    {
        auto index = chainOf (*p);
        auto& c = chains[index];
        c.index = index;

        if (isFader (*p))
        {
            c.fader = dynamic_cast<te::VolumeAndPanPlugin*> (p);
            c.name = instanceNode (*p)[nameID].toString();
            c.muted = instanceNode (*p)[mutedID];
        }
        else
        {
            members[index].push_back ({ orderOf (*p), p });
        }
    }

    std::vector<Chain> result;

    for (auto& [index, c] : chains)
    {
        auto& m = members[index];
        std::stable_sort (m.begin(), m.end(), [] (auto& a, auto& b) { return a.first < b.first; });

        for (auto& entry : m)
            c.plugins.add (entry.second);

        if (c.name.isEmpty())
            c.name = "Chain " + juce::String (index + 1);

        if (c.fader != nullptr) // a chain without its fader isn't one of ours
            result.push_back (c);
    }

    return result;
}

void ParallelRack::addChain (te::RackType& rack, const juce::String& name)
{
    int index = 0;

    for (auto& c : getChains (rack))
        index = juce::jmax (index, c.index + 1);

    auto fader = rack.edit.getPluginCache().createNewPlugin (te::VolumeAndPanPlugin::xmlTypeName, {});

    if (fader == nullptr || ! rack.addPlugin (fader, { 0.9f, juce::jlimit (0.05f, 0.95f, 0.1f + index * 0.15f) }, false))
        return;

    auto node = instanceNode (*fader);
    node.setProperty (faderID, true, um (rack));
    node.setProperty (chainID, index, um (rack));
    node.setProperty (nameID, name, um (rack));
    rebuildConnections (rack);
}

void ParallelRack::removeChain (te::RackType& rack, int chainIndex)
{
    for (auto& c : getChains (rack))
    {
        if (c.index != chainIndex)
            continue;

        for (auto* p : c.plugins)
            p->deleteFromParent();

        c.fader->deleteFromParent();
    }

    rebuildConnections (rack);
}

void ParallelRack::renameChain (te::RackType& rack, int chainIndex, const juce::String& name)
{
    for (auto& c : getChains (rack))
        if (c.index == chainIndex)
            instanceNode (*c.fader).setProperty (nameID, name, um (rack));
}

void ParallelRack::setChainMuted (te::RackType& rack, int chainIndex, bool muted)
{
    for (auto& c : getChains (rack))
        if (c.index == chainIndex)
            instanceNode (*c.fader).setProperty (mutedID, muted, um (rack));

    rebuildConnections (rack);
}

void ParallelRack::addPlugin (te::RackType& rack, int chainIndex, te::Plugin::Ptr plugin)
{
    if (plugin == nullptr)
        return;

    double order = 0.0;
    int position = 0;

    for (auto& c : getChains (rack))
    {
        if (c.index == chainIndex)
        {
            position = c.plugins.size();

            for (auto* p : c.plugins)
                order = juce::jmax (order, orderOf (*p) + 1.0);
        }
    }

    if (! rack.addPlugin (plugin, { juce::jlimit (0.05f, 0.85f, 0.15f + position * 0.15f),
                                    juce::jlimit (0.05f, 0.95f, 0.1f + chainIndex * 0.15f) }, false))
        return;

    tag (rack, *plugin, chainIndex, order);
    rebuildConnections (rack);
}

void ParallelRack::removePlugin (te::RackType& rack, te::Plugin& plugin)
{
    if (isFader (plugin))
        return;

    plugin.deleteFromParent();
    rebuildConnections (rack);
}

void ParallelRack::movePlugin (te::RackType& rack, te::Plugin& plugin, int delta)
{
    for (auto& c : getChains (rack))
    {
        auto i = c.plugins.indexOf (&plugin);

        if (i < 0)
            continue;

        auto j = i + delta;

        if (! juce::isPositiveAndBelow (j, c.plugins.size()))
            return;

        c.plugins.swap (i, j);

        for (int k = 0; k < c.plugins.size(); ++k)
            tag (rack, *c.plugins[k], c.index, k);
    }

    rebuildConnections (rack);
}

void ParallelRack::rebuildConnections (te::RackType& rack)
{
    for (auto* conn : rack.getConnections())
        rack.removeConnection (conn->sourceID, conn->sourcePin, conn->destID, conn->destPin);

    const int rackChans = juce::jmax (1, rack.getInputNames().size() - 1); // pin 0 is MIDI

    for (auto& c : getChains (rack))
    {
        if (c.muted)
            continue;

        te::EditItemID previous;   // the rack's input
        int previousChans = rackChans;

        for (auto* p : c.plugins)
        {
            connect (rack, previous, previousChans, p->itemID, channelNames (*p, true).size());
            rack.addConnection (previous, 0, p->itemID, 0); // MIDI along too
            previous = p->itemID;
            previousChans = channelNames (*p, false).size();
        }

        connect (rack, previous, previousChans, c.fader->itemID, 2);
        connect (rack, c.fader->itemID, 2, {}, juce::jmax (1, rack.getOutputNames().size() - 1));
    }
}

//==============================================================================
namespace
{
    constexpr int chainWidth = 180, slotHeight = 24;

    class ChainColumn : public juce::Component
    {
    public:
        ChainColumn (te::RackType& r, const ParallelRack::Chain& c, bool canRemove)
            : rack (r), chain (c)
        {
            addAndMakeVisible (nameLabel);
            nameLabel.setText (c.name, juce::dontSendNotification);
            nameLabel.setEditable (false, true);
            nameLabel.setColour (juce::Label::textColourId, PT::textPrimary);
            nameLabel.setTooltip ("Double-click to rename");
            nameLabel.onTextChange = [this]
            {
                rack.edit.getUndoManager().beginNewTransaction ("Rename Chain");
                ParallelRack::renameChain (rack, chain.index, nameLabel.getText());
            };

            addAndMakeVisible (muteButton);
            muteButton.setClickingTogglesState (true);
            muteButton.setToggleState (c.muted, juce::dontSendNotification);
            muteButton.setColour (juce::TextButton::buttonOnColourId, PT::muteLit);
            muteButton.setTooltip ("Mute this chain");
            muteButton.onClick = [this]
            {
                rack.edit.getUndoManager().beginNewTransaction ("Mute Chain");
                ParallelRack::setChainMuted (rack, chain.index, muteButton.getToggleState());
            };

            addAndMakeVisible (removeButton);
            removeButton.setEnabled (canRemove);
            removeButton.setTooltip ("Remove this chain and its plugins");
            removeButton.onClick = [this]
            {
                auto& r = rack;
                auto index = chain.index;
                juce::MessageManager::callAsync ([&r, index] // this column goes with it
                {
                    r.edit.getUndoManager().beginNewTransaction ("Remove Chain");
                    ParallelRack::removeChain (r, index);
                });
            };

            for (auto* s : { &levelSlider, &panSlider })
            {
                addAndMakeVisible (s);
                s->setSliderStyle (juce::Slider::LinearBar);
                s->setColour (juce::Slider::trackColourId, PT::toolSelected.withAlpha (0.6f));
            }

            levelSlider.setRange (-60.0, 12.0, 0.1);
            levelSlider.setTextValueSuffix (" dB");
            levelSlider.setDoubleClickReturnValue (true, 0.0);
            levelSlider.setTooltip ("Chain level (double-click: 0 dB)");
            levelSlider.onDragStart = [this] { rack.edit.getUndoManager().beginNewTransaction ("Chain Level"); };
            levelSlider.onValueChange = [this] { chain.fader->setVolumeDb ((float) levelSlider.getValue()); };

            panSlider.setRange (-1.0, 1.0, 0.01);
            panSlider.setDoubleClickReturnValue (true, 0.0);
            panSlider.textFromValueFunction = [] (double v)
            {
                auto pct = juce::roundToInt (std::abs (v) * 100.0);
                return pct == 0 ? juce::String ("C") : (v < 0 ? "L" : "R") + juce::String (pct);
            };
            panSlider.updateText();
            panSlider.setTooltip ("Chain pan (double-click: centre)");
            panSlider.onDragStart = [this] { rack.edit.getUndoManager().beginNewTransaction ("Chain Pan"); };
            panSlider.onValueChange = [this] { chain.fader->setPan ((float) panSlider.getValue()); };

            for (auto* p : c.plugins)
            {
                auto* b = slots.add (new juce::TextButton (p->getName()));
                addAndMakeVisible (b);
                b->setColour (juce::TextButton::buttonColourId, p->isEnabled() ? PT::insertActive : PT::insertBypassed);
                b->setTooltip ("Click: open; right-click: bypass, move, remove");
                te::Plugin::Ptr plugin (p);
                b->onClick = [this, plugin, b]
                {
                    if (juce::ModifierKeys::currentModifiers.isPopupMenu())
                        return;

                    juce::ignoreUnused (b);
                    plugin->showWindowExplicitly();
                };
                b->addMouseListener (this, false);
            }

            addAndMakeVisible (addButton);
            addButton.onClick = [this]
            {
                auto& r = rack;
                auto index = chain.index;
                PluginHosting::chooseEffect (rack.edit, "Add to " + chain.name, [&r, index] (te::Plugin::Ptr p)
                {
                    r.edit.getUndoManager().beginNewTransaction ("Add Plugin to Chain");
                    ParallelRack::addPlugin (r, index, p);
                    p->showWindowExplicitly();
                });
            };

            refreshValues();
        }

        void refreshValues()
        {
            if (! levelSlider.isMouseButtonDown())
                levelSlider.setValue (chain.fader->getVolumeDb(), juce::dontSendNotification);

            if (! panSlider.isMouseButtonDown())
                panSlider.setValue (chain.fader->getPan(), juce::dontSendNotification);
        }

        int getIdealHeight() const   { return 28 + 24 + 24 + 8 + slots.size() * (slotHeight + 3) + slotHeight + 10; }

        void resized() override
        {
            auto r = getLocalBounds().reduced (6);
            auto top = r.removeFromTop (24);
            removeButton.setBounds (top.removeFromRight (22));
            top.removeFromRight (3);
            muteButton.setBounds (top.removeFromRight (24));
            nameLabel.setBounds (top);
            r.removeFromTop (4);
            levelSlider.setBounds (r.removeFromTop (20));
            r.removeFromTop (3);
            panSlider.setBounds (r.removeFromTop (20));
            r.removeFromTop (8);

            for (auto* s : slots)
            {
                s->setBounds (r.removeFromTop (slotHeight));
                r.removeFromTop (3);
            }

            addButton.setBounds (r.removeFromTop (slotHeight));
        }

        void paint (juce::Graphics& g) override
        {
            g.setColour (chain.muted ? PT::recessedBg : PT::headerBg);
            g.fillRoundedRectangle (getLocalBounds().reduced (2).toFloat(), 4.0f);
        }

        void mouseUp (const juce::MouseEvent& e) override
        {
            if (! e.mods.isPopupMenu())
                return;

            auto i = slots.indexOf (dynamic_cast<juce::TextButton*> (e.eventComponent));

            if (i < 0 || i >= chain.plugins.size())
                return;

            te::Plugin::Ptr plugin (chain.plugins[i]);
            juce::PopupMenu m;
            m.addSectionHeader (plugin->getName());
            m.addItem (1, "Open");
            m.addItem (2, plugin->isEnabled() ? "Bypass" : "Enable");
            m.addItem (3, "Move Up", i > 0);
            m.addItem (4, "Move Down", i < chain.plugins.size() - 1);
            m.addSeparator();
            m.addItem (5, "Remove");

            auto& r = rack;
            m.showMenuAsync (juce::PopupMenu::Options(), [&r, plugin] (int result)
            {
                auto& umgr = r.edit.getUndoManager();

                switch (result)
                {
                    case 1: plugin->showWindowExplicitly(); break;
                    case 2: umgr.beginNewTransaction ("Bypass"); plugin->setEnabled (! plugin->isEnabled()); break;
                    case 3: umgr.beginNewTransaction ("Move Plugin"); ParallelRack::movePlugin (r, *plugin, -1); break;
                    case 4: umgr.beginNewTransaction ("Move Plugin"); ParallelRack::movePlugin (r, *plugin, 1); break;
                    case 5: umgr.beginNewTransaction ("Remove Plugin"); ParallelRack::removePlugin (r, *plugin); break;
                    default: break;
                }
            });
        }

    private:
        te::RackType& rack;
        ParallelRack::Chain chain;
        juce::Label nameLabel;
        juce::TextButton muteButton { "M" }, removeButton { "x" }, addButton { "+ Add Plugin" };
        juce::Slider levelSlider, panSlider;
        juce::OwnedArray<juce::TextButton> slots;
    };

    //==============================================================================
    class RackView : public juce::Component,
                     private juce::ValueTree::Listener,
                     private juce::AsyncUpdater,
                     private juce::Timer
    {
    public:
        explicit RackView (te::RackType& r) : rack (r), rackState (r.state)
        {
            addAndMakeVisible (addChainButton);
            addChainButton.onClick = [this]
            {
                rack.edit.getUndoManager().beginNewTransaction ("Add Chain");
                ParallelRack::addChain (rack, "Chain " + juce::String ((int) ParallelRack::getChains (rack).size() + 1));
            };

            addAndMakeVisible (hint);
            hint.setText ("Each chain gets the insert's input; their outputs are summed. A chain with no plugins is a dry path.",
                          juce::dontSendNotification);
            hint.setColour (juce::Label::textColourId, PT::textDimmed);
            hint.setFont (juce::FontOptions (12.0f));

            rackState.addListener (this);
            rebuild();
            startTimerHz (8);
        }

        ~RackView() override   { rackState.removeListener (this); }

        juce::Point<int> getIdealSize() const
        {
            int h = 0;

            for (auto* c : columns)
                h = juce::jmax (h, c->getIdealHeight());

            return { juce::jmax (520, columns.size() * chainWidth + 16), 40 + juce::jmax (180, h) + 8 };
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (8);
            auto top = r.removeFromTop (28);
            addChainButton.setBounds (top.removeFromLeft (110));
            top.removeFromLeft (10);
            hint.setBounds (top);
            r.removeFromTop (6);

            for (auto* c : columns)
                c->setBounds (r.removeFromLeft (chainWidth).withHeight (juce::jmin (r.getHeight(), c->getIdealHeight())));
        }

        void paint (juce::Graphics& g) override   { g.fillAll (PT::panelBg); }

    private:
        te::RackType& rack;
        juce::ValueTree rackState;
        juce::TextButton addChainButton { "+ Add Chain" };
        juce::Label hint;
        juce::OwnedArray<ChainColumn> columns;

        void rebuild()
        {
            columns.clear();
            auto chains = ParallelRack::getChains (rack);

            for (auto& c : chains)
                addAndMakeVisible (columns.add (new ChainColumn (rack, c, chains.size() > 1)));

            resized();

            // Grow the window to fit new chains / plugins.
            if (auto* w = findParentComponentOfClass<juce::DocumentWindow>())
            {
                auto ideal = getIdealSize();

                if (ideal.x > getWidth() || ideal.y > getHeight())
                    w->setContentComponentSize (juce::jmax (ideal.x, getWidth()), juce::jmax (ideal.y, getHeight()));
            }

            repaint();
        }

        void timerCallback() override
        {
            for (auto* c : columns)
                c->refreshValues();
        }

        void handleAsyncUpdate() override   { rebuild(); }

        // Structure only -- fader moves must not rebuild the sliders being dragged.
        static bool isStructural (const juce::Identifier& id)
        {
            return id == chainID || id == orderID || id == nameID || id == mutedID || id == te::IDs::enabled;
        }

        void valueTreePropertyChanged (juce::ValueTree&, const juce::Identifier& id) override
        {
            if (isStructural (id))
                triggerAsyncUpdate();
        }

        void valueTreeChildAdded (juce::ValueTree&, juce::ValueTree& child) override
        {
            if (child.hasType (te::IDs::PLUGININSTANCE))
                triggerAsyncUpdate();
        }

        void valueTreeChildRemoved (juce::ValueTree&, juce::ValueTree& child, int) override
        {
            if (child.hasType (te::IDs::PLUGININSTANCE))
                triggerAsyncUpdate();
        }
    };

    //==============================================================================
    class RackWindow : public juce::DocumentWindow,
                       private juce::Timer
    {
    public:
        RackWindow (te::Plugin& p, te::RackType& rack)
            : DocumentWindow (title (p), PT::panelBg, DocumentWindow::closeButton), plugin (p), view (rack)
        {
            setUsingNativeTitleBar (true);
            setContentNonOwned (&view, false);
            auto ideal = view.getIdealSize();
            setContentComponentSize (ideal.x, ideal.y);
            setResizable (true, false);

            if (plugin.windowState->lastWindowBounds)
                setBoundsConstrained (plugin.windowState->lastWindowBounds->withSize (getWidth(), getHeight()));
            else
                setBoundsConstrained (getLocalBounds() + plugin.windowState->choosePositionForPluginWindow());

            startTimerHz (4);
        }

        ~RackWindow() override   { clearContentComponent(); }

        void moved() override
        {
            plugin.windowState->lastWindowBounds = getBounds();
        }

        void closeButtonPressed() override   { plugin.windowState->closeWindowExplicitly(); }

    private:
        te::Plugin& plugin;
        RackView view;

        static juce::String title (te::Plugin& p)
        {
            auto name = p.getName();
            return p.getOwnerTrack() != nullptr ? p.getOwnerTrack()->getName() + " - " + name : name;
        }

        void timerCallback() override
        {
            auto shouldFloat = juce::Process::isForegroundProcess();

            if (shouldFloat != isAlwaysOnTop())
                setAlwaysOnTop (shouldFloat);
        }
    };
}

std::unique_ptr<juce::Component> ParallelRack::createWindow (te::Plugin& p)
{
    auto* rack = getRackType (p);

    if (rack == nullptr)
        return {};

    auto w = std::make_unique<RackWindow> (p, *rack);
    w->setVisible (true);
    w->toFront (true);
    return w;
}
