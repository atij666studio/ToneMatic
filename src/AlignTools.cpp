#include "AlignTools.h"
#include "TrackAlign.h"
#include "WarpMarkers.h"
#include "ClipTools.h"
#include "pt/PTColours.h"

namespace AlignTools
{
namespace
{
    // Mono audio from a file: `length` seconds from `start` (zeros past its ends).
    juce::AudioBuffer<float> readMono (te::Engine& engine, const juce::File& file, double start, double length, double& rate)
    {
        auto& fm = engine.getAudioFileFormatManager().readFormatManager;
        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));

        if (reader == nullptr)
            return {};

        if (rate <= 0.0)
            rate = reader->sampleRate;

        const int n = juce::jmax (1, (int) (length * rate));
        juce::AudioBuffer<float> multi ((int) reader->numChannels, n), mono (1, n);
        multi.clear();
        const auto from = (juce::int64) std::llround (start * reader->sampleRate);
        reader->read (&multi, 0, n, from, true, true);
        mono.clear();

        for (int ch = 0; ch < multi.getNumChannels(); ++ch)
            mono.addFrom (0, 0, multi, ch, 0, n, 1.0f / (float) multi.getNumChannels());

        return mono;
    }

    // What a track's clips play over an edit range, mono (clip gain and plugins aside).
    juce::AudioBuffer<float> readTrack (te::AudioTrack& track, te::TimeRange range, double& rate)
    {
        juce::AudioBuffer<float> out;

        for (auto* c : track.getClips())
        {
            auto* ac = dynamic_cast<te::AudioClipBase*> (c);

            if (ac == nullptr || ac->isMuted())
                continue;

            const auto overlap = ac->getPosition().time.getIntersectionWith (range);

            if (overlap.getLength().inSeconds() <= 0.0)
                continue;

            const double fileStart = ac->getPosition().getOffset().inSeconds() + (overlap.getStart() - ac->getPosition().getStart()).inSeconds();
            auto part = readMono (track.edit.engine, ac->getAudioFile().getFile(), fileStart, overlap.getLength().inSeconds(), rate);

            if (part.getNumSamples() == 0)
                continue;

            if (out.getNumSamples() == 0)
            {
                out.setSize (1, juce::jmax (1, (int) (range.getLength().inSeconds() * rate)));
                out.clear();
            }

            const int at = (int) ((overlap.getStart() - range.getStart()).inSeconds() * rate);
            const int count = juce::jmin (part.getNumSamples(), out.getNumSamples() - at);

            if (count > 0)
                out.addFrom (0, at, part, 0, 0, count);
        }

        return out;
    }

    te::TimeRange audioRange (te::AudioTrack& t)
    {
        te::TimeRange r;
        bool first = true;

        for (auto* c : t.getClips())
            if (dynamic_cast<te::AudioClipBase*> (c) != nullptr)
            {
                r = first ? c->getPosition().time : r.getUnionWith (c->getPosition().time);
                first = false;
            }

        return r;
    }

    // The lag (in samples, fractional) where b best matches a (b later = +), and the
    // normalised correlation there (negative: b is upside down).
    std::pair<double, float> bestLag (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b, int maxLag)
    {
        const int n = juce::jmin (a.getNumSamples(), b.getNumSamples());
        int order = 1;

        while ((1 << order) < 2 * n)
            ++order;

        juce::dsp::FFT fft (order);
        const int size = 1 << order;
        std::vector<float> fa ((size_t) size * 2, 0.0f), fb ((size_t) size * 2, 0.0f);
        std::copy (a.getReadPointer (0), a.getReadPointer (0) + n, fa.begin());
        std::copy (b.getReadPointer (0), b.getReadPointer (0) + n, fb.begin());

        double ea = 0.0, eb = 0.0;

        for (int i = 0; i < n; ++i)
        {
            ea += (double) fa[(size_t) i] * fa[(size_t) i];
            eb += (double) fb[(size_t) i] * fb[(size_t) i];
        }

        if (ea <= 1.0e-12 || eb <= 1.0e-12)
            return { 0.0, 0.0f };

        fft.performRealOnlyForwardTransform (fa.data());
        fft.performRealOnlyForwardTransform (fb.data());

        // conj(A) x B: the cross-correlation, b against a.
        std::vector<float> c ((size_t) size * 2);

        for (int k = 0; k <= size / 2; ++k)
        {
            const float ar = fa[(size_t) k * 2], ai = fa[(size_t) k * 2 + 1], br = fb[(size_t) k * 2], bi = fb[(size_t) k * 2 + 1];
            c[(size_t) k * 2] = ar * br + ai * bi;
            c[(size_t) k * 2 + 1] = ar * bi - ai * br;
        }

        fft.performRealOnlyInverseTransform (c.data());
        const double norm = std::sqrt (ea * eb);
        auto at = [&] (int lag) { return c[(size_t) ((lag + size) % size)] / norm; };

        int best = 0;
        double bestValue = 0.0;

        for (int lag = -maxLag; lag <= maxLag; ++lag)
            if (std::abs (at (lag)) > std::abs (bestValue))
            {
                bestValue = at (lag);
                best = lag;
            }

        // Between samples: a parabola through the peak and its neighbours.
        double fraction = 0.0;
        const double y0 = std::abs (at (best - 1)), y1 = std::abs (at (best)), y2 = std::abs (at (best + 1));

        if (const double d = y0 - 2.0 * y1 + y2; std::abs (d) > 1.0e-12)
            fraction = juce::jlimit (-0.5, 0.5, 0.5 * (y0 - y2) / d);

        return { best + fraction, (float) bestValue };
    }
}

