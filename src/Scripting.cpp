#include "Scripting.h"
#include "Actions.h"
#include "EngineHelpers.h"
#include "PluginHosting.h"
#include "MidiFxPlugins.h"

extern "C"
{
   #include "lua.h"
   #include "lauxlib.h"
   #include "lualib.h"
}

namespace Scripting
{
namespace
{
    Context& ctx (lua_State* L)
    {
        lua_getfield (L, LUA_REGISTRYINDEX, "tonematic.context");
        auto* c = static_cast<Context*> (lua_touserdata (L, -1));
        lua_pop (L, 1);
        return *c;
    }

    juce::String* logOf (lua_State* L)
    {
        lua_getfield (L, LUA_REGISTRYINDEX, "tonematic.log");
        auto* l = static_cast<juce::String*> (lua_touserdata (L, -1));
        lua_pop (L, 1);
        return l;
    }

    te::Edit& editOf (lua_State* L)
    {
        auto* e = ctx (L).edit;

        if (e == nullptr)
            luaL_error (L, "no session is open");

        return *e;
    }

    // The session's tracks as scripts count them: audio and MIDI tracks, top to bottom, from 1.
    te::AudioTrack& trackArg (lua_State* L, int arg)
    {
        auto tracks = te::getAudioTracks (editOf (L));
        const auto i = (int) luaL_checkinteger (L, arg);

        if (i < 1 || i > tracks.size())
            luaL_error (L, "no track %d (there are %d)", i, tracks.size());

        return *tracks[i - 1];
    }

    int numberOf (te::Edit& edit, te::Track& t)   { return te::getAudioTracks (edit).indexOf (dynamic_cast<te::AudioTrack*> (&t)) + 1; }

    int l_action (lua_State* L)
    {
        const juce::String id (luaL_checkstring (L, 1));
        auto* actions = ctx (L).actions;
        lua_pushboolean (L, actions != nullptr && actions->run (id));
        return 1;
    }

    int l_message (lua_State* L)
    {
        if (ctx (L).status) ctx (L).status (luaL_checkstring (L, 1));
        return 0;
    }

    int l_print (lua_State* L)
    {
        juce::String line;

        for (int i = 1; i <= lua_gettop (L); ++i)
        {
            line << (i > 1 ? " " : "") << luaL_tolstring (L, i, nullptr);
            lua_pop (L, 1);   // (the string luaL_tolstring pushed)
        }

        if (auto* log = logOf (L)) *log << line << juce::newLine;
        if (ctx (L).status) ctx (L).status (line);
        return 0;
    }

    int l_tracks (lua_State* L)   { lua_pushinteger (L, te::getAudioTracks (editOf (L)).size()); return 1; }

    int l_name (lua_State* L)     { lua_pushstring (L, trackArg (L, 1).getName().toRawUTF8()); return 1; }
    int l_setName (lua_State* L)  { trackArg (L, 1).setName (luaL_checkstring (L, 2)); return 0; }

    int l_volume (lua_State* L)
    {
        auto vp = trackArg (L, 1).getVolumePlugin();
        lua_pushnumber (L, vp != nullptr ? vp->getVolumeDb() : 0.0);
        return 1;
    }

    int l_setVolume (lua_State* L)
    {
        // The saved value directly (the parameter alone writes it back later, outside the script's
        // undo step), then the parameter, so reading it back gives the new value at once.
        if (auto vp = trackArg (L, 1).getVolumePlugin())
        {
            const float db = (float) juce::jlimit (-100.0, 12.0, luaL_checknumber (L, 2));
            vp->volume = te::decibelsToVolumeFaderPosition (db);
            vp->setVolumeDb (db);
        }

        return 0;
    }

    int l_pan (lua_State* L)
    {
        auto vp = trackArg (L, 1).getVolumePlugin();
        lua_pushnumber (L, vp != nullptr ? vp->getPan() : 0.0);
        return 1;
    }

