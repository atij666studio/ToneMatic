#include "SoundLibrary.h"

namespace SoundLibrary
{
namespace
{
    juce::String download (const juce::String& url, const juce::File& dest, std::function<void (float)> progress)
    {
        auto stream = juce::URL (url).createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                                             .withConnectionTimeoutMs (20000)
                                                             .withNumRedirectsToFollow (10));

        if (stream == nullptr)
            return "Couldn't reach " + url;

        dest.deleteFile();
        juce::FileOutputStream out (dest);

        if (! out.openedOk())
            return "Couldn't write " + dest.getFullPathName();

        const auto total = stream->getTotalLength();
        juce::HeapBlock<char> buffer (1 << 16);
        juce::int64 done = 0;

        while (! stream->isExhausted())
        {
            if (juce::Thread::currentThreadShouldExit())
                return "Cancelled";

            const int n = stream->read (buffer, 1 << 16);

            if (n <= 0)
                break;

            out.write (buffer, (size_t) n);
            done += n;

            if (progress && total > 0)
                progress ((float) done / (float) total);
        }

        out.flush();
        return done > 0 && (total <= 0 || done == total) ? juce::String() : "The download of " + url + " stopped short";
    }
}

const std::vector<Sound>& sounds()
{
    static const std::vector<Sound> list =
    {
        { "YDP Grand Piano", "Piano", "https://freepats.zenvoid.org/Piano/YDP-GrandPiano/YDP-GrandPiano-SF2-20160804.tar.bz2",
          "CC BY 3.0", "Roberto (FreePats), from Zenph Studios' Yamaha Disklavier Pro samples", "https://freepats.zenvoid.org/Piano/acoustic-grand-piano.html", 35 },
        { "Upright Piano KW", "Piano", "https://freepats.zenvoid.org/Piano/UprightPianoKW/UprightPianoKW-SF2-20220221.7z",
          "CC0 (public domain)", "Gonzalo and Roberto (FreePats): a Kawai upright", "https://freepats.zenvoid.org/Piano/acoustic-grand-piano.html", 27 },
        { "Finger Bass YR", "Bass", "https://github.com/freepats/electric-bass-YR/releases/download/2019-09-30/FingerBassYR-SF2-20190930.7z",
          "CC0 (public domain)", "FreePats", "https://freepats.zenvoid.org/ElectricGuitar/clean-electric-bass.html", 2 },
        { "Picked Bass YR", "Bass", "https://github.com/freepats/electric-bass-YR/releases/download/2019-09-30/PickedBassYR-SF2-20190930.7z",
          "CC0 (public domain)", "FreePats", "https://freepats.zenvoid.org/ElectricGuitar/clean-electric-bass.html", 2 },
        { "Clean Electric Guitar", "Guitar", "https://github.com/freepats/electric-guitar-FSBS-clean/releases/download/2026-08-07/EGuitarFSBS-clean-bridge-small-SF2-20260807.7z",
          "CC0 (public domain)", "FreePats (FSBS clean, bridge pickup)", "https://freepats.zenvoid.org/ElectricGuitar/clean-electric-guitar.html", 6 },
        { "Jazz Guitar", "Guitar", "https://github.com/freepats/electric-guitar-FSBS-jazz/releases/download/2026-08-07/EGuitarFSBS-jazz-bridge-small-SF2-20260807.7z",
          "CC0 (public domain)", "FreePats (FSBS jazz)", "https://freepats.zenvoid.org/ElectricGuitar/clean-electric-guitar.html", 4 },
        { "Spanish Classical Guitar", "Guitar", "https://freepats.zenvoid.org/Guitar/SpanishClassicalGuitar/SpanishClassicalGuitar-SF2-20190618.7z",
          "CC0 (public domain)", "FreePats", "https://freepats.zenvoid.org/Guitar/acoustic-guitar.html", 9 },
        { "Steel String Guitar", "Guitar", "https://freepats.zenvoid.org/Guitar/FSS-SteelStringGuitar/FSS-SteelStringGuitar-SF2-20200521.tar.xz",
          "GPL 3 with the FreePats exception (music made with it is yours)", "FreePats (FSS steel string)", "https://freepats.zenvoid.org/Guitar/steel-acoustic-guitar.html", 12 },
        { "Drawbar Organ", "Organ", "https://freepats.zenvoid.org/Organ/DrawbarOrganEmulation/DrawbarOrganEmulation-SF2-20190712.tar.xz",
          "CC0 (public domain)", "FreePats", "https://freepats.zenvoid.org/Organ/electric-organ.html", 5 },
        { "Rock Organ", "Organ", "https://freepats.zenvoid.org/Organ/RockOrganEmulation/RockOrganEmulation-SF2-20190715.tar.xz",
          "CC0 (public domain)", "FreePats", "https://freepats.zenvoid.org/Organ/electric-organ.html", 11 },
        { "Tenor Saxophone", "Reed", "https://freepats.zenvoid.org/Reed/TenorSaxophone/TenorSaxophone-SF2-20200717.tar.bz2",
          "CC0 (public domain)", "FreePats", "https://freepats.zenvoid.org/Reed/saxophone.html", 24 },
        { "Xylophone", "Chromatic Percussion", "https://freepats.zenvoid.org/ChromaticPercussion/Xylophone1/Xylophone-MediumMallets-SF2-20200706.tar.xz",
          "CC0 (public domain)", "FreePats (medium mallets)", "https://freepats.zenvoid.org/ChromaticPercussion/xylophone.html", 1 },
        { "Acoustic Drum Kit", "Drum Kits", "https://github.com/freepats/muldjordkit/releases/download/2020-10-18/MuldjordKit-SF2-20201018.7z",
          "CC BY 4.0", "Lars Muldjord (FreePats)", "https://freepats.zenvoid.org/Percussion/acoustic-drum-kit.html", 52 },
        { "MuseScore General", "", "https://ftp.osuosl.org/pub/musescore/soundfont/MuseScore_General/MuseScore_General.sf2",
          "MIT", "S. Christian Collins, after FluidR3 by Frank Wen (MuseScore)", "https://musescore.org/en/handbook/soundfonts", 206 },
    };

    return list;
}

