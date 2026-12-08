#include "VocalSynth.h"
#include "SapiVoice.h"
#include "PitchDetect.h"
#include "SessionFiles.h"

namespace VocalSynth
{
namespace
{
    constexpr double rate = 44100.0;
    juce::StringArray lastLog;
    const juce::Identifier lyricsProperty { "tonematicLyrics" }, voiceProperty { "tonematicVoice" };

    // A syllable as spoken: mono at 44.1 kHz, the silence either side trimmed, with its pitch track.
    struct Spoken
    {
        std::vector<float> x;
        std::vector<float> f0;          // per hop
        static constexpr int hop = 220;  // 5 ms
        int voicedStart = 0, voicedEnd = 0;   // samples; equal when nothing's voiced
        std::vector<int> marks;               // pitch marks: a positive peak per cycle through the voiced part

        // The mark nearest a sample, and the period there (to the next mark).
        int nearestMark (double at, int& period) const
        {
            auto it = std::lower_bound (marks.begin(), marks.end(), (int) at);

            if (it == marks.end()) --it;
            else if (it != marks.begin() && at - *(it - 1) < *it - at) --it;

            const auto i = (size_t) std::distance (marks.begin(), it);
            period = i + 1 < marks.size() ? marks[i + 1] - marks[i] : (i > 0 ? marks[i] - marks[i - 1] : 200);
            return *it;
        }

        float pitchAt (int sample) const
        {
            const int i = juce::jlimit (0, (int) f0.size() - 1, sample / hop);
            return f0.empty() ? 0.0f : f0[(size_t) i];
        }
    };

    std::map<juce::String, Spoken> cache;   // (per text + voice: a word sung many times is spoken once)

    bool speak (const juce::String& text, int voice, Spoken& out)
    {
        const auto key = juce::String (voice) + "|" + text.toLowerCase();

        if (auto it = cache.find (key); it != cache.end())
        {
            out = it->second;
            return true;
        }

        const auto wav = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("tonematic-sing", ".wav", false);

        if (! SapiVoice::speakToWav (text.toWideCharPointer(), wav.getFullPathName().toWideCharPointer(), voice, 0))
            return false;

        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (wav));

        if (reader == nullptr || reader->lengthInSamples <= 0)
        {
            reader.reset();
            wav.deleteFile();
            return false;
        }

        juce::AudioBuffer<float> raw (1, (int) reader->lengthInSamples);
        reader->read (&raw, 0, raw.getNumSamples(), 0, true, false);
        const double ratio = reader->sampleRate / rate;
        reader.reset();
        wav.deleteFile();

        std::vector<float> x ((size_t) (raw.getNumSamples() / ratio));
        juce::WindowedSincInterpolator interp;
        interp.process (ratio, raw.getReadPointer (0), x.data(), (int) x.size(), raw.getNumSamples(), 0);

        // Trim the silence (-45 dB) either side.
        float peak = 0.0f;

        for (auto v : x)
            peak = juce::jmax (peak, std::abs (v));

        const float floor = peak * 0.0056f;
        size_t a = 0, b = x.size();

        while (a < b && std::abs (x[a]) < floor) ++a;
        while (b > a && std::abs (x[b - 1]) < floor) --b;

        out.x.assign (x.begin() + (long) a, x.begin() + (long) b);

        if (peak > 0.0f)
            for (auto& v : out.x)
                v *= 0.5f / peak;

        // The pitch every 5 ms (YIN), a median of 5 to steady it.
        PitchDetector detector;
        const int window = 2048;
        detector.prepare (window);
        std::vector<float> raw0;

        for (int s = 0; s + window <= (int) out.x.size(); s += Spoken::hop)
            raw0.push_back (detector.detect (out.x.data() + s, window, rate, 70.0f, 400.0f, 0.3f));   // (speech: a looser threshold than a tuner's)

        // (centre the frames on their windows)
        const int shift = window / 2 / Spoken::hop;
        out.f0.assign ((size_t) (out.x.size() / Spoken::hop + 1), 0.0f);

        for (size_t i = 0; i < raw0.size(); ++i)
        {
            std::array<float, 5> v {};

            for (int k = -2; k <= 2; ++k)
                v[(size_t) (k + 2)] = raw0[(size_t) juce::jlimit (0, (int) raw0.size() - 1, (int) i + k)];

            std::sort (v.begin(), v.end());
            const size_t at = i + (size_t) shift;

            if (at < out.f0.size())
                out.f0[at] = v[2];
        }

        int first = -1, last = -1;