//==============================================================================
std::vector<PhaseResult> phaseAlign (te::AudioTrack& reference, const juce::Array<te::AudioTrack*>& tracks, double maxMs)
{
    std::vector<PhaseResult> results;
    auto range = audioRange (reference);

    if (range.getLength().inSeconds() <= 0.0)
        return results;

    // Up to 20 s, from the reference's first clip.
    range = range.withLength (te::TimeDuration::fromSeconds (juce::jmin (20.0, range.getLength().inSeconds())));
    double rate = 0.0;
    const auto ref = readTrack (reference, range, rate);

    if (ref.getNumSamples() == 0)
        return results;

    reference.edit.getUndoManager().beginNewTransaction ("Phase Align");
    const float refDelay = TrackAlign::getDelayMs (reference);
    const bool refFlipped = TrackAlign::isInverted (reference);

    for (auto* t : tracks)
    {
        if (t == &reference)
            continue;

        PhaseResult r;
        r.track = t->getName();
        const auto audio = readTrack (*t, range, rate);

        if (audio.getNumSamples() > 0)
        {
            const auto [lag, corr] = bestLag (ref, audio, (int) (maxMs * rate / 1000.0));
            r.offsetMs = lag * 1000.0 / rate;
            r.flipped = corr < 0.0f;
            r.correlation = std::abs (corr);

            // Too little in common (a different instrument): left alone.
            if (r.correlation >= 0.1f)
            {
                TrackAlign::setInverted (*t, refFlipped != r.flipped, false);
                TrackAlign::setDelayMs (*t, (float) (refDelay - r.offsetMs), false);
                r.applied = true;
            }
        }

        results.push_back (r);
    }

    return results;
}

void showPhaseAlignResult (const juce::String& reference, const std::vector<PhaseResult>& results)
{
    juce::String text;

    for (auto& r : results)
    {
        text << r.track << ": ";

        if (! r.applied)
            text << "no clear match with " << reference << " (left as it was)";
        else
            text << (std::abs (r.offsetMs) < 0.01 ? juce::String ("already in time")
                                                  : juce::String (std::abs (r.offsetMs), 2) + " ms " + (r.offsetMs > 0 ? "late" : "early") + " -> moved")
                 << (r.flipped ? ", polarity flipped" : "") << "  (match " << juce::roundToInt (r.correlation * 100.0f) << "%)";

        text << "\n";
    }

    if (results.empty())
        text = reference + " has no audio to align to.";

    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Phase Align to " + reference,
                                            text + "\nThe changes are on each track's polarity and delay (the mixer's I/O section) -- one Undo puts them back.");
}

