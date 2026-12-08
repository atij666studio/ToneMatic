#include "Aaf.h"
#include "Cfb.h"
#include "SessionFiles.h"
#include <BinaryData_Aaf.h>

namespace Aaf
{
namespace
{
    // Property formats (pyaaf2's names).
    constexpr juce::uint16 SF_DATA = 0x82, SF_STRONG = 0x22, SF_VECTOR = 0x32, SF_SET = 0x3A, SF_WEAK = 0x02;

    // Baseline classes: AUID 0d010101-0101-XX00-060e-2b3402060101, told apart by XX.
    enum Class : juce::uint16
    {
        compositionMob = 0x3500, masterMob = 0x3600, sourceMob = 0x3700, timelineSlot = 0x3b00, sequence = 0x0f00, sourceClip = 0x1100,
        filler = 0x0900, transition = 0x1700, operationGroup = 0x0a00, selector = 0x0e00, essenceGroup = 0x0500,
        pcmDescriptor = 0x4800, waveDescriptor = 0x2c00, aifcDescriptor = 0x2600, soundDescriptor = 0x4200, multipleDescriptor = 0x4400,
        networkLocator = 0x3200, essenceData = 0x2300
    };

    std::array<juce::uint8, 16> classId (juce::uint16 cls)
    {
        // (stored as a GUID: the first three fields little-endian)
        return { 0x01, 0x01, 0x01, 0x0d, 0x01, 0x01, (juce::uint8) (cls & 0xFF), (juce::uint8) (cls >> 8), 0x06, 0x0e, 0x2b, 0x34, 0x02, 0x06, 0x01, 0x01 };
    }

    juce::uint16 classOf (const Cfb::Entry& e)
    {
        static const juce::uint8 tail[] = { 0x06, 0x0e, 0x2b, 0x34, 0x02, 0x06, 0x01, 0x01 };

        if (e.clsid[0] != 0x01 || e.clsid[1] != 0x01 || e.clsid[2] != 0x01 || e.clsid[3] != 0x0d || std::memcmp (e.clsid.data() + 8, tail, 8) != 0)
            return 0;   // (an extension class)

        return (juce::uint16) (e.clsid[6] | (e.clsid[7] << 8));
    }

    juce::uint16 rd16 (const void* p)   { auto b = static_cast<const juce::uint8*> (p); return (juce::uint16) (b[0] | (b[1] << 8)); }
    juce::uint32 rd32 (const void* p)   { auto b = static_cast<const juce::uint8*> (p); return (juce::uint32) b[0] | ((juce::uint32) b[1] << 8) | ((juce::uint32) b[2] << 16) | ((juce::uint32) b[3] << 24); }
    juce::int64 rd64 (const void* p)    { return (juce::int64) ((juce::uint64) rd32 (p) | ((juce::uint64) rd32 (static_cast<const juce::uint8*> (p) + 4) << 32)); }

    juce::MemoryBlock utf16z (const juce::String& s)
    {
        juce::MemoryBlock m;
        const auto u = s.toUTF16();
        const auto bytes = juce::CharPointer_UTF16::getBytesRequiredFor (s.getCharPointer());
        m.append (u.getAddress(), bytes);
        const juce::uint16 zero = 0;
        m.append (&zero, 2);
        return m;
    }

    juce::String fromUtf16 (const juce::MemoryBlock& m, size_t from = 0)
    {
        if (m.getSize() <= from + 1)
            return {};

        return juce::String (juce::CharPointer_UTF16 (reinterpret_cast<const juce::CharPointer_UTF16::CharType*> (static_cast<const char*> (m.getData()) + from)),
                             (m.getSize() - from) / 2).trimCharactersAtEnd (juce::String::charToString (0));
    }

    template <typename T> juce::MemoryBlock le (T v)
    {
        juce::MemoryBlock m (sizeof (T));
        for (size_t i = 0; i < sizeof (T); ++i)
            static_cast<juce::uint8*> (m.getData())[i] = (juce::uint8) ((juce::uint64) v >> (8 * i));
        return m;
    }

    juce::MemoryBlock rational (int num, int den)   { auto m = le<juce::int32> (num); m.append (le<juce::int32> (den).getData(), 4); return m; }

    juce::MemoryBlock timestamp()
    {
        const auto t = juce::Time::getCurrentTime();
        juce::uint8 b[8] = { (juce::uint8) (t.getYear() & 0xFF), (juce::uint8) (t.getYear() >> 8), (juce::uint8) (t.getMonth() + 1), (juce::uint8) t.getDayOfMonth(),
                             (juce::uint8) t.getHours(), (juce::uint8) t.getMinutes(), (juce::uint8) t.getSeconds(), 0 };
        return { b, 8 };
    }

    using MobId = std::array<juce::uint8, 32>;

    MobId newMobId()
    {
        MobId id {};
        const juce::uint8 label[] = { 0x06, 0x0a, 0x2b, 0x34, 0x01, 0x01, 0x01, 0x05, 0x01, 0x01, 0x0f, 0x20, 0x13, 0x00, 0x00, 0x00 };
        std::memcpy (id.data(), label, 16);
        const auto uuid = juce::Uuid();
        std::memcpy (id.data() + 16, uuid.getRawData(), 16);
        return id;
    }

