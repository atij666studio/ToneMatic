#include "AbletonImport.h"
#include <map>
#include <set>

namespace
{
    using Xml = juce::XmlElement;

    // "A/B/C" below e.
    const Xml* child (const Xml* e, const juce::String& path)
    {
        for (auto& part : juce::StringArray::fromTokens (path, "/", {}))
        {
            if (e == nullptr)
                return nullptr;

            e = e->getChildByName (part);
        }

        return e;
    }

    juce::String value (const Xml* e, const juce::String& path, const juce::String& fallback = {})
    {
        if (auto* c = child (e, path); c != nullptr && c->hasAttribute ("Value"))
            return c->getStringAttribute ("Value");

        return fallback;
    }

    double number (const Xml* e, const juce::String& path, double fallback = 0.0)
    {
        auto v = value (e, path);
        return v.isEmpty() ? fallback : v.getDoubleValue();
    }

    // The first element called one of `tags`, depth first (e itself included).
    const Xml* findFirst (const Xml* e, const juce::StringArray& tags)
    {
        if (e == nullptr)
            return nullptr;

        if (tags.contains (e->getTagName()))
            return e;

        for (auto* c : e->getChildIterator())
            if (auto* found = findFirst (c, tags))
                return found;

        return nullptr;
    }

    int countDescendants (const Xml* e, const juce::StringArray& tags)
    {
        int n = 0;

        if (e != nullptr)
            for (auto* c : e->getChildIterator())
                n += (tags.contains (c->getTagName()) ? 1 : 0) + countDescendants (c, tags);

        return n;
    }

    double dbFromGain (double gain)    { return gain > 0.0 ? 20.0 * std::log10 (gain) : -100.0; }

    //==============================================================================
    // A parameter: its value is <Manual Value> from Live 9 on; Live 8 keeps
    // it as the first point of the parameter's own arrangement automation.
    // Automation itself: on the parameter (Live 8), or in the owning track's
    // AutomationEnvelopes, matched by the parameter's AutomationTarget id.
    struct Param
    {
        double value = 0.0;
        std::vector<std::pair<double, double>> points; // beat, value (from beat 0)

        // Live ramps linearly from one point to the next (two points at the
        // same time are a jump). A section change drawn as a quick ramp
        // can start a hair before the section's first note.
        double at (double beat) const
        {
            if (points.empty() || beat < points.front().first)
                return points.empty() ? value : points.front().second;

            for (size_t i = 0; i + 1 < points.size(); ++i)
            {
                const auto& [t0, v0] = points[i];
                const auto& [t1, v1] = points[i + 1];

                if (beat >= t0 && beat < t1)
                    return t1 > t0 ? v0 + (v1 - v0) * (beat - t0) / (t1 - t0) : v1;
            }

            return points.back().second;
        }

        bool isAutomated() const
        {
            std::set<double> values;

            for (auto& p : points)
                values.insert (p.second);

            return values.size() > 1;
        }
    };

    double boolOrNumber (const juce::String& s)
    {
        if (s == "true")  return 1.0;
        if (s == "false") return 0.0;
        return s.getDoubleValue();
    }

    Param readParam (const Xml* p, const Xml* owner, double fallback)
    {
        Param result;
        result.value = fallback;

        if (p == nullptr)
            return result;

        auto readPoints = [&result] (const Xml* events)
        {
            if (events != nullptr)
                for (auto* e : events->getChildIterator())
                    result.points.push_back ({ juce::jmax (0.0, e->getDoubleAttribute ("Time")), boolOrNumber (e->getStringAttribute ("Value")) });
        };

        if (auto* manual = p->getChildByName ("Manual"))
        {
            result.value = boolOrNumber (manual->getStringAttribute ("Value"));
        }
        else if (auto* events = child (p, "ArrangerAutomation/Events"))
        {
            if (auto* first = events->getFirstChildElement())
                result.value = boolOrNumber (first->getStringAttribute ("Value"));

            readPoints (events);
        }

        if (result.points.empty() && owner != nullptr)
        {
            if (auto* target = p->getChildByName ("AutomationTarget"))
            {
                const auto id = target->getStringAttribute ("Id");

                if (auto* envelopes = child (owner, "AutomationEnvelopes/Envelopes"))
                    for (auto* env : envelopes->getChildIterator())
                        if (value (env, "EnvelopeTarget/PointeeId") == id)
                            readPoints (child (env, "Automation/Events"));
            }
        }

        std::stable_sort (result.points.begin(), result.points.end(),
                          [] (auto& a, auto& b) { return a.first < b.first; });
        return result;
    }

