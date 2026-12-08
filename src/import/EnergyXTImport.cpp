#include "EnergyXTImport.h"

namespace
{
    constexpr double ticksPerBeat = 960.0;

    struct Chunk
    {
        juce::String name;
        const uint8_t* data = nullptr;
        size_t size = 0;
    };

    struct Reader
    {
        const uint8_t* p;
        size_t size, pos = 0;

        bool canRead (size_t n) const   { return pos + n <= size; }

        uint32_t u32()
        {
            uint32_t v = (uint32_t) p[pos] | ((uint32_t) p[pos + 1] << 8) | ((uint32_t) p[pos + 2] << 16) | ((uint32_t) p[pos + 3] << 24);
            pos += 4;
            return v;
        }

        int32_t i32()   { return (int32_t) u32(); }

        float f32()
        {
            auto v = u32();
            float f;
            std::memcpy (&f, &v, 4);
            return f;
        }
    };

    int32_t readInt (const uint8_t* p)   { Reader r { p, 4 }; return r.i32(); }
    float readFloat (const uint8_t* p)   { Reader r { p, 4 }; return r.f32(); }

    // A run of (u32 nameLength, name, u32 dataLength, data) chunks that has
    // to cover the buffer exactly -- otherwise it isn't a chunk list.
    bool parseChunks (const uint8_t* data, size_t size, std::vector<Chunk>& out)
    {
        out.clear();
        Reader r { data, size };

        while (r.pos < size)
        {
            if (! r.canRead (4)) return false;
            auto n = r.u32();

            if (n == 0 || n > 64 || ! r.canRead (n)) return false;

            juce::String name;

            for (uint32_t i = 0; i < n; ++i)
            {
                auto c = data[r.pos + i];
                if (c < 32 || c >= 127) return false;
                name += (juce::juce_wchar) c;
            }

            r.pos += n;

            if (! r.canRead (4)) return false;
            auto m = r.u32();

            if (! r.canRead (m)) return false;

            out.push_back ({ name, data + r.pos, m });
            r.pos += m;
        }

        return ! out.empty();
    }

    const Chunk* find (const std::vector<Chunk>& chunks, const char* name)
    {
        for (auto& c : chunks)
            if (c.name == name)
                return &c;

        return nullptr;
    }

    // A component ("comp2"): an 11-byte header, its name, a few more bytes,
    // then its own chunk list. Finds where that list starts.
    bool parseComponent (const Chunk& comp, juce::String& name, std::vector<Chunk>& chunks)
    {
        if (comp.size < 15)
            return false;

        auto nameLength = (size_t) readInt (comp.data + 11);

        if (nameLength > 64 || 15 + nameLength > comp.size)
            return false;

        name = juce::String::fromUTF8 ((const char*) comp.data + 15, (int) nameLength);

        for (size_t k = 15 + nameLength; k < juce::jmin (comp.size, (size_t) 15 + nameLength + 64); ++k)
            if (parseChunks (comp.data + k, comp.size - k, chunks))
                return true;

        return false;
    }

    struct Note { int64_t tick; int pitch, velocity; int64_t length; };

    // "mevents": count, then 13-byte events: delta ticks, a byte, status,
    // data1, data2, a byte, duration ticks. Only notes are kept.
    std::vector<Note> readMidiEvents (const Chunk& c)
    {
        std::vector<Note> notes;

        if (c.size < 4)
            return notes;

        Reader r { c.data, c.size };
        auto count = r.u32();
        int64_t tick = 0;

        for (uint32_t i = 0; i < count && r.canRead (13); ++i)
        {
            tick += r.i32();
            r.pos += 1;
            auto status = c.data[r.pos], d1 = c.data[r.pos + 1], d2 = c.data[r.pos + 2];
            r.pos += 4; // status, data1, data2, a byte
            auto duration = r.i32();

            if ((status & 0xf0) == 0x90 && d2 > 0)
                notes.push_back ({ tick, d1, d2, juce::jmax (1, duration) });
        }

        return notes;
    }

    juce::File findSample (const juce::String& storedPath, const juce::File& audioDir, const juce::File& projectDir)
    {
        auto fileName = storedPath.replaceCharacter ('\\', '/').fromLastOccurrenceOf ("/", false, false);

        for (auto f : { audioDir.getChildFile (fileName), projectDir.getChildFile (fileName), juce::File (storedPath) })
            if (juce::File::isAbsolutePath (f.getFullPathName()) && f.existsAsFile())
                return f;

        return audioDir.getChildFile (fileName); // offline, but where it should be
    }
}