    //==============================================================================
    // Writing: an object is a storage with its CLSID and a "properties" stream.
    struct Writer
    {
        Cfb::Entry& e;
        std::vector<std::pair<juce::uint16, std::pair<juce::uint16, juce::MemoryBlock>>> props;

        Writer (Cfb::Entry& entry, juce::uint16 cls) : e (entry)   { e.clsid = classId (cls); }
        ~Writer()   { flush(); }

        void data (juce::uint16 pid, const juce::MemoryBlock& d)    { props.push_back ({ pid, { SF_DATA, d } }); }
        void raw (juce::uint16 pid, juce::uint16 format, const juce::MemoryBlock& d)   { props.push_back ({ pid, { format, d } }); }

        // A strong reference to one object, made here.
        Cfb::Entry& strong (juce::uint16 pid, const juce::String& name)
        {
            props.push_back ({ pid, { SF_STRONG, utf16z (name) } });
            return e.addStorage (name);
        }

        // A strong vector: the index stream and the objects' storages "name{0}", "name{1}"...
        std::vector<Cfb::Entry*> vector (juce::uint16 pid, const juce::String& name, int count)
        {
            props.push_back ({ pid, { SF_VECTOR, utf16z (name) } });
            juce::MemoryBlock index;
            index.append (le<juce::uint32> ((juce::uint32) count).getData(), 4);
            index.append (le<juce::uint32> ((juce::uint32) count).getData(), 4);
            index.append (le<juce::uint32> (0xFFFFFFFFu).getData(), 4);
            std::vector<Cfb::Entry*> out;

            for (int i = 0; i < count; ++i)
            {
                index.append (le<juce::uint32> ((juce::uint32) i).getData(), 4);
                out.push_back (&e.addStorage (name + "{" + juce::String::toHexString (i) + "}"));
            }

            e.addStream (name + " index", index.getData(), index.getSize());
            return out;
        }

        void flush()
        {
            juce::MemoryBlock s;
            const juce::uint8 head[] = { 0x4c, 32 };
            s.append (head, 2);
            s.append (le<juce::uint16> ((juce::uint16) props.size()).getData(), 2);

            for (auto& [pid, p] : props)
            {
                s.append (le<juce::uint16> (pid).getData(), 2);
                s.append (le<juce::uint16> (p.first).getData(), 2);
                s.append (le<juce::uint16> ((juce::uint16) p.second.getSize()).getData(), 2);
            }

            for (auto& [pid, p] : props)
                s.append (p.second.getData(), p.second.getSize());

            e.addStream ("properties", s.getData(), s.getSize());
        }
    };

    //==============================================================================
    // Reading.
    struct Obj
    {
        const Cfb::Entry* e = nullptr;
        juce::uint16 cls = 0;
        std::map<juce::uint16, juce::MemoryBlock> props;

        bool has (juce::uint16 pid) const   { return props.count (pid) > 0; }
        const juce::MemoryBlock* get (juce::uint16 pid) const   { auto it = props.find (pid); return it != props.end() ? &it->second : nullptr; }
        juce::int64 i64 (juce::uint16 pid, juce::int64 fallback = 0) const   { auto* m = get (pid); return m != nullptr && m->getSize() >= 8 ? rd64 (m->getData()) : fallback; }
        juce::uint32 u32 (juce::uint16 pid, juce::uint32 fallback = 0) const { auto* m = get (pid); return m != nullptr && m->getSize() >= 4 ? rd32 (m->getData()) : fallback; }
        juce::String text (juce::uint16 pid) const   { auto* m = get (pid); return m != nullptr ? fromUtf16 (*m) : juce::String(); }

        double rate (juce::uint16 pid) const
        {
            auto* m = get (pid);

            if (m == nullptr || m->getSize() < 8)
                return 0.0;

            const auto num = (juce::int32) rd32 (m->getData()), den = (juce::int32) rd32 (static_cast<const char*> (m->getData()) + 4);
            return den != 0 ? (double) num / den : 0.0;
        }

        MobId mobId (juce::uint16 pid) const
        {
            MobId id {};
            if (auto* m = get (pid); m != nullptr && m->getSize() >= 32)
                std::memcpy (id.data(), m->getData(), 32);
            return id;
        }
    };

    Obj readObj (const Cfb::Entry* e)
    {
        Obj o;
        o.e = e;

        if (e == nullptr)
            return o;

        o.cls = classOf (*e);

        if (auto* p = e->find ("properties"))
        {
            auto* d = static_cast<const juce::uint8*> (p->data.getData());
            const size_t size = p->data.getSize();

            if (size >= 4 && d[0] == 0x4c)
            {
                const int count = rd16 (d + 2);
                size_t offset = 4 + (size_t) count * 6;

                for (int i = 0; i < count && 4 + (size_t) i * 6 + 6 <= size; ++i)
                {
                    const auto pid = rd16 (d + 4 + i * 6), len = rd16 (d + 4 + i * 6 + 4);

                    if (offset + len > size)
                        break;

                    o.props[pid] = juce::MemoryBlock (d + offset, len);
                    offset += len;
                }
            }
        }

        return o;
    }

    Obj strongRef (const Obj& o, juce::uint16 pid)
    {
        if (auto* m = o.get (pid))
            return readObj (o.e->find (fromUtf16 (*m)));

        return {};
    }