        for (size_t i = 0; i < out.f0.size(); ++i)
            if (out.f0[i] > 0.0f)
            {
                if (first < 0) first = (int) i;
                last = (int) i;
            }

        // Gaps inside the voiced stretch hold the pitch before them (one voice, not on-off).
        for (int i = first + 1; first >= 0 && i <= last; ++i)
            if (out.f0[(size_t) i] <= 0.0f)
                out.f0[(size_t) i] = out.f0[(size_t) (i - 1)];

        out.voicedStart = first < 0 ? 0 : first * Spoken::hop;
        out.voicedEnd = first < 0 ? 0 : juce::jmin ((int) out.x.size(), (last + 1) * Spoken::hop);

        // Pitch marks: from the first positive peak, the highest sample 0.8-1.2 periods on, cycle by cycle.
        if (out.voicedEnd > out.voicedStart)
        {
            const auto& x = out.x;
            auto peakIn = [&x] (int from, int to)
            {
                int best = from;

                for (int i = from; i < to && i < (int) x.size(); ++i)
                    if (x[(size_t) i] > x[(size_t) best])
                        best = i;

                return best;
            };

            float f = out.pitchAt (out.voicedStart);
            int period = (int) (rate / (f > 0.0f ? f : 120.0f));
            int m = peakIn (out.voicedStart, out.voicedStart + period);

            while (m < out.voicedEnd)
            {
                out.marks.push_back (m);
                f = out.pitchAt (m);

                if (f > 0.0f)
                    period = (int) (rate / f);

                const int next = peakIn (m + (int) (period * 0.8), m + (int) (period * 1.2) + 1);

                if (next <= m)
                    break;

                m = next;
            }
        }
        cache[key] = out;
        return true;
    }

    // PSOLA: the syllable onto `length` samples at `hz`, consonants at speaking speed, the vowel stretched.
    std::vector<float> sing (const Spoken& s, int length, double hz, bool vowelOnly, float vibrato)
    {
        std::vector<float> y ((size_t) length + 4096, 0.0f);
        const int n = (int) s.x.size();

        if (n < 64 || length < 64)
            return y;

        const bool voiced = s.voicedEnd > s.voicedStart;
        int vStart = voiced ? s.voicedStart : 0, vEnd = voiced ? s.voicedEnd : n;
        int head = vowelOnly ? 0 : juce::jmin (vStart, (int) (length * 0.4));
        int tail = vowelOnly ? 0 : juce::jmin (n - vEnd, (int) (length * 0.25));
        const int aFrom = vowelOnly ? vStart : 0, aTo = vowelOnly ? vEnd : n;

        // Synthesis time -> analysis time: the head and tail as spoken, the voiced middle stretched.
        auto map = [&] (double t) -> double
        {
            if (t < head)            return aFrom + (head > 0 ? t / head * (vStart - aFrom) : 0.0);
            if (t >= length - tail)  return vEnd + (tail > 0 ? (t - (length - tail)) / tail * (aTo - vEnd) : 0.0);
            const double mid = juce::jmax (1, length - tail - head);
            return vStart + (t - head) / mid * (vEnd - vStart);
        };

        double ts = 0.0;

        while (ts < length)
        {
            const double ta = juce::jlimit (0.0, (double) n - 1.0, map (ts));
            const float f = s.pitchAt ((int) ta);
            const bool v = voiced && ta >= vStart && ta < vEnd && ! s.marks.empty();
            juce::ignoreUnused (f);

            // Vibrato after the first 250 ms, easing in.
            const double seconds = ts / rate;
            const double depth = vibrato * juce::jlimit (0.0, 1.0, (seconds - 0.25) / 0.3);
            const double target = hz * std::pow (2.0, depth * std::sin (juce::MathConstants<double>::twoPi * 5.5 * seconds) / 12.0);

            // Voiced: the grain is two periods round the nearest pitch mark, laid one target period apart.
            int period = Spoken::hop;
            const int centre = v ? s.nearestMark (ta, period) : (int) ta;
            const int half = v ? juce::jlimit (32, 1024, period) : Spoken::hop;
            const double step = v ? rate / target : (double) Spoken::hop;

            const float gain = v ? (float) juce::jlimit (0.3, 2.0, step / half) : 1.0f;

            for (int k = -half; k <= half; ++k)
            {
                const int src = centre + k, dst = (int) ts + k;

                if (src < 0 || src >= n || dst < 0 || dst >= (int) y.size())
                    continue;

                const float w = 0.5f * (1.0f + std::cos (juce::MathConstants<float>::pi * (float) k / (float) half));
                y[(size_t) dst] += s.x[(size_t) src] * w * gain;
            }

            ts += step;
        }

        // Ease in and out (5 ms / 25 ms), nothing past the note.
        const int in = 220, out = 1100;

        for (int i = 0; i < juce::jmin (in, length); ++i)
            y[(size_t) i] *= (float) i / in;

        for (int i = 0; i < juce::jmin (out, length); ++i)
            y[(size_t) (length - 1 - i)] *= (float) i / out;

        std::fill (y.begin() + length, y.end(), 0.0f);
        y.resize ((size_t) length);
        return y;
    }

