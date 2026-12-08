#include "LowerZone.h"
#include "PitchEditor.h"
#include "PiecewiseStretch.h"
#include "PitchDetect.h"
#include "SessionFiles.h"
#include "PitchCorrectPlugin.h"
#include "InstrumentPlayer.h"
#include "pt/PTColours.h"
#include "../third_party/tracktion_engine/modules/tracktion_engine/3rd_party/signalsmith-stretch/signalsmith-stretch.h"
#include <map>
#include <set>
#include <thread>

namespace
{
    const juce::Colour noteColour (0xfff2a33a);

    // Middle C (60) = C3, as in the MIDI editor (and PT).
    juce::String noteName (int midi)   { return juce::MidiMessage::getMidiNoteName (midi, true, true, 3); }

    //==============================================================================
    // The clip's audio, its pitch every 10 ms and the notes found in it.
    struct Analysis
    {
        juce::AudioBuffer<float> audio;      // the clip's stretch of its file
        double rate = 48000.0;
        int hop = 480;                       // samples per pitch frame
        std::vector<float> pitch;            // MIDI note per frame, 0 = unvoiced

        struct Note
        {
            int start = 0, end = 0;          // frames, end exclusive
            float centre = 0.0f;             // the median sung pitch
            float shift = 0.0f;              // the edit, semitones
            double outStart = -1.0, outEnd = -1.0;   // timing edits: where its edges go (seconds), -1 = where sung
        };

        std::vector<Note> notes;

        double frameToSeconds (int f) const   { return (double) f * hop / rate; }
        double lengthSeconds() const          { return audio.getNumSamples() / rate; }

        // Timing: each note's edges can be moved (Melodyne's note timing);
        // the audio between edges is stretched to fit -- a piecewise-linear
        // map from where things were sung to where they now play.
        double outStartOf (const Note& n) const   { return n.outStart >= 0.0 ? n.outStart : frameToSeconds (n.start); }
        double outEndOf (const Note& n) const     { return n.outEnd >= 0.0 ? n.outEnd : frameToSeconds (n.end); }

        bool hasTiming() const
        {
            for (auto& n : notes)
                if (std::abs (outStartOf (n) - frameToSeconds (n.start)) > 1.0e-6 || std::abs (outEndOf (n) - frameToSeconds (n.end)) > 1.0e-6)
                    return true;

            return false;
        }

        std::vector<std::pair<double, double>> anchors() const   // (sung, played) seconds
        {
            std::vector<std::pair<double, double>> v { { 0.0, 0.0 } };

            auto add = [&v] (double in, double out)
            {
                if (in > v.back().first + 1.0e-9 && out > v.back().second + 1.0e-9)
                    v.push_back ({ in, out });
            };

            for (auto& n : notes)
            {
                add (frameToSeconds (n.start), outStartOf (n));
                add (frameToSeconds (n.end), outEndOf (n));
            }

            add (lengthSeconds(), lengthSeconds() + (v.back().second - v.back().first));
            return v;
        }

        static double mapThrough (const std::vector<std::pair<double, double>>& v, double t, bool forward)
        {
            auto from = [forward] (const std::pair<double, double>& p) { return forward ? p.first : p.second; };
            auto to   = [forward] (const std::pair<double, double>& p) { return forward ? p.second : p.first; };

            for (size_t i = 1; i < v.size(); ++i)
                if (t <= from (v[i]) || i + 1 == v.size())
                {
                    const double span = from (v[i]) - from (v[i - 1]);
                    const double k = span > 0.0 ? (t - from (v[i - 1])) / span : 0.0;
                    return to (v[i - 1]) + k * (to (v[i]) - to (v[i - 1]));
                }

            return t;
        }

        double toOut (double sung) const     { return mapThrough (anchors(), sung, true); }
        double toIn (double played) const    { return mapThrough (anchors(), played, false); }
        double outLengthSeconds() const      { return toOut (lengthSeconds()); }
    };