    std::vector<Obj> vectorRef (const Obj& o, juce::uint16 pid)
    {
        std::vector<Obj> out;
        auto* m = o.get (pid);

        if (m == nullptr)
            return out;

        const auto name = fromUtf16 (*m);
        auto* index = o.e->find (name + " index");

        if (index == nullptr || index->data.getSize() < 12)
            return out;

        auto* d = static_cast<const juce::uint8*> (index->data.getData());
        const auto count = rd32 (d);

        for (juce::uint32 i = 0; i < count && 12 + (i + 1) * 4 <= index->data.getSize(); ++i)
            out.push_back (readObj (o.e->find (name + "{" + juce::String::toHexString ((juce::int64) rd32 (d + 12 + i * 4)) + "}")));

        return out;
    }

    std::vector<Obj> setRef (const Obj& o, juce::uint16 pid)
    {
        std::vector<Obj> out;
        auto* m = o.get (pid);

        if (m == nullptr)
            return out;

        const auto name = fromUtf16 (*m);
        auto* index = o.e->find (name + " index");

        if (index == nullptr || index->data.getSize() < 15)
            return out;

        auto* d = static_cast<const juce::uint8*> (index->data.getData());
        const auto count = rd32 (d);
        const int keySize = d[14];
        size_t at = 15;

        for (juce::uint32 i = 0; i < count && at + 8 + (size_t) keySize <= index->data.getSize(); ++i, at += 8 + (size_t) keySize)
            out.push_back (readObj (o.e->find (name + "{" + juce::String::toHexString ((juce::int64) rd32 (d + at)) + "}")));

        return out;
    }

    juce::String urlToPath (juce::String url)
    {
        if (url.startsWithIgnoreCase ("file://"))
            url = url.substring (7);

        if (url.startsWithIgnoreCase ("localhost/"))
            url = url.substring (9);

        url = juce::URL::removeEscapeChars (url);

        if (url.startsWith ("/") && url.length() > 2 && url[2] == ':')
            url = url.substring (1);   // /C:/... -> C:/...

        return url.replaceCharacter ('/', '\\');
    }

