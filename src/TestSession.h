#pragma once

#include <JuceHeader.h>
#include "AirwindowsPlugin.h"
#include "InstrumentPlayer.h"
#include "EngineHelpers.h"

namespace te = tracktion;

// `ToneMatic --make-test-session <folder>`: a small, self-made session for
// the headless tests (--ui-shot, --snapshot, --batch, --smoke-actions) --
// so they never depend on files that may have been cleared away. Eight bars
// at 104 BPM: Kick, Snare, Hats, Bass (mono, synthesised), Pad (stereo),
// Keys and Lead (MIDI on ToneMatic Instruments), with built-in inserts on
// most tracks (4-band EQ and compressor, reverb, delay, an Airwindows
// Baxandall2, chorus and phaser) so every plugin window has something to show.
namespace TestSession
{
    namespace detail
    {
        constexpr double rate = 48000.0, bpm = 104.0;
        constexpr int bars = 8;
        inline double beatSeconds()   { return 60.0 / bpm; }
        inline int totalSamples()     { return (int) (bars * 4 * beatSeconds() * rate); }

        inline juce::File writeWav (const juce::File& file, const juce::AudioBuffer<float>& audio)
        {
            file.deleteFile();
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> stream (file.createOutputStream().release());

            if (stream == nullptr)
                return {};

            auto options = juce::AudioFormatWriterOptions().withSampleRate (rate)
                                                           .withNumChannels (audio.getNumChannels())
                                                           .withBitsPerSample (24);

            if (auto writer = wav.createWriterFor (stream, options))
                writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());

            return file;
        }

