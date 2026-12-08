#include "ProjectBuilder.h"
#include "ReaperImport.h"
#include "EnergyXTImport.h"
#include "LogicImport.h"
#include "ProToolsImport.h"
#include "AbletonImport.h"
#include "DawProjectImport.h"
#include "StudioOneImport.h"
#include "FLStudioImport.h"
#include "CubaseImport.h"
#include "../DrumKit.h"
#include "../InstrumentPlayer.h"
#include "../EngineHelpers.h"
#include "../TrackStacks.h"
#include "../Routing.h"

namespace
{
    struct Format
    {
        const char* extensions; // ";"-separated, for matching and the chooser
        Import::Importer importer;
    };

    const std::vector<Format>& formats();

    // A zipped project (FL's "Export > Zipped loop package", a project sent
    // with its audio): unpacked into a folder beside the zip, named after it,
    // then the first project file inside is opened from there.
    juce::String importProjectZip (const juce::File& zipFile, Import::Project& project)
    {
        juce::ZipFile zip (zipFile);
        auto folder = zipFile.getSiblingFile (zipFile.getFileNameWithoutExtension());
        juce::File projectFile;

        for (int i = 0; i < zip.getNumEntries(); ++i)
            if (auto* entry = zip.getEntry (i))
                for (auto& f : formats())
                    for (auto& ext : juce::StringArray::fromTokens (f.extensions, ";", {}))
                        if (ext != "zip" && entry->filename.endsWithIgnoreCase ("." + ext) && projectFile == juce::File())
                            projectFile = folder.getChildFile (entry->filename);

        if (projectFile == juce::File())
            return zipFile.getFileName() + " has no project inside that ToneMatic can open.";

        if (! projectFile.existsAsFile())
            if (auto r = zip.uncompressTo (folder, false); r.failed())
                return "Couldn't unpack " + zipFile.getFileName() + ": " + r.getErrorMessage();

        for (auto& f : formats())
            for (auto& ext : juce::StringArray::fromTokens (f.extensions, ";", {}))
                if (ext != "zip" && projectFile.hasFileExtension (ext))
                {
                    auto error = f.importer (projectFile, project);
                    project.notes.add ("Unpacked to " + folder.getFullPathName() + ".");
                    return error;
                }

        return {};
    }

    const std::vector<Format>& formats()
    {
        static const std::vector<Format> list =
        {
            { "rpp", Import::importReaper },
            { "xt",  Import::importEnergyXT },
            { "fcpxml", Import::importFcpXml },
            { "ptx;ptf;pts", Import::importProTools },
            { "als", Import::importAbleton },
            { "dawproject", Import::importDawProject },
            { "song", Import::importStudioOne },
            { "flp", Import::importFLStudio },
            { "cpr;npr", Import::importCubase },
            { "zip", importProjectZip },
        };

        return list;
    }

    // The original's instrument, if it's installed here: a scanned instrument
    // plugin whose name appears in the track's plugin names or instrument
    // ("Superior Drummer 3", "Serum #2" -> Serum). Names under 5 letters
    // aren't matched (too likely to be a coincidence).
    std::optional<juce::PluginDescription> findInstalledInstrument (te::Engine& engine, const juce::StringArray& names)
    {
        auto squash = [] (const juce::String& t) { return t.toLowerCase().retainCharacters ("abcdefghijklmnopqrstuvwxyz0123456789"); };
        juce::String haystack;

        for (auto& n : names)
            haystack << squash (n) << "|";

        std::optional<juce::PluginDescription> best;

        for (auto& d : engine.getPluginManager().knownPluginList.getTypes())
        {
            const auto name = squash (d.name);

            if (d.isInstrument && name.length() >= 5 && haystack.contains (name) && (! best || name.length() > squash (best->name).length()))
                best = d;
        }

        return best;
    }