    int l_setPan (lua_State* L)
    {
        if (auto vp = trackArg (L, 1).getVolumePlugin())
        {
            const float p = (float) juce::jlimit (-1.0, 1.0, luaL_checknumber (L, 2));
            vp->pan = p;
            vp->setPan (p);
        }

        return 0;
    }

    int l_mute (lua_State* L)
    {
        auto& t = trackArg (L, 1);

        if (lua_gettop (L) >= 2)
            t.setMute (lua_toboolean (L, 2));

        lua_pushboolean (L, t.isMuted (false));
        return 1;
    }

    int l_solo (lua_State* L)
    {
        auto& t = trackArg (L, 1);

        if (lua_gettop (L) >= 2)
            t.setSolo (lua_toboolean (L, 2));

        lua_pushboolean (L, t.isSolo (false));
        return 1;
    }

    int l_addTrack (lua_State* L)
    {
        auto& edit = editOf (L);
        auto* t = AtijEngine::getOrAddAudioTrack (edit, (int) te::getAudioTracks (edit).size());

        if (t == nullptr)
            return luaL_error (L, "couldn't add a track");

        if (lua_gettop (L) >= 1)
            t->setName (luaL_checkstring (L, 1));

        lua_pushinteger (L, numberOf (edit, *t));
        return 1;
    }

    int l_selected (lua_State* L)
    {
        auto& edit = editOf (L);
        lua_newtable (L);
        int n = 0;

        if (ctx (L).selectedTracks)
            for (auto* t : ctx (L).selectedTracks())
                if (auto num = numberOf (edit, *t); num > 0)
                {
                    lua_pushinteger (L, num);
                    lua_rawseti (L, -2, ++n);
                }

        return 1;
    }

    te::Clip& clipArg (lua_State* L, te::AudioTrack& t, int arg)
    {
        const auto c = (int) luaL_checkinteger (L, arg);
        auto clips = t.getClips();

        if (c < 1 || c > clips.size())
            luaL_error (L, "no clip %d on that track (it has %d)", c, clips.size());

        return *clips[c - 1];
    }

    int l_clips (lua_State* L)   { lua_pushinteger (L, trackArg (L, 1).getClips().size()); return 1; }

    int l_clip (lua_State* L)
    {
        auto& c = clipArg (L, trackArg (L, 1), 2);
        lua_newtable (L);
        lua_pushstring (L, c.getName().toRawUTF8());                       lua_setfield (L, -2, "name");
        lua_pushnumber (L, c.getPosition().getStart().inSeconds());        lua_setfield (L, -2, "start");
        lua_pushnumber (L, c.getPosition().getLength().inSeconds());       lua_setfield (L, -2, "length");
        lua_pushboolean (L, dynamic_cast<te::MidiClip*> (&c) != nullptr);  lua_setfield (L, -2, "midi");
        return 1;
    }

    int l_addNote (lua_State* L)
    {
        auto* midi = dynamic_cast<te::MidiClip*> (&clipArg (L, trackArg (L, 1), 2));

        if (midi == nullptr)
            return luaL_error (L, "that clip isn't a MIDI clip");

        midi->getSequence().addNote ((int) juce::jlimit (0LL, 127LL, (long long) luaL_checkinteger (L, 3)),
                                     te::BeatPosition::fromBeats (luaL_checknumber (L, 4)),
                                     te::BeatDuration::fromBeats (juce::jmax (0.01, luaL_optnumber (L, 5, 1.0))),
                                     (int) juce::jlimit (1LL, 127LL, (long long) luaL_optinteger (L, 6, 100)), 0, &midi->edit.getUndoManager());
        return 0;
    }

    int l_play (lua_State* L)          { editOf (L).getTransport().play (false); return 0; }
    int l_stop (lua_State* L)          { editOf (L).getTransport().stop (false, false); return 0; }
    int l_position (lua_State* L)      { lua_pushnumber (L, editOf (L).getTransport().getPosition().inSeconds()); return 1; }
    int l_setPosition (lua_State* L)   { editOf (L).getTransport().setPosition (te::TimePosition::fromSeconds (juce::jmax (0.0, luaL_checknumber (L, 1)))); return 0; }
    int l_tempo (lua_State* L)         { lua_pushnumber (L, editOf (L).tempoSequence.getTempoAt (te::TimePosition()).getBpm()); return 1; }

