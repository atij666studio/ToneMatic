#include "LogicImport.h"
#include <map>
#include <cstring>
#include <algorithm>
#include <cmath>
#include <optional>

namespace
{
    //==============================================================================
    // Apple binary property lists ("bplist00"), as Logic writes MetaData.plist:
    // read into juce::var (dictionaries become DynamicObjects).
    class BinaryPlist
    {
    public:
        static juce::var parse (const juce::MemoryBlock& data)
        {
            BinaryPlist p (data);
            return p.ok ? p.readObject (p.topObject, 0) : juce::var();
        }

    private:
        const juce::uint8* d;
        size_t size;
        bool ok = false;
        int offsetIntSize = 0, refSize = 0;
        juce::uint64 numObjects = 0, topObject = 0, offsetTable = 0;

        explicit BinaryPlist (const juce::MemoryBlock& data)
            : d (static_cast<const juce::uint8*> (data.getData())), size (data.getSize())
        {
            if (size < 40 || std::memcmp (d, "bplist00", 8) != 0)
                return;

            auto* t = d + size - 32;
            offsetIntSize = t[6];
            refSize = t[7];
            numObjects = be (t + 8, 8);
            topObject = be (t + 16, 8);
            offsetTable = be (t + 24, 8);
            ok = offsetIntSize > 0 && refSize > 0 && offsetTable < size;
        }

        static juce::uint64 be (const juce::uint8* p, int n)
        {
            juce::uint64 v = 0;

            for (int i = 0; i < n; ++i)
                v = (v << 8) | p[i];

            return v;
        }

        size_t offsetOf (juce::uint64 index) const
        {
            auto at = offsetTable + index * (juce::uint64) offsetIntSize;
            return at + (size_t) offsetIntSize <= size ? (size_t) be (d + at, offsetIntSize) : size;
        }

        // The length that follows a marker: in its low nibble, or an int object after it.
        bool lengthAt (size_t& pos, int low, juce::uint64& length) const
        {
            if (low != 0xf)
            {
                length = (juce::uint64) low;
                return true;
            }

            if (pos >= size || (d[pos] >> 4) != 0x1)
                return false;

            const int n = 1 << (d[pos] & 0xf);
            ++pos;

            if (pos + (size_t) n > size)
                return false;

            length = be (d + pos, n);
            pos += (size_t) n;
            return true;
        }

        juce::var readObject (juce::uint64 index, int depth) const
        {
            if (index >= numObjects || depth > 32)
                return {};

            auto pos = offsetOf (index);

            if (pos >= size)
                return {};

            const int marker = d[pos++];
            const int high = marker >> 4, low = marker & 0xf;

            switch (high)
            {
                case 0x0: return low == 0x9 ? juce::var (true) : low == 0x8 ? juce::var (false) : juce::var();
                case 0x1:
                {
                    const int n = 1 << low;
                    return pos + (size_t) n <= size ? juce::var ((juce::int64) be (d + pos, n)) : juce::var();
                }
                case 0x2:
                {
                    if (low == 2 && pos + 4 <= size)
                    {
                        auto bits = (juce::uint32) be (d + pos, 4);
                        float f;
                        std::memcpy (&f, &bits, 4);
                        return (double) f;
                    }

                    if (low == 3 && pos + 8 <= size)
                    {
                        auto bits = be (d + pos, 8);
                        double v;
                        std::memcpy (&v, &bits, 8);
                        return v;
                    }

                    return {};
                }
                case 0x5:
                case 0x6:
                {
                    juce::uint64 n = 0;

                    if (! lengthAt (pos, low, n))
                        return {};

                    if (high == 0x5)
                        return pos + n <= size ? juce::var (juce::String (juce::CharPointer_ASCII ((const char*) d + pos), (size_t) n)) : juce::var();

                    juce::String s;

                    for (juce::uint64 i = 0; i < n && pos + i * 2 + 1 < size; ++i)
                        s += (juce::juce_wchar) be (d + pos + i * 2, 2);

                    return s;
                }
                case 0xa:
                case 0xd:
                {
                    juce::uint64 n = 0;

                    if (! lengthAt (pos, low, n) || pos + n * (juce::uint64) refSize * (high == 0xd ? 2 : 1) > size)
                        return {};

                    if (high == 0xa)
                    {
                        juce::Array<juce::var> items;

                        for (juce::uint64 i = 0; i < n; ++i)
                            items.add (readObject (be (d + pos + i * (juce::uint64) refSize, refSize), depth + 1));

                        return items;
                    }

                    auto* obj = new juce::DynamicObject();

                    for (juce::uint64 i = 0; i < n; ++i)
                    {
                        auto key = readObject (be (d + pos + i * (juce::uint64) refSize, refSize), depth + 1).toString();
                        auto value = readObject (be (d + pos + (n + i) * (juce::uint64) refSize, refSize), depth + 1);

                        if (key.isNotEmpty())
                            obj->setProperty (key, value);
                    }

                    return juce::var (obj);
                }
                default:
                    return {};
            }
        }
    };