    std::unique_ptr<Analysis> analyse (const juce::File& file, double offsetSeconds, double lengthSeconds,
                                       std::atomic<float>& progress, const std::atomic<bool>& cancelled, juce::String& error)
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));

        if (reader == nullptr)
        {
            error = "Couldn't read " + file.getFileName();
            return {};
        }

        auto a = std::make_unique<Analysis>();
        a->rate = reader->sampleRate;
        a->hop = juce::jmax (64, (int) (a->rate / 100.0));
        const auto start = (juce::int64) (offsetSeconds * a->rate);
        const auto length = (int) juce::jmin ((juce::int64) (lengthSeconds * a->rate), reader->lengthInSamples - start);

        if (length < a->hop * 4)
        {
            error = "The clip is too short to analyse.";
            return {};
        }

        a->audio.setSize (juce::jlimit (1, 2, (int) reader->numChannels), length);
        reader->read (&a->audio, 0, length, start, true, a->audio.getNumChannels() > 1);

        // Pitch every hop, over a 2048-sample window centred on it.
        constexpr int window = 2048;
        PitchDetector detector;
        detector.prepare (window);
        std::vector<float> mono (window);
        const int frames = length / a->hop;
        a->pitch.assign ((size_t) frames, 0.0f);

        for (int f = 0; f < frames && ! cancelled; ++f)
        {
            const int centre = f * a->hop + a->hop / 2;

            for (int i = 0; i < window; ++i)
            {
                const int at = centre - window / 2 + i;
                float sum = 0.0f;

                if (at >= 0 && at < length)
                    for (int ch = 0; ch < a->audio.getNumChannels(); ++ch)
                        sum += a->audio.getSample (ch, at);

                mono[(size_t) i] = sum;
            }

            if (auto hz = detector.detect (mono.data(), window, a->rate, 60.0f, 1500.0f, 0.15f); hz > 0.0f)
                a->pitch[(size_t) f] = 69.0f + 12.0f * std::log2 (hz / 440.0f);

            if ((f & 63) == 0)
                progress = (float) f / (float) frames;
        }

        // Notes: runs of voiced frames that stay near the same pitch, 60 ms or longer.
        auto closeNote = [&a] (int s, int e)
        {
            if (e - s < 6)
                return;

            std::vector<float> values (a->pitch.begin() + s, a->pitch.begin() + e);
            std::nth_element (values.begin(), values.begin() + (long) values.size() / 2, values.end());
            a->notes.push_back ({ s, e, values[values.size() / 2], 0.0f });
        };

        int noteStart = -1;
        float recent = 0.0f;

        for (int f = 0; f <= frames; ++f)
        {
            const float p = f < frames ? a->pitch[(size_t) f] : 0.0f;

            if (noteStart >= 0 && (p <= 0.0f || std::abs (p - recent) > 0.75f))
            {
                closeNote (noteStart, f);
                noteStart = -1;
            }

            if (p > 0.0f)
            {
                if (noteStart < 0)
                {
                    noteStart = f;
                    recent = p;
                }

                recent += (p - recent) * 0.2f;   // follows slow glides, not a jump to another note
            }
        }

        progress = 1.0f;
        return a;
    }

    //==============================================================================
    // The shift (semitones) every frame gets: its note's edit, plus Flatten
    // pulling it toward the note's centre; smoothed so changes glide.
    std::vector<float> shiftCurve (const Analysis& a, float flatten)
    {
        std::vector<float> shift (a.pitch.size(), 0.0f);

        for (auto& n : a.notes)
            for (int f = n.start; f < n.end; ++f)
                shift[(size_t) f] = n.shift + (a.pitch[(size_t) f] > 0.0f ? flatten * (n.centre - a.pitch[(size_t) f]) : 0.0f);

        // ~20 ms each way.
        for (int pass = 0; pass < 2; ++pass)
        {
            float y = 0.0f;

            if (pass == 0) for (size_t i = 0; i < shift.size(); ++i)        { y += (shift[i] - y) * 0.4f; shift[i] = y; }
            else           for (size_t i = shift.size(); i-- > 0;)          { y += (shift[i] - y) * 0.4f; shift[i] = y; }
        }

        return shift;
    }

    // The nearest note to `value` that's in the chosen key and scale.
    float snapToScale (float value, int key, int scale)
    {
        int best = (int) std::round (value);

        for (int d = 0; d <= 6; ++d)
        {
            const int up = (int) std::round (value) + d, down = (int) std::round (value) - d;
            const bool upOk = PitchCorrectPlugin::isInScale (up, key, scale), downOk = PitchCorrectPlugin::isInScale (down, key, scale);

            if (upOk || downOk)
            {
                best = upOk && downOk ? (std::abs ((float) up - value) < std::abs ((float) down - value) ? up : down)
                                      : (upOk ? up : down);
                break;
            }
        }

        return (float) best;
    }

    // The median sung pitch of frames [s, e), or 0 if none is voiced.
    float centreOf (const Analysis& a, int s, int e)
    {
        std::vector<float> values;

        for (int f = s; f < e; ++f)
            if (a.pitch[(size_t) f] > 0.0f)
                values.push_back (a.pitch[(size_t) f]);

        if (values.empty())
            return 0.0f;

        std::nth_element (values.begin(), values.begin() + (long) values.size() / 2, values.end());
        return values[values.size() / 2];
    }

    //==============================================================================
    // Renders samples [from, to) of the clip with the shift curve into dest (same
    // sample positions). Signalsmith starts a little earlier so `from` comes out
    // clean. renderedUpTo (if given) follows the progress; stops early if asked.
    void renderRange (const Analysis& a, const std::vector<float>& shift, int from, int to,
                      juce::AudioBuffer<float>& dest, std::atomic<int>* renderedUpTo, std::function<bool()> shouldStop)
    {
        const int channels = a.audio.getNumChannels(), length = a.audio.getNumSamples();
        to = juce::jmin (to, length);

        signalsmith::stretch::SignalsmithStretch<float> stretch;
        stretch.presetDefault (channels, (float) a.rate);
        stretch.setFormantFactor (1.0f, true);
        const int latency = stretch.inputLatency() + stretch.outputLatency();

        juce::AudioBuffer<float> in (channels, a.hop), out (channels, a.hop);
        std::vector<const float*> inPtrs ((size_t) channels);
        std::vector<float*> outPtrs ((size_t) channels);

        for (int ch = 0; ch < channels; ++ch)
        {
            inPtrs[(size_t) ch] = in.getReadPointer (ch);
            outPtrs[(size_t) ch] = out.getWritePointer (ch);
        }

        // Input at sample i comes out at i - latency.
        for (int pos = juce::jmax (0, from - latency - 4 * a.hop); pos - latency < to; pos += a.hop)
        {
            if (shouldStop && shouldStop())
                return;

            in.clear();

            for (int ch = 0; ch < channels; ++ch)
                if (pos < length)
                    in.copyFrom (ch, 0, a.audio, ch, pos, juce::jmin (a.hop, length - pos));

            // The shift for the audio Signalsmith is working on just then.
            const int frame = juce::jlimit (0, juce::jmax (0, (int) shift.size() - 1), (pos - stretch.inputLatency()) / a.hop);
            stretch.setTransposeSemitones (shift.empty() ? 0.0f : shift[(size_t) frame]);
            stretch.process (inPtrs.data(), a.hop, outPtrs.data(), a.hop);

            const int outStart = pos - latency;

            for (int i = 0; i < a.hop; ++i)
            {
                const int at = outStart + i;

                if (at >= from && at < to)
                    for (int ch = 0; ch < dest.getNumChannels(); ++ch)
                        dest.setSample (ch, at, out.getSample (juce::jmin (ch, channels - 1), i));
            }

            if (renderedUpTo != nullptr && outStart + a.hop > from)
                renderedUpTo->store (juce::jmin (to, outStart + a.hop));
        }
    }

    // The timing edits: `pitched` (the clip with its pitch edits, sung timing)
    // laid out on the played timeline (PiecewiseStretch.h).
    void applyTiming (const Analysis& a, const juce::AudioBuffer<float>& pitched, juce::AudioBuffer<float>& out)
    {
        PiecewiseStretch::apply (pitched, a.rate, a.anchors(), out);
    }

    juce::String render (te::WaveAudioClip& clip, const Analysis& a, float flatten)
    {
        auto& edit = clip.edit;
        auto sessionFile = edit.editFileRetriever ? edit.editFileRetriever() : juce::File();

        if (sessionFile == juce::File())
            return "Save the session first -- the new file goes in its Audio folder.";

        const int channels = a.audio.getNumChannels(), length = a.audio.getNumSamples();
        juce::AudioBuffer<float> out (channels, length);
        out.clear();
        renderRange (a, shiftCurve (a, flatten), 0, length, out, nullptr, {});

        if (a.hasTiming())
        {
            juce::AudioBuffer<float> timed;
            applyTiming (a, out, timed);
            out = std::move (timed);
        }

        const int outLength = out.getNumSamples();
        auto folder = SessionFiles::getAudioFolder (sessionFile);
        folder.createDirectory();
        auto dest = folder.getNonexistentChildFile (juce::File::createLegalFileName (clip.getName()) + "_pitch", ".wav", false);
        std::unique_ptr<juce::AudioFormatWriter> writer;

        if (std::unique_ptr<juce::OutputStream> stream { dest.createOutputStream() })
            writer = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (a.rate).withNumChannels ((int) channels).withBitsPerSample (24));

        if (writer == nullptr)
            return "Couldn't write " + dest.getFullPathName();

        writer->writeFromAudioSampleBuffer (out, 0, outLength);
        writer.reset();

        edit.getUndoManager().beginNewTransaction ("Pitch Edit");
        clip.getSourceFileReference().source = te::SourceFileReference::findPathFromFile (edit, dest, true).replaceCharacter ('\\', '/');
        clip.setOffset ({});

        if (outLength != length)   // timing edits made it longer or shorter
            clip.setLength (te::TimeDuration::fromSeconds (outLength / a.rate), true);
        return {};
    }

    //==============================================================================
    // Audio to MIDI: the notes (at their edited pitches) as a MIDI clip on a new
    // instrument track under the clip's, lined up with it; velocity from each
    // note's loudness. One undo step. Returns the clip, or nullptr.
    te::MidiClip* makeMidiClip (te::WaveAudioClip& clip, const Analysis& a)
    {
        auto& edit = clip.edit;
        auto* audioTrack = clip.getClipTrack();

        if (audioTrack == nullptr || a.notes.empty())
            return nullptr;

        edit.getUndoManager().beginNewTransaction ("Audio to MIDI");
        auto newTrack = edit.insertNewAudioTrack (te::TrackInsertPoint (audioTrack->getParentTrack(), audioTrack), nullptr);

        if (newTrack == nullptr)
            return nullptr;

        newTrack->setName (clip.getName() + " (MIDI)");

        if (auto instrument = edit.getPluginCache().createNewPlugin (InstrumentPlayer::xmlTypeName, {}))
            newTrack->pluginList.insertPlugin (instrument, newTrack->pluginList.indexOf (newTrack->getVolumePlugin()), nullptr);

        const auto pos = clip.getPosition();
        auto midi = newTrack->insertMIDIClip (clip.getName() + " (MIDI)", { pos.getStart(), pos.getEnd() }, nullptr);

        if (midi == nullptr)
            return nullptr;

        auto& ts = edit.tempoSequence;
        auto* um = &edit.getUndoManager();

        for (auto& n : a.notes)
        {
            const auto t0 = pos.getStart() + te::TimeDuration::fromSeconds (a.outStartOf (n));
            const auto t1 = pos.getStart() + te::TimeDuration::fromSeconds (a.outEndOf (n));
            const auto b0 = midi->getContentBeatAtTime (t0);
            const auto length = ts.toBeats (t1) - ts.toBeats (t0);

            // Loudness -> velocity: -40 dBFS soft, -6 dBFS loud.
            const int s0 = n.start * a.hop, len = juce::jmax (1, (n.end - n.start) * a.hop);
            float rms = 0.0f;
            for (int ch = 0; ch < a.audio.getNumChannels(); ++ch)
                rms = juce::jmax (rms, a.audio.getRMSLevel (ch, s0, juce::jmin (len, a.audio.getNumSamples() - s0)));

            const float db = juce::Decibels::gainToDecibels (rms, -100.0f);
            const int velocity = juce::jlimit (30, 127, juce::roundToInt (juce::jmap (db, -40.0f, -6.0f, 40.0f, 120.0f)));
            const int pitch = juce::jlimit (0, 127, (int) std::round (n.centre + n.shift));

            midi->getSequence().addNote (pitch, b0, length, velocity, 0, um);
        }

        return midi.get();
    }

    //==============================================================================
    // Plays the editor's preview buffer on the audio device, beside the engine,
    // only as far as it has been rendered.
    class PreviewPlayer : public juce::AudioIODeviceCallback
    {
    public:
        PreviewPlayer (const juce::AudioBuffer<float>& b, double fileRate) : buffer (b), rate (fileRate) {}

        std::atomic<double> position { 0.0 };   // samples into the clip
        std::atomic<int> renderedUpTo { 0 };
        std::atomic<bool> playing { false };

        void audioDeviceIOCallbackWithContext (const float* const*, int, float* const* outputs, int numOutputs, int numSamples,
                                               const juce::AudioIODeviceCallbackContext&) override
        {
            for (int ch = 0; ch < numOutputs; ++ch)
                if (outputs[ch] != nullptr)
                    juce::FloatVectorOperations::clear (outputs[ch], numSamples);

            if (! playing)
                return;

            double p = position;
            const int ready = renderedUpTo, length = buffer.getNumSamples(), chans = buffer.getNumChannels();

            for (int i = 0; i < numSamples; ++i)
            {
                if (p >= length - 1)
                {
                    playing = false;
                    break;
                }

                if (p + 1 >= ready)   // waiting for the renderer
                    break;

                const int i0 = (int) p;
                const float t = (float) (p - i0);

                for (int ch = 0; ch < numOutputs; ++ch)
                    if (outputs[ch] != nullptr)
                    {
                        const float* d = buffer.getReadPointer (juce::jmin (ch, chans - 1));
                        outputs[ch][i] = d[i0] + t * (d[i0 + 1] - d[i0]);
                    }

                p += step;
            }

            position = p;
        }

        void audioDeviceAboutToStart (juce::AudioIODevice* device) override
        {
            step = device != nullptr && device->getCurrentSampleRate() > 0 ? rate / device->getCurrentSampleRate() : 1.0;
        }

        void audioDeviceStopped() override {}

    private:
        const juce::AudioBuffer<float>& buffer;
        double rate, step = 1.0;
    };

    //==============================================================================
    // The piano roll: semitone rows (the scale's brighter), each note a blob at
    // its (edited) pitch with its sung line through it, and the preview playhead.
    class Canvas : public juce::Component
    {
    public:
        explicit Canvas (Analysis& an) : a (an)
        {
            float lo = 127.0f, hi = 0.0f;

            for (auto& n : a.notes)
            {
                lo = juce::jmin (lo, n.centre);
                hi = juce::jmax (hi, n.centre);
            }

            if (a.notes.empty()) { lo = 55.0f; hi = 72.0f; }

            topNote = (int) std::ceil (hi) + 5;
            bottomNote = (int) std::floor (lo) - 5;
            setWantsKeyboardFocus (true);
            updateSize();
        }

        std::function<void()> onChange;                 // an edit was made
        std::function<void (double)> onSeek;            // clicked the timeline (seconds)
        std::function<double()> getPlayhead;            // seconds, or < 0 when not playing
        std::function<void()> onTogglePlay;
        float flatten = 0.0f;
        int key = 0, scale = 0;                         // what snapping aims at (scale 0 = chromatic)

        void zoom (float factor)
        {
            pixelsPerSecond = juce::jlimit (20.0f, 2000.0f, pixelsPerSecond * factor);
            updateSize();
        }

        float pixelsForSeconds (double s) const   { return (float) gutter + (float) (s * pixelsPerSecond); }
        double secondsAt (float x) const          { return juce::jmax (0.0, (double) (x - (float) gutter) / pixelsPerSecond); }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (PT::recessedBg);
            const auto clipArea = g.getClipBounds();

            // Rows: black keys darker, notes outside the scale dimmer still.
            for (int n = bottomNote; n <= topNote; ++n)
            {
                const float y = yFor ((float) n) - rowHeight * 0.5f;
                const int pc = ((n % 12) + 12) % 12;
                const bool black = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
                const bool inScale = PitchCorrectPlugin::isInScale (n, key, scale);
                auto c = black ? PT::recessedBg.darker (0.25f) : PT::recessedBg.brighter (0.04f);
                if (! inScale && scale != 0) c = c.darker (0.45f);
                g.setColour (c);
                g.fillRect (juce::Rectangle<float> ((float) clipArea.getX(), y, (float) clipArea.getWidth(), rowHeight));
                g.setColour (PT::gridLine.withAlpha (pc == 0 ? 0.8f : 0.3f));
                g.drawHorizontalLine ((int) (y + rowHeight), (float) clipArea.getX(), (float) clipArea.getRight());
            }

            // Seconds, along the top (click there to move the playhead).
            g.setColour (PT::headerBg.withAlpha (0.8f));
            g.fillRect (juce::Rectangle<int> (clipArea.getX(), 0, clipArea.getWidth(), rulerHeight));
            g.setFont (juce::FontOptions (10.0f));

            for (int s = 0; s <= (int) a.outLengthSeconds(); ++s)
            {
                const float x = pixelsForSeconds (s);
                g.setColour (PT::gridLine.withAlpha (0.35f));
                g.drawVerticalLine ((int) x, (float) rulerHeight, (float) getHeight());
                g.setColour (PT::textDimmed);
                g.drawText (juce::String (s) + "s", juce::Rectangle<float> (x + 3.0f, 0.0f, 40.0f, (float) rulerHeight), juce::Justification::centredLeft);
            }

            // Notes and their pitch lines.
            for (int i = 0; i < (int) a.notes.size(); ++i)
            {
                auto& n = a.notes[(size_t) i];
                auto box = noteBounds (n);

                if (! box.intersects (clipArea.toFloat()))
                    continue;

                const bool sel = selected.count (i) > 0;
                g.setColour (noteColour.withAlpha (sel ? 0.75f : 0.4f));
                g.fillRoundedRectangle (box, 5.0f);
                g.setColour (sel ? PT::textPrimary : noteColour);
                g.drawRoundedRectangle (box, 5.0f, sel ? 2.0f : 1.0f);

                juce::Path line;
                bool drawing = false;

                for (int f = n.start; f < n.end; ++f)
                {
                    const float p = a.pitch[(size_t) f];
                    if (p <= 0.0f) { drawing = false; continue; }

                    const float shown = p + n.shift + flatten * (n.centre - p);
                    const juce::Point<float> pt (pixelsForSeconds (a.toOut (a.frameToSeconds (f))), yFor (shown));
                    if (drawing) line.lineTo (pt); else line.startNewSubPath (pt);
                    drawing = true;
                }

                g.setColour (PT::textPrimary.withAlpha (0.85f));
                g.strokePath (line, juce::PathStrokeType (1.5f));

                if (box.getWidth() > 34.0f)
                {
                    const float target = n.centre + n.shift;
                    const float cents = (target - std::round (target)) * 100.0f;
                    g.setColour (juce::Colours::black.withAlpha (0.75f));
                    g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
                    g.drawText (noteName ((int) std::round (target)) + (std::abs (cents) >= 5.0f ? (cents > 0 ? " +" : " ") + juce::String (juce::roundToInt (cents)) : juce::String()),
                                box.reduced (4.0f, 0.0f), juce::Justification::centredLeft, false);
                }
            }

            // Row names last, so notes don't cover them.
            g.setFont (juce::FontOptions (10.0f));
            for (int n = bottomNote; n <= topNote; ++n)
            {
                const float y = yFor ((float) n) - rowHeight * 0.5f;
                if (y < (float) rulerHeight) continue;
                g.setColour (PT::recessedBg.withAlpha (0.8f));
                g.fillRect (juce::Rectangle<float> ((float) clipArea.getX(), y + 1.0f, (float) gutter - 2.0f, rowHeight - 2.0f));
                g.setColour (PT::textDimmed);
                g.drawText (noteName (n), juce::Rectangle<float> ((float) clipArea.getX() + 3.0f, y, 30.0f, rowHeight), juce::Justification::centredLeft);
            }

            if (getPlayhead)
                if (auto t = getPlayhead(); t >= 0.0)
                {
                    g.setColour (PT::textPrimary);
                    g.fillRect (pixelsForSeconds (t) - 0.5f, 0.0f, 1.5f, (float) getHeight());
                }
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            grabKeyboardFocus();
            dragAnchor = -1;

            if (e.y < rulerHeight)
            {
                if (onSeek) onSeek (secondsAt ((float) e.x));
                return;
            }

            // A note's left or right edge: drag it to move that edge in time.
            if (auto [index, isStart] = edgeAt (e.position); index >= 0)
            {
                edgeIndex = index;
                edgeIsStart = isStart;
                return;
            }

            const int hit = noteAt (e.position);

            if (hit < 0)
            {
                if (! e.mods.isShiftDown()) selected.clear();
                repaint();
                return;
            }

            // Ctrl+click splits the note there.
            if (e.mods.isCommandDown())
            {
                split (hit, (int) (secondsAt ((float) e.x) * a.rate / a.hop));
                return;
            }

            if (e.mods.isShiftDown())
            {
                if (selected.count (hit)) selected.erase (hit); else selected.insert (hit);
            }
            else if (! selected.count (hit))
            {
                selected = { hit };
            }

            dragStartShifts.clear();
            for (auto i : selected)
                dragStartShifts[i] = a.notes[(size_t) i].shift;

            dragAnchor = hit;
            repaint();
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            setMouseCursor (edgeAt (e.position).first >= 0 ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (edgeIndex >= 0)
            {
                dragEdge (secondsAt ((float) e.x));
                return;
            }

            if (dragAnchor < 0)
                return;

            const float delta = (float) -e.getDistanceFromDragStartY() / rowHeight;
            auto& anchor = a.notes[(size_t) dragAnchor];
            float newShift = dragStartShifts[dragAnchor] + delta;

            // Snap: the anchor note's target lands on a note of the scale (Alt = free).
            if (! e.mods.isAltDown())
                newShift = snapToScale (anchor.centre + newShift, key, scale) - anchor.centre;

            const float moved = newShift - dragStartShifts[dragAnchor];

            for (auto& [i, startShift] : dragStartShifts)
                a.notes[(size_t) i].shift = startShift + moved;

            repaint();
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if ((dragAnchor >= 0 || edgeIndex >= 0) && onChange) onChange();
            dragAnchor = -1;
            edgeIndex = -1;
        }

        // Moves one edge of a note to `t` (played seconds), between its
        // neighbours; a note touching it moves its edge too.
        void dragEdge (double t)
        {
            auto& notes = a.notes;
            auto& n = notes[(size_t) edgeIndex];
            constexpr double minLength = 0.03;
            n.outStart = a.outStartOf (n);
            n.outEnd = a.outEndOf (n);

            Analysis::Note* prev = edgeIndex > 0 ? &notes[(size_t) edgeIndex - 1] : nullptr;
            Analysis::Note* next = edgeIndex + 1 < (int) notes.size() ? &notes[(size_t) edgeIndex + 1] : nullptr;

            if (edgeIsStart)
            {
                const bool touching = prev != nullptr && prev->end == n.start;
                const double lo = prev == nullptr ? 0.0 : (touching ? a.outStartOf (*prev) + minLength : a.outEndOf (*prev));
                n.outStart = juce::jlimit (lo, n.outEnd - minLength, t);

                if (touching)
                {
                    prev->outStart = a.outStartOf (*prev);
                    prev->outEnd = n.outStart;
                }
            }
            else
            {
                const bool touching = next != nullptr && next->start == n.end;
                const double hi = next == nullptr ? a.outLengthSeconds() + 10.0 : (touching ? a.outEndOf (*next) - minLength : a.outStartOf (*next));
                n.outEnd = juce::jlimit (n.outStart + minLength, hi, t);

                if (touching)
                {
                    next->outEnd = a.outEndOf (*next);
                    next->outStart = n.outEnd;
                }
            }

            updateSize();
        }

        // The note edge under the mouse: (index, is it the start), or (-1, _).
        std::pair<int, bool> edgeAt (juce::Point<float> p) const
        {
            for (int i = (int) a.notes.size(); --i >= 0;)
            {
                auto box = noteBounds (a.notes[(size_t) i]);

                if (p.y < box.getY() - 2.0f || p.y > box.getBottom() + 2.0f || box.getWidth() < 14.0f)
                    continue;

                if (std::abs (p.x - box.getX()) <= 5.0f)      return { i, true };
                if (std::abs (p.x - box.getRight()) <= 5.0f)  return { i, false };
            }

            return { -1, false };
        }

        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            if (auto hit = noteAt (e.position); hit >= 0 && ! e.mods.isCommandDown())
            {
                auto& n = a.notes[(size_t) hit];
                n.shift = snapToScale (n.centre + n.shift, key, scale) - n.centre;
                repaint();
                if (onChange) onChange();
            }
        }

        void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            if (e.mods.isCommandDown())
                zoom (w.deltaY > 0 ? 1.2f : 1.0f / 1.2f);
            else
                Component::mouseWheelMove (e, w);   // the viewport scrolls
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            const float step = key.getModifiers().isShiftDown() ? 12.0f : 1.0f;

            if (key == juce::KeyPress::spaceKey)
            {
                if (onTogglePlay) onTogglePlay();
                return true;
            }

            if (key.isKeyCode (juce::KeyPress::upKey) || key.isKeyCode (juce::KeyPress::downKey))
            {
                for (auto i : selected)
                    a.notes[(size_t) i].shift += key.isKeyCode (juce::KeyPress::upKey) ? step : -step;
            }
            else if (key.isKeyCode (juce::KeyPress::deleteKey) || key.isKeyCode (juce::KeyPress::backspaceKey))
            {
                for (auto i : selected)
                    a.notes[(size_t) i].shift = 0.0f;
            }
            else if (key == juce::KeyPress ('a', juce::ModifierKeys::commandModifier, 0))
            {
                for (int i = 0; i < (int) a.notes.size(); ++i)
                    selected.insert (i);
            }
            else if (key == juce::KeyPress ('m'))
            {
                mergeSelected();
                return true;
            }
            else
            {
                return false;
            }

            repaint();
            if (onChange) onChange();
            return true;
        }

        const std::set<int>& getSelected() const   { return selected; }

        // One note becomes two at a frame (each keeps the edit, centres re-measured).
        void split (int index, int frame)
        {
            auto n = a.notes[(size_t) index];

            if (frame - n.start < 3 || n.end - frame < 3)
                return;

            Analysis::Note second = n;
            const bool timed = n.outStart >= 0.0 || n.outEnd >= 0.0;
            const double splitAt = a.toOut (a.frameToSeconds (frame));
            n.end = frame;
            second.start = frame;

            if (timed)
            {
                n.outEnd = splitAt;
                second.outStart = splitAt;
            }
            n.centre = centreOf (a, n.start, n.end);
            second.centre = centreOf (a, second.start, second.end);
            n.shift += a.notes[(size_t) index].centre - n.centre;           // each half keeps the pitch it was edited to
            second.shift += a.notes[(size_t) index].centre - second.centre;

            a.notes[(size_t) index] = n;
            a.notes.insert (a.notes.begin() + index + 1, second);
            selected = { index + 1 };
            repaint();
            if (onChange) onChange();
        }

        // The selected notes (two or more) become one, at the first one's edited pitch.
        void mergeSelected()
        {
            if (selected.size() < 2)
                return;

            const int first = *selected.begin(), last = *selected.rbegin();
            const float target = a.notes[(size_t) first].centre + a.notes[(size_t) first].shift;
            Analysis::Note merged;
            merged.start = a.notes[(size_t) first].start;
            merged.end = a.notes[(size_t) last].end;
            merged.outStart = a.notes[(size_t) first].outStart;
            merged.outEnd = a.notes[(size_t) last].outEnd;
            merged.centre = centreOf (a, merged.start, merged.end);
            merged.shift = target - merged.centre;

            a.notes.erase (a.notes.begin() + first, a.notes.begin() + last + 1);
            a.notes.insert (a.notes.begin() + first, merged);
            selected = { first };
            repaint();
            if (onChange) onChange();
        }

    private:
        Analysis& a;
        int topNote = 72, bottomNote = 48;
        float pixelsPerSecond = 120.0f, rowHeight = 16.0f;
        static constexpr int rulerHeight = 16, gutter = 34;   // the time ruler; the note names' column
        std::set<int> selected;
        std::map<int, float> dragStartShifts;
        int dragAnchor = -1;
        int edgeIndex = -1;          // a note edge being dragged (timing)
        bool edgeIsStart = false;

        void updateSize()
        {
            setSize (juce::jmax (400, (int) pixelsForSeconds (a.outLengthSeconds() + 2.0) + 40),
                     rulerHeight + (int) ((topNote - bottomNote + 1) * rowHeight));
            repaint();
        }

        float yFor (float midi) const   { return (float) rulerHeight + ((float) topNote + 0.5f - midi) * rowHeight; }

        juce::Rectangle<float> noteBounds (const Analysis::Note& n) const
        {
            const float x1 = pixelsForSeconds (a.outStartOf (n));
            const float x2 = pixelsForSeconds (a.outEndOf (n));
            const float y = yFor (n.centre + n.shift);
            return { x1, y - rowHeight * 0.45f, juce::jmax (4.0f, x2 - x1), rowHeight * 0.9f };
        }

        int noteAt (juce::Point<float> p) const
        {
            for (int i = (int) a.notes.size(); --i >= 0;)
                if (noteBounds (a.notes[(size_t) i]).expanded (0.0f, 3.0f).contains (p))
                    return i;

            return -1;
        }
    };

    //==============================================================================
    class EditorComponent : public juce::Component,
                            private juce::Thread,
                            private juce::Timer
    {
    public:
        EditorComponent (te::WaveAudioClip& c, std::function<void()> closeWindow)
            : juce::Thread ("Pitch analysis"), clip (&c), close (std::move (closeWindow))
        {
            file = c.getAudioFile().getFile();
            offset = c.getPosition().getOffset().inSeconds() * c.getSpeedRatio();
            length = c.getPosition().getLength().inSeconds() * c.getSpeedRatio();

            for (auto* b : { &playButton, &correctButton, &mergeButton, &resetButton, &midiButton, &applyButton, &cancelButton })
            {
                addAndMakeVisible (b);
                b->setEnabled (false);
            }

            midiButton.setTooltip ("Audio to MIDI: these notes (as edited) on a new instrument track under this one");
            midiButton.onClick = [this]
            {
                auto* wave = dynamic_cast<te::WaveAudioClip*> (clip.get());

                if (wave != nullptr && analysis != nullptr && makeMidiClip (*wave, *analysis) != nullptr)
                    midiButton.setButtonText ("MIDI made");
            };

            cancelButton.setEnabled (true);
            applyButton.setColour (juce::TextButton::buttonColourId, PT::toolSelected);
            playButton.setTooltip ("Hear the edits before applying them (Space). Click the time ruler to start elsewhere.");
            playButton.onClick = [this] { togglePlay(); };
            correctButton.setTooltip ("Put the selected notes (or all of them) on the nearest note of the scale");
            correctButton.onClick = [this] { correct(); };
            mergeButton.setTooltip ("Join the selected notes into one (M). Ctrl+click a note to split it.");
            mergeButton.onClick = [this] { canvas->mergeSelected(); };
            resetButton.onClick = [this]
            {
                for (auto& n : analysis->notes)
                {
                    n.shift = 0.0f;
                    n.outStart = n.outEnd = -1.0;
                }

                flattenSlider.setValue (0.0);

                if (canvas != nullptr)
                    canvas->setSize (canvas->getWidth(), canvas->getHeight());

                edited();
            };
            applyButton.onClick = [this] { apply(); };
            cancelButton.onClick = [this] { close(); };

            flattenSlider.setRange (0.0, 100.0, 1.0);
            flattenSlider.setTextValueSuffix ("%");
            flattenSlider.setSliderStyle (juce::Slider::LinearHorizontal);
            flattenSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 46, 20);
            flattenSlider.setColour (juce::Slider::trackColourId, noteColour);
            flattenSlider.setTooltip ("Straighten vibrato and drift toward each note's centre");
            flattenSlider.onValueChange = [this] { if (canvas) { canvas->flatten = (float) flattenSlider.getValue() / 100.0f; edited(); } };
            flattenSlider.onDragEnd = [this] { edited(); };
            flattenSlider.setEnabled (false);
            addAndMakeVisible (flattenSlider);

            keyBox.addItemList (PitchCorrectPlugin::keyNames(), 1);
            scaleBox.addItemList (PitchCorrectPlugin::scaleNames(), 1);
            keyBox.setSelectedItemIndex (0, juce::dontSendNotification);
            scaleBox.setSelectedItemIndex (0, juce::dontSendNotification);
            keyBox.setTooltip ("Key and scale that dragging, double-click and Correct snap to");
            scaleBox.setTooltip (keyBox.getTooltip());

            for (auto* box : { &keyBox, &scaleBox })
            {
                box->onChange = [this] { if (canvas) { canvas->key = keyBox.getSelectedItemIndex(); canvas->scale = scaleBox.getSelectedItemIndex(); canvas->repaint(); } };
                addAndMakeVisible (box);
            }

            for (auto* l : { &flattenLabel, &snapLabel })
            {
                l->setColour (juce::Label::textColourId, PT::textSecondary);
                addAndMakeVisible (l);
            }

            addAndMakeVisible (viewport);
            viewport.setScrollBarsShown (true, true);

            setSize (1060, 580);
            startThread();
            startTimerHz (15);
        }

        ~EditorComponent() override
        {
            stopPreview();

            if (player != nullptr && clip != nullptr)
                clip->edit.engine.getDeviceManager().deviceManager.removeAudioCallback (player.get());

            cancelled = true;
            stopThread (5000);
            viewport.setViewedComponent (nullptr, false);
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (PT::panelBg);
            auto top = getLocalBounds().reduced (10).removeFromTop (30);
            g.setColour (PT::textPrimary);
            g.setFont (juce::FontOptions (15.0f, juce::Font::bold));
            g.drawText (clip != nullptr ? clip->getName() : juce::String(), top.removeFromLeft (150), juce::Justification::centredLeft, true);

            g.setColour (PT::textDimmed);
            g.setFont (juce::FontOptions (12.0f));
            auto status = analysis == nullptr ? (error.isNotEmpty() ? error : "Analysing... " + juce::String (juce::roundToInt (progress.load() * 100.0f)) + "%")
                                              : (analysis->notes.empty() ? juce::String ("No notes.") : juce::String ((int) analysis->notes.size()) + " notes.") + "  Drag up/down (Alt = free), double-click = in tune, "
                                                  "arrows = semitone, Ctrl+click = split, M = merge, Space = play, Ctrl+wheel = zoom";
            g.drawText (status, getLocalBounds().reduced (10).removeFromBottom (24).withTrimmedRight (310), juce::Justification::centredLeft, true);
        }

        // Nothing with a pitch in it (drums, noise, a chord): say why the grid's empty.
        void paintOverChildren (juce::Graphics& g) override
        {
            if (analysis == nullptr || ! analysis->notes.empty() || ! viewport.isVisible())
                return;

            auto box = viewport.getBounds().withSizeKeepingCentre (juce::jmin (560, viewport.getWidth() - 20), 50);
            g.setColour (PT::panelBg.withAlpha (0.92f));
            g.fillRoundedRectangle (box.toFloat(), 4.0f);
            g.setColour (PT::textSecondary);
            g.setFont (juce::FontOptions (13.0f));
            g.drawFittedText ("No notes found: the Pitch Editor follows one note at a time (a voice, a bass, a lead).\n"
                              "Drums, noise and chords have no single pitch to show.", box.reduced (10, 4), juce::Justification::centred, 2);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (10);
            auto top = r.removeFromTop (30);
            top.removeFromLeft (156);
            playButton.setBounds (top.removeFromLeft (64).reduced (2));
            correctButton.setBounds (top.removeFromLeft (150).reduced (2));
            mergeButton.setBounds (top.removeFromLeft (64).reduced (2));
            resetButton.setBounds (top.removeFromLeft (60).reduced (2));
            top.removeFromLeft (10);
            snapLabel.setBounds (top.removeFromLeft (40));
            keyBox.setBounds (top.removeFromLeft (62).reduced (2));
            scaleBox.setBounds (top.removeFromLeft (140).reduced (2));
            top.removeFromLeft (8);
            flattenLabel.setBounds (top.removeFromLeft (50));
            flattenSlider.setBounds (top.removeFromLeft (190));

            auto bottom = r.removeFromBottom (24);
            cancelButton.setBounds (bottom.removeFromRight (90));
            bottom.removeFromRight (8);
            applyButton.setBounds (bottom.removeFromRight (90));
            bottom.removeFromRight (8);
            midiButton.setBounds (bottom.removeFromRight (100));
            r.removeFromBottom (8);
            r.removeFromTop (8);
            viewport.setBounds (r);
        }

        bool keyPressed (const juce::KeyPress& key) override
        {
            if (key == juce::KeyPress::spaceKey)
            {
                togglePlay();
                return true;
            }

            return false;
        }

    private:
        te::Clip::Ptr clip;
        std::function<void()> close;
        juce::File file;
        double offset = 0.0, length = 0.0;

        std::unique_ptr<Analysis> analysis;
        std::atomic<float> progress { 0.0f };
        std::atomic<bool> cancelled { false }, finished { false };
        juce::String error;
        std::unique_ptr<Analysis> pending;

        std::unique_ptr<Canvas> canvas;
        juce::Viewport viewport;
        juce::TextButton playButton { "Play" }, correctButton { "Correct to Scale" }, mergeButton { "Merge" },
                         resetButton { "Reset" }, midiButton { "Make MIDI" }, applyButton { "Apply" }, cancelButton { "Close" };
        juce::Slider flattenSlider;
        juce::ComboBox keyBox, scaleBox;
        juce::Label flattenLabel { {}, "Flatten" }, snapLabel { {}, "Snap" };

        // Preview: the clip rendered with the current edits, played beside the engine.
        juce::AudioBuffer<float> preview;
        std::unique_ptr<PreviewPlayer> player;
        std::unique_ptr<std::thread> renderThread;
        std::atomic<bool> stopRender { false };
        double startSeconds = 0.0;

        void run() override
        {
            juce::String err;
            auto result = analyse (file, offset, length, progress, cancelled, err);
            error = err;
            pending = std::move (result);
            finished = true;
        }

        void timerCallback() override
        {
            if (analysis == nullptr)
            {
                if (! finished)
                {
                    repaint();
                    return;
                }

                analysis = std::move (pending);

                if (analysis != nullptr)
                    ready();

                repaint();
                return;
            }

            // Playing: follow the playhead.
            if (canvas != nullptr && player != nullptr)
            {
                canvas->repaint();

                if (player->playing)
                {
                    const int x = (int) canvas->pixelsForSeconds (player->position / analysis->rate);
                    auto view = viewport.getViewArea();

                    if (x > view.getRight() - 40 || x < view.getX())
                        viewport.setViewPosition (juce::jmax (0, x - 60), view.getY());
                }
                else if (playButton.getButtonText() == "Stop")
                {
                    playButton.setButtonText ("Play");
                }
            }
        }

        void ready()
        {
            canvas = std::make_unique<Canvas> (*analysis);
            canvas->onChange = [this] { edited(); };
            canvas->onSeek = [this] (double s) { seek (s); };
            canvas->onTogglePlay = [this] { togglePlay(); };
            canvas->getPlayhead = [this] { return player != nullptr && (player->playing || startSeconds > 0.0)
                                                      ? (player->playing ? player->position / analysis->rate : startSeconds) : -1.0; };
            viewport.setViewedComponent (canvas.get(), false);
            viewport.setViewPosition (0, juce::jmax (0, canvas->getHeight() / 2 - viewport.getHeight() / 2));

            preview.setSize (analysis->audio.getNumChannels(), analysis->audio.getNumSamples());
            preview.clear();
            player = std::make_unique<PreviewPlayer> (preview, analysis->rate);

            if (auto* wave = dynamic_cast<te::WaveAudioClip*> (clip.get()))
                wave->edit.engine.getDeviceManager().deviceManager.addAudioCallback (player.get());

            // (No notes found: only Play -- nothing to correct, merge, turn into MIDI or apply.)
            const bool anyNotes = ! analysis->notes.empty();
            playButton.setEnabled (true);

            for (auto* b : { &correctButton, &mergeButton, &resetButton, &midiButton, &applyButton })
                b->setEnabled (anyNotes);

            flattenSlider.setEnabled (anyNotes);
            canvas->grabKeyboardFocus();
        }

        // Re-renders the preview from `fromSample` on, in the background.
        void startRender (int fromSample)
        {
            stopRenderThread();
            stopRender = false;
            auto shift = shiftCurve (*analysis, canvas->flatten);   // a copy: the thread doesn't touch the notes

            // Timing edits: the whole clip is rendered (pitch, then timing) before
            // it plays -- the played timeline's length changes with them.
            if (analysis->hasTiming())
            {
                player->renderedUpTo = 0;   // playback waits for it
                auto timed = std::make_shared<Analysis> (*analysis);   // a snapshot for the thread

                renderThread = std::make_unique<std::thread> ([this, shift = std::move (shift), timed]
                {
                    juce::AudioBuffer<float> pitched (timed->audio.getNumChannels(), timed->audio.getNumSamples());
                    pitched.clear();
                    renderRange (*timed, shift, 0, timed->audio.getNumSamples(), pitched, nullptr, [this] { return stopRender.load(); });

                    if (stopRender)
                        return;

                    juce::AudioBuffer<float> out;
                    applyTiming (*timed, pitched, out);

                    juce::MessageManager::callAsync ([this, out = std::move (out), alive = juce::Component::SafePointer<EditorComponent> (this)]
                    {
                        if (alive == nullptr || stopRender)
                            return;

                        const juce::ScopedLock sl (audioLock());   // not while the player reads it
                        preview.makeCopyOf (out);
                        player->renderedUpTo = preview.getNumSamples();
                    });
                });
                return;
            }

            if (preview.getNumSamples() != analysis->audio.getNumSamples())
            {
                const juce::ScopedLock sl (audioLock());
                preview.setSize (analysis->audio.getNumChannels(), analysis->audio.getNumSamples());
                preview.clear();
                fromSample = 0;
            }

            player->renderedUpTo = fromSample;

            renderThread = std::make_unique<std::thread> ([this, shift = std::move (shift), fromSample]
            {
                renderRange (*analysis, shift, fromSample, analysis->audio.getNumSamples(), preview, &player->renderedUpTo,
                             [this] { return stopRender.load(); });
            });
        }

        const juce::CriticalSection& audioLock()   { return clip->edit.engine.getDeviceManager().deviceManager.getAudioCallbackLock(); }

        void stopRenderThread()
        {
            if (renderThread != nullptr)
            {
                stopRender = true;
                renderThread->join();
                renderThread.reset();
            }
        }

        void togglePlay()
        {
            if (player == nullptr)
                return;

            if (player->playing)
            {
                stopPreview();
                return;
            }

            const int from = juce::jlimit (0, juce::jmax (analysis->audio.getNumSamples(), preview.getNumSamples()) - 1, (int) (startSeconds * analysis->rate));
            player->position = (double) from;
            startRender (from);
            player->playing = true;
            playButton.setButtonText ("Stop");
        }

        void stopPreview()
        {
            if (player != nullptr)
                player->playing = false;

            stopRenderThread();
            playButton.setButtonText ("Play");
        }

        void seek (double seconds)
        {
            startSeconds = juce::jlimit (0.0, analysis->outLengthSeconds(), seconds);

            if (player != nullptr && player->playing)
            {
                stopPreview();
                togglePlay();
            }

            canvas->repaint();
        }

        // An edit while playing: render again from just ahead of the playhead.
        void edited()
        {
            if (canvas != nullptr)
                canvas->repaint();

            if (player != nullptr && player->playing)
            {
                const int from = juce::jmin (analysis->audio.getNumSamples() - 1, (int) player->position.load() + (int) (0.15 * analysis->rate));
                startRender (from);
            }
        }

        void correct()
        {
            if (analysis == nullptr)
                return;

            const auto& sel = canvas->getSelected();

            for (int i = 0; i < (int) analysis->notes.size(); ++i)
                if (sel.empty() || sel.count (i))
                {
                    auto& n = analysis->notes[(size_t) i];
                    n.shift = snapToScale (n.centre + n.shift, canvas->key, canvas->scale) - n.centre;
                }

            edited();
        }

        void apply()
        {
            if (analysis == nullptr || clip == nullptr)
                return;

            stopPreview();
            applyButton.setEnabled (false);
            applyButton.setButtonText ("Rendering...");
            paintImmediately();

            auto* wave = dynamic_cast<te::WaveAudioClip*> (clip.get());
            auto err = wave != nullptr ? render (*wave, *analysis, (float) flattenSlider.getValue() / 100.0f)
                                       : juce::String ("The clip is gone.");

            if (err.isNotEmpty())
            {
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Pitch Editor", err);
                applyButton.setButtonText ("Apply");
                applyButton.setEnabled (true);
                return;
            }

            close();
        }

        void paintImmediately()
        {
            if (auto* peer = getPeer())
            {
                repaint();
                peer->performAnyPendingRepaintsNow();
            }
        }
    };

    //==============================================================================
    class Window : public juce::DocumentWindow
    {
    public:
        explicit Window (te::WaveAudioClip& clip)
            : juce::DocumentWindow ("Pitch Editor -- " + clip.getName(), PT::panelBg, juce::DocumentWindow::closeButton)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new EditorComponent (clip, [] { juce::MessageManager::callAsync ([] { PitchEditor::closeAll(); }); }), true);
            setResizable (true, false);
            setResizeLimits (700, 360, 3000, 2000);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }

        void closeButtonPressed() override   { juce::MessageManager::callAsync ([] { PitchEditor::closeAll(); }); }
    };

    std::unique_ptr<Window>& current()
    {
        static std::unique_ptr<Window> w;
        return w;
    }
}