    int l_setTempo (lua_State* L)
    {
        editOf (L).tempoSequence.getTempos()[0]->setBpm (juce::jlimit (20.0, 400.0, luaL_checknumber (L, 1)));
        return 0;
    }


    //==============================================================================
    // Plugins: a track's inserts, numbered from 1 in signal order (the chain list's order).
    te::Plugin& fxArg (lua_State* L, te::AudioTrack& t, int arg)
    {
        auto inserts = PluginHosting::getInserts (t);
        const auto f = (int) luaL_checkinteger (L, arg);

        if (f < 1 || f > inserts.size())
            luaL_error (L, "no plugin %d on that track (it has %d)", f, inserts.size());

        return *inserts[f - 1];
    }

    te::AutomatableParameter& paramArg (lua_State* L, te::Plugin& p, int arg)
    {
        auto params = p.getAutomatableParameters();

        // By number (from 1) or by name.
        if (lua_type (L, arg) == LUA_TSTRING)
        {
            const juce::String name (lua_tostring (L, arg));

            for (auto* param : params)
                if (param->getParameterName().equalsIgnoreCase (name) || param->paramID.equalsIgnoreCase (name))
                    return *param;

            luaL_error (L, "%s has no parameter \"%s\"", p.getName().toRawUTF8(), name.toRawUTF8());
        }

        const auto i = (int) luaL_checkinteger (L, arg);

        if (i < 1 || i > params.size())
            luaL_error (L, "no parameter %d on %s (it has %d)", i, p.getName().toRawUTF8(), params.size());

        return *params[i - 1];
    }

    int l_fxCount (lua_State* L)   { lua_pushinteger (L, PluginHosting::getInserts (trackArg (L, 1)).size()); return 1; }

    int l_fxName (lua_State* L)
    {
        lua_pushstring (L, PluginHosting::getDisplayName (fxArg (L, trackArg (L, 1), 2)).toRawUTF8());
        return 1;
    }

    // addFX (track, name [, position]): a plugin by its name in the Plugin Browser (exact, else the first
    // whose name contains it) or its key ("builtin:...", "aw:Density"...). Returns its number.
    int l_addFX (lua_State* L)
    {
        auto& t = trackArg (L, 1);
        const juce::String wanted (luaL_checkstring (L, 2));
        juce::String key;

        auto catalogue = PluginHosting::getCatalogue (t.edit.engine, true);

        for (auto& e : catalogue)
            if (e.key == wanted || e.name.equalsIgnoreCase (wanted))
                key = e.key;

        if (key.isEmpty())
            for (auto& e : catalogue)
                if (key.isEmpty() && e.name.containsIgnoreCase (wanted))
                    key = e.key;

        if (key.isEmpty())
            return luaL_error (L, "no plugin called \"%s\"", wanted.toRawUTF8());

        auto p = PluginHosting::createFromCatalogue (t.edit, key);

        if (p == nullptr)
            return luaL_error (L, "\"%s\" didn't load", wanted.toRawUTF8());

        auto inserts = PluginHosting::getInserts (t);
        const auto at = (int) luaL_optinteger (L, 3, inserts.size() + 1);
        int index = insertIndexForPlugin (t, *p);

        if (at >= 1 && at <= inserts.size())
            index = t.pluginList.indexOf (inserts[at - 1]);

        t.pluginList.insertPlugin (p, index, nullptr);
        lua_pushinteger (L, PluginHosting::getInserts (t).indexOf (p.get()) + 1);
        return 1;
    }

    int l_removeFX (lua_State* L)
    {
        auto& p = fxArg (L, trackArg (L, 1), 2);
        p.windowState->closeWindowExplicitly();
        p.deleteFromParent();
        return 0;
    }

    int l_fxEnabled (lua_State* L)
    {
        auto& p = fxArg (L, trackArg (L, 1), 2);

        if (lua_gettop (L) >= 3)
            p.setEnabled (lua_toboolean (L, 3));

        lua_pushboolean (L, p.isEnabled());
        return 1;
    }