    //==============================================================================
    // FCPXML times: "0s", "5s", "1001/30000s".
    double parseTime (const juce::String& text)
    {
        auto t = text.trim().trimCharactersAtEnd ("s");

        if (t.isEmpty())
            return 0.0;

        if (t.containsChar ('/'))
        {
            auto den = t.fromFirstOccurrenceOf ("/", false, false).getDoubleValue();
            return den != 0.0 ? t.upToFirstOccurrenceOf ("/", false, false).getDoubleValue() / den : 0.0;
        }

        return t.getDoubleValue();
    }

    // An asset's media, wherever it ended up: its own path if it exists here,
    // else the same file name next to the XML or in the usual media folders.
    juce::File resolveMedia (const juce::String& src, const juce::File& searchDir)
    {
        if (src.isEmpty())
            return {};

        auto path = juce::URL::removeEscapeChars (src.startsWithIgnoreCase ("file://") ? src.substring (7) : src);

        // "file:///C:/..." leaves "/C:/..." on Windows.
        if (path.length() > 2 && path[0] == '/' && path[2] == ':')
            path = path.substring (1);

        if (juce::File::isAbsolutePath (path) && juce::File (path).existsAsFile())
            return juce::File (path);

        auto name = path.replaceCharacter ('\\', '/').fromLastOccurrenceOf ("/", false, false);

        for (auto dir : { searchDir, searchDir.getParentDirectory() })
            for (auto sub : { "", "Media", "Audio Files", "Media/Audio Files", "Bounces", "Audio" })
                if (auto f = dir.getChildFile (sub).getChildFile (name); f.existsAsFile())
                    return f;

        // Missing: keep the name so the clip comes in offline, recognisably.
        return searchDir.getChildFile (name);
    }

    struct Asset
    {
        juce::String name;
        juce::File file;
        double start = 0.0;
        bool hasAudio = true;
    };

    class FcpXmlReader
    {
    public:
        FcpXmlReader (Import::Project& p, const juce::File& xmlFile) : project (p), dir (xmlFile.getParentDirectory()) {}

        juce::String read (const juce::XmlElement& root)
        {
            if (! root.hasTagName ("fcpxml"))
                return "This isn't a Final Cut Pro XML file.";

            if (auto* resources = root.getChildByName ("resources"))
            {
                for (auto* r : resources->getChildIterator())
                {
                    if (! r->hasTagName ("asset"))
                        continue;

                    Asset a;
                    a.name = r->getStringAttribute ("name");
                    a.start = parseTime (r->getStringAttribute ("start"));
                    a.hasAudio = r->getStringAttribute ("hasAudio", "1") != "0";
                    auto src = r->getStringAttribute ("src");

                    if (auto* rep = r->getChildByName ("media-rep"))
                        src = rep->getStringAttribute ("src", src);

                    a.file = resolveMedia (src, dir);
                    assets[r->getStringAttribute ("id")] = a;
                }
            }

            auto* sequence = findFirst (root, "sequence");

            if (sequence == nullptr)
                return "No project (sequence) found in this Final Cut Pro XML file.";

            if (auto* projectElement = findParentProject (root, sequence))
                if (auto name = projectElement->getStringAttribute ("name"); name.isNotEmpty())
                    project.name = name;

            tcStart = parseTime (sequence->getStringAttribute ("tcStart"));

            if (auto* spine = sequence->getChildByName ("spine"))
                readSpine (*spine, 0.0, 0, true);

            for (auto& key : trackOrder)
                project.tracks.push_back (std::move (tracks[key]));

            if (skippedCompound > 0)
                project.notes.add (juce::String (skippedCompound) + " compound / multicam clip(s) weren't imported -- break them apart before exporting.");

            if (retimed > 0)
                project.notes.add (juce::String (retimed) + " clip(s) had speed changes; they're placed at their start, at normal speed.");

            return {};
        }

    private:
        Import::Project& project;
        juce::File dir;
        std::map<juce::String, Asset> assets;
        std::map<juce::String, Import::Track> tracks;
        juce::StringArray trackOrder;
        double tcStart = 0.0;
        int skippedCompound = 0, retimed = 0;

        static const juce::XmlElement* findFirst (const juce::XmlElement& e, const juce::String& tag)
        {
            if (e.hasTagName (tag))
                return &e;

            for (auto* c : e.getChildIterator())
                if (auto* found = findFirst (*c, tag))
                    return found;

            return nullptr;
        }

        static const juce::XmlElement* findParentProject (const juce::XmlElement& e, const juce::XmlElement* target)
        {
            for (auto* c : e.getChildIterator())
            {
                if (c == target)
                    return e.hasTagName ("project") ? &e : nullptr;

                if (auto* p = findParentProject (*c, target))
                    return p;

                if (c->hasTagName ("project") && findFirst (*c, "sequence") == target)
                    return c;
            }

            return nullptr;
        }

