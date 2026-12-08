#include "DrumKitLibrary.h"
#include "DrumKit.h"
#include "SoundLibrary.h"
#include "InstrumentPlayer.h"

namespace DrumKitLibrary
{
namespace
{
    const char* const sf = "https://sourceforge.net/projects/hydrogen/files/Sound%20Libraries/Main%20sound%20libraries/";
    const char* const raw808 = "https://raw.githubusercontent.com/hydrogen-music/hydrogen/main/data/drumkits/TR808EmulationKit/";

    // A file pulled out of an archive.
    struct Entry
    {
        juce::String path;
        juce::MemoryBlock data;
    };

    juce::String fetch (const juce::String& url, juce::MemoryBlock& out, std::function<void (float)> progress)
    {
        auto stream = juce::URL (url).createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                                             .withConnectionTimeoutMs (20000)
                                                             .withNumRedirectsToFollow (10));

        if (stream == nullptr)
            return "Couldn't reach " + url;

        const auto total = stream->getTotalLength();
        juce::MemoryOutputStream mo (out, false);
        juce::HeapBlock<char> buffer (1 << 16);

        while (! stream->isExhausted())
        {
            const int n = stream->read (buffer, 1 << 16);

            if (n <= 0)
                break;

            mo.write (buffer, (size_t) n);

            if (progress && total > 0)
                progress ((float) mo.getDataSize() / (float) total);
        }

        mo.flush();
        return out.getSize() > 0 ? juce::String() : "Nothing downloaded from " + url;
    }

    // A (gzipped) tar archive's files. Handles GNU long names ('L' entries) and ustar prefixes.
    std::vector<Entry> untar (const juce::MemoryBlock& archive)
    {
        juce::MemoryBlock tar;
        const auto* bytes = static_cast<const juce::uint8*> (archive.getData());

        if (archive.getSize() > 2 && bytes[0] == 0x1f && bytes[1] == 0x8b)
        {
            juce::MemoryInputStream in (archive, false);
            juce::GZIPDecompressorInputStream gz (&in, false, juce::GZIPDecompressorInputStream::gzipFormat);
            juce::MemoryOutputStream mo (tar, false);
            mo.writeFromInputStream (gz, -1);
        }
        else
        {
            tar = archive;
        }

        std::vector<Entry> entries;
        const auto* t = static_cast<const char*> (tar.getData());
        size_t pos = 0;
        juce::String longName;

        while (pos + 512 <= tar.getSize())
        {
            const char* h = t + pos;

            if (h[0] == 0)
                break;

            auto field = [h] (int offset, int length) { return juce::String (juce::CharPointer_UTF8 (h + offset), (size_t) strnlen (h + offset, (size_t) length)); };
            juce::int64 octal = 0;   // the size, in octal

            for (auto c : field (124, 12).trim())
                if (c >= '0' && c <= '7')
                    octal = octal * 8 + (c - '0');

            const char type = h[156];
            auto name = field (0, 100);
            const auto prefix = field (345, 155);

            if (prefix.isNotEmpty())
                name = prefix + "/" + name;

            if (longName.isNotEmpty())
            {
                name = longName;
                longName.clear();
            }

            pos += 512;
            const auto dataSize = (size_t) octal;

            if (pos + dataSize > tar.getSize())
                break;

            if (type == 'L')
                longName = juce::String (juce::CharPointer_UTF8 (t + pos), dataSize).trimCharactersAtEnd (juce::String::charToString (0));
            else if (type == '0' || type == 0)
                entries.push_back ({ name, juce::MemoryBlock (t + pos, dataSize) });

            pos += (dataSize + 511) / 512 * 512;
        }

        return entries;
    }