    //==============================================================================
    // Beats to seconds through the set's tempo (steps; ramps aren't followed).
    struct TempoMap
    {
        std::vector<std::pair<double, double>> changes { { 0.0, 120.0 } }; // beat, bpm

        double seconds (double beat) const
        {
            double s = 0.0;

            for (size_t i = 0; i < changes.size(); ++i)
            {
                const auto from = changes[i].first;
                const auto to = i + 1 < changes.size() ? changes[i + 1].first : beat;

                if (beat <= from)
                    break;

                s += (juce::jmin (beat, to) - from) * 60.0 / changes[i].second;
            }

            return s + juce::jmin (0.0, beat) * 60.0 / changes.front().second;
        }

        double bpmAt (double beat) const
        {
            auto bpm = changes.front().second;

            for (auto& [b, t] : changes)
                if (b <= beat)
                    bpm = t;

            return bpm;
        }
    };

    //==============================================================================
    // Where a set's samples are: the path Live saved (relative to the set,
    // or absolute), else any file of that name in the project folder.
    class SampleFinder
    {
    public:
        explicit SampleFinder (const juce::File& setFile) : setDir (setFile.getParentDirectory()) {}

        juce::File find (const Xml* fileRef)
        {
            if (fileRef == nullptr)
                return {};

            const auto name = value (fileRef, "Name");
            juce::StringArray candidates;

            if (auto* rel = fileRef->getChildByName ("RelativePath"))
            {
                if (rel->hasAttribute ("Value"))
                {
                    candidates.add (rel->getStringAttribute ("Value"));
                }
                else
                {
                    juce::String path;

                    for (auto* el : rel->getChildWithTagNameIterator ("RelativePathElement"))
                        path << el->getStringAttribute ("Dir") << "/";

                    candidates.add (path + name);
                }
            }

            for (auto& c : candidates)
                if (c.isNotEmpty())
                    if (auto f = setDir.getChildFile (c); f.existsAsFile())
                        return f;

            if (auto path = value (fileRef, "Path"); path.isNotEmpty() && juce::File::isAbsolutePath (path))
                if (juce::File f (path); f.existsAsFile())
                    return f;

            if (name.isEmpty())
                return {};

            if (byName.empty())
                for (const auto& entry : juce::RangedDirectoryIterator (setDir, true, "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.ogg"))
                    byName.emplace (entry.getFile().getFileName().toLowerCase(), entry.getFile());

            if (auto it = byName.find (name.toLowerCase()); it != byName.end())
                return it->second;

            return setDir.getChildFile (candidates.isEmpty() ? name : candidates[0]); // offline, by name
        }

    private:
        juce::File setDir;
        std::map<juce::String, juce::File> byName;
    };

    //==============================================================================
    // A clip's content, played from the timeline: Live keeps the visible
    // span on the timeline (CurrentStart..CurrentEnd) and where in the
    // content it starts (LoopStart + StartRelative); a looped clip goes back
    // to LoopStart at LoopEnd. Each piece: timeline beat, content position,
    // length (content units are beats; an unwarped audio clip's seconds are
    // turned into beats by the caller).
    struct Piece { double timeline, content, length; };