juce::String Import::importEnergyXT (const juce::File& file, Project& project)
{
    juce::MemoryBlock block;

    if (! file.loadFileAsData (block) || block.getSize() < 8)
        return "Couldn't read " + file.getFileName() + ".";

    auto* bytes = (const uint8_t*) block.getData();

    if (std::memcmp (bytes + 4, "XTF", 3) != 0)
        return file.getFileName() + " isn't an energyXT project.";

    project.sourceFormat = "energyXT";

    std::vector<Chunk> top;

    if (! parseChunks (bytes + 7, block.getSize() - 7, top))
        return "This energyXT project uses a layout ToneMatic doesn't understand yet -- please send it over so support can be added.";

    if (auto* bpm = find (top, "bpm"); bpm != nullptr && bpm->size == 4)
        project.bpm = readFloat (bpm->data);

    project.timeSigNumerator = 4; // energyXT 2 projects here are 4/4 (no meter found in the file)
    const double secondsPerTick = 60.0 / (project.bpm * ticksPerBeat);

    // Where the recordings live: "<audiodir>" next to the project.
    auto projectDir = file.getParentDirectory();
    auto audioDir = projectDir;

    if (auto* dir = find (top, "audiodir"); dir != nullptr && dir->size > 4)
        audioDir = projectDir.getChildFile (juce::String::fromUTF8 ((const char*) dir->data + 4, juce::jmin ((int) dir->size - 4, readInt (dir->data))));

    // The sample list: count, then (u32 length, path, f32 rate, 5 bytes).
    struct Sample { juce::File file; double rate = 44100.0; };
    std::vector<Sample> samples;

    if (auto* s = find (top, "samples2"); s != nullptr && s->size >= 4)
    {
        Reader r { s->data, s->size };
        auto count = r.u32();

        for (uint32_t i = 0; i < count && r.canRead (4); ++i)
        {
            auto length = r.u32();

            if (! r.canRead (length + 9))
                break;

            // NUL-terminated within its length.
            auto* text = (const char*) s->data + r.pos;
            size_t textLength = 0;

            while (textLength < length && text[textLength] != 0)
                ++textLength;

            auto path = juce::String::fromUTF8 (text, (int) textLength);
            r.pos += length;
            auto rate = r.f32();
            r.pos += 5;
            samples.push_back ({ findSample (path, audioDir, projectDir), rate > 1000.0f ? (double) rate : 44100.0 });
        }
    }

    // Components: the Sequencer holds the arrangement; the rest are the
    // modular graph (I/O, plugins), reported by name.
    std::vector<Chunk> sequencer;
    juce::StringArray plugins;

    for (auto& c : top)
    {
        if (c.name != "comp2")
            continue;

        juce::String name;
        std::vector<Chunk> chunks;

        if (! parseComponent (c, name, chunks))
            continue;

        if (name == "Sequencer")
            sequencer = std::move (chunks);
        else if (name != "energy" && ! name.startsWith ("MIDI ") && ! name.startsWith ("Audio "))
            plugins.add (name);
    }

    if (sequencer.empty())
        return "Couldn't find the arrangement (Sequencer) in " + file.getFileName() + ".";

    // Track names, in order.
    for (auto& c : sequencer)
        if (c.name == "track" && c.size >= 12)
        {
            auto length = juce::jmin ((int) c.size - 12, readInt (c.data + 8));
            Track t;
            t.name = juce::String::fromUTF8 ((const char*) c.data + 12, juce::jmax (0, length));
            project.tracks.push_back (std::move (t));
        }

    // Parts: the pattern pool comes before the first "ptrack"; after the
    // k-th "ptrack" they belong to track k-1.
    struct Part { int kind = 0; int link = -1; int64_t start = 0, offset = 0, length = 0; std::vector<Note> notes; };
    std::vector<Part> pool;
    int group = -1;
    Part* current = nullptr;
    Track* currentTrack = nullptr;
    int unknownParts = 0, missingPatterns = 0;

    auto finishPart = [&]
    {
        if (current == nullptr || currentTrack == nullptr)
            return;

        // A linked MIDI part plays its pool pattern's notes.
        const std::vector<Note>* notes = &current->notes;

        if (current->kind == 1 && current->link >= 0)
        {
            if (current->link < (int) pool.size())
                notes = &pool[(size_t) current->link].notes;
            else
                ++missingPatterns;
        }

        Clip clip;
        clip.isMidi = true;
        clip.name = currentTrack->name;
        clip.startSeconds = (double) current->start * secondsPerTick;
        clip.lengthSeconds = (double) current->length * secondsPerTick;

        for (auto& n : *notes)
        {
            auto at = n.tick + current->offset;

            if (at < 0 || at >= current->length)
                continue;

            clip.notes.push_back ({ n.pitch, (double) at / ticksPerBeat,
                                    (double) juce::jmin (n.length, current->length - at) / ticksPerBeat, n.velocity });
        }

        currentTrack->clips.push_back (std::move (clip));
    };

    // The MIDI part being read (its notes arrive in the following
    // "mevents"), and the audio part whose "aevents" are next.
    Part midiPart;
    bool haveMidiPart = false;
    int64_t audioPartStart = 0, audioPartLength = 0;

    auto flushMidi = [&]
    {
        if (haveMidiPart)
        {
            current = &midiPart;
            finishPart();
            haveMidiPart = false;
            current = nullptr;
        }
    };

    for (auto& c : sequencer)
    {
        if (c.name == "ptrack")
        {
            flushMidi();
            ++group;
            currentTrack = juce::isPositiveAndBelow (group, (int) project.tracks.size()) ? &project.tracks[(size_t) group] : nullptr;
            continue;
        }

        if (c.name == "part" && c.size >= 19)
        {
            flushMidi();

            Part part;
            part.start = readInt (c.data + 7);
            part.offset = readInt (c.data + 11);
            part.length = readInt (c.data + 15);
            const bool isMidi = c.data[1] == 0x01, isAudio = c.data[1] == 0x02;
            const bool linked = c.data[2] == 0x01;

            if (group < 0)
            {
                pool.push_back (part); // notes follow in "mevents"
                continue;
            }

            if (isMidi)
            {
                midiPart = part;
                midiPart.kind = linked ? 1 : 0;
                midiPart.link = linked ? readInt (c.data + 3) : -1;
                haveMidiPart = true;
            }
            else if (isAudio)
            {
                audioPartStart = part.start;
                audioPartLength = part.length;
            }
            else
            {
                ++unknownParts;
            }

            continue;
        }

        if (c.name == "mevents")
        {
            if (group < 0 && ! pool.empty())
                pool.back().notes = readMidiEvents (c);
            else if (haveMidiPart)
                midiPart.notes = readMidiEvents (c);

            continue;
        }

        if (c.name == "aevents" && currentTrack != nullptr && c.size >= 4)
        {
            // count, then 51-byte events: time ticks (4), a byte, sample
            // index (4), gain (f32), 6 bytes, source start/end in samples, ...
            Reader r { c.data, c.size };
            auto count = r.u32();

            for (uint32_t i = 0; i < count && r.canRead (51); ++i)
            {
                auto eventStart = r.pos;
                auto time = r.i32();
                r.pos += 1;
                auto sampleIndex = r.i32();
                auto gain = r.f32();
                r.pos += 6;
                auto sourceStart = r.i32();
                auto sourceEnd = r.i32();
                r.pos = eventStart + 51;

                if (! juce::isPositiveAndBelow (sampleIndex, (int) samples.size()))
                    continue;

                auto& sample = samples[(size_t) sampleIndex];
                Clip clip;
                clip.audioFile = sample.file;
                clip.name = sample.file.getFileNameWithoutExtension();
                clip.startSeconds = (double) (audioPartStart + time) * secondsPerTick;
                clip.sourceOffsetSeconds = juce::jmax (0, sourceStart) / sample.rate;
                clip.lengthSeconds = juce::jmin ((double) audioPartLength * secondsPerTick,
                                                 juce::jmax (0, sourceEnd - sourceStart) / sample.rate);
                clip.gainDb = gain > 0.0f ? juce::Decibels::gainToDecibels (gain) : -100.0f;
                currentTrack->clips.push_back (std::move (clip));
            }
        }
    }

    flushMidi();

    // Tracks that ended up empty (energyXT keeps unused ones) are dropped.
    project.tracks.erase (std::remove_if (project.tracks.begin(), project.tracks.end(),
                                          [] (const Track& t) { return t.clips.empty(); }),
                          project.tracks.end());

    // What played the MIDI: energyXT's instruments are graph components, not on
    // the tracks; with one kind of instrument (seven EZdrummers, say) it's
    // what every MIDI track played -- the builder then finds it installed, or
    // a stand-in for it.
    {
        juce::StringArray kinds;

        for (auto& p : plugins)
            kinds.addIfNotAlreadyThere (p.toLowerCase());

        if (kinds.size() == 1)
        {
            for (auto& t : project.tracks)
                if (std::any_of (t.clips.begin(), t.clips.end(), [] (auto& c) { return c.isMidi; }))
                    t.instrument = plugins[0];

            project.notes.add ("The MIDI tracks played " + plugins[0] + " (" + juce::String (plugins.size()) + "): they play your installed "
                               "copy if there is one, otherwise a stand-in -- drums get ToneMatic's recorded Drum Kit, with "
                               "EZdrummer's own extra notes mapped.");
            plugins.clear();
        }
    }

    if (! plugins.isEmpty())
        project.notes.add ("Plugins in the project weren't brought across (re-insert them on the matching tracks): "
                           + plugins.joinIntoString (", "));

    project.notes.add ("Mixer levels/pans and energyXT's modular routing aren't imported yet -- tracks come in at 0 dB, centre.");

    if (unknownParts > 0)
        project.notes.add (juce::String (unknownParts) + " parts of a kind ToneMatic doesn't know yet were skipped.");

    if (missingPatterns > 0)
        project.notes.add (juce::String (missingPatterns) + " linked MIDI parts pointed at patterns that weren't in the file.");

    return {};
}