juce::String PitchEditor::correctAllForTest (te::WaveAudioClip& clip, const juce::File& png)
{
    std::atomic<float> progress { 0.0f };
    std::atomic<bool> cancelled { false };
    juce::String error;
    auto a = analyse (clip.getAudioFile().getFile(), clip.getPosition().getOffset().inSeconds(),
                      clip.getPosition().getLength().inSeconds(), progress, cancelled, error);

    if (a == nullptr)
        return error;

    juce::String report;
    for (auto& n : a->notes)
        report << juce::String (a->frameToSeconds (n.start), 2) << "-" << juce::String (a->frameToSeconds (n.end), 2)
               << " s  sung " << juce::String (n.centre, 2) << " (" << noteName ((int) std::round (n.centre)) << ")" << juce::newLine;

    {
        Canvas canvas (*a);
        png.deleteFile();
        juce::FileOutputStream out (png);
        juce::PNGImageFormat().writeImageToStream (canvas.createComponentSnapshot (canvas.getLocalBounds()), out);
    }

    for (auto& n : a->notes)
        n.shift = std::round (n.centre) - n.centre;

    if (auto* midi = makeMidiClip (clip, *a))
    {
        report << "MIDI clip on \"" << midi->getClipTrack()->getName() << "\":";
        for (auto* note : midi->getSequence().getNotes())
            report << " " << noteName (note->getNoteNumber()) << "@" << juce::String (midi->edit.tempoSequence.toTime (midi->getStartBeat() + toDuration (note->getStartBeat())).inSeconds(), 2)
                   << "s/v" << note->getVelocity();
        report << juce::newLine;
    }

    // The preview path (rendering from part-way in) must match the full render.
    {
        const auto curve = shiftCurve (*a, 0.0f);
        const int len = a->audio.getNumSamples(), from = len / 2;
        juce::AudioBuffer<float> full (a->audio.getNumChannels(), len), part (a->audio.getNumChannels(), len);
        full.clear();
        part.clear();
        renderRange (*a, curve, 0, len, full, nullptr, {});
        renderRange (*a, curve, from, len, part, nullptr, {});
        // A phase vocoder started elsewhere gives each harmonic another phase, so
        // compare what's heard: the level every 20 ms (where there's sound) and the pitch.
        float worstDb = 0.0f;
        const int win = (int) (0.02 * a->rate);

        for (int i = from + (int) (0.1 * a->rate); i + win < len; i += win)
        {
            const float rf = full.getRMSLevel (0, i, win), rp = part.getRMSLevel (0, i, win);
            if (rf > 0.01f)
                worstDb = juce::jmax (worstDb, std::abs (juce::Decibels::gainToDecibels (rp / rf)));
        }

        PitchDetector d;
        d.prepare (2048);
        const int at = (int) (3.4 * a->rate);
        const float pf = at + 2048 < len ? d.detect (full.getReadPointer (0, at), 2048, a->rate, 60.0f, 1500.0f) : 0.0f;
        const float pp = at + 2048 < len ? d.detect (part.getReadPointer (0, at), 2048, a->rate, 60.0f, 1500.0f) : 0.0f;
        report << "preview from the middle vs full render: level within " << juce::String (worstDb, 2) << " dB, pitch at 3.4 s "
               << juce::String (pf, 1) << " / " << juce::String (pp, 1) << " Hz" << juce::newLine;
    }

    if (auto err = render (clip, *a, 0.0f); err.isNotEmpty())
        return err;

    return report + "rendered to " + clip.getAudioFile().getFile().getFullPathName();
}

