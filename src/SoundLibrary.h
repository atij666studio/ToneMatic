#pragma once

#include <JuceHeader.h>

// Real sampled instruments for ToneMatic Instruments, downloaded once on
// request into %APPDATA%/Tonematic/Sounds/Library: freely licensed SoundFonts
// (FreePats' public-domain and CC BY pianos, basses, guitars, organs, sax,
// mallets and a recorded drum kit, and MuseScore General, an MIT-licensed
// General MIDI set much fuller than the bundled one). Each archive is
// unpacked with Windows' own tar, its SoundFont kept as <name>.sf2, and the
// sound's author, licence and source written beside it (<name>.txt).
namespace SoundLibrary
{
    struct Sound
    {
        const char* name;       // also the file's name: Library/<name>.sf2
        const char* family;     // the ToneMatic Instruments family it belongs to ("" = a whole GM set)
        const char* url;        // a .sf2, or an archive (.7z, .tar.xz, .tar.bz2) holding one
        const char* licence;
        const char* credit;
        const char* page;       // where it comes from
        int megabytes;          // the download, roughly
    };

    const std::vector<Sound>& sounds();
    const Sound* find (const juce::String& name);
    const Sound* findByFile (const juce::File&);

    juce::File getFolder();
    juce::File getFile (const Sound&);
    bool isInstalled (const Sound&);
    bool allInstalled();
    int missingMegabytes();

    // One sound (blocking; any thread). "" or the error.
    juce::String install (const Sound&, std::function<void (float)> progress = {});

    // Every missing sound, in the background with a progress window; then `done` (message thread).
    void installAllAsync (std::function<void (const juce::String& error)> done);

    // Who made each sound, and its licence.
    juce::String getCredits();
}
