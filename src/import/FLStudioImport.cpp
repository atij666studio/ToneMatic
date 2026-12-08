#include "FLStudioImport.h"

// FL Studio .flp (checked on the user's Cymatics projects, FL 11; event ids as
// documented by the PyFLP project):
//   "FLhd" u32 6, i16 format, u16 channels, u16 PPQ; "FLdt" u32 size, events:
//   id < 64: 1 byte, < 128: u16, < 192: u32, else a varint length + data.
//   156 tempo x 1000 (66: tempo, older), 17 / 18 time signature, 199 version;
//   64 a new channel (its index), 21 its type (0 sampler, 2 plugin, 4 audio
//   clip, 5 automation), 192 / 203 its name, 201 its plugin, 196 its sample;
//   65 a new pattern, 193 its name, 224 its notes (24 bytes each: u32 position,
//   u16 flags, u16 channel, u32 length, u16 key, u16 group, u8 fine pitch, u8,
//   u8 release, u8 MIDI channel, u8 pan, u8 velocity, u8 x, u8 y);
//   238 a new playlist track, 239 its name; 233 the playlist: items of 32
//   bytes (FL 21+: 60) -- u32 position, u16 pattern base (20480), u16 index
//   (>= base: pattern index - base, else a channel), u32 length, u16 track
//   (counted from the bottom: 198 - index, or 499 - with 500 tracks), u16
//   group, u16, u16 flags, u32, f32 start / f32 end offset (audio: ms into
//   the source; -1 = none). Positions and lengths in ticks (PPQ per beat).
// Levels: 22 a channel's mixer insert, 219 its levels (i32 pan 0..12800,
//   centre 6400; i32 volume 0..12800, default 10000); 225 the mixer's
//   parameters, 12 bytes each (u32, u8 id, u8, u16 insert << 6 | slot, i32
//   value; id 192 volume 0..16000, 12800 = 0 dB; 193 pan -6400..6400).
//   Insert 0 is the master.
namespace
{
    struct Event { int id; juce::uint32 value; juce::MemoryBlock data; };

    std::vector<Event> readEvents (const juce::MemoryBlock& file, int& ppq, juce::String& error)
    {
        std::vector<Event> events;
        auto* d = (const juce::uint8*) file.getData();
        const size_t size = file.getSize();

        if (size < 22 || std::memcmp (d, "FLhd", 4) != 0)
        {
            error = "This isn't an FL Studio project.";
            return events;
        }

        const auto headerLength = juce::ByteOrder::littleEndianInt (d + 4);
        ppq = juce::jmax (1, (int) juce::ByteOrder::littleEndianShort (d + 12));
        size_t p = 8 + headerLength;

        if (p + 8 > size || std::memcmp (d + p, "FLdt", 4) != 0)
        {
            error = "The project's data is missing.";
            return events;
        }

        p += 8;

        while (p < size)
        {
            Event e;
            e.id = d[p++];

            if (e.id < 64)        { if (p + 1 > size) break; e.value = d[p]; p += 1; }
            else if (e.id < 128)  { if (p + 2 > size) break; e.value = juce::ByteOrder::littleEndianShort (d + p); p += 2; }
            else if (e.id < 192)  { if (p + 4 > size) break; e.value = juce::ByteOrder::littleEndianInt (d + p); p += 4; }
            else
            {
                size_t length = 0;
                int shift = 0;

                while (p < size)
                {
                    const auto b = d[p++];
                    length |= (size_t) (b & 0x7f) << shift;
                    shift += 7;
                    if ((b & 0x80) == 0 || shift > 28) break;
                }

                length = juce::jmin (length, size - p);
                e.value = (juce::uint32) length;
                e.data.append (d + p, length);
                p += length;
            }

            events.push_back (std::move (e));
        }

        return events;
    }

    // FL writes UTF-16 text from 11.5 on, single-byte before.
    juce::String text (const juce::MemoryBlock& data)
    {
        auto* b = (const char*) data.getData();
        const auto size = data.getSize();

        if (size >= 2 && b[1] == 0)
        {
            juce::String s;
            for (size_t i = 0; i + 1 < size; i += 2)
            {
                const auto c = (juce::juce_wchar) ((juce::uint8) b[i] | ((juce::uint8) b[i + 1] << 8));
                if (c == 0) break;
                s += c;
            }
            return s.trim();
        }

        size_t n = 0;
        while (n < size && b[n] != 0) ++n;
        return juce::String::createStringFromData (b, (int) n).trim();
    }