        static bool isClipTag (const juce::XmlElement& e)
        {
            for (auto t : { "asset-clip", "audio", "clip", "sync-clip", "gap", "ref-clip", "mc-clip", "spine" })
                if (e.hasTagName (t))
                    return true;

            return false;
        }

        // A primary or secondary storyline: items one after another from `position`.
        void readSpine (const juce::XmlElement& spine, double position, int lane, bool primary)
        {
            double running = position;

            for (auto* item : spine.getChildIterator())
            {
                if (! isClipTag (*item))
                    continue;

                // Primary-storyline offsets are timeline positions; a
                // secondary storyline's items simply follow one another.
                const double at = primary && item->hasAttribute ("offset")
                                    ? parseTime (item->getStringAttribute ("offset")) - tcStart
                                    : running;

                readItem (*item, at, lane);
                running = at + parseTime (item->getStringAttribute ("duration"));
            }
        }

        // Connected items and markers inside an item whose own timeline starts at `parentStart`.
        void readChildren (const juce::XmlElement& parent, double parentPosition, double parentStart, int parentLane)
        {
            for (auto* c : parent.getChildIterator())
            {
                if (c->hasTagName ("marker") || c->hasTagName ("chapter-marker"))
                {
                    project.markers.push_back ({ c->getStringAttribute ("value", "Marker"),
                                                 parentPosition + parseTime (c->getStringAttribute ("start")) - parentStart });
                    continue;
                }

                if (! isClipTag (*c))
                    continue;

                const double at = parentPosition + parseTime (c->getStringAttribute ("offset")) - parentStart;
                const int lane = c->hasAttribute ("lane") ? c->getIntAttribute ("lane") : parentLane;

                if (c->hasTagName ("spine"))
                    readSpine (*c, at, lane == 0 ? 1 : lane, false);
                else
                    readItem (*c, at, lane);
            }
        }

        void readItem (const juce::XmlElement& e, double position, int lane)
        {
            const double start = parseTime (e.getStringAttribute ("start"));

            if (e.getChildByName ("timeMap") != nullptr)
                ++retimed;

            if (e.hasTagName ("ref-clip") || e.hasTagName ("mc-clip"))
            {
                ++skippedCompound;
                return;
            }

            if (e.hasTagName ("asset-clip") || e.hasTagName ("audio"))
                addClip (e, position, start, lane);

            readChildren (e, position, start, lane);
        }

        void addClip (const juce::XmlElement& e, double position, double start, int lane)
        {
            auto it = assets.find (e.getStringAttribute ("ref"));

            if (it == assets.end() || ! it->second.hasAudio)
                return;

            const auto& asset = it->second;

            Import::Clip clip;
            clip.name = e.getStringAttribute ("name", asset.name);
            clip.startSeconds = juce::jmax (0.0, position);
            clip.lengthSeconds = parseTime (e.getStringAttribute ("duration"));
            clip.sourceOffsetSeconds = juce::jmax (0.0, start - asset.start);
            clip.audioFile = asset.file;
            clip.muted = e.getStringAttribute ("enabled", "1") == "0";

            if (auto* volume = e.getChildByName ("adjust-volume"))
                clip.gainDb = (float) volume->getStringAttribute ("amount").retainCharacters ("-+.0123456789").getDoubleValue();

            if (clip.lengthSeconds <= 0.0)
                return;

            // One track per role (Logic exports each track as its own role),
            // otherwise per lane.
            auto role = e.getStringAttribute ("audioRole", e.getStringAttribute ("role"));
            auto key = role.isNotEmpty() ? "role:" + role : "lane:" + juce::String (lane);

            if (! trackOrder.contains (key))
            {
                trackOrder.add (key);
                auto& t = tracks[key];
                t.name = role.isNotEmpty() ? (role.containsChar ('.') ? role.fromFirstOccurrenceOf (".", false, false) : role)
                                           : clip.name;
            }

            tracks[key].clips.push_back (std::move (clip));
        }
    };


