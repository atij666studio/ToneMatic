#pragma once

#include <JuceHeader.h>
#include "AppInfo.h"

namespace te = tracktion;

// Plugin presets, for every kind of plugin (built-in, Airwindows, VST3/AU):
// a preset is the plugin's saved state, in
//   <user app data>/Tonematic/Presets/<plugin name>/<preset>.tonepreset
// (XML: <TONEMATIC_PRESET plugin="..." type="..."><PLUGIN .../></...>).
// Loading one puts those settings on the plugin as a single undo step.
namespace PluginPresets
{
    inline const juce::String extension = ".tonepreset";

    inline juce::File getFolder (te::Plugin& plugin)
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                 .getChildFile (AppInfo::name).getChildFile ("Presets")
                 .getChildFile (juce::File::createLegalFileName (plugin.getName()));
    }

    inline juce::Array<juce::File> getPresets (te::Plugin& plugin)
    {
        auto files = getFolder (plugin).findChildFiles (juce::File::findFiles, false, "*" + extension);
        files.sort();
        return files;
    }

    // The plugin's settings, without the parts that belong to this instance
    // (its ID, its automation, its window).
    inline juce::ValueTree captureState (te::Plugin& plugin)
    {
        plugin.flushPluginStateToValueTree();
        auto state = plugin.state.createCopy();

        for (auto id : { te::IDs::id, te::IDs::enabled, te::IDs::windowX, te::IDs::windowY })
            state.removeProperty (id, nullptr);

        for (int i = state.getNumChildren(); --i >= 0;)
            if (state.getChild (i).hasType (te::IDs::AUTOMATIONCURVE) || state.getChild (i).hasType (te::IDs::MODIFIERASSIGNMENTS))
                state.removeChild (i, nullptr);

        return state;
    }

    inline juce::Result save (te::Plugin& plugin, const juce::String& name)
    {
        auto folder = getFolder (plugin);

        if (! folder.createDirectory())
            return juce::Result::fail ("Couldn't create " + folder.getFullPathName());

        juce::ValueTree preset ("TONEMATIC_PRESET", { { "plugin", plugin.getName() }, { "type", plugin.getPluginType() } });
        preset.appendChild (captureState (plugin), nullptr);

        auto file = folder.getChildFile (juce::File::createLegalFileName (name) + extension);

        if (auto xml = preset.createXml(); xml != nullptr && xml->writeTo (file))
            return juce::Result::ok();

        return juce::Result::fail ("Couldn't write " + file.getFullPathName());
    }

    // Puts saved settings (captureState's) on the plugin -- presets, and the
    // plugin window's A/B compare. Part of the caller's undo step.
    inline void applyState (te::Plugin& plugin, const juce::ValueTree& saved)
    {
        auto* um = &plugin.edit.getUndoManager();

        // The settings go into the plugin's own state (so the session saves
        // them), then the plugin reloads itself from them.
        for (int i = 0; i < saved.getNumProperties(); ++i)
        {
            auto name = saved.getPropertyName (i);

            if (name != te::IDs::type)
                plugin.state.setProperty (name, saved.getProperty (name), um);
        }

        plugin.restorePluginStateFromValueTree (saved);

        // ...and the live parameters too (what's heard and what the knobs
        // show), for plugins whose parameters aren't driven by that state.
        for (auto* param : plugin.getAutomatableParameters())
            if (saved.hasProperty (param->paramID))
                param->setParameter ((float) saved[param->paramID], juce::sendNotification);

        plugin.changed();
    }

    inline juce::Result load (te::Plugin& plugin, const juce::File& file)
    {
        auto xml = juce::parseXML (file);

        if (xml == nullptr || ! xml->hasTagName ("TONEMATIC_PRESET"))
            return juce::Result::fail ("Not a ToneMatic preset: " + file.getFileName());

        auto preset = juce::ValueTree::fromXml (*xml);

        if (preset["type"].toString() != plugin.getPluginType())
            return juce::Result::fail ("That preset is for " + preset["plugin"].toString() + ", not " + plugin.getName() + ".");

        applyState (plugin, preset.getChild (0));
        return juce::Result::ok();
    }

}