//==============================================================================
namespace
{
    constexpr double frameSeconds = 0.01;
    constexpr int numBands = 24;

    // Per 10 ms: log energy in 24 bands from 80 Hz to 10 kHz, each band then
    // normalised over the clip (so a quieter or brighter double still matches),
    // plus the overall loudness.
    std::vector<std::array<float, numBands + 1>> features (const juce::AudioBuffer<float>& mono, double rate)
    {
        constexpr int order = 11, size = 1 << order;
        juce::dsp::FFT fft (order);
        const int hop = (int) (frameSeconds * rate);
        const int frames = juce::jmax (0, mono.getNumSamples() / hop);
        std::vector<std::array<float, numBands + 1>> f ((size_t) frames);
        std::vector<float> buffer ((size_t) size * 2);
        const float* in = mono.getReadPointer (0);

        std::array<int, numBands + 1> edges;

        for (int b = 0; b <= numBands; ++b)
            edges[(size_t) b] = juce::jlimit (1, size / 2, (int) (80.0 * std::pow (10000.0 / 80.0, (double) b / numBands) * size / rate));

        for (int i = 0; i < frames; ++i)
        {
            std::fill (buffer.begin(), buffer.end(), 0.0f);
            const int start = i * hop - size / 2;

            for (int k = 0; k < size; ++k)
                if (const int s = start + k; s >= 0 && s < mono.getNumSamples())
                    buffer[(size_t) k] = in[s] * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) k / (float) size));

            fft.performFrequencyOnlyForwardTransform (buffer.data());
            float total = 0.0f;

            for (int b = 0; b < numBands; ++b)
            {
                float e = 1.0e-9f;

                for (int k = edges[(size_t) b]; k < juce::jmax (edges[(size_t) b] + 1, edges[(size_t) b + 1]); ++k)
                    e += buffer[(size_t) k] * buffer[(size_t) k];

                total += e;
                f[(size_t) i][(size_t) b] = std::log10 (e);
            }

            f[(size_t) i][numBands] = std::log10 (total);
        }

        // Each band's mean over the clip taken away (level and EQ differences don't count).
        for (int b = 0; b <= numBands; ++b)
        {
            double mean = 0.0;

            for (auto& fr : f)
                mean += fr[(size_t) b];

            mean /= juce::jmax ((size_t) 1, f.size());

            for (auto& fr : f)
                fr[(size_t) b] -= (float) mean;
        }

        return f;
    }

    // Dynamic time warping within +-band frames of the diagonal: for each frame
    // of `a`, the matching frame of `b`.
    std::vector<int> warpPath (const std::vector<std::array<float, numBands + 1>>& a, const std::vector<std::array<float, numBands + 1>>& b,
                               int offset, int band)
    {
        const int n = (int) a.size(), m = (int) b.size();
        const int width = 2 * band + 1;
        constexpr float inf = 1.0e30f;
        std::vector<float> cost ((size_t) n * width, inf);
        std::vector<signed char> from ((size_t) n * width, 0);   // 0 diagonal, 1 from (i-1, j), 2 from (i, j-1)

        auto distance = [&] (int i, int j)
        {
            float d = 0.0f;

            for (int k = 0; k <= numBands; ++k)
            {
                const float x = a[(size_t) i][(size_t) k] - b[(size_t) j][(size_t) k];
                d += x * x * (k == numBands ? 3.0f : 1.0f);   // loudness counts more: it marks the syllables
            }

            return std::sqrt (d);
        };

        auto centre = [&] (int i) { return i + offset; };   // (frame i of `a` sits at frame i + offset of `b` before warping)
        auto cell = [&] (int i, int j) -> float& { static float none = inf; const int k = j - centre (i) + band; return (k < 0 || k >= width || j < 0 || j >= m) ? (none = inf) : cost[(size_t) i * width + k]; };

        for (int i = 0; i < n; ++i)
            for (int j = juce::jmax (0, centre (i) - band); j <= juce::jmin (m - 1, centre (i) + band); ++j)
            {
                const float d = distance (i, j);

                if (i == 0)   // (it may start anywhere in the band)
                {
                    cell (i, j) = d;
                    continue;
                }

                // Diagonal steps cost the distance once; holding one side still costs a little extra.
                const float diag = i > 0 && j > 0 ? cell (i - 1, j - 1) : inf;
                const float up = i > 0 ? cell (i - 1, j) + 0.3f : inf;
                const float left = j > 0 ? cell (i, j - 1) + 0.3f : inf;
                const float best = juce::jmin (diag, up, left);

                if (best >= inf)
                    continue;

                cell (i, j) = best + d;
                from[(size_t) i * width + (j - centre (i) + band)] = (signed char) (best == diag ? 0 : best == up ? 1 : 2);
            }

        // Back from the cheapest end in the band: each frame of `a` gets the first `b` frame it met.
        std::vector<int> match ((size_t) n, 0);
        int i = n - 1, j = -1;
        float cheapest = inf;

        for (int k = juce::jmax (0, centre (i) - band); k <= juce::jmin (m - 1, centre (i) + band); ++k)
            if (cell (i, k) < cheapest)
            {
                cheapest = cell (i, k);
                j = k;
            }

        if (j < 0)
            return match;

        while (i >= 0 && j >= 0)
        {
            match[(size_t) i] = j;
            const int k = j - centre (i) + band;

            if (k < 0 || k >= width)
                break;

            const auto step = from[(size_t) i * width + k];

            if (i == 0)
                break;

            if (step == 0)      { --i; --j; }
            else if (step == 1) { --i; }
            else                { --j; }
        }

        return match;
    }
}

