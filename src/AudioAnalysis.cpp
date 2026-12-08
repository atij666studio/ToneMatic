#include "AudioAnalysis.h"
#include "ChordTrack.h"

namespace AudioAnalysis
{
namespace
{
    constexpr int fftOrder = 12, fftSize = 1 << fftOrder, hop = 1024;
    constexpr double targetRate = 11025.0;

    // Where each FFT bin's energy goes: a pitch class, and how near the bin is to the note (1 on it, 0 a quarter-tone off).
    struct BinMap
    {
        std::vector<int> treblePc, bassPc;
        std::vector<float> trebleW, bassW;

        explicit BinMap (double rate)
        {
            const int bins = fftSize / 2;
            treblePc.assign ((size_t) bins, -1); bassPc.assign ((size_t) bins, -1);
            trebleW.assign ((size_t) bins, 0.0f); bassW.assign ((size_t) bins, 0.0f);

            for (int k = 1; k < bins; ++k)
            {
                const double f = k * rate / fftSize;
                const double midi = 69.0 + 12.0 * std::log2 (f / 440.0);
                const double nearest = std::round (midi);
                const float w = (float) std::pow (std::cos (juce::MathConstants<double>::pi * (midi - nearest)), 2.0);
                const int pc = (((int) nearest % 12) + 12) % 12;

                if (f >= 80.0 && f <= 5000.0) { treblePc[(size_t) k] = pc; trebleW[(size_t) k] = w; }
                if (f >= 40.0 && f <= 260.0)  { bassPc[(size_t) k] = pc;   bassW[(size_t) k] = w; }
            }
        }
    };

    // Frames below this share of the loudest one are left out (silence, tails).
    bool audible (const Frame& f, float loudest)   { return f.energy > loudest * 0.05f && f.energy > 1.0e-4f; }

