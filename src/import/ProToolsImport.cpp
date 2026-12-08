#include "ProToolsImport.h"
#include <ptformat/ptformat.h>
#include <map>

namespace
{
    // A session's audio, wherever it is now: the session's Audio Files
    // folder first, then the other usual places.
    juce::File findAudio (const std::string& name, const juce::File& sessionDir)
    {
        auto fileName = juce::String::fromUTF8 (name.c_str());

        for (auto dir : { sessionDir.getChildFile ("Audio Files"), sessionDir, sessionDir.getParentDirectory().getChildFile ("Audio Files"),
                          sessionDir.getChildFile ("Audio") })
            if (auto f = dir.getChildFile (fileName); f.existsAsFile())
                return f;

        return sessionDir.getChildFile ("Audio Files").getChildFile (fileName); // missing: offline, by name
    }

    // "Drum 1_01.L.wav" -> "Drum 1_01" and 'L'; anything else -> itself and 0.
    juce::String splitChannel (const juce::String& fileName, juce::juce_wchar& side)
    {
        auto base = fileName.upToLastOccurrenceOf (".", false, false);
        side = 0;

        if (base.endsWithIgnoreCase (".L") || base.endsWithIgnoreCase (".R"))
        {
            side = juce::CharacterFunctions::toUpperCase (base.getLastCharacter());
            return base.dropLastCharacters (2);
        }

        return base.isEmpty() ? fileName : base;
    }

    // Pro Tools' split stereo (two mono files) as one interleaved file,
    // made once per pair, in ToneMatic's temp folder (Save copies it into
    // the session like any other audio).
    juce::File mergeStereo (const juce::File& left, const juce::File& right, const juce::File& cacheDir, juce::String& error)
    {
        auto out = cacheDir.getChildFile (left.getFileNameWithoutExtension().dropLastCharacters (2) + ".wav");

        if (out.existsAsFile())
            return out;

        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> l (formats.createReaderFor (left)), r (formats.createReaderFor (right));

        if (l == nullptr || r == nullptr)
        {
            error = "couldn't read " + (l == nullptr ? left : right).getFileName();
            return {};
        }

        cacheDir.createDirectory();
        const auto length = juce::jmax (l->lengthInSamples, r->lengthInSamples);
        const int bits = (int) juce::jlimit (16u, 32u, l->bitsPerSample);

        juce::WavAudioFormat wav;
        std::unique_ptr<juce::OutputStream> stream (out.createOutputStream().release());
        std::unique_ptr<juce::AudioFormatWriter> writer;

        if (stream != nullptr)
            writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (l->sampleRate).withNumChannels (2).withBitsPerSample (bits));

        if (writer == nullptr)
        {
            error = "couldn't write " + out.getFullPathName();
            return {};
        }

        constexpr int block = 65536;
        juce::AudioBuffer<float> buffer (2, block);

        for (juce::int64 pos = 0; pos < length; pos += block)
        {
            const int n = (int) juce::jmin ((juce::int64) block, length - pos);
            buffer.clear();
            l->read (&buffer, 0, n, pos, true, false);

            juce::AudioBuffer<float> right1 (buffer.getArrayOfWritePointers() + 1, 1, n);
            r->read (&right1, 0, n, pos, true, false);

            writer->writeFromAudioSampleBuffer (buffer, 0, n);
        }

