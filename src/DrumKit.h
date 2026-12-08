#pragma once

#include <JuceHeader.h>

namespace te = tracktion;

// ToneMatic's built-in drum kit, so a new Drum Track (Logic's Drummer /
// Ultrabeat track, Reaper's ReaSamplOmatic kit) makes sound with nothing
// installed: twelve classic analogue-style drums, synthesised once into
// %APPDATA%/Tonematic/DrumKit/*.wav and played by Tracktion's Sampler on
// their General MIDI notes -- so patterns also drive any GM drum plugin.
namespace DrumKit
{
    struct Drum { int note; const char* name; };

    // General MIDI drum map, in the step sequencer's row order.
    inline const Drum drums[] =
    {
        { 36, "Kick" },
        { 38, "Snare" },
        { 37, "Rim" },
        { 39, "Clap" },
        { 42, "Closed Hat" },
        { 46, "Open Hat" },
        { 41, "Low Tom" },
        { 45, "Mid Tom" },
        { 48, "High Tom" },
        { 49, "Crash" },
        { 51, "Ride" },
        { 56, "Cowbell" },
    };

    inline juce::String getDrumName (int note)
    {
        for (auto& d : drums)
            if (d.note == note)
                return d.name;

        return juce::MidiMessage::getMidiNoteName (note, true, true, 3);
    }

    //==============================================================================
    // The kits: one synthesis, tuned per kit -- the Drummer picks the one that
    // suits its style. Kit 0, Classic, is the original kit (its files stay in
    // the DrumKit folder itself, so older sessions are unchanged); the others
    // live in DrumKit/<name>/.
    struct Kit
    {
        const char* name;
        // kick: pitch, extra pitch at the start, how fast it falls, decay, beater click, length (s)
        double kickHz, kickBend, kickBendRate, kickDecay; float kickClick; double kickLength;
        // snare: shell tone and decay, wires' decay and high-pass, the mix of the two
        double snareHz, snareToneDecay, snareNoiseDecay, snareNoiseHp; float snareTone, snareNoise; double snareLength;
        // hats and cymbals: metal pitch scale, closed / open decay, high-pass; cymbal decay
        double hatScale, closedDecay, openDecay, hatHp, cymbalDecay;
        // toms: pitch scale and decay scale
        double tomScale, tomDecayScale;
        // the whole kit: room (0..1), drive (0..1), brightness of the rim
        float room, drive; double rimHz;
    };

    inline const Kit kits[] =
    {
        //                kick                           snare                                       hats & cymbals                    toms        room drive rim
        { "Classic",      48, 2.2, 28, 6.0, 0.35f, 0.55,  185, 22, 13, 1800, 0.55f, 0.9f, 0.32,   10.0, 55, 6.5, 7500, 2.4,   1.00, 1.0,   0.00f, 0.00f, 1700 },
        { "Arena Rock",   52, 2.4, 30, 7.0, 0.50f, 0.50,  192, 18, 12, 1700, 0.60f, 0.9f, 0.40,   10.0, 50, 6.0, 7000, 2.2,   1.00, 0.9,   0.28f, 0.30f, 1700 },
        { "Metal",        58, 3.5, 42, 12., 0.95f, 0.30,  235, 20, 16, 2500, 0.50f, 1.0f, 0.30,   11.0, 60, 7.0, 8000, 2.6,   1.10, 1.1,   0.12f, 0.55f, 1900 },
        { "Studio Pop",   50, 2.2, 28, 8.0, 0.40f, 0.45,  200, 20, 14, 2000, 0.50f, 0.9f, 0.32,   10.5, 60, 7.0, 8000, 2.6,   1.00, 1.0,   0.18f, 0.15f, 1800 },
        { "Funk",         62, 1.6, 34, 11., 0.45f, 0.35,  262, 26, 18, 2200, 0.65f, 0.8f, 0.25,   11.5, 75, 8.0, 8500, 3.0,   1.15, 1.2,   0.06f, 0.10f, 2100 },
        { "808",          45, 1.0, 14, 1.6, 0.20f, 1.40,  180, 30, 10, 1200, 0.30f, 1.0f, 0.38,    9.0, 70, 5.0, 7000, 2.0,   0.90, 0.8,   0.00f, 0.40f, 1600 },
        { "70s Big Room", 60, 1.5, 24, 9.0, 0.15f, 0.45,  168, 16,  9, 1200, 0.65f, 0.8f, 0.40,    8.5, 45, 5.0, 5500, 2.0,   0.95, 0.9,   0.36f, 0.15f, 1500 },
        { "Punk",         55, 2.0, 30, 9.0, 0.60f, 0.45,  210, 18, 10, 1500, 0.50f, 1.0f, 0.38,   12.0, 35, 4.5, 6500, 1.8,   1.05, 1.0,   0.22f, 0.65f, 1800 },
        { "Hot Rods",     50, 1.6, 22, 6.0, 0.10f, 0.55,  175, 14,  6, 1000, 0.20f, 1.0f, 0.55,    9.0, 40, 5.0, 6000, 1.6,   0.95, 0.8,   0.45f, 0.05f, 1500 },
        { "Disco 70s",    55, 2.0, 30, 10., 0.45f, 0.40,  220, 22, 15, 2000, 0.55f, 0.9f, 0.30,   11.0, 65, 4.0, 8500, 2.4,   1.00, 1.0,   0.10f, 0.10f, 1800 },
        { "Reggae",       58, 1.8, 26, 8.0, 0.30f, 0.45,  330, 30, 25, 2400, 0.70f, 0.7f, 0.22,   10.0, 55, 6.0, 7500, 2.4,   1.10, 1.0,   0.30f, 0.10f, 2400 },
        { "Live Room",    52, 2.4, 30, 7.0, 0.50f, 0.50,  192, 18, 12, 1700, 0.60f, 0.9f, 0.40,   10.0, 50, 6.0, 7000, 2.2,   1.00, 0.9,   0.28f, 0.30f, 1700 },
    };