    //==============================================================================
    // Logic's own arrangement (Alternatives/NNN/ProjectData): a 24-byte file
    // header, then records back to back -- a 36-byte header (reversed
    // four-character tag, kind at +6, object id at +8, sub-index at +14,
    // payload size at +28) and the payload. What's read here, worked out on
    // the user's own projects and checked against the public notes in
    // jonkubis/LogicProFormatWriter (PROJECTDATA_FORMAT.md):
    //  - "AuFl" audio files: UTF-16 name at +10 (length at +8), keyed by id >> 16
    //  - "AuRg" regions: start in the file (samples) at +6, length at +0x16,
    //    name at +0x4c (length at +0x4a); keyed by file and sub-index
    //  - "Envi" channel strips: name at +0xa0 (length at +0x9e); after it, the
    //    mixer channel it is (see LogicArrangement's stripMixer)
    //  - "AuCO" mixer channels: type at +4, number in the record header, fader
    //    at +0x74 (fixed point, 0..127 with 90 = 0 dB), pan at +0x59 (64 = centre).
    //    Checked on 21 projects from Logic 9 to 11: 444 of 466 moved faders
    //    belong to a named strip, and no two strips share a channel.
    //  - "Trak" (id 0x40000) arrange rows in order: their channel (16-bit) at +8
    //  - "EvSq" (id 0x40000, kind 0x17): the arrangement; an audio region
    //    placement is an 80-byte event of type 0x24 -- position at +4
    //    (ticks at 960 per quarter, bar 1 = 34560), row at +0x14, region
    //    sub-index at +0x28, file id at +0x2c. Type 0x20 is a MIDI region.
    //  - tempo events (0x60, BPM x 10000 at +0x10, position from 38400)
    //  - MIDI regions: a type 0x20 arrangement event names its sequence at
    //    +8 (the "MSeq" with that id >> 16 has the region's name at +0x12,
    //    length at +0x10; the "EvSq" with the same id has its notes: 0x90
    //    events, position at +4 from 38400 relative to the region, velocity
    //    +0xb, pitch +0xc, length +0x1c, all in 960-PPQ ticks)
    struct LogicArrangement
    {
        struct Region { juce::String name; juce::int64 offset = 0, length = 0; };
        struct Placement { juce::int64 tick; int row, file, sub; };
        struct Note { juce::int64 tick, length; int pitch, velocity; };
        struct MidiPlacement { juce::int64 tick; int row, sequence; };
        std::map<int, juce::String> midiNames;
        std::map<int, std::vector<Note>> midiNotes;
        std::vector<MidiPlacement> midiRegions;

        bool ok = false;
        std::map<int, juce::String> files;
        std::map<std::pair<int, int>, Region> regions;
        std::map<int, juce::String> channels;
        std::vector<int> rows;
        std::vector<Placement> placements;
        std::vector<std::pair<juce::int64, double>> tempo; // tick, bpm
        int midiPlacements = 0;

        // The mixer: each channel strip's fader and pan ("AuCO", by type and
        // number), and which of them an environment strip is.
        struct Mix { double fader; int pan; };             // fader 0..127 (90 = 0 dB), pan 0..127 (64 = centre)
        std::map<std::pair<int, int>, Mix> mixers;         // (0x40 audio / 0x43 instrument-aux, number)
        std::map<int, std::pair<int, int>> stripMixer;     // environment object id -> its mixer key

        // Logic's fader to dB: 90 is 0 dB and 127 is +6 dB; in between, the
        // MIDI volume law (gain goes with the square of the value).
        static float faderToDb (double fader)
        {
            return fader <= 0.5 ? -96.0f : (float) juce::jlimit (-96.0, 6.0, 40.0 * std::log10 (fader / 90.0));
        }

        std::optional<Mix> mixFor (int object) const
        {
            if (auto s = stripMixer.find (object); s != stripMixer.end())
                if (auto m = mixers.find (s->second); m != mixers.end())
                    return m->second;

            return std::nullopt;
        }