    // How well an instrument's name fits a drum (higher is better; <= 0: no).
    int score (int note, const juce::String& rawName)
    {
        const auto n = rawName.toLowerCase();
        auto has = [&n] (std::initializer_list<const char*> words)
        {
            for (auto* w : words)
                if (n.contains (w))
                    return true;

            return false;
        };

        int s = 0;
        const bool unwanted = has ({ "edge", "choke", "swish", "semi", "blast", "flam", "ghost", "brush", "roll", "release" });

        switch (note)
        {
            case 36: s = has ({ "kick", "kik", "bass drum", "bassdrum" }) ? 10 : 0;
                     if (has ({ "-tr", "treble", "click" })) s -= 4;
                     if (n.trim() == "kick") s += 5;
                     break;
            case 38: s = has ({ "snare" }) && ! has ({ "rim", "side", "stick" }) ? 10 : 0;
                     if (has ({ "center", "centre" })) s += 3;
                     if (n.trim() == "snare") s += 5;
                     break;
            case 37: s = has ({ "sidestick", "side stick", "rim", "stick" }) && ! has ({ "click" }) ? 10 : 0; break;
            case 39: s = has ({ "clap" }) ? 10 : 0; break;
            case 42: s = has ({ "hat", "hh", "hihat" }) && has ({ "close", "clsd", "chh" }) ? 10
                       : has ({ "hat", "hh", "hihat" }) && ! has ({ "open", "pedal", "foot" }) ? 6 : 0;
                     break;
            case 46: s = has ({ "hat", "hh", "hihat" }) && has ({ "open" }) ? 10 : (n.startsWith ("open") ? 8 : 0);
                     if (s == 0 && has ({ "hat", "hh" }) && has ({ "semi", "half" }))   // (no open hat: the half-open one)
                         return 7;
                     break;
            case 49: s = has ({ "crash" }) ? 10 : has ({ "cymbal" }) ? 7 : 0; break;
            case 51: s = has ({ "ride" }) && ! has ({ "bell" }) ? 10 : 0;
                     if (has ({ "tip", "bow" })) s += 2;
                     break;
            case 56: s = has ({ "cowbell" }) ? 10 : 0; break;
            default: break;
        }

        return s > 0 && unwanted ? s - 6 : s;
    }

    // The toms, high to low: by "hi" / "mid" / "low|floor" words, else their order.
    std::vector<juce::XmlElement*> orderToms (std::vector<juce::XmlElement*> toms)
    {
        auto rank = [] (juce::XmlElement* e)
        {
            const auto n = e->getChildElementAllSubText ("name", {}).toLowerCase();

            if (n.contains ("flr") || n.contains ("floor") || n.contains ("low"))   return 2;
            if (n.contains ("mid"))                                                   return 1;
            return 0;   // high, or unnamed
        };

        std::stable_sort (toms.begin(), toms.end(), [&] (auto* a, auto* b) { return rank (a) < rank (b); });
        return toms;
    }

    // A layer's file to use: the hit nearest a strong (not the hardest) velocity.
    juce::String pickLayer (juce::XmlElement& instrument)
    {
        juce::String best;
        double bestDistance = 1.0e9;

        std::function<void (juce::XmlElement&)> walk = [&] (juce::XmlElement& e)
        {
            for (auto* child : e.getChildIterator())
            {
                if (child->hasTagName ("layer"))
                {
                    const auto file = child->getChildElementAllSubText ("filename", {});
                    const auto mid = (child->getChildElementAllSubText ("min", "0").getDoubleValue() + child->getChildElementAllSubText ("max", "1").getDoubleValue()) * 0.5;

                    if (file.isNotEmpty() && std::abs (mid - 0.8) < bestDistance)
                    {
                        bestDistance = std::abs (mid - 0.8);
                        best = file;
                    }
                }
                else
                {
                    walk (*child);
                }
            }
        };

        walk (instrument);

        // Older kits: one <filename> straight on the instrument.
        if (best.isEmpty())
            best = instrument.getChildElementAllSubText ("filename", {});

        return best;
    }

    juce::String writeDrum (const juce::MemoryBlock& audio, const juce::String& fileName, const juce::File& dest)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (std::make_unique<juce::MemoryInputStream> (audio, false)));

        if (reader == nullptr)
            return "Couldn't read " + fileName;

        const int length = (int) juce::jmin<juce::int64> (reader->lengthInSamples, (juce::int64) (reader->sampleRate * 4.0));
        juce::AudioBuffer<float> buffer ((int) juce::jmax (1u, reader->numChannels), length);
        reader->read (&buffer, 0, length, 0, true, true);

        // Peak to -3 dBFS, like the synthesised kits; a short fade at the end.
        if (const auto peak = buffer.getMagnitude (0, length); peak > 0.0f)
            buffer.applyGain (0.708f / peak);

        const int fade = juce::jmin (length, (int) (reader->sampleRate * 0.005));
        buffer.applyGainRamp (length - fade, fade, 1.0f, 0.0f);

        dest.deleteFile();
        std::unique_ptr<juce::OutputStream> stream (dest.createOutputStream().release());
        auto options = juce::AudioFormatWriterOptions().withSampleRate (reader->sampleRate).withNumChannels (buffer.getNumChannels()).withBitsPerSample (24);
        auto writer = stream != nullptr ? juce::WavAudioFormat().createWriterFor (stream, options) : nullptr;

        if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (buffer, 0, length))
            return "Couldn't write " + dest.getFullPathName();

        return {};
    }
}