        return out;
    }

    struct Placement
    {
        juce::String regionName, fileName;
        juce::int64 start, offset, length;
    };

    //==============================================================================
    // Track pan, which libptformat doesn't read. Worked out on a real Pro Tools
    // 10+ session and its 21 backups (pans moving between saves):
    //  - the decrypted session is a tree of blocks: 0x5a, type (2), size (4),
    //    content type (2), then the content, which can hold child blocks
    //  - 0x1014 is a track: name (length-prefixed), a flag byte, its channel
    //    count (1 mono, 2 stereo), ... then 2a 00 00 00 and an 8-byte id
    //  - 0x2624 is the mixer; each 0x261c in it is an audio track's channel
    //    strip, whose 0x2619 has the channel's id (the track's id with its
    //    fifth byte one lower) and whose 0x1029 has the pan, -100..100, as a
    //    32-bit int at +15 (a stereo track's left side; its right side at +43)
    struct PtBlock
    {
        size_t offset = 0, size = 0;
        int type = 0;
        std::vector<PtBlock> children;
    };

    class PtSessionMixer
    {
    public:
        struct Pan { int left = 0, right = 0; bool stereo = false; };

        PtSessionMixer (const unsigned char* data, size_t length) : d (data), len (length)
        {
            if (d == nullptr || len < 0x40)
                return;

            big = d[0x11] != 0;

            for (size_t pos = 0x1f; pos < len;)
            {
                PtBlock b;

                if (parseAt (pos, len, b))
                {
                    pos += b.size + 7;
                    roots.push_back (std::move (b));
                }
                else
                {
                    ++pos;
                }
            }
        }

        // Track name -> pan, for tracks whose channel strip was found.
        std::map<juce::String, Pan> trackPans() const
        {
            std::map<juce::uint64, std::pair<juce::String, bool>> tracks; // id -> name, stereo
            std::map<juce::String, Pan> pans;

            visit (roots, [&] (const PtBlock& b)
            {
                if (b.type == 0x1014)
                    if (auto [name, id] = nameAndId (b); id != 0)
                        tracks.emplace (id, std::make_pair (name, d[b.offset + 7 + u32 (b.offset + 2)] == 2));
            });

            visit (roots, [&] (const PtBlock& mixer)
            {
                if (mixer.type != 0x2624)
                    return;

                for (auto& strip : mixer.children)
                {
                    if (strip.type != 0x261c)
                        continue;

                    juce::uint64 id = 0;
                    const PtBlock* panBlock = nullptr;

                    visit (strip.children, [&] (const PtBlock& c)
                    {
                        if (c.type == 0x2619 && id == 0)
                            id = nameAndId (c).second;
                        else if (c.type == 0x1029 && panBlock == nullptr && c.size >= 47)
                            panBlock = &c;
                    });

                    if (id == 0 || panBlock == nullptr)
                        continue;

                    // The track whose id is nearest (it differs only in its fifth byte).
                    const std::pair<juce::String, bool>* track = nullptr;
                    juce::uint64 bestDistance = (juce::uint64) 1 << 40;

                    for (auto& [trackId, t] : tracks)
                    {
                        const auto distance = trackId > id ? trackId - id : id - trackId;

                        if ((trackId & 0xffffffffu) == (id & 0xffffffffu) && distance < bestDistance)
                        {
                            bestDistance = distance;
                            track = &t;
                        }
                    }

                    const Pan pan { s32 (panBlock->offset + 15), s32 (panBlock->offset + 43), track != nullptr && track->second };

                    if (track != nullptr && std::abs (pan.left) <= 100 && std::abs (pan.right) <= 100)
                        pans.emplace (track->first, pan);
                }
            });

            return pans;
        }

    private:
        const unsigned char* d;
        size_t len;
        bool big = false;
        std::vector<PtBlock> roots;

        juce::uint32 u32 (size_t at) const
        {
            if (at + 4 > len)
                return 0;

            return big ? ((juce::uint32) d[at] << 24 | (juce::uint32) d[at + 1] << 16 | (juce::uint32) d[at + 2] << 8 | d[at + 3])
                       : ((juce::uint32) d[at + 3] << 24 | (juce::uint32) d[at + 2] << 16 | (juce::uint32) d[at + 1] << 8 | d[at]);
        }

        int s32 (size_t at) const   { return (int) u32 (at); }
        int u16 (size_t at) const   { return at + 2 > len ? 0 : (big ? (d[at] << 8 | d[at + 1]) : (d[at + 1] << 8 | d[at])); }

        // Same rules as libptformat's parse_block_at.
        bool parseAt (size_t pos, size_t max, PtBlock& b) const
        {
            if (pos + 9 > len || d[pos] != 0x5a)
                return false;

            const auto blockType = u16 (pos + 1);
            b.size = u32 (pos + 3);
            b.type = u16 (pos + 7);
            b.offset = pos + 7;

            if (b.size + b.offset > max || (blockType & 0xff00) != 0)
                return false;

            for (size_t i = 1; i < b.size && pos + i < max;)
            {
                PtBlock child;

                if (parseAt (pos + i, b.offset + b.size, child))
                {
                    i += child.size + 7;
                    b.children.push_back (std::move (child));
                }
                else
                {
                    ++i;
                }
            }

            return true;
        }

        template <typename Fn>
        static void visit (const std::vector<PtBlock>& blocks, Fn&& fn)
        {
            for (auto& b : blocks)
            {
                fn (b);
                visit (b.children, fn);
            }
        }

        // A length-prefixed name at +2, then the 8-byte id after 2a 00 00 00.
        std::pair<juce::String, juce::uint64> nameAndId (const PtBlock& b) const
        {
            const auto n = (size_t) u32 (b.offset + 2);
            const auto end = b.offset + b.size;

            if (n == 0 || n > 256 || b.offset + 6 + n > end)
                return {};

            juce::String name (juce::CharPointer_UTF8 ((const char*) d + b.offset + 6), (size_t) n);

            for (auto i = b.offset + 6 + n; i + 12 <= end; ++i)
            {
                if (d[i] == 0x2a && d[i + 1] == 0 && d[i + 2] == 0 && d[i + 3] == 0)
                {
                    juce::uint64 id = 0;

                    for (int k = 7; k >= 0; --k)
                        id = (id << 8) | d[i + 4 + (size_t) k];

                    return { name, id };
                }
            }

            return { name, 0 };
        }
    };
}

