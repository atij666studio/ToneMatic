#pragma once

#include <JuceHeader.h>

// Reaper's action list: every command the app has, by name, each with any
// number of keyboard shortcuts. The defaults are PT's keys where PT has
// them; the user can change any of them (Window > Actions & Shortcuts),
// and only the changes are saved -- so new defaults still arrive with
// updates for everything the user hasn't touched.
class ActionList
{
public:
    struct Action
    {
        juce::String id, category, name;
        juce::Array<juce::KeyPress> defaultKeys;
        std::function<void()> run;
    };

    void add (const juce::String& id, const juce::String& category, const juce::String& name,
              juce::Array<juce::KeyPress> defaultKeys, std::function<void()> run)
    {
        actions.push_back ({ id, category, name, defaultKeys, std::move (run) });
    }

    const std::vector<Action>& getAll() const noexcept   { return actions; }

    // Drops every action whose id starts with this (the Scripts, when rescanned).
    void removeWithPrefix (const juce::String& prefix)
    {
        actions.erase (std::remove_if (actions.begin(), actions.end(), [&prefix] (const Action& a) { return a.id.startsWith (prefix); }),
                       actions.end());
    }

    const Action* find (const juce::String& id) const
    {
        for (auto& a : actions)
            if (a.id == id)
                return &a;

        return nullptr;
    }

    juce::Array<juce::KeyPress> getKeys (const juce::String& id) const
    {
        if (auto it = overrides.find (id); it != overrides.end())
            return it->second;

        if (auto* a = find (id))
            return a->defaultKeys;

        return {};
    }

    juce::String getKeysDescription (const juce::String& id) const
    {
        juce::StringArray s;

        for (auto& k : getKeys (id))
            s.add (k.getTextDescriptionWithIcons());

        return s.joinIntoString (", ");
    }

    // The action a key is bound to, if any.
    const Action* findForKey (const juce::KeyPress& key) const
    {
        for (auto& a : actions)
            for (auto& k : getKeys (a.id))
                if (k == key)
                    return &a;

        return nullptr;
    }

    bool perform (const juce::KeyPress& key) const
    {
        if (auto* a = findForKey (key))
        {
            if (beforeRun) beforeRun (*a);
            a->run();
            return true;
        }

        return false;
    }

    bool run (const juce::String& id) const
    {
        if (auto* a = find (id))
        {
            if (beforeRun) beforeRun (*a);
            a->run();
            return true;
        }

        return false;
    }

    // Binds the key to the action (taking it off any other action first).
    void assign (const juce::String& id, const juce::KeyPress& key)
    {
        for (auto& a : actions)
        {
            auto keys = getKeys (a.id);

            if (a.id != id && keys.contains (key))
            {
                keys.removeAllInstancesOf (key);
                setKeys (a.id, keys);
            }
        }

        auto keys = getKeys (id);
        keys.addIfNotAlreadyThere (key);
        setKeys (id, keys);
    }

    void setKeys (const juce::String& id, const juce::Array<juce::KeyPress>& keys)
    {
        auto* a = find (id);

        if (a != nullptr && keys == a->defaultKeys)
            overrides.erase (id);
        else
            overrides[id] = keys;

        if (onChanged) onChanged();
    }

    void resetAll()
    {
        overrides.clear();
        if (onChanged) onChanged();
    }

    // Saved as <KEYMAP><ACTION id="..." keys="ctrl + S; F5"/></KEYMAP>, only
    // for actions whose keys differ from their defaults.
    juce::String toString() const
    {
        juce::XmlElement xml ("KEYMAP");

        for (auto& [id, keys] : overrides)
        {
            juce::StringArray s;

            for (auto& k : keys)
                s.add (k.getTextDescription());

            auto* e = xml.createNewChildElement ("ACTION");
            e->setAttribute ("id", id);
            e->setAttribute ("keys", s.joinIntoString ("; "));
        }

        return xml.toString (juce::XmlElement::TextFormat().singleLine());
    }

    void restoreFromString (const juce::String& text)
    {
        overrides.clear();

        if (auto xml = juce::parseXML (text))
        {
            for (auto* e : xml->getChildWithTagNameIterator ("ACTION"))
            {
                juce::Array<juce::KeyPress> keys;

                for (auto& d : juce::StringArray::fromTokens (e->getStringAttribute ("keys"), ";", {}))
                    if (auto k = juce::KeyPress::createFromDescription (d.trim()); k.isValid())
                        keys.add (k);

                overrides[e->getStringAttribute ("id")] = keys;
            }
        }
    }

    std::function<void()> onChanged;

    // Called just before any action runs (the app names the undo step
    // after the action, so Undo History reads "Nudge Clip Later" etc.).
    std::function<void (const Action&)> beforeRun;

private:
    std::vector<Action> actions;
    std::map<juce::String, juce::Array<juce::KeyPress>> overrides;
};