    int l_moveFX (lua_State* L)
    {
        auto& t = trackArg (L, 1);
        auto& p = fxArg (L, t, 2);
        auto inserts = PluginHosting::getInserts (t);
        const int to = juce::jlimit (1, inserts.size(), (int) luaL_checkinteger (L, 3));
        const int from = inserts.indexOf (&p);

        if (from != to - 1)
        {
            auto parent = p.state.getParent();
            parent.moveChild (parent.indexOf (p.state), parent.indexOf (inserts[to - 1]->state), &t.edit.getUndoManager());
        }

        return 0;
    }

    int l_openFX (lua_State* L)       { fxArg (L, trackArg (L, 1), 2).showWindowExplicitly(); return 0; }

    int l_renameFX (lua_State* L)
    {
        auto& p = fxArg (L, trackArg (L, 1), 2);
        const juce::String name (luaL_optstring (L, 3, ""));

        if (name.isEmpty()) p.state.removeProperty (PluginHosting::customNameProperty, &p.edit.getUndoManager());
        else                p.state.setProperty (PluginHosting::customNameProperty, name, &p.edit.getUndoManager());

        return 0;
    }

    int l_audition (lua_State* L)
    {
        auto& t = trackArg (L, 1);

        if (lua_gettop (L) < 2 || lua_isnil (L, 2))
        {
            PluginHosting::endAudition (t);
            return 0;
        }

        auto& p = fxArg (L, t, 2);

        if (PluginHosting::getAuditioned (t) != &p)
            PluginHosting::toggleAudition (t, p);

        return 0;
    }

    int l_fxParams (lua_State* L)
    {
        auto& p = fxArg (L, trackArg (L, 1), 2);
        lua_newtable (L);
        int n = 0;

        for (auto* param : p.getAutomatableParameters())
        {
            lua_pushstring (L, param->getParameterName().toRawUTF8());
            lua_rawseti (L, -2, ++n);
        }

        return 1;
    }

    // fxParam (track, fx, param [, value]): the parameter's value in its own units (as its range says),
    // set first when a value is given.
    int l_fxParam (lua_State* L)
    {
        auto& param = paramArg (L, fxArg (L, trackArg (L, 1), 2), 3);

        if (lua_gettop (L) >= 4)
        {
            const auto range = param.getValueRange();
            param.parameterChangeGestureBegin();
            param.setParameter (juce::jlimit (range.getStart(), range.getEnd(), (float) luaL_checknumber (L, 4)), juce::sendNotification);
            param.parameterChangeGestureEnd();
        }

        lua_pushnumber (L, param.getCurrentValue());
        return 1;
    }

    int l_fxParamText (lua_State* L)
    {
        auto& param = paramArg (L, fxArg (L, trackArg (L, 1), 2), 3);
        lua_pushstring (L, param.getCurrentValueAsString().toRawUTF8());
        return 1;
    }

    int l_fxParamRange (lua_State* L)
    {
        auto& param = paramArg (L, fxArg (L, trackArg (L, 1), 2), 3);
        lua_pushnumber (L, param.getValueRange().getStart());
        lua_pushnumber (L, param.getValueRange().getEnd());
        return 2;
    }

    // Chains: the .tonechain files the chain window saves (by name, in the FX Chains folder).
    juce::File chainFile (lua_State* L, te::Engine& engine, int arg)
    {
        juce::String name (luaL_checkstring (L, arg));
        return PluginHosting::getChainsFolder (engine).getChildFile (juce::File::createLegalFileName (name.upToLastOccurrenceOf (".tonechain", false, true)) + ".tonechain");
    }