    juce::String pathToUrl (const juce::File& f)
    {
        auto path = f.getFullPathName().replaceCharacter ('\\', '/');
        juce::String out ("file:///");
        const auto utf8 = path.toUTF8();

        for (auto* c = utf8.getAddress(); *c != 0; ++c)
        {
            const auto b = (juce::uint8) *c;

            if (juce::CharacterFunctions::isLetterOrDigit ((char) b) && b < 128)
                out << (char) b;
            else if (juce::String ("/:-._~").containsChar ((juce::juce_wchar) b))
                out << (char) b;
            else
                out << "%" << juce::String::toHexString ((int) b).toUpperCase().paddedLeft ('0', 2);
        }

        return out;
    }
}

//==============================================================================
Report exportSession (te::Edit& edit, const juce::File& dest)
{
    Report r;
    Cfb::File file;

    if (auto error = file.read (BinaryData_Aaf::template_aaf, (size_t) BinaryData_Aaf::template_aafSize); error.isNotEmpty())
        return { false, "The AAF template: " + error };

    auto* header = file.root.find ("Header-2");
    auto* content = header != nullptr ? header->find ("Content-3b03") : nullptr;

    if (content == nullptr)
        return { false, "The AAF template has no Content." };

    // The weak reference to the Sound data definition, as the template's own sound clips carry it.
    juce::MemoryBlock soundRef;
    {
        std::function<void (const Cfb::Entry&)> find = [&] (const Cfb::Entry& e)
        {
            if (soundRef.getSize() > 0)
                return;

            const auto o = readObj (&e);

            if (o.cls == sequence)
                if (auto* m = o.get (0x0201))
                    soundRef = *m;

            for (auto& c : e.children)
                if (c->storage)
                    find (*c);
        };

        find (*content);
    }

    if (soundRef.getSize() == 0)
        return { false, "The AAF template has no sound data definition." };

    content->children.clear();

    // What's in the session: each audio track's clips, in seconds.
    struct Clip { juce::File file; double start, length, offset; };
    struct Track { juce::String name; std::vector<Clip> clips; };
    std::vector<Track> tracks;
    juce::StringArray notes;

    for (auto* t : te::getAudioTracks (edit))
    {
        Track track { t->getName(), {} };

        for (auto* c : t->getClips())
            if (auto* wc = dynamic_cast<te::WaveAudioClip*> (c))
            {
                if (! wc->getAudioFile().getFile().existsAsFile())
                    continue;

                if (std::abs (wc->getSpeedRatio() - 1.0) > 1.0e-6 || std::abs (wc->getPitchChange()) > 1.0e-3f || wc->getAutoTempo())
                    notes.addIfNotAlreadyThere ("stretched or transposed clips go as they are on disk");

                const auto pos = wc->getPosition();
                track.clips.push_back ({ wc->getAudioFile().getFile(), pos.getStart().inSeconds(), pos.getLength().inSeconds(), pos.getOffset().inSeconds() });
            }

        if (! track.clips.empty())
        {
            std::sort (track.clips.begin(), track.clips.end(), [] (auto& a, auto& b) { return a.start < b.start; });
            tracks.push_back (track);
        }
    }

    if (tracks.empty())
        return { false, "No audio clips to export." };

    // A master mob (and file source mob) per audio file.
    struct Media { MobId master, source; double rate = 48000.0; juce::int64 length = 0; int channels = 1, bits = 24; };
    std::map<juce::String, Media> media;
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();

    for (auto& t : tracks)
        for (auto& c : t.clips)
            if (media.count (c.file.getFullPathName()) == 0)
            {
                Media m;
                m.master = newMobId();
                m.source = newMobId();

                if (std::unique_ptr<juce::AudioFormatReader> reader { fm.createReaderFor (c.file) })
                {
                    m.rate = reader->sampleRate;
                    m.length = reader->lengthInSamples;
                    m.channels = (int) reader->numChannels;
                    m.bits = (int) reader->bitsPerSample;
                }

                media[c.file.getFullPathName()] = m;
            }

    const int compositionRate = 48000;
    std::vector<std::pair<MobId, std::function<void (Cfb::Entry&)>>> mobs;   // (built in the Mobs set's order)
    const auto now = timestamp();

    auto mobCommon = [&] (Writer& w, const MobId& id, const juce::String& name)
    {
        w.data (0x4402, utf16z (name));
        w.data (0x4401, juce::MemoryBlock (id.data(), 32));
        w.data (0x4405, now);
        w.data (0x4404, now);
    };

    auto slotCommon = [&] (Writer& w, juce::uint32 slotId, const juce::String& name, int rate, int physicalTrack)
    {
        w.data (0x4801, le<juce::uint32> (slotId));
        w.data (0x4802, utf16z (name));

        if (physicalTrack > 0)
            w.data (0x4804, le<juce::uint32> ((juce::uint32) physicalTrack));

        w.data (0x4b02, le<juce::int64> (0));
        w.data (0x4b01, rational (rate, 1));
    };

    auto writeSourceClip = [&] (Cfb::Entry& e, juce::int64 length, juce::int64 start, const MobId& source, juce::uint32 slot)
    {
        Writer w (e, sourceClip);
        w.raw (0x0201, SF_WEAK, soundRef);
        w.data (0x0202, le<juce::int64> (length));
        w.data (0x1201, le<juce::int64> (start));
        w.data (0x1101, juce::MemoryBlock (source.data(), 32));
        w.data (0x1102, le<juce::uint32> (slot));
    };

    // The composition.
    const auto compositionId = newMobId();
    const auto sessionName = edit.getName().isNotEmpty() ? edit.getName() : juce::String ("ToneMatic");
    int clipCount = 0;

    mobs.push_back ({ compositionId, [&] (Cfb::Entry& e)
    {
        Writer w (e, compositionMob);
        mobCommon (w, compositionId, sessionName);
        auto slots = w.vector (0x4403, "Slots-4403", (int) tracks.size());

        for (size_t t = 0; t < tracks.size(); ++t)
        {
            Writer slot (*slots[t], timelineSlot);
            slotCommon (slot, (juce::uint32) t + 1, tracks[t].name, compositionRate, (int) t + 1);

            // Fillers in the gaps, the clips (an overlap: the later clip starts where the earlier ends).
            struct Part { bool clip; juce::int64 length, start; const Media* m; };
            std::vector<Part> parts;
            juce::int64 cursor = 0;

            for (auto& c : tracks[t].clips)
            {
                auto start = (juce::int64) std::llround (c.start * compositionRate);
                auto length = (juce::int64) std::llround (c.length * compositionRate);
                double offset = c.offset;

                if (start < cursor)
                {
                    const auto cut = cursor - start;
                    length -= cut;
                    offset += (double) cut / compositionRate;
                    start = cursor;
                }

                if (length <= 0)
                    continue;

                if (start > cursor)
                    parts.push_back ({ false, start - cursor, 0, nullptr });

                const auto& m = media[c.file.getFullPathName()];
                parts.push_back ({ true, length, (juce::int64) std::llround (offset * m.rate), &m });
                cursor = start + length;
                ++clipCount;
            }

            Writer seq (slot.strong (0x4803, "Segment-4803"), sequence);
            seq.raw (0x0201, SF_WEAK, soundRef);
            seq.data (0x0202, le<juce::int64> (cursor));
            auto comps = seq.vector (0x1001, "Components-1001", (int) parts.size());

            for (size_t i = 0; i < parts.size(); ++i)
            {
                if (parts[i].clip)
                {
                    writeSourceClip (*comps[i], parts[i].length, parts[i].start, parts[i].m->master, 1);
                }
                else
                {
                    Writer f (*comps[i], filler);
                    f.raw (0x0201, SF_WEAK, soundRef);
                    f.data (0x0202, le<juce::int64> (parts[i].length));
                }
            }
        }
    } });

    // The master and file source mobs.
    for (auto& [path, m] : media)
    {
        const auto f = juce::File (path);
        const auto* mm = &m;

        mobs.push_back ({ m.master, [f, mm, &mobCommon, &slotCommon, &writeSourceClip, &soundRef] (Cfb::Entry& e)
        {
            Writer w (e, masterMob);
            mobCommon (w, mm->master, f.getFileNameWithoutExtension());
            auto slots = w.vector (0x4403, "Slots-4403", 1);
            Writer slot (*slots[0], timelineSlot);
            slotCommon (slot, 1, {}, (int) mm->rate, 1);
            writeSourceClip (slot.strong (0x4803, "Segment-4803"), mm->length, 0, mm->source, 1);
            juce::ignoreUnused (soundRef);
        } });

        mobs.push_back ({ m.source, [f, mm, &mobCommon, &slotCommon, &soundRef] (Cfb::Entry& e)
        {
            Writer w (e, sourceMob);
            mobCommon (w, mm->source, f.getFileName());
            auto slots = w.vector (0x4403, "Slots-4403", 1);
            {
                Writer slot (*slots[0], timelineSlot);
                slotCommon (slot, 1, {}, (int) mm->rate, 0);
                Writer seq (slot.strong (0x4803, "Segment-4803"), sequence);
                seq.raw (0x0201, SF_WEAK, soundRef);
                seq.data (0x0202, le<juce::int64> (0));
                auto comps = seq.vector (0x1001, "Components-1001", 1);
                Writer end (*comps[0], sourceClip);   // (the end of the chain: no source)
                end.raw (0x0201, SF_WEAK, soundRef);
                end.data (0x0202, le<juce::int64> (mm->length));
                end.data (0x1201, le<juce::int64> (0));
                end.data (0x1101, juce::MemoryBlock (32, true));
                end.data (0x1102, le<juce::uint32> (0));
            }

            Writer d (w.strong (0x4701, "EssenceDescription-4701"), pcmDescriptor);
            const int bytes = (mm->bits + 7) / 8;
            d.data (0x3001, rational ((int) mm->rate, 1));
            d.data (0x3d03, rational ((int) mm->rate, 1));
            d.data (0x3d07, le<juce::uint32> ((juce::uint32) mm->channels));
            d.data (0x3d01, le<juce::uint32> ((juce::uint32) mm->bits));
            d.data (0x3d0a, le<juce::uint16> ((juce::uint16) (bytes * mm->channels)));
            d.data (0x3d09, le<juce::uint32> ((juce::uint32) (mm->rate * bytes * mm->channels)));
            d.data (0x3002, le<juce::int64> (mm->length));
            auto locs = d.vector (0x2f01, "Locator-2f01", 1);
            Writer loc (*locs[0], networkLocator);
            loc.data (0x4001, utf16z (pathToUrl (f)));
        } });
    }

    // Content: the Mobs set (keyed by MobID) and its objects.
    {
        Writer w (*content, 0x1800);
        w.raw (0x1901, SF_SET, utf16z ("Mobs-1901"));
        juce::MemoryBlock index;
        index.append (le<juce::uint32> ((juce::uint32) mobs.size()).getData(), 4);
        index.append (le<juce::uint32> ((juce::uint32) mobs.size()).getData(), 4);
        index.append (le<juce::uint32> (0xFFFFFFFFu).getData(), 4);
        index.append (le<juce::uint16> (0x4401).getData(), 2);
        const juce::uint8 keySize = 32;
        index.append (&keySize, 1);

        for (size_t i = 0; i < mobs.size(); ++i)
        {
            index.append (le<juce::uint32> ((juce::uint32) i).getData(), 4);
            index.append (le<juce::uint32> (1).getData(), 4);
            index.append (mobs[i].first.data(), 32);
            mobs[i].second (content->addStorage ("Mobs-1901{" + juce::String::toHexString ((int) i) + "}"));
        }

        content->addStream ("Mobs-1901 index", index.getData(), index.getSize());
    }

    if (auto error = file.write (dest); error.isNotEmpty())
        return { false, error };

    r.ok = true;
    r.text << dest.getFileName() << ": " << (int) tracks.size() << " audio tracks, " << clipCount << " clips, " << (int) media.size()
           << " audio files linked where they are (send the Audio Files folder with it)."
           << (notes.isEmpty() ? juce::String() : " Note: " + notes.joinIntoString ("; ") + ".")
           << " Clip gain, fades and plugins aren't in AAF exports from ToneMatic.";
    return r;
}

//==============================================================================
Report importInto (te::Edit& edit, const juce::File& aafFile, const juce::File& audioFolder)
{
    Report r;
    Cfb::File file;

    if (auto error = file.read (aafFile); error.isNotEmpty())
        return { false, aafFile.getFileName() + ": " + error };

    auto* header = file.root.find ("Header-2");

    if (header == nullptr)
    {
        // (The header's storage name comes from the root's properties.)
        const auto root = readObj (&file.root);

        for (auto& [pid, data] : root.props)
            if (auto* e = file.root.find (fromUtf16 (data)); e != nullptr && fromUtf16 (data).startsWith ("Header"))
                header = e;
    }

    if (header == nullptr)
        return { false, "Not an AAF file (no Header)." };

    const auto head = readObj (header);
    const auto content = strongRef (head, 0x3b03);

    if (content.e == nullptr)
        return { false, "The AAF has no Content." };

    std::map<MobId, Obj> mobs;
    std::vector<Obj> compositions;

    for (auto& m : setRef (content, 0x1901))
    {
        mobs[m.mobId (0x4401)] = m;

        if (m.cls == compositionMob)
            compositions.push_back (m);
    }

    std::map<MobId, Obj> essence;

    for (auto& d : setRef (content, 0x1902))
        essence[d.mobId (0x2701)] = d;

    if (compositions.empty())
        return { false, "The AAF has no composition (sequence) in it." };

    // (A file with several: the one with the most slots, as editors put the main sequence first or biggest.)
    auto composition = compositions.front();

    for (auto& c : compositions)
        if (vectorRef (c, 0x4403).size() > vectorRef (composition, 0x4403).size())
            composition = c;

    // Following a source clip down to the file: (the audio file, its offset in seconds), or nothing.
    std::map<MobId, juce::File> extracted;
    juce::StringArray problems;

    // A name for audio taken out of the AAF: the source's, without ".PHYS" or an audio extension.
    auto nameFor = [] (const Obj& mob)
    {
        auto n = mob.text (0x4402).trim();

        if (n.endsWithIgnoreCase (".PHYS"))
            n = n.dropLastCharacters (5);

        for (auto ext : { ".wav", ".aif", ".aiff", ".bwf", ".mxf" })
            if (n.endsWithIgnoreCase (ext))
                n = n.dropLastCharacters ((int) std::strlen (ext));

        return n.isNotEmpty() ? juce::File::createLegalFileName (n) : juce::String ("AAF audio");
    };

    auto fileOf = [&] (const Obj& sourceMobObj) -> juce::File
    {
        const auto id = sourceMobObj.mobId (0x4401);

        if (auto it = extracted.find (id); it != extracted.end())
            return it->second;

        auto descriptor = strongRef (sourceMobObj, 0x4701);

        if (descriptor.cls == multipleDescriptor)
        {
            const auto subs = vectorRef (descriptor, 0x6101);

            if (! subs.empty())
                descriptor = subs.front();
        }

        // Linked: the locator's URL, or the same name beside the AAF.
        for (auto& loc : vectorRef (descriptor, 0x2f01))
        {
            const auto path = urlToPath (loc.text (0x4001));
            const juce::File f (juce::File::isAbsolutePath (path) ? path : aafFile.getSiblingFile (path).getFullPathName());

            if (f.existsAsFile())
                return extracted[id] = f;

            if (auto beside = aafFile.getSiblingFile (f.getFileName()); beside.existsAsFile())
                return extracted[id] = beside;

            problems.addIfNotAlreadyThere ("missing: " + path);
        }

        // Embedded: the essence data's stream, written out as a WAV.
        auto it = essence.find (id);

        if (it == essence.end())
            return {};

        const auto* streamProp = it->second.get (0x2702);
        const auto* stream = streamProp != nullptr && streamProp->getSize() > 1 ? it->second.e->find (fromUtf16 (*streamProp, 1)) : nullptr;

        if (stream == nullptr)
            return {};

        const double rate = descriptor.rate (0x3001) > 0.0 ? descriptor.rate (0x3001) : descriptor.rate (0x3d03);
        const int channels = (int) juce::jmax (1u, descriptor.u32 (0x3d07, 1));
        const int bits = (int) descriptor.u32 (0x3d01, 16);
        const bool bigEndian = descriptor.cls == aifcDescriptor;
        auto* d = static_cast<const juce::uint8*> (stream->data.getData());
        size_t size = stream->data.getSize();

        // (A WAVE essence stream may be the whole file.)
        if (size > 12 && std::memcmp (d, "RIFF", 4) == 0)
        {
            audioFolder.createDirectory();
            const auto out = audioFolder.getNonexistentChildFile (nameFor (sourceMobObj), ".wav", false);
            out.replaceWithData (d, size);
            return extracted[id] = out;
        }

        if (rate <= 0.0 || (bits != 16 && bits != 24 && bits != 32))
        {
            problems.addIfNotAlreadyThere ("embedded audio in a form this can't read");
            return {};
        }

        const int bytes = bits / 8;
        const int frames = (int) (size / (size_t) (bytes * channels));
        juce::AudioBuffer<float> audio (channels, frames);

        for (int i = 0; i < frames; ++i)
            for (int ch = 0; ch < channels; ++ch)
            {
                const auto* s = d + ((size_t) i * channels + ch) * bytes;
                juce::int32 v = 0;

                for (int b = 0; b < bytes; ++b)
                    v |= (juce::int32) s[bigEndian ? bytes - 1 - b : b] << (8 * b);

                v <<= (32 - bits);   // (sign-extended from the top)
                audio.setSample (ch, i, (float) v / 2147483648.0f);
            }

        audioFolder.createDirectory();
        const auto out = audioFolder.getNonexistentChildFile (nameFor (sourceMobObj), ".wav", false);
        std::unique_ptr<juce::OutputStream> os (out.createOutputStream().release());

        if (auto w = juce::WavAudioFormat().createWriterFor (os, juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (channels).withBitsPerSample (juce::jmin (bits, 24))))
            w->writeFromAudioSampleBuffer (audio, 0, frames);

        return extracted[id] = out;
    };

    // The segment of a slot at an offset (in that slot's units): the clip there and how far into it.
    std::function<bool (const Obj&, juce::int64, Obj&, juce::int64&)> clipAt = [&] (const Obj& seg, juce::int64 offset, Obj& clip, juce::int64& into) -> bool
    {
        switch (seg.cls)
        {
            case sourceClip:   clip = seg; into = offset; return true;
            case sequence:
            {
                juce::int64 pos = 0;

                for (auto& c : vectorRef (seg, 0x1001))
                {
                    const auto length = c.i64 (0x0202);

                    if (c.cls == transition)
                    {
                        pos -= length;
                        continue;
                    }

                    if (offset < pos + length)
                        return clipAt (c, offset - pos, clip, into);

                    pos += length;
                }

                return false;
            }
            case operationGroup: { auto in = vectorRef (seg, 0x0b02); return ! in.empty() && clipAt (in.front(), offset, clip, into); }
            case selector:       return clipAt (strongRef (seg, 0x0f01), offset, clip, into);
            case essenceGroup:   { auto c = vectorRef (seg, 0x0501); return ! c.empty() && clipAt (c.front(), offset, clip, into); }
            default:             return false;
        }
    };

    // (A clip's StartTime is in the units of the slot it points at; `extraSeconds` is how far past it.)
    std::function<bool (const Obj&, double, juce::File&, double&, int)> resolve = [&] (const Obj& clip, double extraSeconds, juce::File& out, double& seconds, int depth) -> bool
    {
        if (depth > 16)
            return false;

        auto it = mobs.find (clip.mobId (0x1101));

        if (it == mobs.end())
            return false;

        const auto& mob = it->second;
        const auto slotId = clip.u32 (0x1102);

        for (auto& slot : vectorRef (mob, 0x4403))
        {
            if (slot.u32 (0x4801) != slotId)
                continue;

            const double rate = slot.rate (0x4b01);

            if (rate <= 0.0)
                return false;

            const juce::int64 units = clip.i64 (0x1201) + (juce::int64) std::llround (extraSeconds * rate) + slot.i64 (0x4b02);

            if (mob.cls == sourceMob)
                if (auto f = fileOf (mob); f != juce::File())
                {
                    out = f;
                    seconds = (double) units / rate;
                    return true;
                }

            Obj next;
            juce::int64 into = 0;

            if (! clipAt (strongRef (slot, 0x4803), units, next, into))
                return false;

            return resolve (next, (double) into / rate, out, seconds, depth + 1);
        }

        return false;
    };

    // The composition's slots: each with audio becomes a track.
    edit.getUndoManager().beginNewTransaction ("Import AAF");
    int tracksMade = 0, clipsMade = 0;
    te::Track* after = te::getAllTracks (edit).getLast();

    for (auto& slot : vectorRef (composition, 0x4403))
    {
        const double rate = slot.rate (0x4b01);
        const auto segment = strongRef (slot, 0x4803);

        if (rate <= 0.0 || segment.e == nullptr)
            continue;

        std::vector<Obj> parts = segment.cls == sequence ? vectorRef (segment, 0x1001) : std::vector<Obj> { segment };
        juce::int64 pos = 0;
        te::AudioTrack::Ptr track;

        for (auto& part : parts)
        {
            const auto length = part.i64 (0x0202);

            if (part.cls == transition)
            {
                pos -= length;
                continue;
            }

            Obj clip;
            juce::int64 into = 0;

            if (part.cls != filler && clipAt (part, 0, clip, into))
            {
                juce::File f;
                double offset = 0.0;

                if (resolve (clip, (double) into / rate, f, offset, 0))
                {
                    if (track == nullptr)
                    {
                        track = edit.insertNewAudioTrack (te::TrackInsertPoint (after != nullptr ? after->getParentTrack() : nullptr, after), nullptr);

                        if (track == nullptr)
                            break;

                        const auto name = slot.text (0x4802);
                        track->setName (name.isNotEmpty() ? name : composition.text (0x4402) + " " + juce::String (slot.u32 (0x4801)));
                        after = track.get();
                        ++tracksMade;
                    }

                    const auto start = te::TimePosition::fromSeconds ((double) pos / rate);
                    track->insertWaveClip (f.getFileNameWithoutExtension(), f,
                                           { { start, start + te::TimeDuration::fromSeconds ((double) length / rate) }, te::TimeDuration::fromSeconds (offset) }, false);
                    ++clipsMade;
                }
            }

            pos += length;
        }
    }

    r.ok = tracksMade > 0;
    r.text << aafFile.getFileName() << ": \"" << composition.text (0x4402) << "\" -- " << tracksMade << " audio tracks, " << clipsMade << " clips"
           << (problems.isEmpty() ? juce::String() : " (" + problems.joinIntoString ("; ") + ")");
    return r;
}

void exportWithChooser (te::Edit& edit, const juce::File& sessionFile)
{
    auto chooser = std::make_shared<juce::FileChooser> ("Export AAF (Pro Tools, Media Composer, Nuendo, Premiere...)",
                                                        sessionFile != juce::File() ? sessionFile.withFileExtension (".aaf") : juce::File(), "*.aaf");
    auto* e = &edit;

    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting, [chooser, e] (const juce::FileChooser& fc)
    {
        if (fc.getResult() == juce::File())
            return;

        const auto r = exportSession (*e, fc.getResult().withFileExtension (".aaf"));
        juce::AlertWindow::showMessageBoxAsync (r.ok ? juce::MessageBoxIconType::InfoIcon : juce::MessageBoxIconType::WarningIcon, "Export AAF", r.text);
    });
}