    std::vector<Piece> pieces (const Xml* clip, double unitsToBeats)
    {
        const auto cs = number (clip, "CurrentStart", clip->getDoubleAttribute ("Time"));
        const auto ce = number (clip, "CurrentEnd", cs);
        const auto ls = number (clip, "Loop/LoopStart") * unitsToBeats;
        const auto le = number (clip, "Loop/LoopEnd") * unitsToBeats;
        const auto start = ls + number (clip, "Loop/StartRelative") * unitsToBeats;
        const bool looped = value (clip, "Loop/LoopOn") == "true" && le - ls > 1.0e-6;

        std::vector<Piece> out;
        auto remaining = ce - cs;

        if (remaining <= 0.0)
            return out;

        if (! looped)
            return { { cs, start, remaining } };

        auto t = cs, c = start;

        for (int guard = 0; remaining > 1.0e-9 && guard < 100000; ++guard)
        {
            if (c >= le - 1.0e-9)
            {
                c = ls;
                continue;
            }

            const auto piece = juce::jmin (remaining, le - c);
            out.push_back ({ t, c, piece });
            t += piece;
            remaining -= piece;
            c = ls;
        }

        return out;
    }

    struct Note { int key; double time, duration; int velocity; };

    std::vector<Note> clipNotes (const Xml* clip)
    {
        std::vector<Note> notes;

        if (auto* keyTracks = child (clip, "Notes/KeyTracks"))
        {
            for (auto* kt : keyTracks->getChildIterator())
            {
                const auto key = (int) number (kt, "MidiKey", -1);

                if (auto* events = kt->getChildByName ("Notes"); events != nullptr && key >= 0)
                    for (auto* n : events->getChildIterator())
                        if (n->getStringAttribute ("IsEnabled", "true") != "false")
                            notes.push_back ({ key, n->getDoubleAttribute ("Time"), n->getDoubleAttribute ("Duration"),
                                               (int) std::round (n->getDoubleAttribute ("Velocity", 100.0)) });
            }
        }

        return notes;
    }

    //==============================================================================
    // A Drum Rack: each pad's sound(s). A pad holding an Instrument Rack can
    // have several chains (zones of the rack's Chain Selector); `bankAt`
    // says which zone plays at a beat.
    struct DrumRack
    {
        struct Chain { int zoneMin = 0, zoneMax = 127; Import::SamplerSound sound; };
        struct Pad { int note = 60; std::vector<Chain> chains; double selector = 0.0; };

        std::vector<Pad> pads;
        Param bankMacro;        // the automated macro switching the chains, if any
        bool switched = false;  // chains follow bankMacro
        int maxZone = 0;
        juce::StringArray skipped;

        int bankAt (double beat) const
        {
            if (! switched)
                return -1;

            return juce::roundToInt (bankMacro.at (beat) / 127.0 * maxZone);
        }

        const Import::SamplerSound* soundFor (const Pad& pad, int bank) const
        {
            const auto zone = bank >= 0 ? (double) bank : pad.selector;

            for (auto& c : pad.chains)
                if (zone >= c.zoneMin && zone <= c.zoneMax)
                    return &c.sound;

            return pad.chains.size() == 1 && bank < 0 ? &pad.chains.front().sound : nullptr;
        }
    };

    // A Simpler's sample as a sampler sound (its start/end, volume).
    bool readSimpler (const Xml* simpler, SampleFinder& finder, juce::AudioFormatManager& formats, double extraDb,
                      Import::SamplerSound& sound)
    {
        auto* part = findFirst (simpler, { "MultiSamplePart" });
        auto* fileRef = child (part, "SampleRef/FileRef");

        if (fileRef == nullptr)
            return false;

        sound.file = finder.find (fileRef);
        sound.gainDb = (float) (extraDb + readParam (child (simpler, "VolumeAndPan/Volume"), nullptr, 0.0).value
                                + dbFromGain (number (part, "Volume", 1.0)));

        const auto startSample = number (part, "SampleStart");
        const auto endSample = number (part, "SampleEnd");

        if (endSample > startSample)
        {
            if (std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (sound.file)); r != nullptr && r->sampleRate > 0.0)
            {
                sound.startSeconds = startSample / r->sampleRate;
                sound.lengthSeconds = (endSample - startSample) / r->sampleRate;
            }
        }