    int l_loadChain (lua_State* L)
    {
        auto& t = trackArg (L, 1);
        auto file = chainFile (L, t.edit.engine, 2);

        if (! file.existsAsFile())
            return luaL_error (L, "no chain \"%s\"", file.getFileNameWithoutExtension().toRawUTF8());

        int added = 0;

        for (auto& state : PluginHosting::readChain (file))
            if (auto p = PluginHosting::pluginFromState (t.edit, state))
            {
                t.pluginList.insertPlugin (p, insertIndexForPlugin (t, *p), nullptr);
                ++added;
            }

        lua_pushinteger (L, added);
        return 1;
    }

    int l_saveChain (lua_State* L)
    {
        auto& t = trackArg (L, 1);
        auto file = chainFile (L, t.edit.engine, 2);
        juce::ValueTree chain ("TONEMATIC_FX_CHAIN");

        for (auto* p : PluginHosting::getInserts (t))
        {
            p->flushPluginStateToValueTree();
            chain.appendChild (p->state.createCopy(), nullptr);
        }

        file.getParentDirectory().createDirectory();

        if (auto xml = chain.createXml())
            xml->writeTo (file);

        return 0;
    }

    //==============================================================================
    // Markers, from 1 in time order.
    juce::Array<te::Clip*> markersOf (te::Edit& edit)
    {
        juce::Array<te::Clip*> markers;

        for (auto* m : edit.getMarkerManager().getMarkers())
            markers.add (m);

        std::sort (markers.begin(), markers.end(), [] (auto* a, auto* b) { return a->getPosition().getStart() < b->getPosition().getStart(); });
        return markers;
    }

    int l_markers (lua_State* L)   { lua_pushinteger (L, markersOf (editOf (L)).size()); return 1; }

    int l_marker (lua_State* L)
    {
        auto markers = markersOf (editOf (L));
        const auto m = (int) luaL_checkinteger (L, 1);

        if (m < 1 || m > markers.size())
            return luaL_error (L, "no marker %d (there are %d)", m, markers.size());

        lua_newtable (L);
        lua_pushstring (L, markers[m - 1]->getName().toRawUTF8());               lua_setfield (L, -2, "name");
        lua_pushnumber (L, markers[m - 1]->getPosition().getStart().inSeconds()); lua_setfield (L, -2, "time");
        return 1;
    }

    int l_addMarker (lua_State* L)
    {
        auto& edit = editOf (L);
        auto marker = edit.getMarkerManager().createMarker (-1, te::TimePosition::fromSeconds (juce::jmax (0.0, luaL_checknumber (L, 1))), {}, nullptr);

        if (marker != nullptr && lua_gettop (L) >= 2)
            marker->setName (luaL_checkstring (L, 2));

        lua_pushinteger (L, marker != nullptr ? markersOf (edit).indexOf (marker.get()) + 1 : 0);
        return 1;
    }

    int l_removeMarker (lua_State* L)
    {
        auto markers = markersOf (editOf (L));
        const auto m = (int) luaL_checkinteger (L, 1);

        if (m < 1 || m > markers.size())
            return luaL_error (L, "no marker %d (there are %d)", m, markers.size());

        markers[m - 1]->removeFromParent();
        return 0;
    }

    //==============================================================================
    // Clips: move, resize, rename, split, delete.
    int l_moveClip (lua_State* L)
    {
        clipArg (L, trackArg (L, 1), 2).setStart (te::TimePosition::fromSeconds (juce::jmax (0.0, luaL_checknumber (L, 3))), false, true);
        return 0;
    }

    int l_setClipLength (lua_State* L)
    {
        clipArg (L, trackArg (L, 1), 2).setLength (te::TimeDuration::fromSeconds (juce::jmax (0.001, luaL_checknumber (L, 3))), true);
        return 0;
    }

    int l_setClipName (lua_State* L)   { clipArg (L, trackArg (L, 1), 2).setName (luaL_checkstring (L, 3)); return 0; }

    int l_splitClip (lua_State* L)
    {
        auto& t = trackArg (L, 1);
        auto& c = clipArg (L, t, 2);
        auto* right = t.splitClip (c, te::TimePosition::fromSeconds (luaL_checknumber (L, 3)));
        lua_pushinteger (L, right != nullptr ? t.getClips().indexOf (right) + 1 : 0);
        return 1;
    }

