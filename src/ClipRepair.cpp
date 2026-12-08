#include "ClipRepair.h"
#include "ClipProcess.h"

namespace ClipRepair
{
using Repair = tonematic::dsp::AudioRepair;

juce::String apply (te::AudioClipBase& clip, const Repair::Settings& settings, int* clicks, int* clips)
{
    juce::AudioBuffer<float> audio;
    double rate = 44100.0;

    if (! ClipProcess::readAudio (clip, audio, rate))
        return "Couldn't read the clip's audio file.";

    int fixedClicks = 0, fixedClips = 0;
    Repair::processBuffer (audio, rate, settings, &fixedClicks, &fixedClips);

    if (clicks != nullptr) *clicks = fixedClicks;
    if (clips != nullptr)  *clips = fixedClips;

    if (fixedClicks + fixedClips == 0)
        return {};   // (nothing found: the clip stays as it is)

    return ClipProcess::replaceAudio (clip, audio, rate, "repaired", "Repair Clicks and Clipping");
}

void showDialog (te::AudioClipBase& clip)
{
    auto* w = new juce::AlertWindow ("Repair Clicks and Clipping - " + clip.getName(),
                                     "Clicks, pops and crackle are found and rebuilt from the audio around them; "
                                     "clipped peaks are rebuilt above where they were cut off. Anything longer than "
                                     "a couple of milliseconds (a drum hit, a consonant) is left alone.",
                                     juce::MessageBoxIconType::NoIcon);
    w->addComboBox ("clicks", { "Off", "Low (only obvious clicks)", "Medium", "High (quieter clicks, crackle)" }, "De-click");
    w->getComboBoxComponent ("clicks")->setSelectedItemIndex (2);
    w->addComboBox ("clipping", { "Off", "On (finds the flat tops itself)", "On: everything over -1 dB", "On: everything over -3 dB", "On: everything over -6 dB" }, "De-clip");
    w->getComboBoxComponent ("clipping")->setSelectedItemIndex (1);
    w->addButton ("Repair", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    te::Clip::Ptr clipPtr (&clip);

    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, clipPtr] (int r)
    {
        auto* ac = dynamic_cast<te::AudioClipBase*> (clipPtr.get());

        if (r == 0 || ac == nullptr)
            return;

        const float sensitivities[] = { 0.0f, 25.0f, 50.0f, 80.0f };
        const float levels[] = { 0.0f, 0.0f, -1.0f, -3.0f, -6.0f };
        const int clipChoice = juce::jlimit (0, 4, w->getComboBoxComponent ("clipping")->getSelectedItemIndex());

        Repair::Settings s;
        s.clickSensitivity = sensitivities[juce::jlimit (0, 3, w->getComboBoxComponent ("clicks")->getSelectedItemIndex())];
        s.declip = clipChoice > 0;
        s.clipLevelDb = levels[clipChoice];

        int clicks = 0, clips = 0;

        if (auto error = apply (*ac, s, &clicks, &clips); error.isNotEmpty())
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Repair", error);
        else
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "Repair",
                                                    clicks + clips == 0 ? juce::String ("Nothing to repair was found -- the clip is unchanged.")
                                                                        : juce::String (clicks) + " click" + (clicks == 1 ? "" : "s") + " fixed, "
                                                                            + juce::String (clips) + " clipped peak" + (clips == 1 ? "" : "s") + " restored."
                                                                            + " (Undo puts the original back.)");
    }), true);
}

