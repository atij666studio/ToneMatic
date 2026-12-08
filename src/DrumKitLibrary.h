#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// Real, recorded drum kits for the Drummer's styles -- freely licensed
// Hydrogen kits (GPL / CC BY / CC BY-SA), downloaded once on request into
// %APPDATA%/Tonematic/DrumKit/Sampled/<kit>/: each archive unpacked (gzip +
// tar), its drumkit.xml read, every instrument matched to its General MIDI
// drum (kick, snare, rim, clap, hats, three toms, crash, ride, cowbell), a
// strong hit of each converted to WAV, and the kit's author, licence and
// source written beside them (LICENSE.txt). DrumKit::loadKit plays these
// when they're there, the synthesised kit otherwise.
namespace DrumKitLibrary
{
    struct Source
    {
        int kit;                 // DrumKit::kits index it fills
        const char* url;         // a .h2drumkit archive, or a folder of raw files (raw808)
        const char* original;    // the kit's own name (credited)
    };

    const std::vector<Source>& sources();

    juce::File getFolder (int kit);              // DrumKit/Sampled/<name>
    bool isInstalled (int kit);
    bool allInstalled();
    juce::int64 approximateDownloadBytes();

    // Installs one kit (blocking; any thread). `progress` gets 0..1. "" or the error.
    juce::String install (int kit, std::function<void (float)> progress = {});

    // All missing kits, in the background with a progress window; then `done` (message thread).
    void installAllAsync (std::function<void (const juce::String& error)> done);

    //==============================================================================
    // Your own samples, on any Drum Kit: one drum at a time (dropped on its
    // pad), a whole folder matched by file name (kick, snare, hat, tom...),
    // or a kit saved under a name and loaded back on any track. Each sample
    // is copied in as a WAV (DrumKit/My Samples, My Kits/<name>), so sessions
    // keep playing if the original moves.
    juce::File getMySamplesFolder();
    juce::File getMyKitsFolder();
    juce::Array<juce::File> getMyKits();                 // the saved kits' folders, by name
    const juce::String& audioWildcard();                 // "*.wav;*.aif;..."

    // Puts a sample on one drum (by its GM note). "" or the error.
    juce::String setDrumSample (te::SamplerPlugin&, int note, const juce::File& sample);

    // The drum's sample back to the kit's own.
    void resetDrum (te::SamplerPlugin&, int note);

    // A folder's samples on the drums their names fit. How many drums got
    // one (and, in `report`, which file went where).
    int loadFolder (te::SamplerPlugin&, const juce::File& folder, juce::String* report = nullptr);

    // The drums as they are now, saved as My Kits/<name>. "" or the error.
    juce::String saveMyKit (te::SamplerPlugin&, const juce::String& name);

    // A drum's sample: the sampler's file, and whether it's one of yours.
    juce::File getDrumFile (te::SamplerPlugin&, int note);
    bool isOwnSample (const juce::File&);

    juce::String test (te::Edit&);   // the "drum-samples" self-test
}