    int l_deleteClip (lua_State* L)    { clipArg (L, trackArg (L, 1), 2).removeFromParent(); return 0; }

    void addApi (lua_State* L)
    {
        static const luaL_Reg functions[] =
        {
            { "action", l_action }, { "message", l_message }, { "tracks", l_tracks }, { "name", l_name }, { "setName", l_setName },
            { "volume", l_volume }, { "setVolume", l_setVolume }, { "pan", l_pan }, { "setPan", l_setPan }, { "mute", l_mute },
            { "solo", l_solo }, { "addTrack", l_addTrack }, { "selected", l_selected }, { "clips", l_clips }, { "clip", l_clip },
            { "addNote", l_addNote }, { "play", l_play }, { "stop", l_stop }, { "position", l_position }, { "setPosition", l_setPosition },
            { "tempo", l_tempo }, { "setTempo", l_setTempo },
            { "fxCount", l_fxCount }, { "fxName", l_fxName }, { "addFX", l_addFX }, { "removeFX", l_removeFX }, { "fxEnabled", l_fxEnabled },
            { "moveFX", l_moveFX }, { "openFX", l_openFX }, { "renameFX", l_renameFX }, { "audition", l_audition }, { "fxParams", l_fxParams },
            { "fxParam", l_fxParam }, { "fxParamText", l_fxParamText }, { "fxParamRange", l_fxParamRange }, { "loadChain", l_loadChain },
            { "saveChain", l_saveChain }, { "markers", l_markers }, { "marker", l_marker }, { "addMarker", l_addMarker },
            { "removeMarker", l_removeMarker }, { "moveClip", l_moveClip }, { "setClipLength", l_setClipLength },
            { "setClipName", l_setClipName }, { "splitClip", l_splitClip }, { "deleteClip", l_deleteClip }, { nullptr, nullptr }
        };

        luaL_newlib (L, functions);
        lua_setglobal (L, "tm");
        lua_pushcfunction (L, l_print);
        lua_setglobal (L, "print");
    }

    // Stops a runaway script (an endless loop) after ~5 s.
    void watchdog (lua_State* L, lua_Debug*)
    {
        lua_getfield (L, LUA_REGISTRYINDEX, "tonematic.deadline");
        const auto deadline = lua_tonumber (L, -1);
        lua_pop (L, 1);

        if (juce::Time::getMillisecondCounterHiRes() > deadline)
            luaL_error (L, "stopped: the script ran for more than 5 seconds");
    }

    const char* const examples[][2] =
    {
        { "Number the tracks.lua",
          "-- Names every track \"<number> <name>\" (run again to keep renumbering).\n"
          "for i = 1, tm.tracks() do\n"
          "  local name = tm.name(i):gsub(\"^%d+ \", \"\")\n"
          "  tm.setName(i, i .. \" \" .. name)\n"
          "end\n" },
        { "Reset all faders.lua",
          "-- Every track back to 0 dB, centre, not muted or soloed.\n"
          "for i = 1, tm.tracks() do\n"
          "  tm.setVolume(i, 0)\n"
          "  tm.setPan(i, 0)\n"
          "  tm.mute(i, false)\n"
          "  tm.solo(i, false)\n"
          "end\n"
          "tm.message(\"Faders reset on \" .. tm.tracks() .. \" tracks\")\n" },
        { "Add a vocal tracking set.lua",
          "-- Lead, double and two harmony tracks, ready to record.\n"
          "for _, name in ipairs({ \"Lead Vox\", \"Double Vox\", \"Harmony Hi\", \"Harmony Lo\" }) do\n"
          "  tm.addTrack(name)\n"
          "end\n" },
        { "Pull selected tracks down 3 dB.lua",
          "-- The selected tracks 3 dB quieter (select tracks first).\n"
          "for _, i in ipairs(tm.selected()) do\n"
          "  tm.setVolume(i, tm.volume(i) - 3)\n"
          "end\n" },
    };
}

juce::File getScriptsFolder()
{
    auto folder = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("ToneMatic").getChildFile ("Scripts");

    if (! folder.isDirectory())
    {
        folder.createDirectory();

        for (auto& e : examples)
            folder.getChildFile (e[0]).replaceWithText (e[1]);

        folder.getChildFile ("README.txt").replaceWithText (
            "ToneMatic scripts (Lua 5.4). Every .lua file here is an action: Options > Scripts, or give it a shortcut\n"
            "in the Actions window. Each run is one undo step. The API is the table `tm` -- see the examples, or\n"
            "src/Scripting.h in ToneMatic's source for the full list. Options > Scripts > New Custom Action... makes\n"
            "a script that runs existing actions in order.\n");
    }

    return folder;
}

juce::Array<juce::File> getScripts()
{
    auto files = getScriptsFolder().findChildFiles (juce::File::findFiles, false, "*.lua");
    std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b) { return a.getFileName().compareNatural (b.getFileName()) < 0; });
    return files;
}