    struct Channel { int type = -1; juce::String name, plugin, sample; int volume = 10000, pan = 6400, insert = 0; };
    struct Insert { int volume = 12800, pan = 0; };

    // FL's volume laws, fitted to what it shows: a channel at 100% is 0 dB
    // (its default 78% about -5.2 dB); a mixer fader at 12800 is 0 dB, full
    // up +5.6 dB.
    float channelDb (int v)  { return v <= 0 ? -100.0f : (float) (2.43 * 20.0 * std::log10 (v / 12800.0)); }
    float faderDb (int v)    { return v <= 0 ? -100.0f : (float) (2.89 * 20.0 * std::log10 (v / 12800.0)); }
    struct Note { juce::uint32 position, length; int channel, key, velocity; };
    struct Pattern { juce::String name; std::vector<Note> notes; };
    struct Item { juce::uint32 position, length; int index, track; float startOffset, endOffset; };

    // A sample FL saved by path ("%FLStudioData%\Patches\...\Kick.wav"): beside
    // the project (its zip's folder) by name, else where it was.
    juce::File findSample (const juce::String& path, const juce::File& projectFolder, juce::StringArray& missing)
    {
        const auto name = path.fromLastOccurrenceOf ("\\", false, false).fromLastOccurrenceOf ("/", false, false);

        if (name.isEmpty())
            return {};

        if (auto beside = projectFolder.getChildFile (name); beside.existsAsFile())
            return beside;

        for (auto& f : projectFolder.findChildFiles (juce::File::findFiles, true, name))
            return f;

        auto expanded = path.replace ("%USERPROFILE%", juce::File::getSpecialLocation (juce::File::userHomeDirectory).getFullPathName());

        if (juce::File::isAbsolutePath (expanded) && juce::File (expanded).existsAsFile())
            return juce::File (expanded);

        missing.addIfNotAlreadyThere (name);
        return projectFolder.getChildFile (name);
    }
}