juce::String alignToGuide (te::AudioClipBase& clip, te::AudioTrack& guide, double tightness, int* markersPlaced, bool renderNow)
{
    auto& edit = clip.edit;

    // Start from the clip as recorded (any earlier warp undone).
    edit.getUndoManager().beginNewTransaction ("Align to Guide");
    WarpMarkers::setOn (clip, true);
    WarpMarkers::clear (clip);

    const auto original = WarpMarkers::getOriginalFile (clip);
    const auto pos = clip.getPosition();
    const double length = pos.getLength().inSeconds();
    double rate = 0.0;
    const auto dub = readMono (edit.engine, original, pos.getOffset().inSeconds(), length, rate);

    // The guide around the same stretch (a little either side, in case the double starts early or late).
    const double margin = 0.5;
    const auto guideRange = te::TimeRange (pos.getStart() - te::TimeDuration::fromSeconds (juce::jmin (margin, pos.getStart().inSeconds())),
                                           pos.getEnd() + te::TimeDuration::fromSeconds (margin));
    const auto guideAudio = readTrack (guide, guideRange, rate);

    if (dub.getNumSamples() < (int) (rate * 0.2) || guideAudio.getNumSamples() == 0)
        return "The guide track has no audio under this clip.";

    const auto fa = features (dub, rate), fb = features (guideAudio, rate);
    const double lead = (pos.getStart() - guideRange.getStart()).inSeconds();   // where the clip starts in the guide buffer
    const auto match = warpPath (fa, fb, juce::roundToInt (lead / frameSeconds), (int) (0.4 / frameSeconds));   // up to 400 ms either way

    // Smooth the path (a 70 ms average), then a marker every 50 ms of the clip
    // where it's not silent; moved by `tightness` of the way.
    const int n = (int) match.size();
    std::vector<double> target ((size_t) n);

    for (int i = 0; i < n; ++i)
    {
        double sum = 0.0;
        int count = 0;

        for (int k = juce::jmax (0, i - 3); k <= juce::jmin (n - 1, i + 3); ++k, ++count)
            sum += match[(size_t) k] * frameSeconds + guideRange.getStart().inSeconds();

        target[(size_t) i] = sum / count;
    }

    // Loudness of each frame (to skip the silences).
    std::vector<float> loud ((size_t) n);
    float peak = -100.0f;

    for (int i = 0; i < n; ++i)
        peak = juce::jmax (peak, loud[(size_t) i] = fa[(size_t) i][numBands]);

    auto state = WarpMarkers::getState (clip);
    auto* um = &edit.getUndoManager();
    const double offset = pos.getOffset().inSeconds();
    const double fileLength = WarpMarkers::getMarkers (clip).back().source;
    double lastWarp = offset - 1.0;
    int placed = 0;
    const int step = (int) (0.05 / frameSeconds);

    for (int i = step; i < n - step; i += step)
    {
        if (loud[(size_t) i] < peak - 4.0f)   // (40 dB below the loudest: silence)
            continue;

        const double editNow = pos.getStart().inSeconds() + i * frameSeconds;
        const double editTo = editNow + tightness * (target[(size_t) i] - editNow);
        const double source = offset + i * frameSeconds;
        const double warp = WarpMarkers::editToWarpTime (clip, editTo);

        if (warp <= lastWarp + 0.02 || warp <= 0.01 || warp >= fileLength - 0.01 || source >= fileLength - 0.01)
            continue;

        juce::ValueTree m (WarpMarkers::markType);
        m.setProperty (WarpMarkers::sourceProp, source, nullptr);
        m.setProperty (WarpMarkers::warpProp, warp, nullptr);
        state.appendChild (m, um);
        lastWarp = warp;
        ++placed;
    }

    if (markersPlaced != nullptr)
        *markersPlaced = placed;

    WarpMarkers::sync (clip, renderNow);
    return {};
}