const Sound* find (const juce::String& name)
{
    for (auto& s : sounds())
        if (name == s.name)
            return &s;

    return nullptr;
}

const Sound* findByFile (const juce::File& f)
{
    return f.getParentDirectory() == getFolder() ? find (f.getFileNameWithoutExtension()) : nullptr;
}

juce::File getFolder()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
               .getChildFile ("ToneMatic").getChildFile ("Sounds").getChildFile ("Library");
}

juce::File getFile (const Sound& s)   { return getFolder().getChildFile (juce::String (s.name) + ".sf2"); }
bool isInstalled (const Sound& s)     { return getFile (s).existsAsFile() && getFile (s).getSize() > 0; }

bool allInstalled()
{
    for (auto& s : sounds())
        if (! isInstalled (s))
            return false;

    return true;
}

int missingMegabytes()
{
    int mb = 0;

    for (auto& s : sounds())
        if (! isInstalled (s))
            mb += s.megabytes;

    return mb;
}

juce::String install (const Sound& s, std::function<void (float)> progress)
{
    auto folder = getFolder();
    auto work = folder.getChildFile ("_download");
    work.deleteRecursively();

    if (! work.createDirectory())
        return "Couldn't make " + work.getFullPathName();

    const juce::String url (s.url);
    auto archive = work.getChildFile (url.fromLastOccurrenceOf ("/", false, false));

    if (auto e = download (url, archive, [&] (float p) { if (progress) progress (p * 0.9f); }); e.isNotEmpty())
    {
        work.deleteRecursively();
        return e;
    }

    juce::File sf2 = archive;

    if (! archive.hasFileExtension ("sf2"))
    {
        // Windows' own tar (libarchive) reads 7z, xz and bzip2.
        auto tar = juce::File::getSpecialLocation (juce::File::windowsSystemDirectory).getChildFile ("tar.exe");
        auto out = work.getChildFile ("x");
        out.createDirectory();
        juce::ChildProcess unpack;

        if (! tar.existsAsFile() || ! unpack.start (juce::StringArray { tar.getFullPathName(), "-xf", archive.getFullPathName(), "-C", out.getFullPathName() }))
        {
            work.deleteRecursively();
            return "Couldn't unpack " + archive.getFileName() + " (Windows' tar.exe is missing)";
        }

        unpack.readAllProcessOutput();
        unpack.waitForProcessToFinish (600000);

        // The biggest SoundFont in it (some archives hold a small variant too).
        sf2 = {};

        for (auto& f : out.findChildFiles (juce::File::findFiles, true, "*.sf2"))
            if (! sf2.existsAsFile() || f.getSize() > sf2.getSize())
                sf2 = f;

        if (! sf2.existsAsFile())
        {
            work.deleteRecursively();
            return "No SoundFont in " + archive.getFileName();
        }
    }

    auto dest = getFile (s);
    dest.deleteFile();

    if (! sf2.moveFileTo (dest))
    {
        work.deleteRecursively();
        return "Couldn't move the SoundFont to " + dest.getFullPathName();
    }

    dest.withFileExtension ("txt").replaceWithText (juce::String (s.name) + "\r\n\r\nBy: " + s.credit + "\r\nLicence: " + s.licence
                                                    + "\r\nFrom: " + s.page + "\r\nDownloaded: " + url + "\r\n");
    work.deleteRecursively();

    if (progress) progress (1.0f);
    return {};
}

void installAllAsync (std::function<void (const juce::String&)> done)
{
    struct Job : public juce::ThreadWithProgressWindow
    {
        Job() : ThreadWithProgressWindow ("Downloading the Sound Library (about " + juce::String (missingMegabytes()) + " MB)...", true, true) {}

        void run() override
        {
            const auto& list = sounds();

            for (size_t i = 0; i < list.size() && ! threadShouldExit(); ++i)
            {
                if (isInstalled (list[i]))
                    continue;

                setStatusMessage (juce::String ((int) i + 1) + " of " + juce::String ((int) list.size()) + ": " + list[i].name
                                  + " (" + juce::String (list[i].megabytes) + " MB)");
                const auto base = (double) i / (double) list.size();

                if (auto e = install (list[i], [this, base, &list] (float p) { setProgress (base + p / (double) list.size()); }); e.isNotEmpty())
                    errors.add (juce::String (list[i].name) + ": " + e);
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

juce::String getCredits()
{
    juce::String text ("ToneMatic's Sound Library: free sampled instruments, downloaded once.\n\n");

    for (auto& s : sounds())
        text << s.name << (isInstalled (s) ? "" : "  (not downloaded)") << "\n    " << s.credit << " -- " << s.licence << "\n    " << s.page << "\n\n";

    return text;
}
}