    // A MIDI track with nothing to play it: ToneMatic's General MIDI player,
    // with a sound guessed from the track's name and its original
    // instrument's ("Superior Drummer 3" -> drums, "EZbass" -> bass...).
    void addStandInInstrument (te::AudioTrack& track, const juce::String& hint)
    {
        const auto h = hint.toLowerCase();
        auto has = [&h] (std::initializer_list<const char*> words)
        {
            for (auto* w : words)
                if (h.contains (w))
                    return true;

            return false;
        };

        int bank = 0, program = 0;   // Acoustic Grand Piano

        // Drums: ToneMatic's Drum Kit (recorded kits, its notes plus General
        // MIDI's extras; EZdrummer's own extra notes too) rather than the
        // General MIDI set's drums. Metal for Drumkit From Hell grooves.
        if (has ({ "drum", "kit", "perc", "bateria", "beat", "808", "snare", "kick", "ezd", "edf_", "groove" }))
        {
            const bool metal = has ({ "metal", "edf_", "hell", "dfh", "death", "blast", "thrash" });
            const int kit = has ({ "808", "trap", "hip" }) ? 5 : metal ? 2 : DrumKit::numKits - 1;   // (the last: Live Room)

            if (auto plugin = DrumKit::createSampler (track.edit, kit))
            {
                track.pluginList.insertPlugin (plugin, juce::jmax (0, track.pluginList.indexOf (track.getVolumePlugin())), nullptr);

                if (auto* sampler = dynamic_cast<te::SamplerPlugin*> (plugin.get()); sampler != nullptr && has ({ "ezd", "edf_" }))
                    DrumKit::addAliases (*sampler, DrumKit::ezDrummerAliases());

                return;
            }

            bank = 128;
            program = 0;
        }
        else if (has ({ "bass", "baixo" }))                                         program = 33;   // Fingered Bass
        else if (has ({ "guitar", "guitarra", "gtr" }))
            program = has ({ "metal", "dist", "heavy", "hellrazer", "lead", "rock" }) ? 30 : has ({ "clean", "acoustic" }) ? 25 : 29;
        else if (has ({ "organ" }))                                                 program = 16;
        else if (has ({ "string", "violin", "cello" }))                             program = 48;
        else if (has ({ "brass", "trumpet", "horn" }))                              program = 61;
        else if (has ({ "choir", "vox", "vocal", "voz" }))                          program = 52;
        else if (has ({ "pad" }))                                                   program = 89;
        else if (has ({ "synth", "lead", "pluck" }))                                program = 81;
        else if (has ({ "epiano", "e-piano", "rhodes", "wurli" }))                  program = 4;

        auto plugin = track.edit.getPluginCache().createNewPlugin (InstrumentPlayer::xmlTypeName, {});

        if (plugin == nullptr)
            return;

        track.pluginList.insertPlugin (plugin, juce::jmax (0, track.pluginList.indexOf (track.getVolumePlugin())), nullptr);

        if (auto* player = dynamic_cast<InstrumentPlayer*> (plugin.get()))
            player->choosePreset (bank, program);
    }

    // The track's instrument: ToneMatic's sampler (the Drum Kit plugin)
    // holding the imported sounds, each on its own note.
    void addSampler (te::AudioTrack& track, const std::vector<Import::SamplerSound>& sounds, juce::StringArray& notes)
    {
        auto plugin = track.edit.getPluginCache().createNewPlugin (DrumKit::Plugin::xmlTypeName, {});
        auto* sampler = dynamic_cast<te::SamplerPlugin*> (plugin.get());

        if (sampler == nullptr)
            return;

        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        juce::StringArray missing;

        for (auto& s : sounds)
        {
            std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (s.file));

            if (reader == nullptr || reader->sampleRate <= 0.0)
            {
                missing.addIfNotAlreadyThere (s.file.getFileName());
                continue;
            }

            const auto fileLength = (double) reader->lengthInSamples / reader->sampleRate;
            const auto start = juce::jlimit (0.0, fileLength, s.startSeconds);
            const auto length = s.lengthSeconds > 0.0 ? juce::jmin (s.lengthSeconds, fileLength - start) : fileLength - start;

            if (length <= 0.0 || sampler->addSound (s.file.getFullPathName(), s.file.getFileNameWithoutExtension(),
                                                    start, length, s.gainDb).isNotEmpty())
                continue;

            const auto index = sampler->getNumSounds() - 1;
            const auto note = juce::jlimit (0, 127, s.note);
            sampler->setSoundParams (index, note, note, note);
            sampler->setSoundOpenEnded (index, s.oneShot);
        }

        if (! missing.isEmpty())
            notes.add ("\"" + track.getName() + "\": " + juce::String (missing.size()) + " sample(s) not found -- " + missing.joinIntoString (", "));