void showAlignToGuideDialog (te::AudioClipBase& clip)
{
    auto* track = dynamic_cast<te::AudioTrack*> (clip.getTrack());
    juce::Array<te::AudioTrack*> guides;
    juce::StringArray names;

    for (auto* t : te::getAudioTracks (clip.edit))
        if (t != track && ! t->getClips().isEmpty())
        {
            guides.add (t);
            names.add (t->getName());
        }

    if (guides.isEmpty())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Align to Guide", "There's no other track with audio to follow.");
        return;
    }

    auto* w = new juce::AlertWindow ("Align to Guide - " + clip.getName(),
                                     "Matches this clip's timing to a guide track -- a double or backing vocal to the lead, a doubled guitar to "
                                     "the first take. The result is warp markers you can still drag (the clip's Warp menu clears them).",
                                     juce::MessageBoxIconType::NoIcon);
    w->addComboBox ("guide", names, "Guide track");
    w->addComboBox ("tight", { "100% (exactly on the guide)", "75%", "50% (looser, more natural)" }, "Tightness");
    w->getComboBoxComponent ("tight")->setSelectedItemIndex (0);
    w->addButton ("Align", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    te::Clip::Ptr cp (&clip);

    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, cp, guides] (int r)
    {
        auto* ac = dynamic_cast<te::AudioClipBase*> (cp.get());
        auto* guide = guides[w->getComboBoxComponent ("guide")->getSelectedItemIndex()];

        if (r == 0 || ac == nullptr || guide == nullptr)
            return;

        const double tightness[] = { 1.0, 0.75, 0.5 };
        int placed = 0;

        if (auto error = alignToGuide (*ac, *guide, tightness[juce::jlimit (0, 2, w->getComboBoxComponent ("tight")->getSelectedItemIndex())], &placed);
            error.isNotEmpty())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Align to Guide", error);
        else if (placed == 0)
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Align to Guide", "Nothing needed moving.");
    }), true);
}