// A kit from a Sound Library drum SoundFont: each GM drum played (velocity
// 0.85) through ToneMatic Instruments' player and kept as a WAV, its tail
// trimmed, peak at -3 dBFS.
// `noteMap` ("36=48,38=50,...": GM drum = the font's note) for a font that
// isn't laid out as General MIDI; then drums it doesn't list stay synthesised.
static juce::String installFromSoundFont (int kit, const juce::String& soundName, const juce::String& noteMap,
                                          std::function<void (float)> progress)
{
    std::map<int, int> fontNote;

    for (auto& pair : juce::StringArray::fromTokens (noteMap, ",", {}))
        if (pair.containsChar ('='))
            fontNote[pair.upToFirstOccurrenceOf ("=", false, false).getIntValue()] = pair.fromFirstOccurrenceOf ("=", false, false).getIntValue();

    auto* sound = SoundLibrary::find (soundName);

    if (sound == nullptr)
        return "No " + soundName + " in the Sound Library";

    if (! SoundLibrary::isInstalled (*sound))
        if (auto e = SoundLibrary::install (*sound, [&] (float p) { if (progress) progress (p * 0.8f); }); e.isNotEmpty())
            return e;

    auto folder = getFolder (kit);
    folder.deleteRecursively();
    folder.createDirectory();
    const double rate = 48000.0;
    int written = 0, i = 0;

    for (auto& d : DrumKit::drums)
    {
        const bool long_ = d.note == 49 || d.note == 51 || d.note == 46;
        juce::AudioBuffer<float> b;

        if (! fontNote.empty() && fontNote.count (d.note) == 0)
            continue;

        if (auto e = InstrumentPlayer::renderNote (SoundLibrary::getFile (*sound), fontNote.empty() ? d.note : fontNote[d.note], 0.85f, long_ ? 4.0 : 2.0, rate, b); e.isNotEmpty())
            return e;

        const float peak = b.getMagnitude (0, b.getNumSamples());

        if (peak < 1.0e-4f)   // the font has no such drum: it stays synthesised
            continue;

        // Trimmed where it falls below -60 dB of its peak, with a short fade.
        int end = b.getNumSamples();

        while (end > 1000 && juce::jmax (std::abs (b.getSample (0, end - 1)), std::abs (b.getSample (1, end - 1))) < peak * 0.001f)
            --end;

        b.setSize (2, end, true);
        b.applyGain (0.708f / peak);
        const int fade = juce::jmin (end, (int) (rate * 0.005));
        b.applyGainRamp (end - fade, fade, 1.0f, 0.0f);

        auto dest = folder.getChildFile (juce::String (d.name) + ".wav");
        dest.deleteFile();
        std::unique_ptr<juce::OutputStream> stream (dest.createOutputStream().release());
        auto options = juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (2).withBitsPerSample (24);

        if (auto writer = stream != nullptr ? juce::WavAudioFormat().createWriterFor (stream, options) : nullptr)
            if (writer->writeFromAudioSampleBuffer (b, 0, end))
                ++written;

        if (progress) progress (0.8f + 0.2f * (float) ++i / (float) std::size (DrumKit::drums));
    }

    if (written == 0)
        return soundName + " has no General MIDI drums to record";

    folder.getChildFile ("LICENSE.txt").replaceWithText (juce::String (DrumKit::kits[kit].name) + ": recorded from " + sound->name
        + " (" + juce::String (written) + " drums)\r\nBy: " + sound->credit + "\r\nLicence: " + sound->licence + "\r\nFrom: " + sound->page + "\r\n");
    return {};
}

const std::vector<Source>& sources()
{
    static const std::vector<Source> list =
    {
        { 1,  "Dave%20Grohl.h2drumkit",                    "Dave Grohl" },
        { 2,  "http://prdownloads.sf.net/hydrogen/DeathMetal.h2drumkit", "DeathMetal" },
        { 3,  "AVLDrumkits-BlackPearl-2023.h2drumkit",     "AVLDrumkits-BlackPearl-2023" },
        { 4,  "AVLDrumkits-BlondeBop.h2drumkit",           "AVLDrumkits-BlondeBop" },
        { 5,  "raw808",                                    "TR808EmulationKit" },
        { 6,  "John%20Bonham.h2drumkit",                   "John Bonham" },
        { 7,  "Travis%20Barker.h2drumkit",                 "Travis Barker" },
        { 8,  "AVLDrumkits-BlondeBop-HotRod.h2drumkit",    "AVLDrumkits-BlondeBop-HotRod" },
        { 9,  "Ian%20Paice.h2drumkit",                     "Ian Paice" },
        { 10, "BJA_Pacific.h2drumkit",                     "BJA_Pacific" },
        // A SoundFont: each drum recorded from it, from its own notes (its .sfz's map; no clap or cowbell).
        { 11, "soundlibrary:Acoustic Drum Kit|36=48,37=65,38=50,42=52,46=53,41=64,45=62,48=61,49=58,51=54", "MuldjordKit" },
    };

    return list;
}