    struct SungNote { double start, length; int pitch, velocity; };

    // The melody: one note at a time (the highest where they overlap), in clip seconds.
    std::vector<SungNote> melodyOf (te::MidiClip& clip)
    {
        std::vector<SungNote> notes;
        auto& ts = clip.edit.tempoSequence;
        const double clipStart = clip.getPosition().getStart().inSeconds();
        const double clipEnd = clip.getPosition().getEnd().inSeconds();

        const double clipStartBeat = ts.toBeats (clip.getPosition().getStart()).inBeats(), offset = clip.getOffsetInBeats().inBeats();
        auto seconds = [&] (double contentBeat) { return ts.toTime (te::BeatPosition::fromBeats (clipStartBeat + contentBeat - offset)).inSeconds(); };

        for (auto* n : clip.getSequence().getNotes())
        {
            const double s = seconds (n->getStartBeat().inBeats()), e = seconds (n->getEndBeat().inBeats());

            if (e <= clipStart || s >= clipEnd)
                continue;

            notes.push_back ({ juce::jmax (0.0, s - clipStart), juce::jmin (e, clipEnd) - juce::jmax (s, clipStart), n->getNoteNumber(), n->getVelocity() });
        }

        std::sort (notes.begin(), notes.end(), [] (auto& a, auto& b) { return a.start < b.start || (a.start == b.start && a.pitch > b.pitch); });
        std::vector<SungNote> melody;

        for (auto& n : notes)
        {
            if (! melody.empty() && n.start < melody.back().start + 1.0e-4)
                continue;   // (a lower note of a chord)

            if (! melody.empty() && melody.back().start + melody.back().length > n.start)
                melody.back().length = n.start - melody.back().start;   // (overlaps: the earlier one ends)

            melody.push_back (n);
        }

        return melody;
    }
}

std::vector<Syllable> splitLyrics (const juce::String& lyrics)
{
    std::vector<Syllable> out;
    auto words = juce::StringArray::fromTokens (lyrics.replace ("\n", " "), " \t", {});

    for (auto w : words)
    {
        w = w.trim();

        if (w.isEmpty())
            continue;

        if (w == "+" || w == "_" || w == "-")
        {
            out.push_back ({ {}, true });
            continue;
        }

        for (auto part : juce::StringArray::fromTokens (w, "-", {}))
        {
            part = part.retainCharacters ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ'0123456789"
                                          "\xc3\xa0\xc3\xa1\xc3\xa2\xc3\xa4\xc3\xa8\xc3\xa9\xc3\xaa\xc3\xab\xc3\xac\xc3\xad\xc3\xae\xc3\xaf\xc3\xb2\xc3\xb3\xc3\xb4\xc3\xb6\xc3\xb9\xc3\xba\xc3\xbb\xc3\xbc\xc3\xb1\xc3\xa7");

            if (part.isNotEmpty())
                out.push_back ({ part, false });
        }
    }

    return out;
}

juce::StringArray voiceNames()
{
    juce::StringArray names;

    for (auto& v : SapiVoice::voices())
        names.add (juce::String (v.c_str()));

    return names;
}