        if (sampler->getNumSounds() > 0)
            track.pluginList.insertPlugin (plugin, track.pluginList.indexOf (track.getVolumePlugin()), nullptr);
    }
}

//==============================================================================
Import::BeatTempoMap::BeatTempoMap (double startBpm, std::vector<Point> pts)
    : points (std::move (pts))
{
    std::stable_sort (points.begin(), points.end(), [] (const Point& a, const Point& b) { return a.beat < b.beat; });
    points.erase (std::remove_if (points.begin(), points.end(), [] (const Point& p) { return p.bpm <= 10.0 || p.bpm >= 1000.0 || p.beat < 0.0; }),
                  points.end());

    if (points.empty() || points.front().beat > 1.0e-9)
        points.insert (points.begin(), Point { 0.0, juce::jlimit (20.0, 999.0, startBpm), false });

    std::vector<tracktion::tempo::TempoChange> changes;

    for (auto& p : points)
        changes.push_back ({ tracktion::BeatPosition::fromBeats (p.beat), p.bpm, p.rampToNext ? 0.0f : 1.0f });

    sequence = std::make_unique<tracktion::tempo::Sequence> (std::move (changes),
                                                              std::vector<tracktion::tempo::TimeSigChange> { { tracktion::BeatPosition(), 4, 4, false } },
                                                              tracktion::tempo::LengthOfOneBeat::isAlwaysACrotchet);
}

double Import::BeatTempoMap::toSeconds (double beats) const
{
    return sequence->toTime (tracktion::BeatPosition::fromBeats (beats)).inSeconds();
}

double Import::BeatTempoMap::toBeats (double seconds) const
{
    return sequence->toBeats (tracktion::TimePosition::fromSeconds (seconds)).inBeats();
}

void Import::BeatTempoMap::fillProject (Project& project) const
{
    project.bpm = points.front().bpm;
    project.tempoChanges.clear();

    for (size_t i = 0; i < points.size(); ++i)
        if (i == 0 ? points[i].rampToNext : true)
            project.tempoChanges.push_back ({ toSeconds (points[i].beat), points[i].bpm, points[i].rampToNext && i + 1 < points.size(), points[i].beat });
}

namespace
{
    // The beat at which a tempo change has to go so it falls at `seconds`
    // given the changes already in the Edit -- solved against Tracktion's own
    // tempo maths, since a ramp before it moves where `seconds` lands (asking
    // the Edit before the change exists reads the ramp as a steady tempo).
    te::BeatPosition beatForTempoChange (te::Edit& edit, double seconds, double bpm, float curve)
    {
        std::vector<tracktion::tempo::TempoChange> base;
        std::vector<tracktion::tempo::TimeSigChange> sigs;

        for (auto* t : edit.tempoSequence.getTempos())
            base.push_back ({ t->getStartBeat(), t->getBpm(), t->getCurve() });

        for (auto* s : edit.tempoSequence.getTimeSigs())
            sigs.push_back ({ s->startBeatNumber.get(), s->numerator.get(), s->denominator.get(), s->triplets.get() });

        const auto mode = edit.engine.getEngineBehaviour().lengthOfOneBeatDependsOnTimeSignature()
                              ? tracktion::tempo::LengthOfOneBeat::dependsOnTimeSignature
                              : tracktion::tempo::LengthOfOneBeat::isAlwaysACrotchet;

        auto timeOf = [&] (double beat)
        {
            auto changes = base;
            changes.push_back ({ te::BeatPosition::fromBeats (beat), bpm, curve });
            return tracktion::tempo::Sequence (std::move (changes), sigs, mode).toTime (te::BeatPosition::fromBeats (beat)).inSeconds();
        };

        double lo = base.empty() ? 0.0 : base.back().startBeat.inBeats();
        double hi = edit.tempoSequence.toBeats (te::TimePosition::fromSeconds (seconds)).inBeats();

        if (hi <= lo || timeOf (lo) >= seconds)
            return te::BeatPosition::fromBeats (lo);

        for (int guard = 0; timeOf (hi) < seconds && guard < 64; ++guard)
            hi = lo + (hi - lo) * 2.0 + 1.0;

        for (int i = 0; i < 60; ++i)
        {
            const auto mid = 0.5 * (lo + hi);
            (timeOf (mid) < seconds ? lo : hi) = mid;
        }

        // Not the midpoint: a ramp's step count is floor (4 * its length in beats),
        // so time jumps where the length crosses a quarter beat -- and a change at
        // the end of a whole-beat ramp sits exactly on such a jump. Of the two
        // ends, take the one that really lands on `seconds`.
        return te::BeatPosition::fromBeats (std::abs (timeOf (lo) - seconds) < std::abs (timeOf (hi) - seconds) ? lo : hi);
    }