//==============================================================================
int quantizeTogether (const juce::Array<te::AudioTrack*>& tracks, std::function<double (double)> snap, double strength, bool renderNow)
{
    if (tracks.isEmpty())
        return 0;

    // The hits, from all the tracks summed.
    te::TimeRange range;
    bool first = true;

    for (auto* t : tracks)
        if (auto r = audioRange (*t); r.getLength().inSeconds() > 0.0)
        {
            range = first ? r : range.getUnionWith (r);
            first = false;
        }

    if (first)
        return 0;

    double rate = 0.0;
    juce::AudioBuffer<float> sum;

    for (auto* t : tracks)
    {
        auto audio = readTrack (*t, range, rate);

        if (audio.getNumSamples() == 0)
            continue;

        if (sum.getNumSamples() == 0)
        {
            sum.setSize (1, audio.getNumSamples());
            sum.clear();
        }

        sum.addFrom (0, 0, audio, 0, 0, juce::jmin (sum.getNumSamples(), audio.getNumSamples()));
    }

    ClipTools::Envelope env;
    const int window = (int) (env.window * rate);

    for (int i = 0; i + window <= sum.getNumSamples(); i += window)
        env.db.push_back (juce::Decibels::gainToDecibels (sum.getMagnitude (0, i, window), -100.0f));

    std::vector<std::pair<double, double>> moves;   // edit time -> where it goes
    double previous = -1.0;

    for (auto t : ClipTools::findTransients (env))
    {
        const double at = range.getStart().inSeconds() + t;
        const double to = at + (snap (at) - at) * strength;

        if (to > previous + 0.01)   // (two hits on one line: the first wins)
        {
            moves.push_back ({ at, to });
            previous = to;
        }
    }

    if (moves.empty())
        return 0;

    // The same moves on every clip of every track.
    tracks.getFirst()->edit.getUndoManager().beginNewTransaction ("Quantize Together");

    for (auto* t : tracks)
        for (auto* c : t->getClips())
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (c))
            {
                WarpMarkers::setOn (*ac, true);
                WarpMarkers::clear (*ac);
                auto state = WarpMarkers::getState (*ac);
                auto markers = WarpMarkers::getMarkers (*ac);
                double lastWarp = markers.front().warp;

                for (auto [at, to] : moves)
                {
                    if (! ac->getPosition().time.contains (te::TimePosition::fromSeconds (at)))
                        continue;

                    const double warpNow = WarpMarkers::editToWarpTime (*ac, at);
                    const double warpTo = WarpMarkers::editToWarpTime (*ac, to);

                    if (warpTo <= lastWarp + 0.005 || warpTo >= markers.back().warp - 0.005)
                        continue;

                    juce::ValueTree m (WarpMarkers::markType);
                    m.setProperty (WarpMarkers::sourceProp, WarpMarkers::warpToSource (markers, warpNow), nullptr);
                    m.setProperty (WarpMarkers::warpProp, warpTo, nullptr);
                    state.appendChild (m, &ac->edit.getUndoManager());
                    lastWarp = warpTo;
                }

                WarpMarkers::sync (*ac, renderNow);
            }

    return (int) moves.size();
}