juce::String Import::importProTools (const juce::File& file, Project& project)
{
    project.sourceFormat = "Pro Tools";

    // libptformat opens the file with fopen: give it a plain path.
    auto readable = file;

    if (! file.getFullPathName().containsOnly ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 _-.:\\/()#&'+,;=[]~!@$%^"))
    {
        readable = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tonematic_pt_import" + file.getFileExtension());
        file.copyFileTo (readable);
    }

    // (PTFFormat owns raw buffers: never copied or moved, only replaced.)
    auto ptfHolder = std::make_unique<PTFFormat>();
    int result = ptfHolder->load (readable.getFullPathName().toStdString(), 48000);

    // Positions in the session's own sample rate.
    if (result == 0 && ptfHolder->sessionrate() > 0 && ptfHolder->sessionrate() != 48000)
    {
        const auto sessionRate = ptfHolder->sessionrate();
        ptfHolder = std::make_unique<PTFFormat>();
        result = ptfHolder->load (readable.getFullPathName().toStdString(), sessionRate);
    }

    auto& ptf = *ptfHolder;

    if (readable != file)
        readable.deleteFile();

    switch (result)
    {
        case 0:  break;
        case -1: return "Couldn't decrypt " + file.getFileName() + ".";
        case -2: return file.getFileName() + " doesn't look like a Pro Tools session.";
        case -3: return "This Pro Tools version's sessions aren't supported yet.";
        default: return "Couldn't read " + file.getFileName() + " (unrecognised session layout).";
    }

    const double rate = (double) juce::jmax ((juce::int64) 1, (juce::int64) ptf.sessionrate());
    const auto sessionDir = file.getParentDirectory();

    // Every placement, by Pro Tools' track number (a stereo track shows up
    // as two numbers with the same name, one per side).
    std::map<int, juce::String> names;
    std::map<int, std::vector<Placement>> placements;

    for (auto& t : ptf.tracks())
    {
        if (t.reg.length <= 0)
            continue;

        names[t.index] = juce::String::fromUTF8 (t.name.c_str());
        placements[t.index].push_back ({ juce::String::fromUTF8 (t.reg.name.c_str()), juce::String::fromUTF8 (t.reg.wave.filename.c_str()),
                                         t.reg.startpos, t.reg.sampleoffset, t.reg.length });
    }

    const auto cacheDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("ToneMatic Pro Tools import").getChildFile (file.getFileNameWithoutExtension());
    juce::StringArray mergeErrors;
    int stereoTracks = 0, pannedTracks = 0, narrowedStereo = 0;
    const auto pans = PtSessionMixer (ptf.unxored_data(), (size_t) ptf.unxored_size()).trackPans();

    auto toSeconds = [rate] (juce::int64 samples) { return (double) samples / rate; };

    for (auto it = placements.begin(); it != placements.end(); ++it)
    {
        Track track;
        track.name = names[it->first];

        // The right side of a split-stereo track: the next number, same
        // name, its clips the ".R" twins of this one's ".L" clips.
        auto next = std::next (it);
        bool stereo = false;

        if (next != placements.end() && names[next->first] == track.name)
        {
            juce::juce_wchar side = 0;
            splitChannel (it->second.front().fileName, side);
            stereo = side == 'L';
        }

        for (auto& p : it->second)
        {
            Clip clip;
            juce::juce_wchar side = 0;
            auto base = splitChannel (p.regionName, side);
            clip.name = stereo ? base : p.regionName;
            clip.startSeconds = toSeconds (p.start);
            clip.lengthSeconds = toSeconds (p.length);
            clip.sourceOffsetSeconds = toSeconds (p.offset);

            auto leftFile = findAudio (p.fileName.toStdString(), sessionDir);
            clip.audioFile = leftFile;

            if (stereo)
            {
                juce::juce_wchar fileSide = 0;
                auto fileBase = splitChannel (p.fileName, fileSide);
                auto rightFile = findAudio ((fileBase + ".R." + leftFile.getFileExtension().substring (1)).toStdString(), sessionDir);

                if (leftFile.existsAsFile() && rightFile.existsAsFile())
                {
                    juce::String error;

                    if (auto merged = mergeStereo (leftFile, rightFile, cacheDir, error); merged.existsAsFile())
                        clip.audioFile = merged;
                    else
                        mergeErrors.addIfNotAlreadyThere (fileBase + ": " + error);
                }
            }

            track.clips.push_back (std::move (clip));
        }

        if (stereo)
        {
            ++stereoTracks;
            it = next; // the right side is in this track now
        }

        // A stereo track's two pans become one balance (ToneMatic has no
        // width control on a track yet).
        if (auto p = pans.find (track.name); p != pans.end())
        {
            // (Pro Tools' own channel count: a stereo track whose two sides
            // didn't pair up above is still stereo in its mixer.)
            const auto& [left, right, stereoStrip] = p->second;
            track.pan = stereoStrip ? (float) (left + right) / 200.0f : (float) left / 100.0f;

            if (stereoStrip && (left != -100 || right != 100))
                ++narrowedStereo;

            if (track.pan != 0.0f)
                ++pannedTracks;
        }

        project.tracks.push_back (std::move (track));
    }

    if (project.tracks.empty())
        return "No audio regions found on this session's tracks.";

    if (! ptf.miditracks().empty())
        project.notes.add (juce::String ((int) ptf.miditracks().size()) + " MIDI track placement(s) weren't brought across yet.");

    if (stereoTracks > 0)
        project.notes.add (juce::String (stereoTracks) + " stereo track(s) were split into .L / .R files in Pro Tools; they're "
                           "one stereo track each again (the pairs joined into stereo files, copied into the session on Save).");

    for (auto& e : mergeErrors)
        project.notes.add ("Couldn't join a stereo pair (" + e + ") -- that clip plays its left side only.");

    if (narrowedStereo > 0)
        project.notes.add (juce::String (narrowedStereo) + " stereo track(s) had their left/right pans narrowed in Pro Tools; "
                           "they come in as a balance setting instead (no stereo width control yet).");

    project.notes.add ("Pro Tools " + juce::String ((int) ptf.version()) + " session at " + juce::String ((int) rate) + " Hz. "
                       + (pans.empty() ? juce::String ("Track pans weren't found in this session; ")
                                       : "Track pans came across (" + juce::String (pannedTracks) + " off centre); ")
                       + "volume, mutes, plugins, sends, fades, tempo and markers aren't in what ToneMatic can read from "
                         "a session file yet -- tracks come in at 0 dB, 120 BPM.");
    return {};
}