    void addAutomation (te::AutomatableParameter&, const std::vector<Import::AutomationPoint>&, std::function<float (float)>);

    int automatedTracks = 0;

    void applyFaderAutomation (te::VolumeAndPanPlugin& vp, const Import::Track& t)
    {
        if (vp.volParam != nullptr)
            addAutomation (*vp.volParam, t.volumeAutomation,
                           [] (float db) { return te::decibelsToVolumeFaderPosition (juce::jlimit (-100.0f, 6.0f, db)); });

        if (vp.panParam != nullptr)
            addAutomation (*vp.panParam, t.panAutomation, [] (float pan) { return juce::jlimit (-1.0f, 1.0f, pan); });

        if (! t.volumeAutomation.empty() || ! t.panAutomation.empty())
            ++automatedTracks;
    }

    // Writes imported volume / pan breakpoints onto a fader's parameters.
    void addAutomation (te::AutomatableParameter& param, const std::vector<Import::AutomationPoint>& points,
                        std::function<float (float)> toParam)
    {
        if (points.empty())
            return;

        auto& curve = param.getCurve();
        curve.clear (nullptr);

        for (size_t i = 0; i < points.size(); ++i)
        {
            const auto& p = points[i];
            const auto value = toParam (p.value);
            curve.addPoint (te::TimePosition::fromSeconds (juce::jmax (0.0, p.seconds)), value, 0.0f, nullptr);

            // A step: hold the value until just before the next point.
            if (p.hold && i + 1 < points.size() && points[i + 1].seconds - p.seconds > 0.002)
                curve.addPoint (te::TimePosition::fromSeconds (points[i + 1].seconds - 0.001), value, 0.0f, nullptr);
        }
    }
}

juce::String Import::getSupportedWildcard()
{
    juce::StringArray patterns;

    for (auto& f : formats())
        for (auto& ext : juce::StringArray::fromTokens (f.extensions, ";", {}))
            patterns.add ("*." + ext);

    // A Logic project is a folder (.logicx): pick the ProjectData or
    // MetaData.plist inside it.
    patterns.add ("ProjectData");
    patterns.add ("MetaData.plist");

    return patterns.joinIntoString (";");
}

juce::String Import::parseProjectFile (const juce::File& file, Project& project)
{
    if (findLogicPackage (file) != juce::File())
        return importLogicPackage (file, project);

    for (auto& f : formats())
        for (auto& ext : juce::StringArray::fromTokens (f.extensions, ";", {}))
            if (file.hasFileExtension (ext))
            {
                project.name = file.getFileNameWithoutExtension();
                return f.importer (file, project);
            }

    return "ToneMatic can't open " + file.getFileExtension() + " projects yet.";
}