    float loudestOf (const std::vector<Frame>& frames)
    {
        float m = 0.0f;

        for (auto& f : frames)
            m = juce::jmax (m, f.energy);

        return m;
    }
}

std::vector<Frame> chromaFrames (juce::AudioFormatReader& reader, double startSeconds, double lengthSeconds, std::function<bool (float)> progress)
{
    std::vector<Frame> frames;

    if (reader.sampleRate <= 0.0 || lengthSeconds <= 0.0)
        return frames;

    // Mono, brought down near 11 kHz by averaging (enough below 5 kHz).
    const int factor = juce::jmax (1, juce::roundToInt (reader.sampleRate / targetRate));
    const double rate = reader.sampleRate / factor;
    const auto first = (juce::int64) juce::jmax (0.0, startSeconds * reader.sampleRate);
    const auto total = juce::jmin ((juce::int64) (lengthSeconds * reader.sampleRate), reader.lengthInSamples - first);

    if (total <= 0)
        return frames;

    std::vector<float> mono;
    mono.reserve ((size_t) (total / factor + 1));
    const int chunk = 65536 - 65536 % factor;
    juce::AudioBuffer<float> buffer ((int) juce::jmax (1u, reader.numChannels), chunk);

    for (juce::int64 pos = 0; pos < total; pos += chunk)
    {
        const int n = (int) juce::jmin ((juce::int64) chunk, total - pos);
        reader.read (&buffer, 0, n, first + pos, true, true);

        for (int i = 0; i + factor <= n; i += factor)
        {
            float sum = 0.0f;

            for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                for (int j = 0; j < factor; ++j)
                    sum += buffer.getSample (ch, i + j);

            mono.push_back (sum / (float) (factor * buffer.getNumChannels()));
        }

        if (progress && ! progress (0.5f * (float) (pos + n) / (float) total))
            return {};
    }

    const BinMap map (rate);
    juce::dsp::FFT fft (fftOrder);
    juce::dsp::WindowingFunction<float> window ((size_t) fftSize, juce::dsp::WindowingFunction<float>::hann, false);
    std::vector<float> data ((size_t) fftSize * 2);
    const int count = (int) mono.size() < fftSize ? 1 : 1 + ((int) mono.size() - fftSize) / hop;

    for (int f = 0; f < count; ++f)
    {
        std::fill (data.begin(), data.end(), 0.0f);
        const int start = f * hop;

        for (int i = 0; i < fftSize && start + i < (int) mono.size(); ++i)
            data[(size_t) i] = mono[(size_t) (start + i)];

        window.multiplyWithWindowingTable (data.data(), (size_t) fftSize);
        fft.performFrequencyOnlyForwardTransform (data.data(), true);

        Frame frame;
        frame.time = startSeconds + (start + fftSize * 0.5) / rate;

        for (int k = 1; k < fftSize / 2; ++k)
        {
            const float m = data[(size_t) k];

            if (map.treblePc[(size_t) k] >= 0)
            {
                frame.chroma[(size_t) map.treblePc[(size_t) k]] += m * map.trebleW[(size_t) k];
                frame.energy += m;
            }

            if (map.bassPc[(size_t) k] >= 0)
                frame.bass[(size_t) map.bassPc[(size_t) k]] += m * map.bassW[(size_t) k];
        }

        if (const float peak = *std::max_element (frame.chroma.begin(), frame.chroma.end()); peak > 0.0f)
            for (auto& c : frame.chroma)
                c /= peak;

        frames.push_back (frame);

        if (progress && (f & 63) == 0 && ! progress (0.5f + 0.5f * (float) f / (float) count))
            return {};
    }

    return frames;
}

juce::String KeyResult::describe() const
{
    if (! key.isSet())
        return "no clear key";

    return key.getName() + " (" + (confidence > 0.75 ? "sure" : confidence > 0.55 ? "likely" : "a guess") + ")";
}

KeyResult keyOf (const std::vector<Frame>& frames)
{
    std::array<double, 12> weight {};
    const float loudest = loudestOf (frames);

    for (auto& f : frames)
        if (audible (f, loudest))
            for (size_t i = 0; i < 12; ++i)
                weight[i] += f.chroma[i] * f.chroma[i];   // (squared: the notes that are really there stand out from the harmonics)

    KeyResult r;
    r.key = SongKey::fromWeights (weight, &r.confidence);
    r.confidence = juce::jlimit (0.0, 1.0, r.confidence);
    return r;
}

KeyResult keyOfFile (te::Engine& engine, const juce::File& file, double maxSeconds)
{
    std::unique_ptr<juce::AudioFormatReader> reader (engine.getAudioFileFormatManager().readFormatManager.createReaderFor (file));

    if (reader == nullptr || reader->sampleRate <= 0.0)
        return {};

    return keyOf (chromaFrames (*reader, 0.0, juce::jmin (maxSeconds, (double) reader->lengthInSamples / reader->sampleRate)));
}

std::vector<Frame> clipFrames (te::AudioClipBase& clip)
{
    std::unique_ptr<juce::AudioFormatReader> reader (clip.edit.engine.getAudioFileFormatManager().readFormatManager
                                                         .createReaderFor (clip.getAudioFile().getFile()));

    if (reader == nullptr)
        return {};

    const auto pos = clip.getPosition();
    const double speed = juce::jmax (0.01, clip.getSpeedRatio());
    const double sourceStart = pos.getOffset().inSeconds() * speed;
    auto frames = chromaFrames (*reader, sourceStart, pos.getLength().inSeconds() * speed);

    // Source seconds -> session seconds.
    for (auto& f : frames)
        f.time = pos.getStart().inSeconds() + (f.time - sourceStart) / speed;

    return frames;
}

KeyResult keyOfClip (te::AudioClipBase& clip)
{
    return keyOf (clipFrames (clip));
}

int detectChords (te::AudioClipBase& clip, double stepBeats)
{
    auto& edit = clip.edit;
    auto& ts = edit.tempoSequence;
    const auto frames = clipFrames (clip);
    const float loudest = loudestOf (frames);
    const auto start = clip.getPosition().getStart();
    const double startBeat = ts.toBeats (start).inBeats();
    const double endBeat = ts.toBeats (clip.getPosition().getEnd()).inBeats();

    if (stepBeats <= 0.0)
    {
        auto& sig = ts.getTimeSigAt (start);
        stepBeats = sig.numerator.get() * 4.0 / juce::jmax (1, sig.denominator.get());
    }

    edit.getUndoManager().beginNewTransaction ("Detect Chords from Audio");
    ChordTrack::clearRange (edit, startBeat, endBeat);
    int written = 0;
    juce::String last;

    for (double ws = startBeat; ws < endBeat - 1.0e-6; ws += stepBeats)
    {
        const double we = juce::jmin (endBeat, ws + stepBeats);
        std::array<double, 12> chroma {}, bass {};
        int used = 0;

        for (auto& f : frames)
        {
            const double beat = ts.toBeats (te::TimePosition::fromSeconds (f.time)).inBeats();

            if (beat >= ws && beat < we && audible (f, loudest))
            {
                for (size_t i = 0; i < 12; ++i)
                {
                    chroma[i] += f.chroma[i];
                    bass[i] += f.bass[i];
                }

                ++used;
            }
        }

        const double peak = *std::max_element (chroma.begin(), chroma.end());

        if (used == 0 || peak <= 0.0)
        {
            last = {};
            continue;
        }

        // Only the strong notes vote: every note has some energy (harmonics, bleed).
        std::array<double, 12> weights {};

        for (size_t i = 0; i < 12; ++i)
            weights[i] = juce::jmax (0.0, chroma[i] / peak - 0.45);

        const auto bassMax = std::max_element (bass.begin(), bass.end());
        const int bassPc = *bassMax > 0.0 ? (int) std::distance (bass.begin(), bassMax) : -1;
        int root = 0;
        juce::String quality;

        if (! ChordTrack::identify (weights, bassPc, root, quality))
        {
            last = {};
            continue;
        }

        // A root and fifth alone is rarely a power chord in audio: the root's own
        // overtones (its fifth) drown a third that's there but quieter.
        if (quality == "5")
        {
            const double minor3 = chroma[(size_t) ((root + 3) % 12)] / peak, major3 = chroma[(size_t) ((root + 4) % 12)] / peak;

            if (juce::jmax (minor3, major3) > 0.2)
                quality = minor3 > major3 ? "m" : "";
        }

        ChordTrack::Chord c { ws, root, quality };

        if (c.getName() != last)
        {
            ChordTrack::setChord (edit, c);
            ++written;
            last = c.getName();
        }
    }

    return written;
}

void addMenuItems (juce::PopupMenu& menu, te::AudioClipBase& clip, std::function<void (const juce::String&)> status)
{
    te::Clip::Ptr cp (&clip);
    juce::PopupMenu analyze;

    analyze.addItem ("Detect Key...", [cp, status]
    {
        auto* ac = dynamic_cast<te::AudioClipBase*> (cp.get());

        if (ac == nullptr)
            return;

        const auto result = keyOfClip (*ac);
        auto* edit = &ac->edit;

        if (! result.key.isSet())
            return status (ac->getName() + ": no clear key");

        const auto key = result.key;
        juce::AlertWindow::showAsync (juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::NoIcon)
                                          .withTitle ("Key of " + ac->getName())
                                          .withMessage (result.describe() + "\n\nThe song's key now: " + SongKey::get (*edit).getName())
                                          .withButton ("Use as the Song Key").withButton ("OK"),
                                      [edit, key, status] (int r)
        {
            if (r == 1)
            {
                edit->getUndoManager().beginNewTransaction ("Song Key from Audio");
                SongKey::set (*edit, key);
                status ("Song key: " + key.getName());
            }
        });
    });