juce::String test (bool& ok)
{
    constexpr double rate = 48000.0;
    const int length = (int) rate * 3;
    juce::String report;
    ok = true;

    // Music: three partials, slowly swelling, over a little noise.
    juce::AudioBuffer<float> clean (2, length);
    juce::Random random (11);

    for (int i = 0; i < length; ++i)
    {
        const double t = i / rate, swell = 0.75 + 0.25 * std::sin (juce::MathConstants<double>::twoPi * 0.7 * t);

        for (int ch = 0; ch < 2; ++ch)
            clean.setSample (ch, i, (float) (swell * (0.3 * std::sin (juce::MathConstants<double>::twoPi * 220.0 * t + ch)
                                                      + 0.2 * std::sin (juce::MathConstants<double>::twoPi * 660.0 * t + 1.0)
                                                      + 0.1 * std::sin (juce::MathConstants<double>::twoPi * 1375.0 * t))
                                             + 0.003 * (random.nextFloat() * 2.0f - 1.0f)));
    }

    auto maxDifference = [] (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b, int from, int to)
    {
        float worst = 0.0f;

        for (int ch = 0; ch < a.getNumChannels(); ++ch)
            for (int i = juce::jmax (0, from); i < juce::jmin (a.getNumSamples(), to); ++i)
                worst = juce::jmax (worst, std::abs (a.getSample (ch, i) - b.getSample (ch, i)));

        return worst;
    };

    Repair::Settings declick;
    declick.clickSensitivity = 50.0f;

    // 1. Clean music: nothing found, every sample back where it was.
    {
        for (float sensitivity : { 50.0f, 100.0f })
        {
            auto copy = clean;
            int clicks = 0;
            Repair::Settings s;
            s.clickSensitivity = sensitivity;
            Repair::processBuffer (copy, rate, s, &clicks);
            const float diff = maxDifference (copy, clean, 0, length);
            report << "clean music, sensitivity " << (int) sensitivity << ": " << clicks << " false clicks, largest change " << juce::String (diff, 6) << "\n";
            ok = ok && (sensitivity < 100.0f ? clicks == 0 && diff < 1.0e-6f : clicks <= 2);
        }
    }

    // 2. Twelve clicks (two-sample spikes) in it: all found, the music rebuilt underneath.
    {
        auto damaged = clean;
        juce::Array<int> at;

        for (int k = 0; k < 12; ++k)
        {
            const int pos = 9000 + k * 10500 + (k * 37) % 400;
            at.add (pos);

            for (int ch = 0; ch < 2; ++ch)
            {
                damaged.addSample (ch, pos, 0.4f);
                damaged.addSample (ch, pos + 1, -0.25f);
            }
        }

        const float before = maxDifference (damaged, clean, 0, length);
        int clicks = 0;
        Repair::processBuffer (damaged, rate, declick, &clicks);
        float after = 0.0f;

        for (auto pos : at)
            after = juce::jmax (after, maxDifference (damaged, clean, pos - 64, pos + 64));

        report << "12 clicks (x 2 channels): " << clicks << " repaired; worst error at a click " << juce::String (before, 3)
               << " before, " << juce::String (after, 4) << " after\n";
        ok = ok && clicks >= 24 && clicks <= 28 && after < 0.03f;
    }

    // 3. A drum hit (a 200 ms burst of noise) in the music: not a click.
    {
        auto drum = clean;
        juce::Random hits (5);
        const int start = (int) (rate * 1.5);

        for (int i = 0; i < (int) (rate * 0.2); ++i)
            for (int ch = 0; ch < 2; ++ch)
                drum.addSample (ch, start + i, (float) (0.6 * std::exp (-i / (rate * 0.03))) * (hits.nextFloat() * 2.0f - 1.0f));

        const auto original = drum;
        int clicks = 0;
        Repair::processBuffer (drum, rate, declick, &clicks);
        const float changed = maxDifference (drum, original, 0, length);
        report << "a drum hit: " << clicks << " taken for clicks, largest change " << juce::String (changed, 4) << "\n";
        ok = ok && clicks <= 1;
    }

    // 4. A wave clipped flat at 0.55: the peaks rebuilt above the cut, closer to the real wave.
    {
        juce::AudioBuffer<float> wave (1, length), clipped (1, length);

        for (int i = 0; i < length; ++i)
        {
            const double t = i / rate;
            const float v = (float) (0.6 * std::sin (juce::MathConstants<double>::twoPi * 180.0 * t) + 0.25 * std::sin (juce::MathConstants<double>::twoPi * 540.0 * t + 0.5));
            wave.setSample (0, i, v);
            clipped.setSample (0, i, juce::jlimit (-0.55f, 0.55f, v));
        }

        auto errorRms = [&wave, length] (const juce::AudioBuffer<float>& b)
        {
            double sum = 0.0;

            for (int i = 0; i < length; ++i)
                sum += juce::square ((double) b.getSample (0, i) - wave.getSample (0, i));

            return std::sqrt (sum / length);
        };

        const double before = errorRms (clipped);
        Repair::Settings s;
        s.clickSensitivity = 0.0f;
        s.declip = true;
        int clips = 0;
        Repair::processBuffer (clipped, rate, s, nullptr, &clips);
        const double after = errorRms (clipped);
        const float peak = clipped.getMagnitude (0, 0, length), truePeak = wave.getMagnitude (0, 0, length);

        report << "clipped at 0.55 (real peak " << juce::String (truePeak, 3) << "): " << clips << " runs rebuilt, peak now "
               << juce::String (peak, 3) << "; error " << juce::String (juce::Decibels::gainToDecibels (before), 1) << " dB before, "
               << juce::String (juce::Decibels::gainToDecibels (after), 1) << " dB after\n";
        ok = ok && clips > 100 && peak > 0.62f && after < before * 0.5;
    }

    return report;
}
}