juce::String run (const juce::String& code, const juce::String& name, Context& context, juce::String* log)
{
    std::unique_ptr<lua_State, decltype (&lua_close)> L (luaL_newstate(), &lua_close);

    if (L == nullptr)
        return "couldn't start Lua";

    // The safe parts of the standard library: no io, os.execute or loading binary modules.
    luaL_requiref (L.get(), "_G", luaopen_base, 1);          lua_pop (L.get(), 1);
    luaL_requiref (L.get(), LUA_STRLIBNAME, luaopen_string, 1); lua_pop (L.get(), 1);
    luaL_requiref (L.get(), LUA_TABLIBNAME, luaopen_table, 1);  lua_pop (L.get(), 1);
    luaL_requiref (L.get(), LUA_MATHLIBNAME, luaopen_math, 1);  lua_pop (L.get(), 1);
    luaL_requiref (L.get(), LUA_UTF8LIBNAME, luaopen_utf8, 1);  lua_pop (L.get(), 1);

    for (auto* unsafe : { "dofile", "loadfile", "load", "require" })
    {
        lua_pushnil (L.get());
        lua_setglobal (L.get(), unsafe);
    }

    juce::String ownLog;
    lua_pushlightuserdata (L.get(), &context);
    lua_setfield (L.get(), LUA_REGISTRYINDEX, "tonematic.context");
    lua_pushlightuserdata (L.get(), log != nullptr ? log : &ownLog);
    lua_setfield (L.get(), LUA_REGISTRYINDEX, "tonematic.log");
    lua_pushnumber (L.get(), juce::Time::getMillisecondCounterHiRes() + 5000.0);
    lua_setfield (L.get(), LUA_REGISTRYINDEX, "tonematic.deadline");
    lua_sethook (L.get(), watchdog, LUA_MASKCOUNT, 10000);
    addApi (L.get());

    if (context.edit != nullptr)
        context.edit->getUndoManager().beginNewTransaction ("Script: " + name);

    const auto utf8 = code.toStdString();

    if (luaL_loadbuffer (L.get(), utf8.data(), utf8.size(), ("=" + name).toRawUTF8()) != LUA_OK
         || lua_pcall (L.get(), 0, 0, 0) != LUA_OK)
    {
        juce::String error (lua_tostring (L.get(), -1));
        return error.isNotEmpty() ? error : juce::String ("the script failed");
    }

    return {};
}

juce::String runFile (const juce::File& file, Context& context, juce::String* log)
{
    if (! file.existsAsFile())
        return "no script " + file.getFullPathName();

    return run (file.loadFileAsString(), file.getFileNameWithoutExtension(), context, log);
}

juce::File makeCustomAction (const juce::String& name, const juce::StringArray& actionIds)
{
    auto file = getScriptsFolder().getNonexistentChildFile (juce::File::createLegalFileName (name), ".lua", false);
    juce::String code;
    code << "-- Custom action: runs these actions in order (made by New Custom Action...)." << juce::newLine;

    for (auto& id : actionIds)
        code << "tm.action(\"" << id << "\")" << juce::newLine;

    file.replaceWithText (code);
    return file;
}
}