void PitchEditor::open (te::WaveAudioClip& clip)
{
    // Docked under the tracks when the main window has a place for it (LowerZone.h).
    if (LowerZone::isShowing (&clip))
        return LowerZone::focus();

    if (! LowerZone::canDock())
    {
        current() = std::make_unique<Window> (clip);
        return;
    }

    current().reset();   // (one Pitch Editor at a time)
    LowerZone::Content content;
    content.title = "Pitch Editor - " + clip.getName();
    content.view = std::make_unique<EditorComponent> (clip, [] { juce::MessageManager::callAsync ([] { LowerZone::close(); }); });
    content.key = &clip;
    content.floatOut = [c = te::Clip::Ptr (&clip)]
    {
        if (auto* wave = dynamic_cast<te::WaveAudioClip*> (c.get()))
            current() = std::make_unique<Window> (*wave);
    };
    content.stillValid = [c = te::Clip::Ptr (&clip)] { return c->getTrack() != nullptr; };
    LowerZone::show (std::move (content));
}

void PitchEditor::closeAll()
{
    current().reset();
}

juce::String PitchEditor::timingTest (const juce::File& audio, double lengthSeconds)
{
    std::atomic<float> progress { 0.0f };
    std::atomic<bool> cancelled { false };
    juce::String error;
    auto a = analyse (audio, 0.0, lengthSeconds, progress, cancelled, error);

    if (a == nullptr)
        return error;

    if (a->notes.size() < 3)
        return "Only " + juce::String ((int) a->notes.size()) + " notes found";

    juce::String r;
    r << a->notes.size() << " notes; note 2 sung " << juce::String (a->frameToSeconds (a->notes[1].start), 3) << "-"
      << juce::String (a->frameToSeconds (a->notes[1].end), 3) << " s" << juce::newLine;

    // Note 2's end 0.2 s later, and every later note moved along with it.
    constexpr double delta = 0.2;
    auto& two = a->notes[1];
    two.outStart = a->outStartOf (two);
    two.outEnd = a->outEndOf (two) + delta;

    for (size_t i = 2; i < a->notes.size(); ++i)
    {
        auto& n = a->notes[i];
        n.outStart = a->frameToSeconds (n.start) + delta;
        n.outEnd = a->frameToSeconds (n.end) + delta;
    }

    const int len = a->audio.getNumSamples();
    juce::AudioBuffer<float> pitched (a->audio.getNumChannels(), len), out;
    pitched.clear();
    renderRange (*a, shiftCurve (*a, 0.0f), 0, len, pitched, nullptr, {});
    applyTiming (*a, pitched, out);

    r << "Length " << juce::String (len / a->rate, 3) << " s -> " << juce::String (out.getNumSamples() / a->rate, 3) << " s" << juce::newLine;

    // After note 2: the played audio should be the sung audio 0.2 s later.
    const int win = (int) (0.02 * a->rate), shiftSamples = (int) (delta * a->rate);
    float worst = 0.0f;
    int compared = 0;

    for (int i = a->notes[2].start * a->hop + win; i + win < len && i + shiftSamples + win < out.getNumSamples(); i += win)
    {
        const float rin = pitched.getRMSLevel (0, i, win), rout = out.getRMSLevel (0, i + shiftSamples, win);

        if (rin > 0.02f)
        {
            worst = juce::jmax (worst, std::abs (juce::Decibels::gainToDecibels (rout / rin)));
            ++compared;
        }
    }

    r << "After note 2, played = sung + 0.2 s: level within " << juce::String (worst, 2) << " dB over " << compared << " windows" << juce::newLine;

    // Note 2 itself: its pitch kept while stretched.
    PitchDetector d;
    d.prepare (2048);
    const int mid = juce::roundToInt ((a->outStartOf (two) + a->outEndOf (two)) * 0.5 * a->rate);
    const int sungMid = (two.start + two.end) / 2 * a->hop;
    const float pOut = d.detect (out.getReadPointer (0, mid - 1024), 2048, a->rate, 60.0f, 1500.0f);
    const float pIn = d.detect (pitched.getReadPointer (0, sungMid - 1024), 2048, a->rate, 60.0f, 1500.0f);
    r << "Note 2 pitch sung / stretched: " << juce::String (pIn, 1) << " / " << juce::String (pOut, 1) << " Hz" << juce::newLine;
    return r;
}