        explicit LogicArrangement (const juce::File& projectData)
        {
            juce::MemoryBlock block;

            if (! projectData.loadFileAsData (block) || block.getSize() < 64)
                return;

            auto* d = static_cast<const juce::uint8*> (block.getData());
            const size_t size = block.getSize();

            if (d[0] != 0x23 || d[1] != 0x47 || d[2] != 0xc0 || d[3] != 0xab)
                return;

            auto u16 = [d] (size_t at) { return (int) (d[at] | (d[at + 1] << 8)); };
            auto u32 = [d] (size_t at) { return (juce::int64) ((juce::uint32) d[at] | ((juce::uint32) d[at + 1] << 8)
                                                               | ((juce::uint32) d[at + 2] << 16) | ((juce::uint32) d[at + 3] << 24)); };

            const juce::uint8* arrange = nullptr;
            size_t arrangeSize = 0;

            for (size_t p = 0x18; p + 36 <= size;)
            {
                const auto payloadSize = (size_t) u32 (p + 0x1c);

                if (p + 36 + payloadSize > size)
                    break;

                const char tag[5] = { (char) d[p + 3], (char) d[p + 2], (char) d[p + 1], (char) d[p], 0 };
                const int kind = d[p + 6];
                const auto id = u32 (p + 8);
                const int sub = u16 (p + 14);
                const size_t q = p + 36; // payload

                auto has = [payloadSize] (size_t n) { return payloadSize >= n; };

                if (std::strcmp (tag, "AuFl") == 0 && has (12))
                {
                    const auto n = (size_t) u16 (q + 8);

                    if (has (10 + n * 2))
                    {
                        juce::String name;

                        for (size_t i = 0; i < n; ++i)
                            name += (juce::juce_wchar) u16 (q + 10 + i * 2);

                        files[(int) (id >> 16)] = name;
                    }
                }
                else if (std::strcmp (tag, "AuRg") == 0 && has (0x4c))
                {
                    Region r;
                    r.offset = u32 (q + 6);
                    r.length = u32 (q + 0x16);
                    const auto n = (size_t) u16 (q + 0x4a);

                    if (has (0x4c + n))
                        r.name = juce::String ((const char*) d + q + 0x4c, n);

                    regions[{ (int) (id >> 16), sub }] = r;
                }
                else if (std::strcmp (tag, "Envi") == 0 && has (0xa0))
                {
                    const auto n = (size_t) u16 (q + 0x9e);

                    if (n > 0 && n < 256 && has (0xa0 + n) && channels.count ((int) (id >> 16)) == 0)
                        channels[(int) (id >> 16)] = juce::String ((const char*) d + q + 0xa0, n);

                    // A channel strip (kind 0x40, or 0x42 in older projects): after its
                    // name (padded to even), its number, its pool and, at +3, its MIDI
                    // channel -- 0xff for instrument and aux strips, which are numbered
                    // pool * 256 + number - 1 among the "AuCO" instrument mixers (0x43),
                    // audio strips among the audio ones (0x40).
                    const auto t = 0xa0 + n + (n & 1);

                    if (n < 256 && has (t + 4) && (d[q + 0x56] == 0x40 || d[q + 0x56] == 0x42)
                        && d[q + t] != 0 && d[q + t + 1] <= 1)
                        stripMixer[(int) (id >> 16)] = { d[q + t + 3] == 0xff ? 0x43 : 0x40, d[q + t + 1] * 256 + d[q + t] - 1 };
                }
                else if (std::strcmp (tag, "AuCO") == 0 && has (0x78))
                {
                    // Fader: 32-bit fixed point at +0x74 (its top byte, at +0x77, is the
                    // 0..127 value, as is +0x55); pan 0..127 at +0x59.
                    mixers[{ d[q + 4], sub }] = { (double) (juce::uint32) u32 (q + 0x74) / 16777216.0, d[q + 0x59] };
                }
                else if (std::strcmp (tag, "MSeq") == 0 && has (0x14))
                {
                    const auto n = (size_t) u16 (q + 0x10);

                    if (n > 0 && n < 64 && has (0x12 + n) && midiNames.count ((int) (id >> 16)) == 0)
                        midiNames[(int) (id >> 16)] = juce::String ((const char*) d + q + 0x12, n);
                }
                else if (std::strcmp (tag, "Trak") == 0 && id == 0x40000 && has (10))
                {
                    rows.push_back (u16 (q + 8));   // (16 bits: big projects have objects past 255)
                }
                else if (std::strcmp (tag, "EvSq") == 0)
                {
                    if (id == 0x40000 && kind == 0x17)
                    {
                        arrange = d + q;
                        arrangeSize = payloadSize;
                    }

                    if (kind == 0x17 && id != 0x40000)
                    {
                        for (size_t i = 0; i + 32 <= payloadSize; i += 16)
                        {
                            auto* e = d + q + i;

                            if (e[0] == 0x90 && e[7] == 0 && e[0x17] == 0x89)
                            {
                                const auto pos = u32 (q + i + 4) - 38400;

                                if (pos >= 0)
                                    midiNotes[(int) (id >> 16)].push_back ({ pos, u32 (q + i + 0x1c), e[0xc] & 0x7f, juce::jlimit (1, 127, (int) e[0xb]) });
                            }
                        }
                    }

                    for (size_t i = 0; i + 32 <= payloadSize; i += 16)
                        if (d[q + i] == 0x60 && d[q + i + 0x14] == 0 && d[q + i + 0x15] == 0 && d[q + i + 0x16] == 0x40 && d[q + i + 0x17] == 0x88)
                            tempo.push_back ({ u32 (q + i + 4) - 38400, (double) u32 (q + i + 0x10) / 10000.0 });
                }

                p += 36 + payloadSize;
            }

            for (size_t i = 0; arrange != nullptr && i + 80 <= arrangeSize; i += 16)
            {
                auto* e = arrange + i;

                if (e[7] != 0 || e[0x17] != 0x89)
                    continue;

                if (e[0] == 0x24)
                    placements.push_back ({ (juce::int64) ((juce::uint32) e[4] | ((juce::uint32) e[5] << 8) | ((juce::uint32) e[6] << 16)) - 34560,
                                            e[0x14], (int) (e[0x2c] | (e[0x2d] << 8)), e[0x28] });
                else if (e[0] == 0x20)
                    midiRegions.push_back ({ (juce::int64) ((juce::uint32) e[4] | ((juce::uint32) e[5] << 8) | ((juce::uint32) e[6] << 16)) - 34560,
                                             e[0x14], (int) (e[8] | (e[9] << 8)) });
            }

            // Only regions that hold notes (the arrangement also lists
            // automation and folder sequences this way).
            midiRegions.erase (std::remove_if (midiRegions.begin(), midiRegions.end(),
                                               [this] (auto& r) { return midiNotes.count (r.sequence) == 0; }),
                               midiRegions.end());
            midiPlacements = (int) midiRegions.size();

            std::sort (tempo.begin(), tempo.end());
            ok = arrange != nullptr;
        }

