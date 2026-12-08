#pragma once

#include <JuceHeader.h>
#include "EngineHelpers.h"

namespace te = tracktion;

// Reaper's subprojects: another session used as one clip in this one -- a
// song section, a stem bus, a sound-design layer worked on in its own
// session. Track > Insert Session as Subproject bounces that session's mix
// into this session's Audio Files and places it at the playhead on a track
// of its own; double-click the clip to open the session in a new tab. When
// its file has been saved since the bounce, the clip is bounced again on
// coming back to this session's tab (or Track > Update Subprojects).
// The clip remembers its session in tonematicSubproject="<path>" and the
// session file's time when it was bounced.
namespace Subprojects
{
    inline const juce::Identifier sourceProp { "tonematicSubproject" }, renderedProp { "tonematicSubprojectTime" };

    // Bounces a session's mix to a file: "" or the error.
    using Renderer = std::function<juce::String (const juce::File& session, const juce::File& out)>;

    // Opens a subproject's session (a new tab); set by the app.
    inline std::function<void (const juce::File&)>& openHandler()
    {
        static std::function<void (const juce::File&)> f;
        return f;
    }

    inline bool isSubproject (const te::Clip& clip)   { return clip.state.hasProperty (sourceProp); }
    inline juce::File sourceOf (const te::Clip& clip)  { return juce::File (clip.state[sourceProp].toString()); }

    // A new file each bounce ("Verse (subproject 3).wav"): the clip's current one may still be open.
    inline juce::File nextRenderFile (const juce::File& audioFolder, const juce::File& session)
    {
        audioFolder.createDirectory();
        const auto base = session.getFileNameWithoutExtension() + " (subproject";

        for (int n = 1;; ++n)
            if (auto f = audioFolder.getChildFile (base + (n == 1 ? juce::String() : " " + juce::String (n)) + ").wav"); ! f.exists())
                return f;
    }

    inline double lengthOf (te::Engine& engine, const juce::File& wav)
    {
        if (std::unique_ptr<juce::AudioFormatReader> r { engine.getAudioFileFormatManager().readFormatManager.createReaderFor (wav) })
            return (double) r->lengthInSamples / r->sampleRate;

        return 0.0;
    }

    // Bounces `session` and places it at `at` on a new track named after it.
    inline te::Clip* insert (te::Edit& edit, const juce::File& session, te::TimePosition at, const juce::File& audioFolder,
                             const Renderer& render, juce::String& report)
    {
        const auto out = nextRenderFile (audioFolder, session);

        if (auto error = render (session, out); error.isNotEmpty())
        {
            report = error;
            return nullptr;
        }

        const auto length = lengthOf (edit.engine, out);

        if (length <= 0.0)
        {
            report = "The bounce of " + session.getFileName() + " came out empty.";
            return nullptr;
        }

        auto* track = AtijEngine::getOrAddAudioTrack (edit, (int) te::getAudioTracks (edit).size());

        if (track == nullptr)
            return nullptr;

        track->setName (session.getFileNameWithoutExtension());
        auto clip = track->insertWaveClip (session.getFileNameWithoutExtension(), out, { { at, te::TimeDuration::fromSeconds (length) }, {} }, false);

        if (clip == nullptr)
            return nullptr;

        clip->state.setProperty (sourceProp, session.getFullPathName(), nullptr);
        clip->state.setProperty (renderedProp, session.getLastModificationTime().toMilliseconds(), nullptr);
        report = session.getFileNameWithoutExtension() + ": a subproject (" + juce::String (length, 1) + " s) -- double-click it to open the session";
        return clip.get();
    }

    // Bounces again every subproject whose session was saved since; the names of those updated.
    inline juce::StringArray refresh (te::Edit& edit, const juce::File& audioFolder, const Renderer& render)
    {
        juce::StringArray updated;

        for (auto* track : te::getAudioTracks (edit))
            for (auto* c : track->getClips())
            {
                auto* clip = dynamic_cast<te::WaveAudioClip*> (c);

                if (clip == nullptr || ! isSubproject (*clip))
                    continue;

                const auto session = sourceOf (*clip);
                const auto saved = session.getLastModificationTime().toMilliseconds();

                if (! session.existsAsFile() || saved <= (juce::int64) clip->state[renderedProp])
                    continue;

                const auto out = nextRenderFile (audioFolder, session);

                if (render (session, out).isNotEmpty())
                    continue;

                const auto length = lengthOf (edit.engine, out);

                if (length <= 0.0)
                    continue;

                clip->state.setProperty (te::IDs::source, out.getFullPathName(), nullptr);   // (the clip follows its source property)
                clip->setLength (te::TimeDuration::fromSeconds (length), true);
                clip->state.setProperty (renderedProp, saved, nullptr);
                updated.add (session.getFileNameWithoutExtension());
            }

        return updated;
    }
}
