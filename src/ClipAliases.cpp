#include "ClipAliases.h"

namespace ClipAliases
{
te::Clip* duplicateAsAlias (te::Clip& clip)
{
    auto* track = clip.getClipTrack();

    if (track == nullptr)
        return nullptr;

    auto& edit = clip.edit;
    edit.getUndoManager().beginNewTransaction ("Duplicate as Alias");

    if (! clip.isLinked())
        clip.setLinkGroupID (juce::Uuid().toString());

    auto state = clip.state.createCopy();
    te::EditItemID::remapIDs (state, nullptr, edit);
    auto* copy = track->insertClipWithState (state);

    if (copy != nullptr)
    {
        copy->setStart (clip.getPosition().getEnd(), false, true);
        copy->setLinkGroupID (clip.getLinkGroupID());
    }

    return copy;
}

void makeIndependent (te::Clip& clip)
{
    clip.edit.getUndoManager().beginNewTransaction ("Make Clip Independent");
    const auto group = clip.getLinkGroupID();
    clip.setLinkGroupID ({});

    // The last one left in a group isn't an alias any more either.
    auto rest = clip.edit.findClipsInLinkGroup (group);

    if (rest.size() == 1)
        rest.getFirst()->setLinkGroupID ({});
}

int countInGroup (te::Clip& clip)
{
    return clip.isLinked() ? clip.edit.findClipsInLinkGroup (clip.getLinkGroupID()).size() : 0;
}

//==============================================================================
Sync::Sync (te::Edit& e) : edit (e), state (e.state)
{
    state.addListener (this);
}

Sync::~Sync()
{
    cancelPendingUpdate();
    state.removeListener (this);
}

void Sync::changedUnder (juce::ValueTree v)
{
    if (copying)
        return;

    // Up to the clip the change is in (if it's in one that's an alias).
    for (; v.isValid(); v = v.getParent())
    {
        if (v.hasProperty (te::IDs::linkID) && v[te::IDs::linkID].toString().isNotEmpty() && v.hasProperty (te::IDs::id))
        {
            dirty.insert (te::EditItemID::fromVar (v[te::IDs::id]));
            triggerAsyncUpdate();
            return;
        }

        if (v.hasType (te::IDs::TRACK) || v.hasType (te::IDs::EDIT))
            return;
    }
}

void Sync::handleAsyncUpdate()
{
    auto changed = std::move (dirty);
    dirty.clear();
    const juce::ScopedValueSetter<bool> guard (copying, true);

    for (auto id : changed)
    {
        auto* source = te::findClipForID (edit, id);

        if (source == nullptr || ! source->isLinked())
            continue;

        for (auto* other : edit.findClipsInLinkGroup (source->getLinkGroupID()))
            if (other != source && typeid (*other) == typeid (*source))
                other->cloneFrom (source);
    }
}
}
