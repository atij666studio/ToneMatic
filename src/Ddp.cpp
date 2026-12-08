#include "Ddp.h"

namespace Ddp
{
namespace
{
    constexpr int sectorBytes = 2352;
    constexpr int trackOnePregap = 150;   // 2 s

    // A fixed-width ASCII record, filled with spaces.
    struct Record
    {
        explicit Record (int size) : bytes ((size_t) size, ' ') {}
        std::string bytes;

        void text (int offset, int width, const juce::String& s)
        {
            const auto t = s.substring (0, width);

            for (int i = 0; i < t.length(); ++i)
                bytes[(size_t) (offset + i)] = (char) (t[i] < 128 ? t[i] : '?');
        }

        void number (int offset, int width, juce::int64 v)   { text (offset, width, juce::String (v).paddedLeft (' ', width)); }
    };

    juce::String upcOf (const Disc& d)
    {
        const auto digits = d.upc.retainCharacters ("0123456789");
        return digits.length() == 12 ? "0" + digits : digits.length() == 13 ? digits : juce::String();   // (a UPC-A is the EAN-13 without its leading 0)
    }

    bool trackOneHasPregapIndex (const Disc& d)   { return ! d.tracks.empty() && d.tracks[0].index0 >= 0; }
    juce::int64 shiftOf (const Disc& d)           { return trackOneHasPregapIndex (d) ? 0 : trackOnePregap; }

    juce::String msf (juce::int64 sectors)
    {
        return juce::String (sectors / 4500).paddedLeft ('0', 2) + juce::String ((sectors / 75) % 60).paddedLeft ('0', 2) + juce::String (sectors % 75).paddedLeft ('0', 2);
    }

    juce::String twoDigits (int n)   { return juce::String (n).paddedLeft ('0', 2); }

    // ISO 8859-1 bytes of a string (anything outside it becomes '?').
    std::string latin1 (const juce::String& s)
    {
        std::string out;

        for (auto c = s.getCharPointer(); ! c.isEmpty(); ++c)
            out.push_back ((char) (*c < 256 ? (unsigned char) *c : '?'));

        return out;
    }

    juce::uint16 crc16 (const juce::uint8* data, int n)
    {
        juce::uint16 crc = 0;

        for (int i = 0; i < n; ++i)
        {
            crc ^= (juce::uint16) (data[i] << 8);

            for (int b = 0; b < 8; ++b)
                crc = (juce::uint16) ((crc & 0x8000) ? (crc << 1) ^ 0x1021 : crc << 1);
        }

        return (juce::uint16) ~crc;
    }

    juce::uint32 crc32 (const juce::File& f)
    {
        static juce::uint32 table[256];
        static bool made = false;

        if (! made)
        {
            for (juce::uint32 i = 0; i < 256; ++i)
            {
                juce::uint32 c = i;

                for (int k = 0; k < 8; ++k)
                    c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;

                table[i] = c;
            }

            made = true;
        }

        juce::uint32 crc = 0xFFFFFFFFu;
        juce::FileInputStream in (f);
        juce::HeapBlock<juce::uint8> buffer (1 << 16);

        while (! in.isExhausted())
        {
            const int n = in.read (buffer, 1 << 16);

            if (n <= 0)
                break;

            for (int i = 0; i < n; ++i)
                crc = table[(crc ^ buffer[i]) & 0xFF] ^ (crc >> 8);
        }

        return crc ^ 0xFFFFFFFFu;
    }