//==============================================================================
juce::String test (te::Edit& edit, const juce::File& folder)
{
    juce::String r;
    const double rate = 48000.0;
    folder.createDirectory();

    auto write = [&] (const juce::File& f, const juce::AudioBuffer<float>& b)
    {
        f.deleteFile();
        std::unique_ptr<juce::OutputStream> stream (f.createOutputStream().release());
        auto options = juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (1).withBitsPerSample (24);

        if (auto writer = juce::WavAudioFormat().createWriterFor (stream, options))
            writer->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
    };

    auto newTrack = [&] (const juce::String& name, const juce::File& file, double start)
    {
        auto t = edit.insertNewAudioTrack (te::TrackInsertPoint (nullptr, te::getAllTracks (edit).getLast()), nullptr);
        t->setName (name);
        t->insertWaveClip (name, file, { { te::TimePosition::fromSeconds (start), te::TimePosition::fromSeconds (start + te::AudioFile (edit.engine, file).getLength()) } }, false);
        return t.get();
    };

    // Kick-ish hits: a decaying low sine with a click, every 0.5 s for 6 s.
    juce::Random random (7);
    auto hit = [&] (juce::AudioBuffer<float>& b, double at, float gain)
    {
        const int s0 = (int) (at * rate);

        for (int i = 0; i < (int) (0.25 * rate) && s0 + i < b.getNumSamples(); ++i)
        {
            const double t = i / rate;
            const float v = (float) (std::sin (juce::MathConstants<double>::twoPi * (60.0 + 140.0 * std::exp (-t * 40.0)) * t) * std::exp (-t * 14.0))
                            + (i < 96 ? (random.nextFloat() * 2.0f - 1.0f) * 0.5f : 0.0f);
            b.addSample (0, s0 + i, v * gain);
        }
    };

    // 1. Phase: an "outside" mic 1.3 ms later, upside down, with room noise.
    {
        juce::AudioBuffer<float> in (1, (int) (6.0 * rate)), outside (1, (int) (6.0 * rate));
        in.clear();
        outside.clear();

        for (double t = 0.1; t < 5.8; t += 0.5)
        {
            hit (in, t, 0.8f);
            hit (outside, t + 0.0013, -0.5f);
        }

        for (int i = 0; i < outside.getNumSamples(); ++i)
            outside.addSample (0, i, (random.nextFloat() * 2.0f - 1.0f) * 0.02f);

        write (folder.getChildFile ("kick in.wav"), in);
        write (folder.getChildFile ("kick out.wav"), outside);
        auto* kickIn = newTrack ("Kick In", folder.getChildFile ("kick in.wav"), 0.0);
        auto* kickOut = newTrack ("Kick Out", folder.getChildFile ("kick out.wav"), 0.0);
        auto results = phaseAlign (*kickIn, { kickOut });

        for (auto& p : results)
            r << "phase: " << p.track << " found " << juce::String (p.offsetMs, 3) << " ms late (made 1.300), flipped " << (p.flipped ? "yes" : "no")
              << ", match " << juce::roundToInt (p.correlation * 100.0f) << "%; its delay now " << TrackAlign::describeDelay (TrackAlign::getDelayMs (*kickOut))
              << ", polarity " << (TrackAlign::isInverted (*kickOut) ? "flipped" : "normal") << juce::newLine;
    }

    // 2. Guide: "syllables" (tone bursts of different pitches); the double sings them up to 60 ms off.
    {
        juce::AudioBuffer<float> lead (1, (int) (5.0 * rate)), dbl (1, (int) (5.0 * rate));
        lead.clear();
        dbl.clear();
        std::vector<double> leadOnsets, doubleOnsets;
        const double pitches[] = { 220.0, 330.0, 262.0, 392.0, 294.0, 440.0, 247.0, 349.0 };

        auto syllable = [&] (juce::AudioBuffer<float>& b, double at, double length, double hz)
        {
            const int s0 = (int) (at * rate);

            for (int i = 0; i < (int) (length * rate) && s0 + i < b.getNumSamples(); ++i)
            {
                const double t = i / rate, env = juce::jmin (1.0, t / 0.01) * juce::jmin (1.0, (length - t) / 0.03);
                b.addSample (0, s0 + i, (float) (0.3 * env * (std::sin (juce::MathConstants<double>::twoPi * hz * t)
                                                               + 0.4 * std::sin (juce::MathConstants<double>::twoPi * 2 * hz * t)
                                                               + 0.2 * std::sin (juce::MathConstants<double>::twoPi * 3 * hz * t))));
            }
        };

        double t = 0.3;

        for (int k = 0; k < 8; ++k)
        {
            const double len = 0.28 + 0.05 * (k % 3);
            const double off = (random.nextFloat() * 2.0 - 1.0) * 0.06;
            syllable (lead, t, len, pitches[k]);
            syllable (dbl, t + off, len * (0.85 + 0.3 * random.nextFloat()), pitches[k] * 1.003);
            leadOnsets.push_back (t);
            doubleOnsets.push_back (t + off);
            t += len + 0.18;
        }

        write (folder.getChildFile ("lead.wav"), lead);
        write (folder.getChildFile ("double.wav"), dbl);
        auto* leadTrack = newTrack ("Lead Vox", folder.getChildFile ("lead.wav"), 10.0);
        auto* doubleTrack = newTrack ("Double", folder.getChildFile ("double.wav"), 10.0);
        auto* clip = dynamic_cast<te::AudioClipBase*> (doubleTrack->getClips().getFirst());

        // How far off each syllable starts, from the onsets found in the audio as it plays.
        auto onsetsOf = [&] (te::AudioTrack& track)
        {
            double sr = 0.0;
            auto audio = readTrack (track, { te::TimePosition::fromSeconds (10.0), te::TimePosition::fromSeconds (15.0) }, sr);
            ClipTools::Envelope env;
            const int window = (int) (env.window * sr);

            for (int i = 0; i + window <= audio.getNumSamples(); i += window)
                env.db.push_back (juce::Decibels::gainToDecibels (audio.getMagnitude (0, i, window), -100.0f));

            return ClipTools::findTransients (env, 12.0f, -40.0f, 0.15);
        };

        auto error = [&] (const std::vector<double>& a, const std::vector<double>& b)
        {
            double sum = 0.0;
            int count = 0;

            for (auto x : a)
            {
                double best = 1.0;

                for (auto y : b)
                    best = juce::jmin (best, std::abs (x - y));

                if (best < 0.2)
                {
                    sum += best;
                    ++count;
                }
            }

            return count > 0 ? juce::String (sum / count * 1000.0, 1) + " ms (" + juce::String (count) + " syllables)" : juce::String ("none matched");
        };

        const auto leadFound = onsetsOf (*leadTrack);
        r << "guide: the double starts its syllables " << error (leadFound, onsetsOf (*doubleTrack)) << " off the lead on average";
        int placed = 0;
        const auto message = alignToGuide (*clip, *leadTrack, 1.0, &placed, true);
        r << (message.isEmpty() ? juce::String() : " [" + message + "]") << "; aligned with " << placed << " markers: now " << error (leadFound, onsetsOf (*doubleTrack))
          << juce::newLine;
    }

    // 3. Together: two mics of a drummer playing a little off the 120 BPM grid, the second 2 ms behind.
    {
        juce::AudioBuffer<float> close (1, (int) (6.0 * rate)), room (1, (int) (6.0 * rate));
        close.clear();
        room.clear();
        std::vector<double> played;

        for (int k = 1; k < 11; ++k)
        {
            const double at = k * 0.5 + (random.nextFloat() * 2.0 - 1.0) * 0.03;
            hit (close, at, 0.8f);
            hit (room, at + 0.002, 0.4f);
            played.push_back (at);
        }

        write (folder.getChildFile ("close.wav"), close);
        write (folder.getChildFile ("room.wav"), room);
        auto* closeTrack = newTrack ("Close", folder.getChildFile ("close.wav"), 20.0);
        auto* roomTrack = newTrack ("Room", folder.getChildFile ("room.wav"), 20.0);

        auto lagMs = [&]
        {
            double sr = 0.0;
            const te::TimeRange range { te::TimePosition::fromSeconds (20.0), te::TimePosition::fromSeconds (26.0) };
            return bestLag (readTrack (*closeTrack, range, sr), readTrack (*roomTrack, range, sr), (int) (0.01 * 48000)).first * 1000.0 / 48000.0;
        };

        auto offGrid = [&]
        {
            double sr = 0.0;
            auto audio = readTrack (*closeTrack, { te::TimePosition::fromSeconds (20.0), te::TimePosition::fromSeconds (26.0) }, sr);
            ClipTools::Envelope env;
            const int window = (int) (env.window * sr);

            for (int i = 0; i + window <= audio.getNumSamples(); i += window)
                env.db.push_back (juce::Decibels::gainToDecibels (audio.getMagnitude (0, i, window), -100.0f));

            double sum = 0.0;
            auto hits = ClipTools::findTransients (env);

            for (auto h : hits)
                sum += std::abs (h - std::round (h / 0.5) * 0.5);

            return juce::String (hits.empty() ? 0.0 : sum / (double) hits.size() * 1000.0, 1) + " ms";
        };

        r << "together: hits " << offGrid() << " off the grid, room mic " << juce::String (lagMs(), 2) << " ms behind";
        const int hits = quantizeTogether ({ closeTrack, roomTrack }, [] (double t) { return 20.0 + std::round ((t - 20.0) / 0.5) * 0.5; }, 1.0, true);

        r << "; quantized " << hits << " hits together: " << offGrid() << " off the grid, room mic still " << juce::String (lagMs(), 2) << " ms behind" << juce::newLine;
    }

    return r;
}
}