void importWithChooser (te::Edit& edit, const juce::File& audioFolder)
{
    auto chooser = std::make_shared<juce::FileChooser> ("Import AAF", juce::File(), "*.aaf");
    auto* e = &edit;

    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [chooser, e, audioFolder] (const juce::FileChooser& fc)
    {
        if (! fc.getResult().existsAsFile())
            return;

        const auto r = importInto (*e, fc.getResult(), audioFolder);
        juce::AlertWindow::showMessageBoxAsync (r.ok ? juce::MessageBoxIconType::InfoIcon : juce::MessageBoxIconType::WarningIcon, "Import AAF", r.text);
    });
}

juce::String test (te::Edit& edit, const juce::File& folder)
{
    juce::String report;
    folder.createDirectory();

    // 1. The session out, and back in (into the same session, as new tracks) -- with a clip after a gap,
    // starting 1.5 s into its file, so fillers and offsets are in it too.
    if (auto* first = te::getAudioTracks (edit).getFirst())
        if (auto* wc = dynamic_cast<te::WaveAudioClip*> (first->getClips().getFirst()))
        {
            const auto at = te::TimePosition::fromSeconds (20.0);
            first->insertWaveClip ("Later", wc->getAudioFile().getFile(), { { at, at + te::TimeDuration::fromSeconds (2.0) }, te::TimeDuration::fromSeconds (1.5) }, false);
        }

    const auto aaf = folder.getChildFile ("Test.aaf");
    const auto out = exportSession (edit, aaf);
    report << "export: " << out.text << " (" << aaf.getSize() / 1024 << " KB)" << juce::newLine;

    juce::StringArray before;

    for (auto* t : te::getAudioTracks (edit))
        for (auto* c : t->getClips())
            if (auto* wc = dynamic_cast<te::WaveAudioClip*> (c))
                before.add (t->getName() + ": " + wc->getAudioFile().getFile().getFileName() + " @" + juce::String (wc->getPosition().getStart().inSeconds(), 3)
                            + " +" + juce::String (wc->getPosition().getLength().inSeconds(), 3) + " from " + juce::String (wc->getPosition().getOffset().inSeconds(), 3));

    const int tracksBefore = te::getAudioTracks (edit).size();
    const auto in = importInto (edit, aaf, folder.getChildFile ("Imported Audio"));
    report << "import back: " << in.text << juce::newLine;

    juce::StringArray after;
    auto tracks = te::getAudioTracks (edit);

    for (int i = tracksBefore; i < tracks.size(); ++i)
        for (auto* c : tracks[i]->getClips())
            if (auto* wc = dynamic_cast<te::WaveAudioClip*> (c))
                after.add (tracks[i]->getName() + ": " + wc->getAudioFile().getFile().getFileName() + " @" + juce::String (wc->getPosition().getStart().inSeconds(), 3)
                           + " +" + juce::String (wc->getPosition().getLength().inSeconds(), 3) + " from " + juce::String (wc->getPosition().getOffset().inSeconds(), 3));

    report << "round trip: " << (before == after ? "every clip back where it was" : "DIFFERENT") << " (" << before.size() << " clips)" << juce::newLine;

    if (before != after)
        report << "  before: " << before.joinIntoString (" | ") << juce::newLine << "  after:  " << after.joinIntoString (" | ") << juce::newLine;

    // 2. An AAF from elsewhere (pyaaf2: embedded audio, and a clip that starts inside its file).
    const juce::File other (juce::SystemStats::getEnvironmentVariable ("TONEMATIC_AAF_IMPORT", {}));

    if (other.existsAsFile())
    {
        const int n = te::getAudioTracks (edit).size();
        const auto r = importInto (edit, other, folder.getChildFile ("Imported Audio"));
        report << "pyaaf2's AAF: " << r.text << juce::newLine;

        auto all = te::getAudioTracks (edit);

        for (int i = n; i < all.size(); ++i)
            for (auto* c : all[i]->getClips())
                if (auto* wc = dynamic_cast<te::WaveAudioClip*> (c))
                {
                    std::unique_ptr<juce::AudioFormatReader> reader (juce::WavAudioFormat().createReaderFor (wc->getAudioFile().getFile().createInputStream().release(), true));
                    report << "  " << all[i]->getName() << ": " << wc->getAudioFile().getFile().getFileName() << " @" << juce::String (wc->getPosition().getStart().inSeconds(), 3)
                           << " +" << juce::String (wc->getPosition().getLength().inSeconds(), 3) << " from " << juce::String (wc->getPosition().getOffset().inSeconds(), 3)
                           << (reader != nullptr ? ", " + juce::String (reader->sampleRate / 1000.0, 1) + " kHz " + juce::String ((int) reader->numChannels) + " ch "
                                                   + juce::String ((double) reader->lengthInSamples / reader->sampleRate, 2) + " s" : juce::String (", unreadable"))
                           << juce::newLine;
                }
    }
    else
    {
        report << "(no TONEMATIC_AAF_IMPORT file: pyaaf2 not available to make one)" << juce::newLine;
    }

    return report;
}
}