juce::String Import::importFLStudio (const juce::File& file, Project& project)
{
    juce::MemoryBlock data;

    if (! file.loadFileAsData (data))
        return "Couldn't read " + file.getFileName() + ".";

    int ppq = 96;
    juce::String error;
    const auto events = readEvents (data, ppq, error);

    if (error.isNotEmpty())
        return error;

    project.name = file.getFileNameWithoutExtension();
    project.sourceFormat = "FL Studio";

    std::map<int, Channel> channels;
    std::map<int, Insert> inserts;
    std::map<int, Pattern> patterns;
    std::map<int, juce::String> trackNames;
    juce::MemoryBlock playlist;
    int channel = -1, pattern = -1, track = -1, version = 0;
    double bpm = 0.0;

    for (auto& e : events)
    {
        switch (e.id)
        {
            case 199:  version = text (e.data).getIntValue(); project.sourceFormat << " " << text (e.data); break;
            case 156:  bpm = e.value / 1000.0; break;
            case 66:   if (bpm <= 0.0) bpm = e.value; break;
            case 17:   project.timeSigNumerator = juce::jlimit (1, 32, (int) e.value); break;
            case 18:   project.timeSigDenominator = juce::jlimit (1, 32, (int) e.value); break;
            case 64:   channel = (int) e.value; channels[channel]; break;
            case 21:   if (channel >= 0) channels[channel].type = (int) e.value; break;
            case 192:  if (channel >= 0 && channels[channel].name.isEmpty()) channels[channel].name = text (e.data); break;
            case 203:  if (channel >= 0) channels[channel].name = text (e.data); break;
            case 201:  if (channel >= 0) channels[channel].plugin = text (e.data); break;
            case 196:  if (channel >= 0) channels[channel].sample = text (e.data); break;
            case 65:   pattern = (int) e.value; patterns[pattern]; break;
            case 193:  if (pattern >= 0) patterns[pattern].name = text (e.data); break;
            case 238:  ++track; break;
            case 239:  trackNames[juce::jmax (0, track)] = text (e.data); break;
            case 233:  playlist = e.data; break;
            case 22:   if (channel >= 0) channels[channel].insert = juce::jmax (0, (int) (juce::int8) e.value); break;

            case 219:
                if (channel >= 0 && e.data.getSize() >= 8)
                {
                    auto* b = (const juce::uint8*) e.data.getData();
                    channels[channel].pan = (int) juce::ByteOrder::littleEndianInt (b);
                    channels[channel].volume = (int) juce::ByteOrder::littleEndianInt (b + 4);
                }
                break;

            case 225:
            {
                auto* b = (const juce::uint8*) e.data.getData();

                for (size_t i = 0; i + 12 <= e.data.getSize(); i += 12)
                {
                    const int insert = (juce::ByteOrder::littleEndianShort (b + i + 6) >> 6) & 0x7f;
                    const int value = (int) juce::ByteOrder::littleEndianInt (b + i + 8);

                    if (b[i + 4] == 192)  inserts[insert].volume = value;
                    if (b[i + 4] == 193)  inserts[insert].pan = value;
                }
                break;
            }

            case 224:
                if (pattern >= 0)
                {
                    auto* b = (const juce::uint8*) e.data.getData();

                    for (size_t i = 0; i + 24 <= e.data.getSize(); i += 24)
                        patterns[pattern].notes.push_back ({ juce::ByteOrder::littleEndianInt (b + i), juce::ByteOrder::littleEndianInt (b + i + 8),
                                                             (int) juce::ByteOrder::littleEndianShort (b + i + 6),
                                                             (int) juce::ByteOrder::littleEndianShort (b + i + 12), (int) b[i + 21] });
                }
                break;

            default: break;
        }
    }

    project.bpm = bpm > 0.0 ? juce::jlimit (10.0, 999.0, bpm) : 140.0;
    const double secondsPerTick = 60.0 / project.bpm / ppq;

    // The playlist's items (FL 21+ writes 60 bytes each).
    const size_t itemSize = version >= 21 && playlist.getSize() % 60 == 0 ? 60 : 32;
    std::vector<Item> items;
    int maxTrackCode = 0;

    for (size_t i = 0; i + itemSize <= playlist.getSize(); i += itemSize)
    {
        auto* b = (const juce::uint8*) playlist.getData() + i;
        Item item;
        item.position = juce::ByteOrder::littleEndianInt (b);
        const int base = juce::ByteOrder::littleEndianShort (b + 4);
        const int index = juce::ByteOrder::littleEndianShort (b + 6);
        item.index = index >= base && base > 0 ? -(index - base) - 1 : index;   // negative: a pattern
        item.length = juce::ByteOrder::littleEndianInt (b + 8);
        item.track = juce::ByteOrder::littleEndianShort (b + 12);
        std::memcpy (&item.startOffset, b + 24, 4);
        std::memcpy (&item.endOffset, b + 28, 4);
        maxTrackCode = juce::jmax (maxTrackCode, item.track);
        items.push_back (item);
    }

    const int lastTrack = maxTrackCode > 198 ? 499 : 198;   // tracks are counted from the bottom
    auto trackName = [&trackNames] (int t) { return trackNames.count (t) && trackNames[t].isNotEmpty() ? trackNames[t] : "Track " + juce::String (t + 1); };

    // Tracks keyed by where they first appear in the playlist (so the
    // session reads top to bottom like FL's): playlist tracks for audio,
    // one per channel for pattern notes.
    struct Built { Track track; int order; };
    std::map<juce::String, Built> built;
    juce::StringArray missing;
    int automation = 0;
    const auto folder = file.getParentDirectory();

    // A channel's level and pan through its mixer insert and the master.
    auto levelDb = [&] (const Channel& c)
    {
        auto db = channelDb (c.volume) + faderDb (inserts[c.insert].volume);
        return juce::jmax (-100.0f, c.insert != 0 ? db + faderDb (inserts[0].volume) : db);
    };
    auto panOf = [&] (const Channel& c)
    {
        return juce::jlimit (-1.0f, 1.0f, (c.pan - 6400) / 6400.0f + inserts[c.insert].pan / 6400.0f);
    };

    for (auto& item : items)
    {
        const int playlistTrack = lastTrack - item.track;
        const double start = item.position * secondsPerTick, length = item.length * secondsPerTick;

        if (item.index < 0)   // a pattern: its notes, split by channel
        {
            auto& pat = patterns[-item.index - 1];
            const double offsetTicks = item.startOffset > 0.0f ? item.startOffset : 0.0;
            std::map<int, std::vector<MidiNote>> perChannel;

            for (auto& n : pat.notes)
            {
                const double at = (n.position - offsetTicks) / ppq;

                if (at < 0.0 || at * ppq >= item.length)
                    continue;

                perChannel[n.channel].push_back ({ juce::jlimit (0, 127, n.key), at, juce::jmax (1.0 / 64.0, (double) n.length / ppq),
                                                   juce::jlimit (1, 127, n.velocity) });
            }

            for (auto& [ch, notes] : perChannel)
            {
                auto& c = channels[ch];
                auto key = "ch" + juce::String (ch);
                auto& b = built[key];

                if (b.track.name.isEmpty())
                {
                    b.order = playlistTrack;
                    b.track.name = c.name.isNotEmpty() ? c.name : "Channel " + juce::String (ch + 1);
                    b.track.volumeDb = levelDb (c);
                    b.track.pan = panOf (c);

                    if (c.type == 0 && c.sample.isNotEmpty())
                    {
                        SamplerSound s;
                        s.file = findSample (c.sample, folder, missing);
                        s.note = 60;      // FL's root note: C5
                        s.oneShot = true;
                        b.track.samplerSounds.push_back (s);
                    }
                    else if (c.plugin.isNotEmpty())
                    {
                        b.track.pluginNames.add (c.plugin == "Fruity Wrapper" ? c.name.upToFirstOccurrenceOf (" #", false, false) : c.plugin);
                    }
                }

                b.order = juce::jmin (b.order, playlistTrack);
                b.track.instrument << " " << pat.name;   // "Reese Bass", "Chord Lead": what the stand-in sounds like

                Clip clip;
                clip.name = pat.name.isNotEmpty() ? pat.name : "Pattern " + juce::String (-item.index);
                clip.isMidi = true;
                clip.startSeconds = start;
                clip.lengthSeconds = length;
                clip.notes = notes;
                b.track.clips.push_back (clip);
            }

            continue;
        }

        auto& c = channels[item.index];

        if (c.type == 5)   // automation clips
        {
            ++automation;
            continue;
        }

        if (c.sample.isEmpty())
            continue;

        auto key = "pl" + juce::String (playlistTrack);
        auto& b = built[key];

        if (b.track.name.isEmpty())
        {
            b.order = playlistTrack;
            b.track.name = trackName (playlistTrack);
            b.track.pan = panOf (c);   // (the first clip's channel; levels go on each clip)
        }

        Clip clip;
        clip.name = c.name;
        clip.audioFile = findSample (c.sample, folder, missing);
        clip.startSeconds = start;
        clip.lengthSeconds = length;
        clip.sourceOffsetSeconds = item.startOffset > 0.0f ? item.startOffset / 1000.0 : 0.0;
        clip.gainDb = levelDb (c);
        b.track.clips.push_back (clip);
    }

    std::vector<Built*> ordered;

    for (auto& [key, b] : built)
        ordered.push_back (&b);

    std::stable_sort (ordered.begin(), ordered.end(), [] (auto* a, auto* b) { return a->order < b->order; });

    for (auto* b : ordered)
    {
        b->track.instrument = b->track.name + " " + b->track.instrument;
        project.tracks.push_back (std::move (b->track));
    }

    if (automation > 0)
        project.notes.add (juce::String (automation) + " automation clip placement(s) weren't brought in.");

    project.notes.add ("Levels and pans come from FL's channels and mixer inserts; the inserts' effects and sends aren't brought in, and plugin channels got a General MIDI stand-in.");

    if (! missing.isEmpty())
        project.notes.add ("Samples not found (imported as offline clips): " + missing.joinIntoString (", ") + ".");

    return {};
}