        return true;
    }

    double chainVolumeDb (const Xml* branch)
    {
        if (auto* mixer = branch->getChildByName ("MixerDevice"))
            return dbFromGain (readParam (mixer->getChildByName ("Volume"), nullptr, 1.0).value);

        return 0.0;
    }

    DrumRack readDrumRack (const Xml* rack, const Xml* track, SampleFinder& finder, juce::AudioFormatManager& formats)
    {
        DrumRack drums;
        bool anyMultiChain = false;

        if (auto* branches = rack->getChildByName ("Branches"))
        {
            for (auto* branch : branches->getChildIterator())
            {
                const auto receiving = value (branch, "BranchInfo/ReceivingNote");

                if (receiving.isEmpty())
                    continue;

                DrumRack::Pad pad;
                pad.note = 128 - receiving.getIntValue(); // Live stores pads upside down
                const auto padDb = chainVolumeDb (branch);
                auto* instrument = findFirst (child (branch, "DeviceChain"), { "OriginalSimpler", "InstrumentGroupDevice", "MultiSampler",
                                                                               "Operator", "InstrumentImpulse", "PluginDevice", "AuPluginDevice" });

                if (instrument == nullptr)
                    continue;

                if (instrument->hasTagName ("OriginalSimpler"))
                {
                    DrumRack::Chain chain;

                    if (readSimpler (instrument, finder, formats, padDb, chain.sound))
                        pad.chains.push_back (chain);
                }
                else if (instrument->hasTagName ("InstrumentGroupDevice"))
                {
                    pad.selector = readParam (instrument->getChildByName ("ChainSelector"), track, 0.0).value;

                    if (auto* chains = instrument->getChildByName ("Branches"))
                    {
                        for (auto* c : chains->getChildIterator())
                        {
                            DrumRack::Chain chain;
                            chain.zoneMin = (int) number (c, "BranchSelectorRange/Min", 0);
                            chain.zoneMax = (int) number (c, "BranchSelectorRange/Max", 127);

                            if (auto* simpler = findFirst (c, { "OriginalSimpler" }))
                                if (readSimpler (simpler, finder, formats, padDb + chainVolumeDb (c), chain.sound))
                                {
                                    drums.maxZone = juce::jmax (drums.maxZone, chain.zoneMax);
                                    pad.chains.push_back (chain);
                                }
                        }
                    }

                    anyMultiChain = anyMultiChain || pad.chains.size() > 1;
                }
                else
                {
                    drums.skipped.addIfNotAlreadyThere (instrument->getTagName());
                }

                if (! pad.chains.empty())
                    drums.pads.push_back (std::move (pad));
            }
        }

        // Pads switching chains together: the one macro that's automated
        // (a Launchpad-style set picking a bank of sounds per section).
        if (anyMultiChain && drums.maxZone > 0)
        {
            for (int i = 0; i < 16; ++i)
            {
                auto* macro = rack->getChildByName ("MacroControls." + juce::String (i));

                if (macro == nullptr)
                    break;

                auto p = readParam (macro, track, 0.0);

                if (p.isAutomated())
                {
                    drums.bankMacro = p;
                    drums.switched = true;
                    break;
                }
            }
        }

        return drums;
    }

    juce::String deviceName (const Xml* d)
    {
        for (auto path : { "PluginDesc/VstPluginInfo/PlugName", "PluginDesc/Vst3PluginInfo/Name", "PluginDesc/AuPluginInfo/Name" })
            if (auto n = value (d, path); n.isNotEmpty())
                return n;

        if (auto n = value (d, "UserName"); n.isNotEmpty())
            return n;

        return d->getTagName();
    }

    // The most common folder among a bank's samples ("intro", "Vocal"...).
    juce::String bankLabel (const std::vector<Import::SamplerSound>& sounds)
    {
        std::map<juce::String, int> folders;

        for (auto& s : sounds)
            ++folders[s.file.getParentDirectory().getFileName()];

        juce::String best;
        int most = 0;

        for (auto& [name, n] : folders)
            if (n > most)
                best = name, most = n;

        return best;
    }
}