juce::String render (te::MidiClip& clip, const Options& options, const juce::File& wav, juce::StringArray* log)
{
    const auto melody = melodyOf (clip);
    const auto syllables = splitLyrics (options.lyrics);

    if (melody.empty())
        return "The clip has no notes to sing.";

    if (syllables.empty())
        return "Type the lyrics first.";

    const double length = clip.getPosition().getLength().inSeconds();
    std::vector<float> out ((size_t) (length * rate) + 1, 0.0f);
    Spoken previous;
    bool hasPrevious = false;
    size_t next = 0;

    for (auto& note : melody)
    {
        if (next >= syllables.size())
            break;   // (more notes than words: the rest are left unsung)

        const auto& syl = syllables[next++];
        Spoken spoken;
        bool vowelOnly = syl.hold;

        if (syl.hold)
        {
            if (! hasPrevious)
                continue;

            spoken = previous;
        }
        else if (! speak (syl.text, options.voice, spoken))
        {
            return "Windows couldn't speak \"" + syl.text + "\" (no speech voice installed?).";
        }

        const int samples = (int) (note.length * rate * 0.97);
        const double hz = 440.0 * std::pow (2.0, (note.pitch - 69) / 12.0);
        auto sung = sing (spoken, samples, hz, vowelOnly, options.vibratoSemitones);
        const float gain = std::pow ((float) note.velocity / 127.0f, 0.7f);
        const auto at = (size_t) (note.start * rate);

        for (size_t i = 0; i < sung.size() && at + i < out.size(); ++i)
            out[at + i] += sung[i] * gain;

        if (log != nullptr)
            log->add ("[voiced " + juce::String (spoken.voicedStart) + "-" + juce::String (spoken.voicedEnd) + " of " + juce::String ((int) spoken.x.size()) + "] " + (syl.hold ? juce::String ("~") : syl.text) + " " + juce::MidiMessage::getMidiNoteName (note.pitch, true, true, 4)
                      + " at " + juce::String (note.start, 2) + " s for " + juce::String (note.length, 2) + " s");

        previous = spoken;
        hasPrevious = true;
    }

    // No clipping.
    float peak = 0.0f;

    for (auto v : out)
        peak = juce::jmax (peak, std::abs (v));

    if (peak > 0.89f)
        for (auto& v : out)
            v *= 0.89f / peak;

    wav.deleteFile();
    std::unique_ptr<juce::OutputStream> stream (wav.createOutputStream().release());

    if (stream == nullptr)
        return "Couldn't write " + wav.getFullPathName();

    if (auto writer = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (1).withBitsPerSample (24)))
    {
        const float* channels[] = { out.data() };
        writer->writeFromFloatArrays (channels, 1, (int) out.size());
        return {};
    }

    return "Couldn't write the WAV";
}

juce::String getLyrics (const te::Clip& clip)   { return clip.state.getProperty (lyricsProperty).toString(); }

te::Clip* singOntoTrack (te::MidiClip& clip, const Options& options, juce::String& error)
{
    auto& edit = clip.edit;
    auto folder = edit.editFileRetriever ? SessionFiles::getAudioFolder (edit.editFileRetriever()) : juce::File();

    if (folder == juce::File())
        folder = juce::File::getSpecialLocation (juce::File::tempDirectory);

    folder.createDirectory();
    const auto wav = folder.getNonexistentChildFile (juce::File::createLegalFileName ("Sung - " + clip.getName()), ".wav", false);

    juce::StringArray log;

    if ((error = render (clip, options, wav, &log)).isNotEmpty())
        return nullptr;

    lastLog = log;
    edit.getUndoManager().beginNewTransaction ("Sing Lyrics");
    clip.state.setProperty (lyricsProperty, options.lyrics, &edit.getUndoManager());
    clip.state.setProperty (voiceProperty, options.voice, &edit.getUndoManager());
    auto* source = clip.getTrack();
    auto track = edit.insertNewAudioTrack (te::TrackInsertPoint (source->getParentTrack(), source), nullptr);

    if (track == nullptr)
        return error = "Couldn't add a track", nullptr;

    track->setName ("Vocal: " + clip.getName());
    const auto pos = clip.getPosition();
    auto sung = track->insertWaveClip (wav.getFileNameWithoutExtension(), wav, { { pos.getStart(), pos.getEnd() }, {} }, false);
    return sung.get();
}

void showDialog (te::MidiClip& clip)
{
    auto* w = new juce::AlertWindow ("Sing Lyrics: " + clip.getName(),
                                     "A word per note; hyphens split a word over notes (\"beau-ti-ful\"); + holds the last vowel over another note.\n"
                                     "Windows' voices sing it (guide-vocal quality) onto a new track under this one.",
                                     juce::MessageBoxIconType::NoIcon);
    w->addTextEditor ("lyrics", getLyrics (clip), "Lyrics");
    w->getTextEditor ("lyrics")->setMultiLine (true, true);
    w->getTextEditor ("lyrics")->setSize (420, 120);
    auto names = voiceNames();
    names.insert (0, "Windows' default voice");
    w->addComboBox ("voice", names, "Voice");
    w->getComboBoxComponent ("voice")->setSelectedItemIndex ((int) clip.state.getProperty (voiceProperty, -1) + 1);
    w->addButton ("Sing", 1, juce::KeyPress (juce::KeyPress::returnKey, juce::ModifierKeys::ctrlModifier, 0));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    te::Clip::Ptr keep (&clip);

    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, keep] (int r)
    {
        auto* mc = dynamic_cast<te::MidiClip*> (keep.get());

        if (r != 1 || mc == nullptr)
            return;

        Options o;
        o.lyrics = w->getTextEditorContents ("lyrics");
        o.voice = w->getComboBoxComponent ("voice")->getSelectedItemIndex() - 1;
        juce::String error;

        if (singOntoTrack (*mc, o, error) == nullptr)
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Sing Lyrics", error);
    }), true);
}