juce::File getFolder (int kit)
{
    return DrumKit::getFolder (0).getChildFile ("Sampled").getChildFile (DrumKit::kits[juce::jlimit (0, DrumKit::numKits - 1, kit)].name);
}

bool isInstalled (int kit)   { return getFolder (kit).getChildFile ("LICENSE.txt").existsAsFile(); }

bool allInstalled()
{
    for (auto& s : sources())
        if (! isInstalled (s.kit))
            return false;

    return true;
}

juce::int64 approximateDownloadBytes()   { return 145LL * 1024 * 1024; }

juce::String install (int kit, std::function<void (float)> progress)
{
    const Source* source = nullptr;

    for (auto& s : sources())
        if (s.kit == kit)
            source = &s;

    if (source == nullptr)
        return "No recorded kit for " + juce::String (DrumKit::kits[kit].name);

    // The files: an archive, or (the 808) the kit's folder in Hydrogen's sources.
    std::vector<Entry> files;
    const juce::String url (source->url);

    if (url.startsWith ("soundlibrary:"))
        return installFromSoundFont (kit, url.fromFirstOccurrenceOf (":", false, false).upToFirstOccurrenceOf ("|", false, false),
                                     url.fromFirstOccurrenceOf ("|", false, false), progress);

    if (url == "raw808")
    {
        juce::MemoryBlock xml;

        if (auto e = fetch (juce::String (raw808) + "drumkit.xml", xml, {}); e.isNotEmpty())
            return e;

        files.push_back ({ "drumkit.xml", xml });

        for (auto* name : { "808_Kick_Long.flac", "808_Snare_1.flac", "808_Clap.flac", "808_Hat_Closed.flac", "808_Hat_Open.flac",
                            "808_Tom_Low.flac", "808_Tom_Mid.flac", "808_Tom_Hi.flac", "808_Cymbal.flac", "808_Cowbell.flac", "808_Clave.flac" })
        {
            juce::MemoryBlock data;

            if (auto e = fetch (juce::String (raw808) + name, data, {}); e.isNotEmpty())
                return e;

            files.push_back ({ name, data });
        }
    }
    else
    {
        juce::MemoryBlock archive;

        if (auto e = fetch (url.startsWith ("http") ? url : juce::String (sf) + url, archive, progress); e.isNotEmpty())
            return e;

        files = untar (archive);
    }

    const Entry* xmlEntry = nullptr;

    for (auto& f : files)
        if (f.path.endsWithIgnoreCase ("drumkit.xml"))
            xmlEntry = &f;

    if (xmlEntry == nullptr)
        return "The kit had no drumkit.xml";

    auto xml = juce::XmlDocument::parse (xmlEntry->data.toString());

    if (xml == nullptr)
        return "Couldn't read the kit's drumkit.xml";

    std::vector<juce::XmlElement*> instruments, toms;
    std::function<void (juce::XmlElement&)> collect = [&] (juce::XmlElement& e)
    {
        for (auto* child : e.getChildIterator())
        {
            if (child->hasTagName ("instrument"))
            {
                instruments.push_back (child);
                const auto n = child->getChildElementAllSubText ("name", {}).toLowerCase();

                if (n.contains ("tom") && ! n.contains ("edge") && ! n.contains ("rim"))
                    toms.push_back (child);
            }
            else
            {
                collect (*child);
            }
        }
    };
    collect (*xml);
    toms = orderToms (toms);

    // A file of the archive by the name the XML gives (archives keep it in the kit's folder).
    auto findFile = [&files] (const juce::String& name) -> const Entry*
    {
        for (auto& f : files)
            if (f.path == name || f.path.endsWith ("/" + name))
                return &f;

        return nullptr;
    };

    // Toms high to low by how they sound (zero crossings in their first 150 ms),
    // when their names don't say -- "tom01".."tom05" could be either way.
    {
        auto pitchOf = [&] (juce::XmlElement* e) -> double
        {
            auto* entry = findFile (pickLayer (*e));

            if (entry == nullptr)
                return 0.0;

            juce::AudioFormatManager formats;
            formats.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (std::make_unique<juce::MemoryInputStream> (entry->data, false)));

            if (r == nullptr)
                return 0.0;

            const int n = (int) juce::jmin<juce::int64> (r->lengthInSamples, (juce::int64) (r->sampleRate * 0.15));
            juce::AudioBuffer<float> b (1, n);
            r->read (&b, 0, n, 0, true, false);
            int crossings = 0;

            for (int i = 1; i < n; ++i)
                if ((b.getSample (0, i - 1) < 0.0f) != (b.getSample (0, i) < 0.0f))
                    ++crossings;

            return crossings / juce::jmax (0.001, n / r->sampleRate);
        };

        auto named = [] (juce::XmlElement* e)
        {
            const auto n = e->getChildElementAllSubText ("name", {}).toLowerCase();
            return n.contains ("hi") || n.contains ("mid") || n.contains ("low") || n.contains ("flr") || n.contains ("floor");
        };

        if (! toms.empty() && std::none_of (toms.begin(), toms.end(), named))
        {
            std::vector<std::pair<double, juce::XmlElement*>> byPitch;

            for (auto* t : toms)
                byPitch.push_back ({ pitchOf (t), t });

            std::stable_sort (byPitch.begin(), byPitch.end(), [] (auto& a, auto& b) { return a.first > b.first; });
            toms.clear();

            for (auto& [p, t] : byPitch)
                toms.push_back (t);
        }
    }

    auto folder = getFolder (kit);
    folder.deleteRecursively();
    folder.createDirectory();
    juce::StringArray report;

    for (auto& drum : DrumKit::drums)
    {
        juce::XmlElement* chosen = nullptr;

        if (drum.note == 48 || drum.note == 45 || drum.note == 41)
        {
            if (! toms.empty())
            {
                const size_t i = drum.note == 48 ? 0 : drum.note == 41 ? toms.size() - 1 : toms.size() / 2;
                chosen = toms[juce::jmin (i, toms.size() - 1)];
            }
        }
        else
        {
            int best = 0;

            for (auto* inst : instruments)
                if (auto s = score (drum.note, inst->getChildElementAllSubText ("name", {})); s > best)
                {
                    best = s;
                    chosen = inst;
                }
        }

        if (chosen == nullptr)
            continue;   // (that drum stays synthesised)

        const auto fileName = pickLayer (*chosen);

        if (auto* entry = findFile (fileName))
            if (writeDrum (entry->data, fileName, folder.getChildFile (juce::String (drum.name) + ".wav")).isEmpty())
                report.add (juce::String (drum.name) + " <- " + chosen->getChildElementAllSubText ("name", {}) + " (" + fileName + ")");
    }

    if (report.isEmpty())
        return "Nothing in the kit matched a drum";

    juce::String licence;
    licence << DrumKit::kits[kit].name << " -- recorded drums for ToneMatic's Drummer" << juce::newLine << juce::newLine
            << "From the Hydrogen drum kit \"" << source->original << "\"" << juce::newLine
            << "Author:  " << xml->getChildElementAllSubText ("author", "(see the kit)") << juce::newLine
            << "Licence: " << xml->getChildElementAllSubText ("license", "(see the kit)") << juce::newLine
            << "Source:  " << (url == "raw808" ? juce::String (raw808) : (url.startsWith ("http") ? url : juce::String (sf) + url)) << juce::newLine
            << juce::newLine << "Samples used (each converted to 24-bit WAV and levelled):" << juce::newLine
            << report.joinIntoString (juce::newLine) << juce::newLine;
    folder.getChildFile ("LICENSE.txt").replaceWithText (licence);
    return {};
}