    constexpr int numKits = (int) (sizeof (kits) / sizeof (kits[0]));

    inline juce::StringArray kitNames()
    {
        juce::StringArray names;

        for (auto& k : kits)
            names.add (k.name);

        return names;
    }

    inline juce::File getFolder (int kit = 0)
    {
        auto root = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                      .getChildFile ("ToneMatic").getChildFile ("DrumKit");
        return kit <= 0 || kit >= numKits ? root : root.getChildFile (kits[kit].name);
    }

    inline juce::File getFile (const Drum& d, int kit = 0)   { return getFolder (kit).getChildFile (juce::String (d.name) + ".wav"); }

    namespace Synth
    {
        constexpr double sampleRate = 48000.0;
        constexpr double twoPi = juce::MathConstants<double>::twoPi;

        // The six detuned square waves of a TR-808's cymbals and hats.
        inline float metal (double t, double scale = 1.0)
        {
            static const double freqs[] = { 205.3, 304.4, 369.6, 522.7, 540.0, 800.0 };
            float sum = 0.0f;

            for (auto f : freqs)
                sum += std::sin (twoPi * f * scale * t) >= 0.0 ? 1.0f : -1.0f;

            return sum / 6.0f;
        }

        inline void filter (juce::AudioBuffer<float>& b, const juce::IIRCoefficients& c, int passes = 1)
        {
            for (int p = 0; p < passes; ++p)
            {
                juce::IIRFilter f;
                f.setCoefficients (c);
                f.processSamples (b.getWritePointer (0), b.getNumSamples());
            }
        }

        // A small room: four combs and two all-passes (Schroeder), mixed in,
        // with the tail the drum needs added on.
        inline void addRoom (juce::AudioBuffer<float>& b, float amount, double tailSeconds)
        {
            if (amount <= 0.0f)
                return;

            const int tail = (int) (tailSeconds * sampleRate);
            juce::AudioBuffer<float> out (1, b.getNumSamples() + tail);
            out.clear();
            out.copyFrom (0, 0, b, 0, 0, b.getNumSamples());

            const int combDelays[] = { 1557, 1617, 1491, 1422 };
            const int allpassDelays[] = { 225, 556 };
            std::vector<float> wet ((size_t) out.getNumSamples(), 0.0f);

            for (auto d : combDelays)
            {
                std::vector<float> line ((size_t) d, 0.0f);
                int pos = 0;

                for (int i = 0; i < out.getNumSamples(); ++i)
                {
                    const float y = line[(size_t) pos];
                    line[(size_t) pos] = out.getSample (0, i) + y * 0.78f;
                    wet[(size_t) i] += y * 0.25f;
                    pos = (pos + 1) % d;
                }
            }

            for (auto d : allpassDelays)
            {
                std::vector<float> line ((size_t) d, 0.0f);
                int pos = 0;

                for (auto& w : wet)
                {
                    const float buffered = line[(size_t) pos];
                    line[(size_t) pos] = w + buffered * 0.5f;
                    w = buffered - w * 0.5f;
                    pos = (pos + 1) % d;
                }
            }

            for (int i = 0; i < out.getNumSamples(); ++i)
                out.setSample (0, i, out.getSample (0, i) + wet[(size_t) i] * amount);

            b = std::move (out);
        }