    analyze.addItem ("Detect Chords to the Chord Track (a chord a bar)", [cp, status]
    {
        if (auto* ac = dynamic_cast<te::AudioClipBase*> (cp.get()))
            status (juce::String (detectChords (*ac)) + " chord change(s) from " + ac->getName() + " on the Chord track");
    });

    analyze.addItem ("Detect Chords to the Chord Track (a chord a beat)", [cp, status]
    {
        if (auto* ac = dynamic_cast<te::AudioClipBase*> (cp.get()))
            status (juce::String (detectChords (*ac, 1.0)) + " chord change(s) from " + ac->getName() + " on the Chord track");
    });

    menu.addSubMenu ("Analyze (key, chords)", analyze);
}

juce::String test (te::Edit& edit, const juce::File& folder)
{
    juce::String report;
    const double rate = 44100.0;
    const double bar = 2.0;   // 120 BPM in 4/4
    folder.createDirectory();

    // Chords as pitch lists (the first the bass), a bar each; rich tones (5 harmonics) with a little noise.
    auto write = [&] (const juce::String& name, const std::vector<std::vector<int>>& chords)
    {
        juce::AudioBuffer<float> b (1, (int) (rate * bar * (double) chords.size()));
        juce::Random random (1);

        for (size_t c = 0; c < chords.size(); ++c)
            for (int i = 0; i < (int) (rate * bar); ++i)
            {
                const double t = i / rate;
                const double env = std::exp (-0.6 * t);
                double v = 0.01 * (random.nextFloat() - 0.5);

                for (size_t n = 0; n < chords[c].size(); ++n)
                {
                    const double hz = 440.0 * std::pow (2.0, (chords[c][n] - 69) / 12.0);

                    for (int h = 1; h <= 5; ++h)
                        v += (n == 0 ? 0.12 : 0.06) * env * std::sin (juce::MathConstants<double>::twoPi * hz * h * t) / h;
                }

                b.setSample (0, (int) (c * rate * bar) + i, (float) v);
            }

        auto f = folder.getChildFile (name + ".wav");
        f.deleteFile();
        std::unique_ptr<juce::OutputStream> stream (f.createOutputStream().release());

        if (auto w = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (1).withBitsPerSample (24)))
            w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());

        return f;
    };

    // C  Am  F  G  C/E  Dm7  G7  C
    const auto major = write ("analysis_major", { { 36, 60, 64, 67 }, { 45, 60, 64, 69 }, { 41, 60, 65, 69 }, { 43, 59, 62, 67 },
                                                  { 40, 60, 64, 67 }, { 38, 60, 62, 65, 69 }, { 43, 59, 62, 65, 67 }, { 36, 60, 64, 67 } });
    // Am  Dm  E  Am  F  G  E7  Am
    const auto minor = write ("analysis_minor", { { 45, 60, 64, 69 }, { 38, 62, 65, 69 }, { 40, 59, 64, 68 }, { 45, 60, 64, 69 },
                                                  { 41, 60, 65, 69 }, { 43, 59, 62, 67 }, { 40, 56, 62, 64, 68 }, { 45, 57, 60, 64 } });

    report << "files: " << major.getFileName() << " key " << keyOfFile (edit.engine, major).describe()
           << "; " << minor.getFileName() << " key " << keyOfFile (edit.engine, minor).describe() << juce::newLine;

    edit.tempoSequence.getTempos()[0]->setBpm (120.0);
    auto track = edit.insertNewAudioTrack (te::TrackInsertPoint (nullptr, te::getAllTracks (edit).getLast()), nullptr);
    track->setName ("Analysis");

    for (auto& file : { major, minor })
    {
        const double length = 8 * bar;
        const auto at = te::TimePosition::fromSeconds (200.0);   // (past the test session's own music)
        auto clip = track->insertWaveClip (file.getFileNameWithoutExtension(), file, { { at, at + te::TimeDuration::fromSeconds (length) }, {} }, true);

        if (clip == nullptr)
            return report + "couldn't add the clip\n";

        const int n = detectChords (*clip);
        juce::StringArray names;

        for (auto& c : ChordTrack::getChords (edit))
            if (c.beat >= edit.tempoSequence.toBeats (at).inBeats() - 0.01)
                names.add (c.getName());

        report << clip->getName() << ": key " << keyOfClip (*clip).describe() << "; " << n << " chord change(s): " << names.joinIntoString (" ") << juce::newLine;
        edit.getUndoManager().undo();
        clip->removeFromParent();
    }

    return report;
}
}
