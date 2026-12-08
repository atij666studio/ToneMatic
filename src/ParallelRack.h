#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Parallel FX racks (Reaper's parallel FX chains, energyXT's modular
// routing, Logic's split chains): one insert holding several chains of
// plugins side by side, each fed the insert's input and summed at its
// output. A chain with no plugins is a dry path -- so parallel
// compression, wet/dry reverb, multi-amp blends or a clean + distorted
// split are one insert.
//
// Built on Tracktion's racks: the insert is a RackInstance of a RackType;
// every chain ends in a volume/pan plugin (its fader) and the rack's
// connections are rebuilt from the chains whenever they change. Chains are
// tagged on each plugin's PLUGININSTANCE node (chain index, order, and on
// the fader the chain's name and mute), so they're saved with the session
// and every change is undoable. Clicking the insert opens the rack window.
namespace ParallelRack
{
    struct Chain
    {
        int index = 0;
        juce::String name;
        bool muted = false;
        te::VolumeAndPanPlugin* fader = nullptr;
        juce::Array<te::Plugin*> plugins;   // in signal order, without the fader
    };

    // A new rack with a dry chain and one empty chain, as an insert to put
    // on a track (not yet on one).
    te::Plugin::Ptr create (te::Edit&);

    // The rack a ToneMatic parallel rack insert plays, or nullptr if the
    // plugin isn't one.
    te::RackType* getRackType (te::Plugin&);

    std::vector<Chain> getChains (te::RackType&);

    void addChain (te::RackType&, const juce::String& name);
    void removeChain (te::RackType&, int chainIndex);
    void renameChain (te::RackType&, int chainIndex, const juce::String& name);
    void setChainMuted (te::RackType&, int chainIndex, bool muted);

    // Adds a plugin at the end of a chain (before its fader).
    void addPlugin (te::RackType&, int chainIndex, te::Plugin::Ptr);
    void removePlugin (te::RackType&, te::Plugin&);
    void movePlugin (te::RackType&, te::Plugin&, int delta); // within its chain

    // Re-wires the rack from its chains: input -> each chain's plugins ->
    // its fader -> output (muted chains left unconnected).
    void rebuildConnections (te::RackType&);

    // The window shown for a parallel rack insert (owned by the plugin's
    // window state, like every plugin window).
    std::unique_ptr<juce::Component> createWindow (te::Plugin& rackInstance);
}