        inline void addDrive (juce::AudioBuffer<float>& b, float drive)
        {
            if (drive <= 0.0f)
                return;

            const float k = 1.0f + drive * 5.0f, norm = std::tanh (k);
            auto* d = b.getWritePointer (0);

            for (int i = 0; i < b.getNumSamples(); ++i)
                d[i] = std::tanh (d[i] * k) / norm;
        }

        inline juce::AudioBuffer<float> make (const Drum& d, const Kit& kit)
        {
            juce::Random rnd (d.note); // the same kit every time
            auto noise = [&rnd] { return rnd.nextFloat() * 2.0f - 1.0f; };
            auto lengthFor = [] (double seconds) { return (int) (seconds * sampleRate); };
            const auto sr = sampleRate;

            auto render = [&] (double seconds, auto&& fn)
            {
                juce::AudioBuffer<float> b (1, lengthFor (seconds));

                for (int i = 0; i < b.getNumSamples(); ++i)
                    b.setSample (0, i, fn (i / sr));

                return b;
            };

            // A drum with a pitch that drops from f0 * (1 + bend) to f0.
            auto pitchedDrum = [&] (double seconds, double f0, double bend, double bendRate, double decay, float clickLevel)
            {
                double phase = 0.0;

                return render (seconds, [&] (double t)
                {
                    phase += twoPi * f0 * (1.0 + bend * std::exp (-t * bendRate)) / sr;
                    auto click = t < 0.004 ? noise() * clickLevel * (float) (1.0 - t / 0.004) : 0.0f;
                    return (float) (std::sin (phase) * std::exp (-t * decay)) + click;
                });
            };

            switch (d.note)
            {
                case 36: return pitchedDrum (kit.kickLength, kit.kickHz, kit.kickBend, kit.kickBendRate, kit.kickDecay, kit.kickClick);
                case 41: return pitchedDrum (0.55, 82.0 * kit.tomScale, 0.6, 18.0, 7.0 * kit.tomDecayScale, 0.15f);
                case 45: return pitchedDrum (0.50, 110.0 * kit.tomScale, 0.6, 18.0, 8.0 * kit.tomDecayScale, 0.15f);
                case 48: return pitchedDrum (0.45, 150.0 * kit.tomScale, 0.6, 18.0, 9.0 * kit.tomDecayScale, 0.15f);

                case 38: // tone + bright noise
                {
                    auto noiseBuf = render (kit.snareLength, [&] (double t) { return noise() * (float) std::exp (-t * kit.snareNoiseDecay); });
                    filter (noiseBuf, juce::IIRCoefficients::makeHighPass (sr, kit.snareNoiseHp));
                    auto tone = pitchedDrum (kit.snareLength, kit.snareHz, 0.4, 40.0, kit.snareToneDecay, 0.0f);

                    for (int i = 0; i < tone.getNumSamples(); ++i)
                        tone.setSample (0, i, kit.snareTone * tone.getSample (0, i) + kit.snareNoise * noiseBuf.getSample (0, i));

                    return tone;
                }

                case 37: // a short wooden click
                {
                    auto b = render (0.08, [&] (double t)
                    {
                        return (float) ((std::sin (twoPi * kit.rimHz * t) * 0.7 + std::sin (twoPi * kit.rimHz * 0.28 * t) * 0.5)
                                          * std::exp (-t * 70.0));
                    });
                    filter (b, juce::IIRCoefficients::makeBandPass (sr, kit.rimHz * 0.88, 1.2));
                    return b;
                }

                case 39: // three quick bursts, then the room
                {
                    auto b = render (0.35, [&] (double t)
                    {
                        double env = 0.0;

                        for (int k = 0; k < 3; ++k)
                            if (t >= k * 0.011)
                                env = juce::jmax (env, std::exp (-(t - k * 0.011) * 140.0));

                        env = juce::jmax (env, 0.5 * std::exp (-(t - 0.022) * 16.0) * (t > 0.022 ? 1.0 : 0.0));
                        return noise() * (float) env;
                    });
                    filter (b, juce::IIRCoefficients::makeBandPass (sr, 1200.0, 1.4), 2);
                    return b;
                }

                case 42:
                case 46:
                {
                    auto decay = d.note == 42 ? kit.closedDecay : kit.openDecay;
                    auto b = render (d.note == 42 ? 0.12 : 0.7, [&] (double t)
                    {
                        return (metal (t, kit.hatScale) * 0.7f + noise() * 0.3f) * (float) std::exp (-t * decay);
                    });
                    filter (b, juce::IIRCoefficients::makeHighPass (sr, kit.hatHp), 2);
                    return b;
                }

                case 49: // crash
                {
                    auto b = render (2.2, [&] (double t)
                    {
                        return (metal (t, kit.hatScale * 0.8) * 0.5f + noise() * 0.5f) * (float) std::exp (-t * kit.cymbalDecay);
                    });
                    filter (b, juce::IIRCoefficients::makeHighPass (sr, kit.hatHp * 0.6), 2);
                    return b;
                }

                case 51: // ride: metallic with a bell
                {
                    auto b = render (1.6, [&] (double t)
                    {
                        return (metal (t, kit.hatScale * 0.6) * 0.6f + noise() * 0.15f) * (float) std::exp (-t * kit.cymbalDecay * 1.25)
                                 + (float) (std::sin (twoPi * 2950.0 * t) * 0.25 * std::exp (-t * 6.0));
                    });
                    filter (b, juce::IIRCoefficients::makeHighPass (sr, 2800.0), 2);
                    return b;
                }

                case 56: // cowbell: two squares, band-passed
                default:
                {
                    auto b = render (0.35, [&] (double t)
                    {
                        auto sq = [t] (double f) { return std::sin (twoPi * f * t) >= 0.0 ? 1.0f : -1.0f; };
                        return (sq (540.0) + sq (800.0)) * 0.5f * (float) std::exp (-t * 11.0);
                    });
                    filter (b, juce::IIRCoefficients::makeBandPass (sr, 800.0, 2.0), 2);
                    return b;
                }
            }
        }