juce::String test (te::Edit& edit)
{
    juce::String report;
    report << "voices: " << voiceNames().joinIntoString (", ") << juce::newLine;

    edit.tempoSequence.getTempos()[0]->setBpm (100.0);
    auto track = edit.insertNewAudioTrack (te::TrackInsertPoint (nullptr, te::getAllTracks (edit).getLast()), nullptr);
    track->setName ("Melody");
    const double beat = 0.6;
    const auto at = te::TimePosition::fromSeconds (120.0);
    auto clip = track->insertMIDIClip ({ at, at + te::TimeDuration::fromSeconds (beat * 10) }, nullptr);

    // Twinkle twinkle little star: C C G G A A G (the last a half note), then a held note.
    const int pitches[] = { 60, 60, 67, 67, 69, 69, 67, 67 };
    const double lengths[] = { 1, 1, 1, 1, 1, 1, 2, 2 };
    double b = 0.0;

    for (int i = 0; i < 8; ++i)
    {
        clip->getSequence().addNote (pitches[i], te::BeatPosition::fromBeats (b), te::BeatDuration::fromBeats (lengths[i]), 100, 0, nullptr);
        b += lengths[i];
    }

    Options o;
    o.lyrics = "Twin-kle twin-kle lit-tle star +";
    juce::String error;
    auto* sung = singOntoTrack (*clip, o, error);

    if (sung == nullptr)
        return report + "sing: " + error + "\n";

    auto* wave = dynamic_cast<te::WaveAudioClip*> (sung);
    report << "sung onto \"" << sung->getTrack()->getName() << "\" at " << juce::String (sung->getPosition().getStart().inSeconds(), 2) << " s, "
           << juce::String (sung->getPosition().getLength().inSeconds(), 2) << " s; the lyrics kept on the clip: " << getLyrics (*clip).quoted() << juce::newLine;

    // Each note's pitch, measured in its middle.
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (wave->getAudioFile().getFile()));
    juce::AudioBuffer<float> audio (1, (int) reader->lengthInSamples);
    reader->read (&audio, 0, audio.getNumSamples(), 0, true, false);
    PitchDetector detector;
    detector.prepare (4096);
    b = 0.0;
    int good = 0;
    juce::StringArray cents;

    for (int i = 0; i < 8; ++i)
    {
        const int mid = (int) ((b + lengths[i] * 0.5) * beat * rate);
        const float hz = detector.detect (audio.getReadPointer (0, juce::jlimit (0, audio.getNumSamples() - 4096, mid - 2048)), 4096, rate, 70.0f, 600.0f, 0.35f);
        const double target = 440.0 * std::pow (2.0, (pitches[i] - 69) / 12.0);
        const double off = hz > 0.0f ? 1200.0 * std::log2 (hz / target) : 9999.0;
        cents.add (hz > 0.0f ? juce::String (juce::roundToInt (off)) : juce::String ("?"));
        const int from = (int) (b * beat * rate), len = (int) (lengths[i] * beat * rate);
        report << "  note " << i << ": rms " << juce::String (juce::Decibels::gainToDecibels (audio.getRMSLevel (0, juce::jmin (from, audio.getNumSamples() - 1), juce::jmin (len, audio.getNumSamples() - from))), 1)
               << " dB, middle " << juce::String (juce::Decibels::gainToDecibels (audio.getRMSLevel (0, juce::jlimit (0, audio.getNumSamples() - 4096, mid - 2048), 4096)), 1) << " dB, " << juce::String (hz, 1) << " Hz" << juce::newLine;
        good += std::abs (off) < 50.0 ? 1 : 0;
        b += lengths[i];
    }

    report << "pitch of each note, cents off: " << cents.joinIntoString (" ") << " -- " << good << " of 8 within 50 cents (vibrato up to 25)" << juce::newLine;
    report << lastLog.joinIntoString ("\n") << juce::newLine;
    report << "syllables of \"beau-ti-ful day + _\": " << (int) splitLyrics ("beau-ti-ful day + _").size() << juce::newLine;
    return report;
}
}