        // Ticks (960 per quarter from bar 1) to seconds, through the tempo map.
        double toSeconds (juce::int64 tick, double fallbackBpm) const
        {
            double seconds = 0.0, bpm = tempo.empty() ? fallbackBpm : tempo.front().second;
            juce::int64 at = 0;

            for (auto& [t, b] : tempo)
            {
                if (t >= tick)
                    break;

                if (t > at)
                {
                    seconds += (double) (t - at) / 960.0 * 60.0 / bpm;
                    at = t;
                }

                bpm = b;
            }

            return seconds + (double) (tick - at) / 960.0 * 60.0 / bpm;
        }
    };

    juce::File findFcpXmlNextTo (const juce::File& package)
    {
        auto dir = package.getParentDirectory();
        auto base = package.getFileNameWithoutExtension();

        for (auto& f : dir.findChildFiles (juce::File::findFilesAndDirectories, false, "*.fcpxml;*.fcpxmld"))
        {
            if (! f.getFileNameWithoutExtension().equalsIgnoreCase (base))
                continue;

            if (f.isDirectory())
                return f.getChildFile ("Info.fcpxml");

            return f;
        }

        return {};
    }
}

//==============================================================================
juce::String Import::importFcpXml (const juce::File& file, Project& project)
{
    project.sourceFormat = "Final Cut Pro XML";

    auto xmlFile = file.isDirectory() ? file.getChildFile ("Info.fcpxml") : file;
    auto xml = juce::parseXML (xmlFile);

    if (xml == nullptr)
        return "Couldn't read " + xmlFile.getFileName() + " as XML.";

    if (project.name.isEmpty() || project.name == "Info")
        project.name = xmlFile.getParentDirectory().getFileNameWithoutExtension();

    FcpXmlReader reader (project, xmlFile);

    if (auto error = reader.read (*xml); error.isNotEmpty())
        return error;

    if (project.tracks.empty())
        return "No audio clips found in this Final Cut Pro XML file.";

    project.notes.add ("Final Cut Pro XML carries no tempo: the session is at " + juce::String (project.bpm, 0)
                       + " BPM -- set the song's tempo if you'll edit to the grid (clips stay where they are in time).");
    return {};
}

juce::File Import::findLogicPackage (const juce::File& file)
{
    for (auto f = file; f.getFullPathName().isNotEmpty() && f != f.getParentDirectory(); f = f.getParentDirectory())
        if (f.hasFileExtension ("logicx") || f.hasFileExtension ("logic"))
            return f;

    return {};
}