//==============================================================================
namespace
{
    int findSound (te::SamplerPlugin& sampler, int note)
    {
        for (int i = 0; i < sampler.getNumSounds(); ++i)
            if (sampler.getKeyNote (i) == note)
                return i;

        return -1;
    }

    const DrumKit::Drum* drumFor (int note)
    {
        for (auto& d : DrumKit::drums)
            if (d.note == note)
                return &d;

        return nullptr;
    }

    double lengthOf (const juce::File& wav)
    {
        juce::WavAudioFormat format;

        if (std::unique_ptr<juce::AudioFormatReader> r { format.createReaderFor (wav.createInputStream().release(), true) })
            return (double) r->lengthInSamples / r->sampleRate;

        return 0.0;
    }

    // A WAV the sampler plays on the drum's note (its whole length, ringing out).
    void putOnDrum (te::SamplerPlugin& sampler, const DrumKit::Drum& d, const juce::File& wav)
    {
        const auto length = lengthOf (wav);

        if (length <= 0.0)
            return;

        if (const int index = findSound (sampler, d.note); index >= 0)
        {
            sampler.setSoundMedia (index, wav.getFullPathName());
            sampler.setSoundExcerpt (index, 0.0, length);
            DrumKit::refreshAliases (sampler);
            return;
        }

        if (sampler.addSound (wav.getFullPathName(), d.name, 0.0, length, 0.0f).isEmpty())
        {
            const int index = sampler.getNumSounds() - 1;
            sampler.setSoundParams (index, d.note, d.note, d.note);
            sampler.setSoundOpenEnded (index, true);
        }
    }