        // A drum of a kit, finished: the kit's drive and room, then levelled.
        inline juce::AudioBuffer<float> makeFinished (const Drum& d, const Kit& kit)
        {
            auto buffer = make (d, kit);
            addDrive (buffer, kit.drive);

            // The room on the drums, less on the cymbals (they ring anyway).
            const bool cymbal = d.note == 49 || d.note == 51 || d.note == 46;
            addRoom (buffer, kit.room * (cymbal ? 0.3f : 1.0f), 0.25 + kit.room * 0.9);
            return buffer;
        }
    }

    // Writes any missing samples of a kit; true if every file exists afterwards.
    inline bool ensureSamples (int kit = 0)
    {
        kit = juce::jlimit (0, numKits - 1, kit);
        auto folder = getFolder (kit);
        folder.createDirectory();
        bool ok = true;

        for (auto& d : drums)
        {
            auto file = getFile (d, kit);

            if (file.existsAsFile())
                continue;

            auto buffer = kit == 0 ? Synth::make (d, kits[0]) : Synth::makeFinished (d, kits[kit]);

            // Peak to -3 dBFS, so the kit sits at a sensible level.
            if (auto peak = buffer.getMagnitude (0, buffer.getNumSamples()); peak > 0.0f)
                buffer.applyGain (0.708f / peak);

            // Fade the last 5 ms so nothing clicks off.
            auto fade = juce::jmin (buffer.getNumSamples(), (int) (0.005 * Synth::sampleRate));
            buffer.applyGainRamp (buffer.getNumSamples() - fade, fade, 1.0f, 0.0f);

            juce::WavAudioFormat wav;
            std::unique_ptr<juce::OutputStream> out (file.createOutputStream());

            if (out == nullptr)
            {
                ok = false;
                continue;
            }

            auto writer = wav.createWriterFor (out, juce::AudioFormatWriterOptions().withSampleRate (Synth::sampleRate).withNumChannels (1).withBitsPerSample (24));

            if (writer == nullptr)
            {
                ok = false;
                continue;
            }

            out.release(); // the writer owns it now
            writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
        }

        return ok;
    }