        // Each hit: a function of time since the hit (seconds) -> sample.
        template <typename Voice>
        juce::AudioBuffer<float> hits (std::initializer_list<double> beatsInBar, Voice voice, double length)
        {
            juce::AudioBuffer<float> b (1, totalSamples());
            b.clear();

            for (int bar = 0; bar < bars; ++bar)
                for (auto beat : beatsInBar)
                {
                    const int start = (int) (((double) bar * 4.0 + beat) * beatSeconds() * rate);

                    for (int i = 0; i < (int) (length * rate) && start + i < b.getNumSamples(); ++i)
                        b.addSample (0, start + i, voice ((double) i / rate));
                }

            return b;
        }
    }

    inline bool make (te::Engine& engine, const juce::File& folder, juce::String& report)
    {
        using namespace detail;
        folder.createDirectory();
        auto audioFolder = folder.getChildFile ("Audio Files");
        audioFolder.createDirectory();
        juce::Random rng (104);
        const double pi = juce::MathConstants<double>::pi;

        // --- The audio --------------------------------------------------------
        auto kick = hits ({ 0.0, 1.0, 2.0, 3.0 }, [pi] (double t)
        {
            const double f = 45.0 + 80.0 * std::exp (-t * 30.0);
            return (float) (0.6 * std::sin (2.0 * pi * f * t) * std::exp (-t * 9.0));
        }, 0.35);

        auto snare = hits ({ 1.0, 3.0 }, [pi, &rng] (double t)
        {
            return (float) ((0.5 * (rng.nextDouble() * 2.0 - 1.0) * std::exp (-t * 18.0))
                            + 0.35 * std::sin (2.0 * pi * 185.0 * t) * std::exp (-t * 25.0));
        }, 0.25);

        double last = 0.0;
        auto hats = hits ({ 0.0, 0.5, 1.0, 1.5, 2.0, 2.5, 3.0, 3.5 }, [&rng, &last] (double t)
        {
            const double n = rng.nextDouble() * 2.0 - 1.0, hp = n - last;   // a crude high-pass
            last = n;
            return (float) (0.25 * hp * std::exp (-t * 60.0));
        }, 0.06);

        // Bass: one note per bar (A, F, C, G), a few harmonics.
        const double roots[] = { 55.0, 43.65, 65.41, 49.0 };
        juce::AudioBuffer<float> bass (1, totalSamples());
        juce::AudioBuffer<float> pad (2, totalSamples());

        for (int i = 0; i < totalSamples(); ++i)
        {
            const double t = (double) i / rate;
            const int bar = (int) (t / (4.0 * beatSeconds()));
            const double inBar = t - bar * 4.0 * beatSeconds();
            const double f = roots[bar % 4];
            double s = 0.0;

            for (int h = 1; h <= 4; ++h)
                s += std::sin (2.0 * pi * f * h * t) / h;

            bass.setSample (0, i, (float) (0.2 * s * std::min (1.0, inBar * 40.0) * std::exp (-inBar * 0.6)));

            // Pad: the triad an octave and two up, slowly swelling, wider on the right.
            const double chord[] = { f * 4.0, f * 4.0 * 1.26, f * 4.0 * 1.5 };
            double l = 0.0, r = 0.0;

            for (auto c : chord)
            {
                l += std::sin (2.0 * pi * c * t);
                r += std::sin (2.0 * pi * c * 1.003 * t);
            }

            const double swell = 0.08 * (0.6 + 0.4 * std::sin (2.0 * pi * 0.25 * t));
            pad.setSample (0, i, (float) (l * swell));
            pad.setSample (1, i, (float) (r * swell));
        }

        // --- The session ------------------------------------------------------
        auto sessionFile = folder.getChildFile ("Test.tracktionedit");
        auto edit = te::createEmptyEdit (engine, sessionFile);
        edit->tempoSequence.getTempos()[0]->setBpm (bpm);

        auto addPlugin = [&edit] (te::AudioTrack& track, te::Plugin::Ptr p)
        {
            if (p != nullptr)
                track.pluginList.insertPlugin (p, track.pluginList.indexOf (track.getVolumePlugin()), nullptr);
        };
        auto builtIn = [&edit] (const char* type) { return edit->getPluginCache().createNewPlugin (type, {}); };

        const std::pair<const char*, const juce::AudioBuffer<float>*> audioTracks[] =
            { { "Kick", &kick }, { "Snare", &snare }, { "Hats", &hats }, { "Bass", &bass }, { "Pad", &pad } };
        int index = 0;

        for (auto& [name, audio] : audioTracks)
        {
            auto* track = AtijEngine::getOrAddAudioTrack (*edit, index++);
            track->setName (name);
            auto wav = writeWav (audioFolder.getChildFile (juce::String (name) + ".wav"), *audio);
            // The path relative to the session folder, written directly: setToFile
            // (inside insertWaveClip) stores "..\Audio Files\x.wav", which resolves
            // one folder too high (see SessionFiles::moveSessionTo).
            if (auto clip = track->insertWaveClip (name, wav, { { te::TimePosition(), te::TimeDuration::fromSeconds (audio->getNumSamples() / rate) }, {} }, false))
                clip->state.setProperty (te::IDs::source, "Audio Files/" + wav.getFileName(), nullptr);
        }

        auto tracks = te::getAudioTracks (*edit);
        addPlugin (*tracks[0], builtIn (te::EqualiserPlugin::xmlTypeName));
        addPlugin (*tracks[0], builtIn (te::CompressorPlugin::xmlTypeName));
        addPlugin (*tracks[1], builtIn (te::ReverbPlugin::xmlTypeName));
        addPlugin (*tracks[2], builtIn (te::DelayPlugin::xmlTypeName));
        addPlugin (*tracks[3], edit->getPluginCache().createNewPlugin (AirwindowsPlugin::createState ("Baxandall2")));
        addPlugin (*tracks[4], builtIn (te::ChorusPlugin::xmlTypeName));
        addPlugin (*tracks[4], builtIn (te::PhaserPlugin::xmlTypeName));

        // Keys and Lead: MIDI on ToneMatic Instruments.
        for (auto* name : { "Keys", "Lead" })
        {
            auto* track = AtijEngine::getOrAddAudioTrack (*edit, index++);
            track->setName (name);
            track->pluginList.insertPlugin (builtIn (InstrumentPlayer::xmlTypeName), 0, nullptr);

            const auto length = te::TimeDuration::fromSeconds (bars * 4 * beatSeconds());

            if (auto clip = track->insertMIDIClip (name, { te::TimePosition(), length }, nullptr))
                for (int bar = 0; bar < bars; ++bar)
                {
                    const int root = juce::String (name) == "Keys" ? 57 : 69;
                    const int offsets[] = { 0, -4, 3, -2 };

                    for (int step = 0; step < (juce::String (name) == "Keys" ? 2 : 4); ++step)
                    {
                        const double beat = bar * 4.0 + step * (juce::String (name) == "Keys" ? 2.0 : 1.0);
                        clip->getSequence().addNote (root + offsets[bar % 4] + (step % 2) * 7, te::BeatPosition::fromBeats (beat),
                                                     te::BeatDuration::fromBeats (0.9), 90, 0, nullptr);
                    }
                }
        }

        te::EditFileOperations (*edit).writeToFile (sessionFile, false);
        report << "Wrote " << sessionFile.getFullPathName() << " (" << te::getAudioTracks (*edit).size() << " tracks, "
               << te::getAllPlugins (*edit, false).size() << " plugins)" << juce::newLine;
        return sessionFile.existsAsFile();
    }
}