    // "BD_01-hard.wav" -> "kick 01 hard": what score() reads, sample packs'
    // abbreviations spelt out.
    juce::String readableName (const juce::File& f)
    {
        static const std::pair<const char*, const char*> abbreviations[] =
        {
            { "bd", "kick" }, { "kd", "kick" }, { "sd", "snare" }, { "sn", "snare" }, { "sna", "snare" }, { "rs", "rim" },
            { "ch", "closed hat" }, { "chh", "closed hat" }, { "oh", "open hat" }, { "ohh", "open hat" },
            { "cy", "cymbal" }, { "cym", "cymbal" }, { "cr", "crash" }, { "rd", "ride" }, { "cp", "clap" }, { "cb", "cowbell" },
        };

        auto words = juce::StringArray::fromTokens (f.getFileNameWithoutExtension().replaceCharacters ("_-.", "   "), " ", {});
        words.removeEmptyStrings();

        for (auto& w : words)
            for (auto& [shortForm, full] : abbreviations)
                if (w.equalsIgnoreCase (shortForm))
                    w = full;

        return words.joinIntoString (" ");
    }

    // Toms: 0 high, 1 mid, 2 low -- by their names' words; -1 if no word says.
    int tomRank (const juce::String& name)
    {
        const auto n = " " + name.toLowerCase() + " ";

        if (n.contains ("floor") || n.contains ("flr") || n.contains ("low") || n.contains (" lo ") || n.contains (" 3 ") || n.contains ("tom3") || n.contains ("tom 3"))
            return 2;
        if (n.contains ("mid") || n.contains (" 2 ") || n.contains ("tom2") || n.contains ("tom 2"))
            return 1;
        if (n.contains ("high") || n.contains (" hi ") || n.contains ("rack") || n.contains (" 1 ") || n.contains ("tom1") || n.contains ("tom 1"))
            return 0;

        return -1;
    }
}

juce::File getMySamplesFolder()   { return DrumKit::getFolder (0).getChildFile ("My Samples"); }
juce::File getMyKitsFolder()      { return DrumKit::getFolder (0).getChildFile ("My Kits"); }