    // Tracktion's Sampler as an instrument: the stock one also passes the
    // track's audio input through, and with a MIDI input assigned that the
    // machine doesn't have open (an unplugged keyboard, or any headless
    // render) its output came out silent. Like 4OSC, this one only takes
    // MIDI. Registered at startup (MainComponent).
    class Plugin : public te::SamplerPlugin
    {
    public:
        explicit Plugin (te::PluginCreationInfo info) : te::SamplerPlugin (info) {}

        static const char* getPluginName()                      { return "Drum Kit"; }
        static inline const char* xmlTypeName = "tonematicDrumKit";

        juce::String getName() const override                   { return getPluginName(); }
        juce::String getPluginType() override                   { return xmlTypeName; }
        juce::String getShortName (int) override                { return "Drums"; }
        juce::String getSelectableDescription() override        { return getPluginName(); }
        bool takesAudioInput() override                         { return false; }
    };

    inline const juce::Identifier kitProperty { "tonematicKit" };

    inline int getKit (te::Plugin& p)   { return juce::jlimit (0, numKits - 1, (int) p.state.getProperty (kitProperty, 0)); }

    // The recorded version of a kit's drum (DrumKitLibrary), when installed.
    inline juce::File getSampledFile (const Drum& d, int kit)
    {
        return getFolder (0).getChildFile ("Sampled").getChildFile (kits[juce::jlimit (0, numKits - 1, kit)].name)
                            .getChildFile (juce::String (d.name) + ".wav");
    }

    inline bool hasSampled (int kit)
    {
        return kit > 0 && getSampledFile (drums[0], kit).getSiblingFile ("LICENSE.txt").existsAsFile();
    }

    inline const juce::Identifier kitSourceProperty { "tonematicKitSource" };   // "recorded" / "synth"

    //==============================================================================
    // Aliases: more notes that play one of the twelve drums, so MIDI written for
    // a bigger kit isn't silent. Each is a sound named "<Drum> (<note>)", kept
    // on the same sample as its drum.
    using Aliases = std::vector<std::pair<int, int>>;   // { note, the drum's note }

    // General MIDI's extra drums onto the nearest of the twelve.
    inline const Aliases& gmAliases()
    {
        static const Aliases a = { { 35, 36 }, { 40, 38 }, { 22, 42 }, { 44, 42 }, { 26, 46 }, { 43, 41 }, { 47, 45 },
                                   { 50, 48 }, { 52, 49 }, { 55, 49 }, { 57, 49 }, { 53, 51 }, { 59, 51 } };
        return a;
    }

    // EZdrummer's (Drumkit From Hell) notes outside General MIDI, worked out
    // from how its grooves use them: 24 plays 8ths with kick and snare (a
    // hi-hat), 54 single full-velocity hits in "CC" clips (a crash), 86 16ths
    // over double kicks (a ride).
    inline const Aliases& ezDrummerAliases()
    {
        static const Aliases a = { { 24, 42 }, { 54, 49 }, { 86, 51 } };
        return a;
    }

    // Every alias plays its drum's current sample (after a kit or a sample changes).
    inline void refreshAliases (te::SamplerPlugin& sampler)
    {
        for (int i = 0; i < sampler.getNumSounds(); ++i)
        {
            const auto name = sampler.getSoundName (i);

            if (! name.endsWithChar (')') || ! name.contains (" ("))
                continue;

            const auto drumName = name.upToLastOccurrenceOf (" (", false, false);

            for (int j = 0; j < sampler.getNumSounds(); ++j)
                if (sampler.getSoundName (j) == drumName)
                {
                    if (sampler.getSoundMedia (i) != sampler.getSoundMedia (j))
                        sampler.setSoundMedia (i, sampler.getSoundMedia (j));

                    sampler.setSoundExcerpt (i, sampler.getSoundStartTime (j), sampler.getSoundLength (j));
                    break;
                }
        }
    }