    juce::String md5Of (const juce::File& f)
    {
        juce::FileInputStream in (f);
        return juce::MD5 (in).toHexString();
    }
}

juce::MemoryBlock ddpid (const Disc& d)
{
    Record r (128);
    r.text (0, 8, "DDP 2.00");
    r.text (8, 13, upcOf (d));
    r.text (87, 2, "CD");
    return { r.bytes.data(), r.bytes.size() };
}

juce::MemoryBlock ddpms (const Disc& d, juce::int64 imageSectors, int pqBytes, int cdTextBytes)
{
    juce::MemoryBlock out;

    auto packet = [&out] (const char* type, juce::int64 length, const char* sub, bool audio, juce::int64 pre2, const char* trk, const char* file)
    {
        Record r (128);
        r.text (0, 4, "VVVM");
        r.text (4, 2, type);
        r.number (14, 8, length);
        r.text (30, 8, sub);

        if (audio)
        {
            r.text (38, 2, "DA");
            r.text (40, 1, "7");
            r.text (41, 1, "1");
            r.number (46, 4, pre2);
        }

        r.text (55, 2, trk);
        r.number (71, 3, 17);
        r.text (74, 17, file);
        out.append (r.bytes.data(), r.bytes.size());
    };

    // (cue2ddp's order: CD-Text, PQ, audio.)
    if (cdTextBytes > 0)
        packet ("S0", cdTextBytes, "CDTEXT", false, 0, "00", "CDTEXT.BIN");

    packet ("S0", pqBytes, "PQ DESCR", false, 0, "", "SD");
    packet ("D0", imageSectors, "", true, d.tracks.empty() ? trackOnePregap : d.tracks[0].index1 + shiftOf (d), "", "IMAGE.DAT");
    return out;
}

juce::MemoryBlock pqDescriptor (const Disc& d, juce::int64 imageSectors)
{
    juce::MemoryBlock out;
    const auto shift = shiftOf (d);

    auto packet = [&out] (const juce::String& track, int index, juce::int64 time, const juce::String& isrc, const juce::String& upc)
    {
        Record r (64);
        r.text (0, 4, "VVVS");
        r.text (4, 2, track);
        r.text (6, 2, twoDigits (index));
        r.text (8, 8, msf (time).paddedLeft (' ', 8));
        r.text (16, 2, "01");
        r.text (20, 12, isrc);
        r.text (32, 13, upc);
        out.append (r.bytes.data(), r.bytes.size());
    };

    packet ("00", 0, 0, {}, upcOf (d));

    for (size_t i = 0; i < d.tracks.size(); ++i)
    {
        const auto& t = d.tracks[i];
        const auto number = twoDigits ((int) i + 1);
        const auto isrc = t.isrc.removeCharacters ("- ").toUpperCase();
        bool first = true;

        // Track 1 always has an index 00, at time 0.
        if (i == 0 || t.index0 >= 0)
        {
            packet (number, 0, i == 0 ? 0 : t.index0 + shift, isrc, {});
            first = false;
        }

        packet (number, 1, t.index1 + shift, first ? isrc : juce::String(), {});
        int index = 2;

        for (auto more : t.moreIndexes)
            packet (number, index++, more + shift, {}, {});
    }

    packet ("AA", 1, imageSectors, {}, {});
    packet ("AA", 1, imageSectors, {}, {});   // (the lead-out twice, as every writer studied does)
    return out;
}

juce::MemoryBlock cdText (const Disc& d)
{
    std::vector<std::array<juce::uint8, 18>> packs;
    std::array<int, 16> counts {};
    const int tracks = (int) d.tracks.size();

    auto addType = [&] (juce::uint8 type, std::function<juce::String (int)> textOf)   // textOf (0): the disc's; (n): track n's
    {
        bool any = false;

        for (int i = 0; i <= tracks; ++i)
            any = any || textOf (i).isNotEmpty();

        if (! any)
            return;

        // The strings one after another, each with its NUL; for each byte, whose string and where in it.
        std::string bytes;
        std::vector<std::pair<int, int>> owner;

        for (int i = 0; i <= tracks; ++i)
        {
            const auto s = latin1 (textOf (i)) + std::string (1, '\0');

            for (size_t k = 0; k < s.size(); ++k)
            {
                bytes.push_back (s[k]);
                owner.push_back ({ i, (int) k });
            }
        }

        for (size_t start = 0; start < bytes.size(); start += 12)
        {
            std::array<juce::uint8, 18> p {};
            p[0] = type;
            p[1] = (juce::uint8) owner[start].first;
            p[2] = (juce::uint8) packs.size();
            p[3] = (juce::uint8) juce::jmin (15, owner[start].second);

            for (size_t k = 0; k < 12 && start + k < bytes.size(); ++k)
                p[4 + k] = (juce::uint8) bytes[start + k];

            packs.push_back (p);
            ++counts[(size_t) (type - 0x80)];
        }
    };

    addType (0x80, [&] (int i) { return i == 0 ? d.title : d.tracks[(size_t) i - 1].title; });
    addType (0x81, [&] (int i) { return i == 0 ? d.performer : d.tracks[(size_t) i - 1].performer; });
    addType (0x82, [&] (int i) { return i == 0 ? d.songwriter : d.tracks[(size_t) i - 1].songwriter; });

    if (packs.empty())
        return {};

    // Size information: three packs whose payloads make 36 bytes.
    counts[15] = 3;
    std::array<juce::uint8, 36> info {};
    info[0] = 0x00;                       // ISO 8859-1
    info[1] = 1;
    info[2] = (juce::uint8) tracks;
    info[3] = 0;                          // copyright

    for (int t = 0; t < 16; ++t)
        info[(size_t) (4 + t)] = (juce::uint8) counts[(size_t) t];

    info[20] = (juce::uint8) (packs.size() + 3 - 1);   // block 0's last sequence number
    info[28] = 0x09;                      // English

    for (int k = 0; k < 3; ++k)
    {
        std::array<juce::uint8, 18> p {};
        p[0] = 0x8F;
        p[1] = (juce::uint8) k;
        p[2] = (juce::uint8) packs.size();

        for (int b = 0; b < 12; ++b)
            p[(size_t) (4 + b)] = info[(size_t) (k * 12 + b)];

        packs.push_back (p);
    }

    juce::MemoryBlock out;

    for (auto& p : packs)
    {
        const auto crc = crc16 (p.data(), 16);
        p[16] = (juce::uint8) (crc >> 8);
        p[17] = (juce::uint8) (crc & 0xFF);
        out.append (p.data(), p.size());
    }

    return out;
}

juce::String write (const Disc& d, const juce::File& audio, const juce::File& folder)
{
    if (d.tracks.empty() || d.tracks.size() > 99)
        return "A CD has 1 to 99 tracks.";

    if (! audio.existsAsFile() || audio.getSize() % sectorBytes != 0)
        return "The audio isn't whole CD sectors.";

    const auto shift = shiftOf (d);
    const juce::int64 imageSectors = audio.getSize() / sectorBytes + shift;

    if (imageSectors >= 100 * 4500)
        return "Longer than a CD address can reach (99:59:74).";

    const auto cdt = cdText (d);

    if (cdt.getSize() / 18 > 256)
        return "Too much CD-Text (more than 256 packs).";

    if (! folder.createDirectory())
        return "Couldn't make " + folder.getFullPathName();

    const auto pq = pqDescriptor (d, imageSectors);
    juce::StringArray names { "DDPID", "DDPMS" };

    if (! folder.getChildFile ("DDPID").replaceWithData (ddpid (d).getData(), 128)
         || ! folder.getChildFile ("DDPMS").replaceWithData (ddpms (d, imageSectors, (int) pq.getSize(), (int) cdt.getSize()).getData(),
                                                             (cdt.getSize() > 0 ? 3 : 2) * 128))
        return "Couldn't write the DDP map";

    if (cdt.getSize() > 0)
    {
        folder.getChildFile ("CDTEXT.BIN").replaceWithData (cdt.getData(), cdt.getSize());
        names.add ("CDTEXT.BIN");
    }

    folder.getChildFile ("SD").replaceWithData (pq.getData(), pq.getSize());
    names.add ("SD");

    // The audio, with track 1's pregap in front when it's added here.
    {
        const auto image = folder.getChildFile ("IMAGE.DAT");
        image.deleteFile();
        juce::FileOutputStream out (image);

        if (! out.openedOk())
            return "Couldn't write IMAGE.DAT";

        std::vector<char> silence ((size_t) sectorBytes, 0);

        for (juce::int64 s = 0; s < shift; ++s)
            out.write (silence.data(), silence.size());

        juce::FileInputStream in (audio);
        out.writeFromInputStream (in, -1);
        out.flush();

        if (out.getStatus().failed() || image.getSize() != imageSectors * sectorBytes)
            return "Couldn't write IMAGE.DAT";
    }

    names.add ("IMAGE.DAT");

    // The checksums plants check (md5sum format, and CRC-32 as zlib makes it).
    juce::String md5, crc ("[CRC32 Checksum]\n");

    for (auto& n : names)
    {
        const auto f = folder.getChildFile (n);
        md5 << md5Of (f) << " *" << n << "\n";
        crc << n << "=" << juce::String::toHexString ((juce::int64) crc32 (f)).toUpperCase().paddedLeft ('0', 8) << "\n";
    }

    folder.getChildFile ("CHECKSUM.MD5").replaceWithText (md5, false, false, "\n");
    folder.getChildFile ("CHECKSUM.TXT").replaceWithText (crc, false, false, "\n");
    return {};
}

juce::String test (const juce::File& reference, const juce::File& work)
{
    juce::String report;

    struct Case { const char* name; juce::int64 sectors; Disc disc; };
    std::vector<Case> cases;

    {
        Disc d;   // 005: one track, ISRC and UPC
        d.upc = "0123456789012";
        Track t;
        t.isrc = "USABC1234567";
        d.tracks.push_back (t);
        cases.push_back ({ "005-isrc-upc", 750, d });
    }
    {
        Disc d;   // 003: track 2 with a pregap
        Track a, b;
        b.index0 = 8 * 75;
        b.index1 = 10 * 75;
        d.tracks = { a, b };
        cases.push_back ({ "003-track2-pregap", 1500, d });
    }
    {
        Disc d;   // 011: CD-Text
        d.title = "Disc Title";
        d.performer = "Disc Performer";
        d.songwriter = "Disc Writer";
        Track a, b;
        a.title = "Track One";
        a.performer = "Perf One";
        a.songwriter = "Writer One";
        b.title = "Track Two";
        b.performer = "Perf Two";
        b.index1 = 10 * 75;
        d.tracks = { a, b };
        cases.push_back ({ "011-cdtext-cue", 1500, d });
    }
    {
        Disc d;   // 014: three tracks, pregaps and an index 02, track 1's own pregap
        Track a, b, c;
        a.index0 = 0;
        a.index1 = 2 * 75;
        b.index0 = 10 * 75;
        b.index1 = 11 * 75;
        b.moreIndexes = { 15 * 75 };
        c.index0 = 20 * 75;
        c.index1 = 22 * 75;
        d.tracks = { a, b, c };
        cases.push_back ({ "014-three-tracks", 2250, d });
    }

    int identical = 0, compared = 0;

    for (auto& c : cases)
    {
        // Silent audio of the case's length (the audio itself isn't in the reference set).
        const auto raw = work.getChildFile (juce::String (c.name) + ".raw");
        work.createDirectory();
        raw.replaceWithData (std::vector<char> ((size_t) (c.sectors * sectorBytes), 0).data(), (size_t) (c.sectors * sectorBytes));
        const auto folder = work.getChildFile (c.name);
        folder.deleteRecursively();
        const auto error = write (c.disc, raw, folder);
        report << c.name << ": " << (error.isEmpty() ? juce::String ("written") : error);

        for (auto name : { "DDPID", "DDPMS", "SD", "CDTEXT.BIN" })
        {
            const auto ours = folder.getChildFile (name), theirs = reference.getChildFile (c.name).getChildFile (name);

            if (! theirs.existsAsFile() && ! ours.existsAsFile())
                continue;

            ++compared;
            juce::MemoryBlock a, b;
            ours.loadFileAsData (a);
            theirs.loadFileAsData (b);
            const bool same = a == b;
            identical += same ? 1 : 0;
            report << "; " << name << (same ? " identical" : " DIFFERS (" + juce::String ((int) a.getSize()) + " vs " + juce::String ((int) b.getSize()) + " bytes)");
        }

        // The checksum lines for the files compared (IMAGE.DAT's audio differs from theirs).
        auto lines = [] (const juce::File& f) { auto l = juce::StringArray::fromLines (f.loadFileAsString()); l.removeEmptyStrings(); return l; };
        const auto ourMd5 = lines (folder.getChildFile ("CHECKSUM.MD5")), theirMd5 = lines (reference.getChildFile (c.name).getChildFile ("CHECKSUM.MD5"));
        int same = 0;

        for (int i = 0; i < juce::jmin (ourMd5.size(), theirMd5.size()); ++i)
            same += (ourMd5[i] == theirMd5[i] || ourMd5[i].endsWith ("IMAGE.DAT")) ? 1 : 0;

        report << "; CHECKSUM.MD5 " << same << "/" << theirMd5.size() << " lines match (IMAGE.DAT's audio isn't theirs)" << juce::newLine;
    }

    report << identical << " of " << compared << " records byte-identical to cue2ddp's" << juce::newLine;
    return report;
}
}