juce::String Import::importLogicPackage (const juce::File& file, Project& project)
{
    auto package = findLogicPackage (file);

    if (package == juce::File())
        return "That file isn't inside a Logic project (.logicx).";

    project.sourceFormat = "Logic Pro";
    project.name = package.getFileNameWithoutExtension();

    // Tempo, meter and audio files from the project's own metadata.
    juce::var meta;

    for (auto& alt : package.getChildFile ("Alternatives").findChildFiles (juce::File::findDirectories, false))
    {
        juce::MemoryBlock data;

        if (alt.getChildFile ("MetaData.plist").loadFileAsData (data))
        {
            meta = BinaryPlist::parse (data);

            if (meta.isObject())
                break;
        }
    }

    if (meta.isObject())
    {
        if (double bpm = meta.getProperty ("BeatsPerMinute", 0.0); bpm > 10.0)
            project.bpm = bpm;

        if (int num = meta.getProperty ("SongSignatureNumerator", 0); num > 0)
            project.timeSigNumerator = num;

        if (int den = meta.getProperty ("SongSignatureDenominator", 0); den > 0)
            project.timeSigDenominator = den;
    }
    else
    {
        project.notes.add ("Couldn't read the project's MetaData.plist -- tempo and meter are left at the defaults.");
    }

    // Logic's own arrangement: the alternative the picked file is in (or the first).
    auto alternative = file.getParentDirectory();

    if (! alternative.getChildFile ("ProjectData").existsAsFile())
        alternative = package.getChildFile ("Alternatives").getChildFile ("000");

    LogicArrangement arrangement (alternative.getChildFile ("ProjectData"));

    if (arrangement.ok && (! arrangement.placements.empty() || ! arrangement.midiRegions.empty()))
    {
        if (! arrangement.tempo.empty())
        {
            project.bpm = arrangement.tempo.front().second;

            for (size_t i = 1; i < arrangement.tempo.size(); ++i)
                if (std::abs (arrangement.tempo[i].second - arrangement.tempo[i - 1].second) > 1.0e-6)
                    project.tempoChanges.push_back ({ arrangement.toSeconds (arrangement.tempo[i].first, project.bpm),
                                                      arrangement.tempo[i].second, false });
        }

        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::map<int, double> fileRates;
        const double projectRate = meta.isObject() ? (double) meta.getProperty ("SampleRate", 44100) : 44100.0;
        juce::StringArray missing;

        auto findFile = [&] (const juce::String& name)
        {
            for (auto dir : { package.getChildFile ("Media").getChildFile ("Audio Files"), package.getParentDirectory().getChildFile ("Audio Files"),
                              package.getChildFile ("Audio Files"), package.getParentDirectory() })
                if (auto f = dir.getChildFile (name); f.existsAsFile())
                    return f;

            return package.getParentDirectory().getChildFile ("Audio Files").getChildFile (name);
        };

        std::map<int, size_t> trackForRow;
        int mixed = 0;

        // A track for an arrange row: named for its channel strip, with that strip's fader and pan.
        auto addTrackFor = [&] (int row)
        {
            if (trackForRow.count (row) > 0)
                return;

            Track t;
            const int object = row > 0 && row <= (int) arrangement.rows.size() ? arrangement.rows[(size_t) row - 1] : -1;
            t.name = arrangement.channels.count (object) > 0 ? arrangement.channels.at (object) : "Track " + juce::String (row);

            if (auto mix = arrangement.mixFor (object))
            {
                t.volumeDb = LogicArrangement::faderToDb (mix->fader);
                t.pan = mix->pan >= 127 ? 1.0f : (float) (mix->pan - 64) / 64.0f;
                ++mixed;
            }

            trackForRow[row] = project.tracks.size();
            project.tracks.push_back (std::move (t));
        };
        auto sorted = arrangement.placements;
        std::sort (sorted.begin(), sorted.end(), [] (auto& a, auto& b) { return a.row != b.row ? a.row < b.row : a.tick < b.tick; });

        for (auto& pl : sorted)
        {
            auto regionIt = arrangement.regions.find ({ pl.file, pl.sub });
            auto fileIt = arrangement.files.find (pl.file);

            if (regionIt == arrangement.regions.end() || fileIt == arrangement.files.end())
                continue;

            addTrackFor (pl.row);

            auto audio = findFile (fileIt->second);
            double rate = projectRate;

            if (auto r = fileRates.find (pl.file); r != fileRates.end())
            {
                rate = r->second;
            }
            else
            {
                if (std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (audio)); reader != nullptr)
                    rate = reader->sampleRate;
                else if (! audio.existsAsFile())
                    missing.addIfNotAlreadyThere (fileIt->second);

                fileRates[pl.file] = rate;
            }

            Clip c;
            c.name = regionIt->second.name.isNotEmpty() ? regionIt->second.name : fileIt->second;
            c.audioFile = audio;
            c.startSeconds = arrangement.toSeconds (pl.tick, project.bpm);
            c.sourceOffsetSeconds = (double) regionIt->second.offset / rate;
            c.lengthSeconds = (double) regionIt->second.length / rate;
            project.tracks[trackForRow[pl.row]].clips.push_back (std::move (c));
        }

        // MIDI regions: notes from their sequences; the length isn't read
        // from Logic, so it's the notes' extent rounded up to a bar (4/4
        // bars of 3840 ticks), and never past the next region on the row.
        int midiClips = 0;
        auto midi = arrangement.midiRegions;
        std::sort (midi.begin(), midi.end(), [] (auto& a, auto& b) { return a.row != b.row ? a.row < b.row : a.tick < b.tick; });
        const juce::int64 barTicks = (juce::int64) 960 * 4 * juce::jmax (1, project.timeSigNumerator) / juce::jmax (1, project.timeSigDenominator);

        for (size_t i = 0; i < midi.size(); ++i)
        {
            auto& r = midi[i];
            auto& notes = arrangement.midiNotes[r.sequence];
            juce::int64 end = 0;

            for (auto& n : notes)
                end = juce::jmax (end, n.tick + juce::jmax ((juce::int64) 1, n.length));

            auto length = juce::jmax (barTicks, (end + barTicks - 1) / barTicks * barTicks);

            if (i + 1 < midi.size() && midi[i + 1].row == r.row && midi[i + 1].tick > r.tick)
                length = juce::jmin (length, midi[i + 1].tick - r.tick);

            addTrackFor (r.row);

            Clip c;
            c.isMidi = true;
            c.name = arrangement.midiNames.count (r.sequence) > 0 ? arrangement.midiNames[r.sequence] : juce::String ("MIDI");
            c.startSeconds = arrangement.toSeconds (r.tick, project.bpm);
            c.lengthSeconds = arrangement.toSeconds (r.tick + length, project.bpm) - c.startSeconds;

            for (auto& n : notes)
                if (n.tick < length)
                    c.notes.push_back ({ n.pitch, (double) n.tick / 960.0, juce::jmax (1.0 / 64.0, (double) n.length / 960.0), n.velocity });

            project.tracks[trackForRow[r.row]].clips.push_back (std::move (c));
            ++midiClips;
        }

        if (! project.tracks.empty())
        {
            project.sourceFormat = "Logic Pro";

            if (midiClips > 0)
                project.notes.add (juce::String (midiClips) + " MIDI region(s) came in with their notes; Logic's instruments "
                                   "(Alchemy, Drum Kit Designer...) don't -- put an instrument on those tracks.");

            if (! missing.isEmpty())
                project.notes.add ("Not found next to the project: " + missing.joinIntoString (", "));

            project.notes.add ("Read from Logic's own project data: audio and MIDI regions with their positions, trims and "
                               "lengths, track names, the tempo map, and each track's fader and pan (" + juce::String (mixed) + " of "
                               + juce::String (project.tracks.size()) + " tracks matched to a channel strip; Logic's fader law between "
                               "0 dB and the bottom is approximated). Not yet: plugins, sends, fades, automation, mute and solo, "
                               "take folders' other takes.");
            return {};
        }
    }

    // The complete picture: an FCPXML export of this project next to it.
    if (auto xml = findFcpXmlNextTo (package); xml.existsAsFile())
    {
        auto bpm = project.bpm;
        auto num = project.timeSigNumerator, den = project.timeSigDenominator;

        if (auto error = importFcpXml (xml, project); error.isNotEmpty())
            return error;

        project.bpm = bpm;
        project.timeSigNumerator = num;
        project.timeSigDenominator = den;
        project.sourceFormat = "Logic Pro (with its Final Cut Pro XML export)";
        project.name = package.getFileNameWithoutExtension();
        project.notes.removeString (project.notes[project.notes.size() - 1]); // the "no tempo" note: we have it
        project.notes.add ("Clips from " + xml.getFileName() + "; tempo " + juce::String (project.bpm, 2)
                           + " BPM and " + juce::String (num) + "/" + juce::String (den) + " from the Logic project.");
        return {};
    }

    // Otherwise: the project's audio files, each on its own track.
    juce::Array<juce::File> files;
    auto addFile = [&files] (const juce::File& f) { if (f.existsAsFile()) files.addIfNotAlreadyThere (f); };

    if (meta.isObject())
        if (auto* list = meta.getProperty ("AudioFiles", {}).getArray())
            for (auto& v : *list)
                for (auto base : { package, package.getParentDirectory(), package.getChildFile ("Media") })
                    addFile (base.getChildFile (v.toString()));

    for (auto dir : { package.getChildFile ("Media").getChildFile ("Audio Files"), package.getParentDirectory().getChildFile ("Audio Files") })
        for (auto& f : dir.findChildFiles (juce::File::findFiles, false, "*.wav;*.aif;*.aiff;*.caf;*.mp3;*.m4a;*.flac"))
            addFile (f);

    for (auto& f : files)
    {
        Track t;
        t.name = f.getFileNameWithoutExtension();

        Clip c;
        c.name = t.name;
        c.audioFile = f;
        c.startSeconds = 0.0;

        juce::AudioFormatManager formats;
        formats.registerBasicFormats();

        if (std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (f)); reader != nullptr)
            c.lengthSeconds = reader->lengthInSamples / reader->sampleRate;

        if (c.lengthSeconds > 0.0)
            t.clips.push_back (c);

        project.tracks.push_back (std::move (t));
    }

    project.notes.add ("Logic's arrangement (where each region sits, MIDI, plugins) is stored in a private format ToneMatic "
                       "can't read. What came across: tempo " + juce::String (project.bpm, 2) + " BPM, "
                       + juce::String (project.timeSigNumerator) + "/" + juce::String (project.timeSigDenominator)
                       + (files.isEmpty() ? juce::String (" (the project has no audio files).")
                                          : ", and the project's " + juce::String (files.size()) + " audio file(s), each on its own track at the start."));
    project.notes.add ("For every region in its exact place: in Logic, File > Export > Project to Final Cut Pro XML, save it "
                       "next to the .logicx with the same name, and open the .logicx again (or open the .fcpxml directly). "
                       "For a complete mix transfer, File > Export > All Tracks as Audio Files gives stems that all start at bar 1.");

    if (project.tracks.empty())
        project.tracks.push_back ({ "Audio 1" });

    return {};
}