//==============================================================================
juce::String Import::importAbleton (const juce::File& file, Project& project)
{
    project.sourceFormat = "Ableton Live";

    juce::FileInputStream in (file);

    if (! in.openedOk())
        return "Couldn't open " + file.getFileName() + ".";

    juce::GZIPDecompressorInputStream gz (&in, false, juce::GZIPDecompressorInputStream::gzipFormat);
    const auto text = gz.readEntireStreamAsString();
    auto doc = juce::XmlDocument::parse (text);

    if (doc == nullptr || ! doc->hasTagName ("Ableton"))
        return file.getFileName() + " doesn't look like an Ableton Live set.";

    auto* set = doc->getChildByName ("LiveSet");

    if (set == nullptr)
        return file.getFileName() + " doesn't look like an Ableton Live set.";

    project.notes.add ("Made with " + doc->getStringAttribute ("Creator", "Ableton Live") + ".");

    // Tempo and time signature, on the master (Live 8: MasterChain).
    auto* masterTrack = set->getChildByName ("MasterTrack");
    auto* masterMixer = child (masterTrack, "DeviceChain/Mixer");

    if (masterMixer == nullptr)
        masterMixer = child (masterTrack, "MasterChain/Mixer");

    TempoMap tempo;
    const auto tempoParam = readParam (child (masterMixer, "Tempo"), masterTrack, 120.0);
    tempo.changes = { { 0.0, tempoParam.value > 10.0 ? tempoParam.value : 120.0 } };

    for (auto& [beat, bpm] : tempoParam.points)
    {
        if (bpm <= 10.0)
            continue;

        if (beat <= 1.0e-9)
            tempo.changes.front().second = bpm;
        else if (std::abs (bpm - tempo.changes.back().second) > 1.0e-6)
            tempo.changes.push_back ({ beat, bpm });
    }

    project.bpm = tempo.changes.front().second;

    for (size_t i = 1; i < tempo.changes.size(); ++i)
        project.tempoChanges.push_back ({ tempo.seconds (tempo.changes[i].first), tempo.changes[i].second, false });

    if (auto sig = readParam (child (masterMixer, "TimeSignature"), nullptr, 201.0).value; sig >= 0.0)
    {
        const auto v = (int) sig; // Live's encoding: numerator - 1 + 99 * log2 (denominator)
        project.timeSigNumerator = v % 99 + 1;
        project.timeSigDenominator = 1 << juce::jlimit (0, 5, v / 99);
    }

    if (auto masterGain = readParam (child (masterMixer, "Volume"), nullptr, 1.0).value; std::abs (dbFromGain (masterGain)) > 0.05)
        project.notes.add ("The master was at " + juce::String (dbFromGain (masterGain), 1) + " dB in Live (ToneMatic's master is left at 0 dB).");

    // Locators become markers.
    if (auto* locators = child (set, "Locators/Locators"))
        for (auto* l : locators->getChildIterator())
            project.markers.push_back ({ value (l, "Name"), tempo.seconds (number (l, "Time")) });

    SampleFinder finder (file);
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();

    struct LiveTrack
    {
        const Xml* xml;
        juce::String id;
        juce::String group;
        bool isGroup = false, isReturn = false;
        std::vector<size_t> made;  // indexes into project.tracks
    };

    std::vector<LiveTrack> liveTracks;

    if (auto* tracks = set->getChildByName ("Tracks"))
        for (auto* t : tracks->getChildIterator())
            liveTracks.push_back ({ t, t->getStringAttribute ("Id"), value (t, "TrackGroupId", "-1"),
                                    t->hasTagName ("GroupTrack"), t->hasTagName ("ReturnTrack"), {} });

    int sessionClips = 0, warpedOffTempo = 0, bankTracks = 0;
    juce::StringArray unsupportedInstruments;
    std::vector<size_t> returns; // live track indexes, in order

    for (size_t li = 0; li < liveTracks.size(); ++li)
    {
        auto& lt = liveTracks[li];
        auto* t = lt.xml;

        if (lt.isReturn)
            returns.push_back (li);

        Track base;
        base.name = value (t, "Name/EffectiveName");

        if (base.name.isEmpty())
            base.name = value (t, "Name/UserName", "Track");

        auto* mixer = child (t, "DeviceChain/Mixer");
        base.volumeDb = (float) dbFromGain (readParam (child (mixer, "Volume"), t, 1.0).value);
        base.pan = (float) readParam (child (mixer, "Pan"), t, 0.0).value;
        base.muted = readParam (child (mixer, "Speaker"), t, 1.0).value < 0.5;
        base.solo = value (mixer, "SoloSink") == "true";

        // Devices: a Drum Rack is rebuilt; the rest are listed.
        const DrumRack* drums = nullptr;
        DrumRack drumRack;

        if (auto* devices = child (t, "DeviceChain/DeviceChain/Devices"))
        {
            for (auto* d : devices->getChildIterator())
            {
                if (d->hasTagName ("DrumGroupDevice") && drums == nullptr)
                {
                    drumRack = readDrumRack (d, t, finder, formats);
                    drums = &drumRack;

                    for (auto& s : drumRack.skipped)
                        unsupportedInstruments.addIfNotAlreadyThere (base.name + ": Drum Rack pads with " + s);

                    continue;
                }

                base.pluginNames.add (deviceName (d));
            }
        }

        if (t->hasTagName ("MidiTrack") && drums == nullptr && ! base.pluginNames.isEmpty())
            unsupportedInstruments.add (base.name + " (" + base.pluginNames[0] + ")");

        sessionClips += countDescendants (child (t, "DeviceChain/MainSequencer/ClipSlotList"), { "AudioClip", "MidiClip" });

        // The tracks this one becomes: one, or one per drum bank.
        std::map<int, Track> outputs; // bank (-1: no banks) -> track

        auto outputFor = [&] (int bank) -> Track&
        {
            auto it = outputs.find (bank);

            if (it == outputs.end())
                it = outputs.emplace (bank, base).first;

            return it->second;
        };

        auto* sequencer = child (t, "DeviceChain/MainSequencer");

        // MIDI clips.
        if (auto* events = child (sequencer, "ClipTimeable/ArrangerAutomation/Events"))
        {
            for (auto* clip : events->getChildWithTagNameIterator ("MidiClip"))
            {
                const auto cs = number (clip, "CurrentStart", clip->getDoubleAttribute ("Time"));
                const auto ce = number (clip, "CurrentEnd", cs);

                if (ce <= cs)
                    continue;

                std::map<int, Clip> perBank;
                const auto notes = clipNotes (clip);

                for (auto& piece : pieces (clip, 1.0))
                {
                    for (auto& n : notes)
                    {
                        if (n.time < piece.content - 1.0e-9 || n.time >= piece.content + piece.length - 1.0e-9)
                            continue;

                        const auto startInClip = piece.timeline - cs + (n.time - piece.content);
                        const auto length = juce::jmin (n.duration, piece.timeline + piece.length - (cs + startInClip));
                        const int bank = drums != nullptr ? drums->bankAt (cs + startInClip) : -1;
                        auto& c = perBank[bank];
                        c.notes.push_back ({ n.key, startInClip, juce::jmax (1.0 / 64.0, length), juce::jlimit (1, 127, n.velocity) });
                    }
                }

                if (perBank.empty())
                    perBank[drums != nullptr ? drums->bankAt (cs) : -1]; // an empty clip still shows

                for (auto& [bank, c] : perBank)
                {
                    c.name = value (clip, "Name", "MIDI");
                    c.isMidi = true;
                    c.startSeconds = tempo.seconds (cs);
                    c.lengthSeconds = tempo.seconds (ce) - c.startSeconds;
                    c.muted = value (clip, "Disabled") == "true";
                    outputFor (bank).clips.push_back (std::move (c));
                }
            }
        }

        // Audio clips.
        if (auto* events = child (sequencer, "Sample/ArrangerAutomation/Events"))
        {
            for (auto* clip : events->getChildWithTagNameIterator ("AudioClip"))
            {
                const auto cs = number (clip, "CurrentStart", clip->getDoubleAttribute ("Time"));
                const bool warped = value (clip, "IsWarped", "true") == "true";
                const auto bpm = tempo.bpmAt (cs);

                // Warp markers: content beat -> seconds in the file.
                std::vector<std::pair<double, double>> markers; // beat, seconds

                if (auto* wm = clip->getChildByName ("WarpMarkers"))
                    for (auto* m : wm->getChildIterator())
                        markers.push_back ({ m->getDoubleAttribute ("BeatTime"), m->getDoubleAttribute ("SecTime") });

                std::sort (markers.begin(), markers.end());

                auto fileSeconds = [&] (double contentBeat)
                {
                    if (! warped)
                        return contentBeat * 60.0 / bpm; // the content was seconds, turned into beats below

                    if (markers.size() >= 2)
                    {
                        size_t i = 0;

                        while (i + 2 < markers.size() && contentBeat > markers[i + 1].first)
                            ++i;

                        auto& [b0, s0] = markers[i];
                        auto& [b1, s1] = markers[i + 1];
                        return b1 > b0 ? s0 + (contentBeat - b0) * (s1 - s0) / (b1 - b0) : s0;
                    }

                    const auto offset = markers.empty() ? 0.0 : markers.front().second - markers.front().first * 60.0 / bpm;
                    return offset + contentBeat * 60.0 / bpm;
                };

                if (warped && markers.size() >= 2)
                {
                    const auto& [b0, s0] = markers.front();
                    const auto& [b1, s1] = markers.back();

                    if (b1 > b0 && s1 > s0 && std::abs ((b1 - b0) * 60.0 / (s1 - s0) / bpm - 1.0) > 0.02)
                        ++warpedOffTempo;
                }

                const auto audio = finder.find (child (clip, "SampleRef/FileRef"));
                const auto gainDb = (float) dbFromGain (number (clip, "SampleVolume", 1.0));

                for (auto& piece : pieces (clip, warped ? 1.0 : bpm / 60.0))
                {
                    Clip c;
                    c.name = value (clip, "Name", audio.getFileNameWithoutExtension());
                    c.audioFile = audio;
                    c.startSeconds = tempo.seconds (piece.timeline);
                    c.lengthSeconds = tempo.seconds (piece.timeline + piece.length) - c.startSeconds;
                    c.sourceOffsetSeconds = juce::jmax (0.0, fileSeconds (piece.content));
                    c.gainDb = gainDb;
                    c.muted = value (clip, "Disabled") == "true";
                    outputFor (-1).clips.push_back (std::move (c));
                }
            }
        }

        if (outputs.empty())
            outputFor (drums != nullptr && drums->switched ? drums->bankAt (0.0) : -1);

        // Each output's instrument: the drum pads it plays.
        for (auto& [bank, track] : outputs)
        {
            if (drums != nullptr)
            {
                for (auto& pad : drums->pads)
                {
                    if (auto* sound = drums->soundFor (pad, bank))
                    {
                        auto s = *sound;
                        s.note = pad.note;
                        track.samplerSounds.push_back (s);
                    }
                }

                if (bank >= 0)
                {
                    const auto label = bankLabel (track.samplerSounds);
                    track.name << " - bank " << bank << (label.isNotEmpty() ? " (" + label + ")" : juce::String());
                    ++bankTracks;
                }
            }

            lt.made.push_back (project.tracks.size());
            project.tracks.push_back (std::move (track));
        }
    }

    // Groups become folders (Track Stacks): a group with tracks in it opens
    // one; the last track inside closes every group it's the last one of.
    auto ancestors = [&] (size_t li)
    {
        std::vector<juce::String> chain;
        auto group = liveTracks[li].group;

        for (int guard = 0; group != "-1" && group.isNotEmpty() && guard < 64; ++guard)
        {
            chain.push_back (group);
            auto it = std::find_if (liveTracks.begin(), liveTracks.end(), [&] (auto& t) { return t.id == group && t.isGroup; });
            group = it != liveTracks.end() ? it->group : juce::String ("-1");
        }

        return chain;
    };

    for (size_t li = 0; li < liveTracks.size(); ++li)
    {
        auto& lt = liveTracks[li];

        if (lt.made.empty())
            continue;

        const bool hasChildren = li + 1 < liveTracks.size() && liveTracks[li + 1].group == lt.id;

        if (lt.isGroup && hasChildren)
        {
            project.tracks[lt.made.front()].folderDepth = 1;
            continue;
        }

        auto mine = ancestors (li);
        auto next = li + 1 < liveTracks.size() ? ancestors (li + 1) : std::vector<juce::String>();

        if (li + 1 < liveTracks.size() && liveTracks[li + 1].isGroup)
            next.insert (next.begin(), liveTracks[li + 1].id);

        int closing = 0;

        for (auto& g : mine)
            if (std::find (next.begin(), next.end(), g) == next.end())
                ++closing;

        project.tracks[lt.made.back()].folderDepth = -closing;
    }

    // Sends to the return tracks (Live lists them in the returns' order).
    for (auto& lt : liveTracks)
    {
        auto* holders = child (lt.xml, "DeviceChain/Mixer/Sends");

        if (holders == nullptr || lt.isReturn)
            continue;

        size_t r = 0;

        for (auto* holder : holders->getChildIterator())
        {
            if (r >= returns.size())
                break;

            const auto gain = readParam (holder->getChildByName ("Send"), lt.xml, 0.0).value;
            auto& ret = liveTracks[returns[r++]];

            if (gain <= 0.000317 || ret.made.empty())
                continue;

            for (auto source : lt.made)
                project.tracks[ret.made.front()].receives.push_back ({ (int) source, (float) dbFromGain (gain), false });
        }
    }

    if (project.tracks.empty())
        return "No tracks found in " + file.getFileName() + ".";

    if (bankTracks > 0)
        project.notes.add ("The Drum Rack switches its pads' sounds with an automated macro (one bank per section): each bank is a "
                           "track of its own here (" + juce::String (bankTracks) + "), playing the notes from the time that bank "
                           "was selected.");

    if (sessionClips > 0)
        project.notes.add (juce::String (sessionClips) + " Session View clip(s) weren't brought across (only the Arrangement is).");

    if (warpedOffTempo > 0)
        project.notes.add (juce::String (warpedOffTempo) + " audio clip(s) were warped to a different tempo in Live; they play "
                           "at their original speed here.");

    for (auto& u : unsupportedInstruments)
        project.notes.add ("Instrument not brought across: " + u + " -- its MIDI is there, silent until you add an instrument.");

    project.notes.add ("Devices (EQs, effects, instruments other than Drum Rack samples) are listed per track but not brought across.");
    return {};
}