    inline void addAliases (te::SamplerPlugin& sampler, const Aliases& aliases)
    {
        for (auto [note, target] : aliases)
        {
            const auto drumName = getDrumName (target);
            const auto name = drumName + " (" + juce::String (note) + ")";
            int drum = -1, existing = -1;

            for (int i = 0; i < sampler.getNumSounds(); ++i)
            {
                if (sampler.getSoundName (i) == drumName)  drum = i;
                if (sampler.getSoundName (i) == name)      existing = i;
            }

            if (drum < 0 || existing >= 0)
                continue;

            if (sampler.addSound (sampler.getSoundMedia (drum), name, sampler.getSoundStartTime (drum), sampler.getSoundLength (drum), 0.0f).isEmpty())
            {
                const int index = sampler.getNumSounds() - 1;
                sampler.setSoundParams (index, note, note, note);
                sampler.setSoundOpenEnded (index, true);
            }
        }

        refreshAliases (sampler);
    }

    // Puts a kit's sounds into a Drum Kit sampler (each drum on its GM note,
    // playing out in full -- drum hits ignore note-offs): the recorded drums
    // when installed (any drum the recording lacks stays synthesised).
    inline void loadKit (te::SamplerPlugin& sampler, int kit)
    {
        kit = juce::jlimit (0, numKits - 1, kit);
        ensureSamples (kit);
        const bool recorded = hasSampled (kit);

        for (auto& d : drums)
        {
            auto file = recorded && getSampledFile (d, kit).existsAsFile() ? getSampledFile (d, kit) : getFile (d, kit);
            int existing = -1;

            for (int i = 0; i < sampler.getNumSounds(); ++i)
                if (sampler.getSoundName (i) == d.name)
                    existing = i;

            if (existing >= 0)
            {
                sampler.setSoundMedia (existing, file.getFullPathName());

                // The new sample's whole length (an 808 kick rings longer).
                juce::WavAudioFormat wav;

                if (std::unique_ptr<juce::AudioFormatReader> r { wav.createReaderFor (file.createInputStream().release(), true) })
                    sampler.setSoundExcerpt (existing, 0.0, (double) r->lengthInSamples / r->sampleRate);

                continue;
            }

            juce::WavAudioFormat wav;
            double length = 0.0;

            if (std::unique_ptr<juce::AudioFormatReader> r { wav.createReaderFor (file.createInputStream().release(), true) })
                length = (double) r->lengthInSamples / r->sampleRate;

            if (length <= 0.0 || sampler.addSound (file.getFullPathName(), d.name, 0.0, length, 0.0f).isNotEmpty())
                continue;

            auto index = sampler.getNumSounds() - 1;
            sampler.setSoundParams (index, d.note, d.note, d.note);
            sampler.setSoundOpenEnded (index, true);
        }

        sampler.state.setProperty (kitProperty, kit, nullptr);
        sampler.state.setProperty (kitSourceProperty, recorded ? "recorded" : "synth", nullptr);
        addAliases (sampler, gmAliases());
    }

    // True if the sampler holds a different kit (or the synthesised one, now
    // that the recorded one is installed).
    inline bool needsLoading (te::Plugin& p, int kit)
    {
        if (getKit (p) == kit && p.state[kitSourceProperty].toString() == "user")   // your own samples stay
            return false;

        return getKit (p) != kit || ! p.state.hasProperty (kitProperty)
            || p.state[kitSourceProperty].toString() != (hasSampled (kit) ? "recorded" : "synth");
    }

    // A Drum Kit sampler with a kit loaded.
    inline te::Plugin::Ptr createSampler (te::Edit& edit, int kit = 0)
    {
        auto plugin = edit.getPluginCache().createNewPlugin (Plugin::xmlTypeName, {});

        if (auto* sampler = dynamic_cast<te::SamplerPlugin*> (plugin.get()))
            loadKit (*sampler, kit);

        return plugin;
    }
}