const juce::String& audioWildcard()
{
    static const juce::String w ("*.wav;*.wave;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
    return w;
}

juce::Array<juce::File> getMyKits()
{
    auto kits = getMyKitsFolder().findChildFiles (juce::File::findDirectories, false);
    kits.sort();
    return kits;
}

juce::File getDrumFile (te::SamplerPlugin& sampler, int note)
{
    sampler.flushPendingUpdates();   // (the sounds follow the state asynchronously)
    const int index = findSound (sampler, note);

    if (index < 0)
        return {};

    if (auto f = sampler.getSoundFile (index).getFile(); f.existsAsFile())
        return f;

    const auto media = sampler.getSoundMedia (index);   // (may be session-relative)
    return juce::File::isAbsolutePath (media) ? juce::File (media) : (sampler.edit.editFileRetriever ? sampler.edit.editFileRetriever().getSiblingFile (media) : juce::File());
}

bool isOwnSample (const juce::File& f)
{
    return f.isAChildOf (getMySamplesFolder()) || f.isAChildOf (getMyKitsFolder());
}

juce::String setDrumSample (te::SamplerPlugin& sampler, int note, const juce::File& sample)
{
    auto* drum = drumFor (note);

    if (drum == nullptr)
        return "No drum on note " + juce::String (note);

    juce::MemoryBlock data;

    if (! sample.loadFileAsData (data))
        return "Couldn't read " + sample.getFullPathName();

    // Copied in as a WAV, peak at -3 dBFS like the kits' own drums.
    auto dest = getMySamplesFolder().getChildFile (juce::File::createLegalFileName (juce::String (drum->name) + " - " + sample.getFileNameWithoutExtension()) + ".wav");

    if (sample != dest)
    {
        dest.getParentDirectory().createDirectory();

        if (auto error = writeDrum (data, sample.getFileName(), dest); error.isNotEmpty())
            return error;
    }

    putOnDrum (sampler, *drum, dest);
    sampler.state.setProperty (DrumKit::kitSourceProperty, "user", nullptr);
    return {};
}

void resetDrum (te::SamplerPlugin& sampler, int note)
{
    auto* drum = drumFor (note);

    if (drum == nullptr)
        return;

    const int kit = DrumKit::getKit (sampler);
    DrumKit::ensureSamples (kit);
    auto recorded = DrumKit::getSampledFile (*drum, kit);
    putOnDrum (sampler, *drum, DrumKit::hasSampled (kit) && recorded.existsAsFile() ? recorded : DrumKit::getFile (*drum, kit));

    bool anyOwn = false;

    for (auto& d : DrumKit::drums)
        anyOwn = anyOwn || isOwnSample (getDrumFile (sampler, d.note));

    if (! anyOwn)
        sampler.state.setProperty (DrumKit::kitSourceProperty, DrumKit::hasSampled (kit) ? "recorded" : "synth", nullptr);
}

int loadFolder (te::SamplerPlugin& sampler, const juce::File& folder, juce::String* report)
{
    auto files = folder.findChildFiles (juce::File::findFiles, true, audioWildcard());
    files.sort();
    std::map<int, juce::File> chosen;
    juce::Array<juce::File> used;

    // A file named for the drum ("Kick.wav", "Low Tom.wav" -- as My Kits saves them) wins.
    for (auto& d : DrumKit::drums)
        for (auto& f : files)
            if (f.getFileNameWithoutExtension().equalsIgnoreCase (d.name) && ! used.contains (f))
            {
                chosen[d.note] = f;
                used.add (f);
                break;
            }

    // Then the best-named file for each (not toms: they're ordered below).
    for (auto& d : DrumKit::drums)
    {
        if (chosen.count (d.note) > 0 || d.note == 41 || d.note == 45 || d.note == 48)
            continue;

        int best = 0;
        juce::File bestFile;

        for (auto& f : files)
            if (! used.contains (f))
                if (const int s = score (d.note, readableName (f)); s > best)
                {
                    best = s;
                    bestFile = f;
                }

        if (best > 0)
        {
            chosen[d.note] = bestFile;
            used.add (bestFile);
        }
    }

    // Toms: high, mid, low by name; unnamed ones fill in, in file order.
    juce::Array<juce::File> toms;

    for (auto& f : files)
        if (! used.contains (f) && readableName (f).containsIgnoreCase ("tom"))
            toms.add (f);

    const int tomNotes[] = { 48, 45, 41 };
    juce::Array<juce::File> unranked;

    for (auto& f : toms)
    {
        const int rank = tomRank (readableName (f));

        if (rank >= 0 && chosen.count (tomNotes[rank]) == 0)
            chosen[tomNotes[rank]] = f;
        else if (rank < 0)
            unranked.add (f);
    }

    for (int note : tomNotes)
        if (chosen.count (note) == 0 && ! unranked.isEmpty())
            chosen[note] = unranked.removeAndReturn (0);

    int count = 0;

    for (auto& [note, f] : chosen)
    {
        if (setDrumSample (sampler, note, f).isEmpty())
        {
            ++count;

            if (report != nullptr)
                *report << DrumKit::getDrumName (note) << " <- " << f.getFileName() << juce::newLine;
        }
    }

    return count;
}

juce::String saveMyKit (te::SamplerPlugin& sampler, const juce::String& name)
{
    const auto legal = juce::File::createLegalFileName (name.trim());

    if (legal.isEmpty())
        return "The kit needs a name";

    auto folder = getMyKitsFolder().getChildFile (legal);

    if (! folder.createDirectory())
        return "Couldn't make " + folder.getFullPathName();

    for (auto& d : DrumKit::drums)
    {
        auto source = getDrumFile (sampler, d.note);
        auto dest = folder.getChildFile (juce::String (d.name) + ".wav");

        if (source.existsAsFile() && source != dest && ! source.copyFileTo (dest))
            return "Couldn't copy " + source.getFullPathName();
    }

    folder.getChildFile ("ToneMatic kit.txt").replaceWithText ("Saved from a ToneMatic Drum Kit: one WAV per drum, named for it.\n");
    return {};
}

juce::String test (te::Edit& edit)
{
    juce::String report;
    auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tonematic-drum-samples-test");
    folder.deleteRecursively();
    folder.createDirectory();

    // A folder of samples named the way sample packs name them.
    auto write = [&folder] (const juce::String& fileName, float freq)
    {
        juce::AudioBuffer<float> b (1, 22050);

        for (int i = 0; i < b.getNumSamples(); ++i)
            b.setSample (0, i, 0.5f * std::sin (juce::MathConstants<float>::twoPi * freq * (float) i / 44100.0f) * std::exp (-(float) i / 4000.0f));

        auto f = folder.getChildFile (fileName);
        std::unique_ptr<juce::OutputStream> stream (f.createOutputStream().release());
        auto options = juce::AudioFormatWriterOptions().withSampleRate (44100.0).withNumChannels (1).withBitsPerSample (16);

        if (auto writer = juce::WavAudioFormat().createWriterFor (stream, options))
            writer->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
    };

    for (auto* n : { "BD_Punchy_01.wav", "SN_Crack.wav", "Snare_Rim_Side_Stick.wav", "HH_Closed_Tight.wav", "HH_Open.wav",
                     "Tom_Floor.wav", "Tom_Hi.wav", "Tom_Mid.wav", "Crash_18.wav", "Ride_Bow.wav", "Clap_Big.wav", "readme.txt" })
        write (juce::String ("selftest ") + n, 120.0f);

    auto plugin = DrumKit::createSampler (edit, 0);
    auto* sampler = dynamic_cast<te::SamplerPlugin*> (plugin.get());

    if (sampler == nullptr)
        return "FAIL: no sampler";

    juce::String mapping;
    report << "folder: " << loadFolder (*sampler, folder, &mapping) << " drums" << juce::newLine << mapping;
    report << "source: " << sampler->state[DrumKit::kitSourceProperty].toString()
           << ", needs reloading: " << (DrumKit::needsLoading (*sampler, 0) ? "yes" : "no") << juce::newLine;

    resetDrum (*sampler, 36);
    report << "kick after reset: " << (isOwnSample (getDrumFile (*sampler, 36)) ? "own" : "kit's") << juce::newLine;

    report << "save: " << (saveMyKit (*sampler, "Test Kit (self-test)").isEmpty() ? "ok" : "failed");
    auto saved = getMyKitsFolder().getChildFile ("Test Kit (self-test)");
    report << ", " << saved.findChildFiles (juce::File::findFiles, false, "*.wav").size() << " WAVs" << juce::newLine;

    auto other = DrumKit::createSampler (edit, 3);
    report << "loaded back: " << loadFolder (*dynamic_cast<te::SamplerPlugin*> (other.get()), saved) << " drums" << juce::newLine;

    saved.deleteRecursively();
    folder.deleteRecursively();

    for (auto& f : getMySamplesFolder().findChildFiles (juce::File::findFiles, false, "*.wav"))
        if (f.getFileName().contains ("selftest"))   // (this test's)
            f.deleteFile();

    return report;
}

void installAllAsync (std::function<void (const juce::String&)> done)
{
    struct Job : public juce::ThreadWithProgressWindow
    {
        Job() : ThreadWithProgressWindow ("Downloading recorded drum kits (~145 MB)...", true, true) {}

        void run() override
        {
            const auto& list = sources();

            for (size_t i = 0; i < list.size() && ! threadShouldExit(); ++i)
            {
                if (isInstalled (list[i].kit))
                    continue;

                setStatusMessage (juce::String ("Kit ") + juce::String ((int) i + 1) + " of " + juce::String ((int) list.size()) + ": "
                                  + DrumKit::kits[list[i].kit].name);
                const auto base = (double) i / (double) list.size();

                if (auto e = install (list[i].kit, [this, base, &list] (float p) { setProgress (base + p / (double) list.size()); }); e.isNotEmpty())
                    errors.add (juce::String (DrumKit::kits[list[i].kit].name) + ": " + e);
            }
        }

        void threadComplete (bool) override
        {
            if (onDone)
                onDone (errors.joinIntoString ("\n"));

            delete this;
        }

        juce::StringArray errors;
        std::function<void (const juce::String&)> onDone;
    };

    auto* job = new Job();
    job->onDone = std::move (done);
    job->launchThread();
}
}