juce::String Import::buildIntoEdit (Project& project, te::Edit& edit)
{
    auto& tempo = edit.tempoSequence;
    automatedTracks = 0;

    if (project.bpm > 10.0 && project.bpm < 1000.0)
        if (auto t = tempo.getTempo (0))
            t->setBpm (project.bpm);

    if (auto sig = tempo.getTimeSig (0))
        sig->setStringTimeSig (juce::String (project.timeSigNumerator) + "/" + juce::String (project.timeSigDenominator));

    // Tempo changes, in order, before any clips go in (clips are placed in
    // seconds, so the tempo map only decides where the bars fall).
    int tempoChanges = 0;

    for (auto& change : project.tempoChanges)
    {
        if (change.bpm <= 10.0 || change.bpm >= 1000.0)
            continue;

        if (change.seconds <= 1.0e-6)
        {
            if (auto t = tempo.getTempo (0))
                t->set (t->getStartBeat(), change.bpm, change.rampToNext ? 0.0f : 1.0f, false);

            continue;
        }

        const auto curve = change.rampToNext ? 0.0f : 1.0f;

        // Its beat as the file gives it, when that's the Edit's beat too (a quarter
        // note); otherwise solved from its time. (The beat is exact: solving it from
        // time after a ramp is only close, since a ramp's time doesn't rise steadily
        // with its length -- Tracktion steps it in whole quarter-beats.)
        const bool beatsAreQuarters = ! edit.engine.getEngineBehaviour().lengthOfOneBeatDependsOnTimeSignature()
                                       || project.timeSigDenominator == 4;
        auto beat = change.quarterNotes >= 0.0 && beatsAreQuarters
                        ? te::BeatPosition::fromBeats (change.quarterNotes)
                        : beatForTempoChange (edit, change.seconds, change.bpm, curve);

        if (auto t = tempo.insertTempo (beat, change.bpm, curve))
            ++tempoChanges;
    }

    // Markers.
    if (! project.markers.empty())
    {
        edit.ensureMarkerTrack();
        auto& mm = edit.getMarkerManager();

        for (auto& m : project.markers)
            if (auto marker = mm.createMarker (mm.getNextUniqueID(), te::TimePosition::fromSeconds (juce::jmax (0.0, m.seconds)), {}, nullptr))
                marker->setName (m.name.isNotEmpty() ? m.name : "Marker");
    }

    // Tracks and clips -- after any tracks the Edit already has (a fresh
    // session has one empty track, which is removed if it stays unused).
    auto existing = te::getAudioTracks (edit);
    te::Track* previous = existing.isEmpty() ? nullptr : existing.getLast();
    int audioClips = 0, midiClips = 0, offline = 0, stacks = 0, sends = 0;

    // Folders become Track Stacks: `parents` is the stack each new track
    // goes into, `previousIn` the last track added at each level.
    std::vector<te::FolderTrack*> parents;
    std::vector<te::Track*> previousIn { previous };
    std::vector<te::Track*> made (project.tracks.size(), nullptr);  // what each imported track became (for sends)
    juce::StringArray notSentToMaster, folderChildrenNotSent;
    std::vector<te::AudioTrack*> keepOutOfStacks; // in a folder but not feeding it: moved out, output off

    for (size_t index = 0; index < project.tracks.size(); ++index)
    {
        auto& t = project.tracks[index];
        auto* parent = parents.empty() ? nullptr : parents.back();
        const te::TrackInsertPoint insertPoint (parent, previousIn.back());

        // A folder: a stack, with the folder's own clips (if any) on a
        // track of their own inside it.
        if (t.folderDepth > 0)
        {
            auto stack = edit.insertNewFolderTrack (insertPoint, nullptr, true);

            if (stack != nullptr)
            {
                stack->setName (t.name.isNotEmpty() ? t.name : "Stack");
                stack->automationMode.setValue (te::AutomationMode::read, nullptr);

                if (auto vp = TrackStacks::getVolumePlugin (*stack))
                {
                    vp->setVolumeDb (juce::jlimit (-100.0f, 6.0f, t.volumeDb));
                    vp->setPan (juce::jlimit (-1.0f, 1.0f, t.pan));
                    applyFaderAutomation (*vp, t);
                    t.volumeAutomation.clear();   // (the stack has them; not its clips' track too)
                    t.panAutomation.clear();
                }

                stack->setMute (t.muted);
                stack->setSolo (t.solo);
                made[index] = stack.get();
                previousIn.back() = stack.get();
                parents.push_back (stack.get());
                previousIn.push_back (nullptr);
                ++stacks;

                if (! t.pluginNames.isEmpty())
                    project.notes.add ("\"" + t.name + "\" had plugins that weren't brought across: " + t.pluginNames.joinIntoString (", "));

                if (t.clips.empty())
                    continue;

                // Its clips go on a track inside it.
                t.name << " (clips)";
                t.pluginNames.clear();
                t.volumeDb = 0.0f;
                t.pan = 0.0f;
                t.folderDepth = 0;
            }
        }

        parent = parents.empty() ? nullptr : parents.back();
        auto newTrack = edit.insertNewAudioTrack (te::TrackInsertPoint (parent, previousIn.back()), nullptr);

        if (newTrack == nullptr)
            continue;

        auto* track = newTrack.get();
        previousIn.back() = track;

        if (made[index] == nullptr)
            made[index] = track;

        track->setName (t.name.isNotEmpty() ? t.name : "Track");

        if (auto vp = track->getVolumePlugin())
        {
            vp->setVolumeDb (juce::jlimit (-100.0f, 6.0f, t.volumeDb));
            vp->setPan (juce::jlimit (-1.0f, 1.0f, t.pan));
            applyFaderAutomation (*vp, t);
        }

        track->setMute (t.muted);
        track->setSolo (t.solo);

        if (! t.samplerSounds.empty())
            addSampler (*track, t.samplerSounds, project.notes);
        else if (std::any_of (t.clips.begin(), t.clips.end(), [] (auto& c) { return c.isMidi; }))
        {
            auto names = t.pluginNames;
            names.add (t.instrument);

            if (auto desc = findInstalledInstrument (edit.engine, names))
            {
                auto plugin = edit.getPluginCache().createNewPlugin (te::ExternalPlugin::xmlTypeName, *desc);

                if (plugin != nullptr)
                {
                    track->pluginList.insertPlugin (plugin, juce::jmax (0, track->pluginList.indexOf (track->getVolumePlugin())), nullptr);
                    project.notes.add ("\"" + t.name + "\" plays your installed " + desc->name + " (at its default sound -- the original's preset can't be read)");
                    auto squash = [] (const juce::String& x) { return x.toLowerCase().retainCharacters ("abcdefghijklmnopqrstuvwxyz0123456789"); };

                    for (int i = t.pluginNames.size(); --i >= 0;)   // "Dexed #2" is this one too
                        if (squash (t.pluginNames[i]).contains (squash (desc->name)))
                            t.pluginNames.remove (i);
                }
                else
                {
                    addStandInInstrument (*track, t.name + " " + t.instrument);
                }
            }
            else
            {
                addStandInInstrument (*track, t.name + " " + t.instrument);
            }
        }

        if (! t.toMaster)
        {
            if (parent == nullptr)
            {
                track->getOutput().setOutputToNone();
                notSentToMaster.add (track->getName());
            }
            else
            {
                folderChildrenNotSent.add (track->getName());
                keepOutOfStacks.push_back (track);
            }
        }

        // The last child of one or more folders: back out of them.
        for (int close = t.folderDepth; close < 0 && ! parents.empty(); ++close)
        {
            parents.pop_back();
            previousIn.pop_back();
        }

        for (auto& c : t.clips)
        {
            if (c.lengthSeconds <= 0.0)
                continue;

            const auto start = te::TimePosition::fromSeconds (juce::jmax (0.0, c.startSeconds));
            const auto end = start + te::TimeDuration::fromSeconds (c.lengthSeconds);

            if (c.isMidi)
            {
                if (auto clip = track->insertMIDIClip (c.name.isNotEmpty() ? c.name : "MIDI", { start, end }, nullptr))
                {
                    auto& seq = clip->getSequence();

                    for (auto& n : c.notes)
                        seq.addNote (juce::jlimit (0, 127, n.pitch), te::BeatPosition::fromBeats (juce::jmax (0.0, n.startBeats)),
                                     te::BeatDuration::fromBeats (juce::jmax (1.0 / 64.0, n.lengthBeats)),
                                     juce::jlimit (1, 127, n.velocity), 0, nullptr);

                    clip->setMuted (c.muted);
                    ++midiClips;
                }

                continue;
            }

            if (! c.audioFile.existsAsFile())
                ++offline;

            te::ClipPosition position { { start, end }, te::TimeDuration::fromSeconds (juce::jmax (0.0, c.sourceOffsetSeconds)) };
            auto name = c.name.isNotEmpty() ? c.name : c.audioFile.getFileNameWithoutExtension();

            if (auto clip = track->insertWaveClip (name, c.audioFile, position, false))
            {
                // Exactly as in the original: no stretching to the tempo,
                // even for files tagged as loops (a "180 BPM" drum loop came
                // in stretched to the session's 120).
                clip->setAutoTempo (false);
                clip->setAutoPitch (false);
                clip->setPosition (position);
                clip->setGainDB (juce::jlimit (-60.0f, 24.0f, c.gainDb));

                if (c.fadeInSeconds > 0.0)  clip->setFadeIn (te::TimeDuration::fromSeconds (juce::jmin (c.fadeInSeconds, c.lengthSeconds)));
                if (c.fadeOutSeconds > 0.0) clip->setFadeOut (te::TimeDuration::fromSeconds (juce::jmin (c.fadeOutSeconds, c.lengthSeconds)));

                clip->setMuted (c.muted);
                ++audioClips;
            }
        }

        if (! t.pluginNames.isEmpty())
            project.notes.add ("\"" + track->getName() + "\" had plugins that weren't brought across: " + t.pluginNames.joinIntoString (", "));
    }

    // Sends (receives in Reaper's terms), now that every track exists.
    for (size_t index = 0; index < project.tracks.size(); ++index)
    {
        for (auto& r : project.tracks[index].receives)
        {
            if (! juce::isPositiveAndBelow (r.sourceTrack, (int) made.size()))
                continue;

            auto* source = made[(size_t) r.sourceTrack];
            auto* dest = made[index];

            if (source == nullptr || dest == nullptr || source == dest || Routing::feeds (*dest, *source))
                continue;

            if (auto* plugin = Routing::addSend (*source, *dest, r.preFader))
            {
                if (auto* send = dynamic_cast<te::AuxSendPlugin*> (plugin))
                    send->setGainDb (juce::jlimit (-100.0f, 6.0f, r.levelDb));

                ++sends;
            }
        }
    }

    // Outputs into another track (a bus), now that every track exists.
    juce::StringArray outputsNotRouted;

    for (size_t index = 0; index < project.tracks.size(); ++index)
    {
        const auto to = project.tracks[index].outputTo;

        if (! juce::isPositiveAndBelow (to, (int) made.size()))
            continue;

        auto* source = made[index];
        auto* dest = dynamic_cast<te::AudioTrack*> (made[(size_t) to]);

        if (source == nullptr || dest == nullptr || source == dest || Routing::feeds (*dest, *source))
        {
            if (source != nullptr)
                outputsNotRouted.add (source->getName());

            continue;
        }

        Routing::setOutput (*source, dest, false);
    }

    if (! outputsNotRouted.isEmpty())
        project.notes.add ("Couldn't route these outputs to their bus (it's a folder, or it would loop): "
                           + outputsNotRouted.joinIntoString (", ") + " -- they go to the master.");

    Routing::syncReceiveBusNames (edit);

    // A stack plays everything inside it, so a folder child that didn't
    // feed its folder (a DI only feeding an amp track, say) moves just
    // outside the stack, its output off -- heard only through its sends.
    for (auto* t : keepOutOfStacks)
    {
        while (TrackStacks::getStack (*t) != nullptr)
            TrackStacks::removeFromStack (*t);

        t->getOutput().setOutputToNone();
    }

    if (! notSentToMaster.isEmpty())
        project.notes.add ("Not sent to the master (as in the original): " + notSentToMaster.joinIntoString (", ")
                           + " -- they're heard only through their sends.");

    if (! folderChildrenNotSent.isEmpty())
        project.notes.add ("Kept out of their folder as in the original (moved just outside its Track Stack, heard only "
                           "through their sends): " + folderChildrenNotSent.joinIntoString (", "));

    // Drop the fresh session's empty starter track(s), now that the
    // imported ones are there.
    if (! project.tracks.empty())
        for (auto* t : existing)
            if (t->getClips().isEmpty())
                edit.deleteTrack (t);

    AtijEngine::freezeTrackNames (edit);

    juce::String summary;
    summary << (int) project.tracks.size() << " tracks, " << audioClips << " audio clips, " << midiClips << " MIDI clips, "
            << (int) project.markers.size() << " markers; tempo " << juce::String (project.bpm, 2) << " bpm"
            << (tempoChanges > 0 ? " with " + juce::String (tempoChanges) + " tempo change(s)" : juce::String()) << ", "
            << project.timeSigNumerator << "/" << project.timeSigDenominator << ".";

    if (stacks > 0 || sends > 0)
        summary << "\n" << stacks << " folder(s) as Track Stacks, " << sends << " send(s).";

    if (automatedTracks > 0)
        summary << "\nVolume / pan automation on " << automatedTracks << " track(s).";

    if (offline > 0)
        project.notes.add (juce::String (offline) + " audio clips point at files that weren't found -- they show as offline.");

    return summary;
}
