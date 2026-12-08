#include "Ambisonics.h"
#include "SpatialPanner.h"

namespace Ambisonics
{
std::array<float, maxChannels> encode (float azimuthDegrees, float elevationDegrees, int order)
{
    std::array<float, maxChannels> g {};
    const double a = juce::degreesToRadians ((double) azimuthDegrees), e = juce::degreesToRadians ((double) elevationDegrees);
    const double x = std::cos (e) * std::cos (a), y = std::cos (e) * std::sin (a), z = std::sin (e);

    // Real spherical harmonics, SN3D, ACN order (AmbiX).
    g[0] = 1.0f;

    if (order >= 1)
    {
        g[1] = (float) y;
        g[2] = (float) z;
        g[3] = (float) x;
    }

    if (order >= 2)
    {
        const double s3 = std::sqrt (3.0);
        g[4] = (float) (s3 * x * y);
        g[5] = (float) (s3 * y * z);
        g[6] = (float) (0.5 * (3.0 * z * z - 1.0));
        g[7] = (float) (s3 * x * z);
        g[8] = (float) (s3 / 2.0 * (x * x - y * y));
    }

    if (order >= 3)
    {
        g[9]  = (float) (std::sqrt (5.0 / 8.0) * y * (3.0 * x * x - y * y));
        g[10] = (float) (std::sqrt (15.0) * x * y * z);
        g[11] = (float) (std::sqrt (3.0 / 8.0) * y * (5.0 * z * z - 1.0));
        g[12] = (float) (0.5 * z * (5.0 * z * z - 3.0));
        g[13] = (float) (std::sqrt (3.0 / 8.0) * x * (5.0 * z * z - 1.0));
        g[14] = (float) (std::sqrt (15.0) / 2.0 * z * (x * x - y * y));
        g[15] = (float) (std::sqrt (5.0 / 8.0) * x * (x * x - 3.0 * y * y));
    }

    return g;
}

void directionOf (float x, float y, float z, float& azimuthDegrees, float& elevationDegrees)
{
    // (Dolby's x is to the right; ambisonic azimuth counts to the left.)
    azimuthDegrees = juce::radiansToDegrees (std::atan2 (-x, y));
    elevationDegrees = juce::radiansToDegrees (std::atan2 (z, std::sqrt (x * x + y * y)));
}

namespace
{
    // Virtual speakers, left-right symmetric: a cube for 1st order; the 12 corners of an icosahedron and the
    // 20 of a dodecahedron (32, evenly spread) for 2nd and 3rd.
    std::vector<std::pair<float, float>> speakers (int order)
    {
        std::vector<std::array<double, 3>> points;
        const double phi = (1.0 + std::sqrt (5.0)) / 2.0, inv = 1.0 / phi;

        for (int a : { -1, 1 })
            for (int b : { -1, 1 })
            {
                for (int c : { -1, 1 })
                    points.push_back ({ (double) a, (double) b, (double) c });   // (the cube: in the dodecahedron too)

                if (order >= 2)
                {
                    points.push_back ({ 0.0, a * 1.0, b * phi });     // icosahedron
                    points.push_back ({ a * 1.0, b * phi, 0.0 });
                    points.push_back ({ a * phi, 0.0, b * 1.0 });
                    points.push_back ({ 0.0, a * inv, b * phi });     // the rest of the dodecahedron
                    points.push_back ({ a * inv, b * phi, 0.0 });
                    points.push_back ({ a * phi, 0.0, b * inv });
                }
            }

        std::vector<std::pair<float, float>> dirs;

        for (auto& p : points)   // (x front, y left, z up)
            dirs.push_back ({ (float) juce::radiansToDegrees (std::atan2 (p[1], p[0])),
                              (float) juce::radiansToDegrees (std::atan2 (p[2], std::sqrt (p[0] * p[0] + p[1] * p[1]))) });

        return dirs;
    }

    // max-rE weights per order (a smoother, less phasey beam than the plain sampling decoder).
    float maxRe (int n, int order)
    {
        static const float w[4][4] = { { 1.0f, 0, 0, 0 }, { 1.0f, 0.577f, 0, 0 }, { 1.0f, 0.775f, 0.4f, 0 }, { 1.0f, 0.861f, 0.612f, 0.305f } };
        return w[juce::jlimit (0, 3, order)][juce::jlimit (0, 3, n)];
    }
}

void decodeBinaural (const juce::AudioBuffer<float>& ambix, int order, double rate, float yawDegrees, juce::AudioBuffer<float>& stereo)
{
    order = juce::jlimit (1, maxOrder, order);
    const int channels = juce::jmin (channelsFor (order), ambix.getNumChannels());
    const int n = ambix.getNumSamples();
    stereo.setSize (2, n);
    stereo.clear();

    const auto dirs = speakers (order);
    std::vector<float> feed ((size_t) n);

    for (auto [az, el] : dirs)
    {
        // The speaker's feed: the field sampled in its direction ((2n+1) and max-rE per order, over the speaker count).
        const auto y = encode (az, el, order);
        std::fill (feed.begin(), feed.end(), 0.0f);

        for (int c = 0; c < channels; ++c)
        {
            const int degree = (int) std::floor (std::sqrt ((double) c));
            const float g = y[(size_t) c] * (2.0f * degree + 1.0f) * maxRe (degree, order) / (float) dirs.size();

            if (std::abs (g) > 1.0e-6f)
                juce::FloatVectorOperations::addWithMultiply (feed.data(), ambix.getReadPointer (c), g, n);
        }

        // Heard from where the speaker is, the listener turned (the panner's azimuth counts to the right).
        SpatialPanner::Source source;
        SpatialPanner::renderSource (source, feed.data(), stereo.getWritePointer (0), stereo.getWritePointer (1), n, rate,
                                     -(az - yawDegrees), el, 1.5f);
    }
}

juce::String importDecoded (te::Edit& edit, const juce::File& file, const juce::File& audioFolder, float yawDegrees)
{
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));

    if (reader == nullptr)
        return "Can't read " + file.getFileName();

    const int channels = (int) reader->numChannels;
    const int order = channels >= 16 ? 3 : channels >= 9 ? 2 : channels >= 4 ? 1 : 0;

    if (order == 0)
        return file.getFileName() + " has " + juce::String (channels) + " channel(s): AmbiX needs 4 (1st order), 9 or 16.";

    juce::AudioBuffer<float> ambix (channels, (int) reader->lengthInSamples);
    reader->read (&ambix, 0, ambix.getNumSamples(), 0, true, true);
    juce::AudioBuffer<float> stereo;
    decodeBinaural (ambix, order, reader->sampleRate, yawDegrees, stereo);

    if (const float peak = stereo.getMagnitude (0, stereo.getNumSamples()); peak > 0.98f)
        stereo.applyGain (0.98f / peak);

    audioFolder.createDirectory();
    const auto out = audioFolder.getNonexistentChildFile (file.getFileNameWithoutExtension() + " (binaural)", ".wav", false);
    {
        std::unique_ptr<juce::OutputStream> stream (out.createOutputStream().release());
        auto writer = stream != nullptr ? juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (reader->sampleRate)
                                                                                              .withNumChannels (2).withBitsPerSample (24))
                                        : nullptr;

        if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (stereo, 0, stereo.getNumSamples()))
            return "Couldn't write " + out.getFullPathName();
    }

    edit.getUndoManager().beginNewTransaction ("Import Ambisonics");
    auto track = edit.insertNewAudioTrack (te::TrackInsertPoint (nullptr, te::getAllTracks (edit).getLast()), nullptr);

    if (track == nullptr)
        return "Couldn't add a track";

    track->setName (file.getFileNameWithoutExtension() + " (ambisonic " + juce::String (order) + (order == 1 ? "st" : order == 2 ? "nd" : "rd") + " order)");
    const auto at = edit.getTransport().getPosition();
    const double length = (double) stereo.getNumSamples() / reader->sampleRate;
    track->insertWaveClip (out.getFileNameWithoutExtension(), out, { { at, at + te::TimeDuration::fromSeconds (length) }, {} }, false);
    return {};
}

void importWithChooser (te::Edit& edit, const juce::File& audioFolder)
{
    auto chooser = std::make_shared<juce::FileChooser> ("Import an Ambisonics (AmbiX) file", juce::File::getSpecialLocation (juce::File::userMusicDirectory), "*.wav;*.aif;*.aiff;*.flac");
    auto* e = &edit;

    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [chooser, e, audioFolder] (const juce::FileChooser& fc)
    {
        const auto f = fc.getResult();

        if (! f.existsAsFile())
            return;

        auto* w = new juce::AlertWindow ("Import Ambisonics", f.getFileName() + "\nDecoded for headphones. Which way should the listener face?", juce::MessageBoxIconType::NoIcon);
        w->addComboBox ("yaw", { "Front (as recorded)", "Left (90)", "Back (180)", "Right (-90)" }, "Facing");
        w->addButton ("Import", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        w->enterModalState (true, juce::ModalCallbackFunction::create ([w, e, f, audioFolder] (int r)
        {
            if (r != 1)
                return;

            const float yaws[] = { 0.0f, 90.0f, 180.0f, -90.0f };
            const auto error = importDecoded (*e, f, audioFolder, yaws[juce::jlimit (0, 3, w->getComboBoxComponent ("yaw")->getSelectedItemIndex())]);

            if (error.isNotEmpty())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Import Ambisonics", error);
        }), true);
    });
}

juce::String test()
{
    juce::String report;
    auto show = [] (const std::array<float, maxChannels>& g, int count)
    {
        juce::StringArray s;

        for (int i = 0; i < count; ++i)
            s.add (juce::String (g[(size_t) i], 3));

        return s.joinIntoString (" ");
    };

    report << "front, 1st order (W Y Z X): " << show (encode (0, 0, 1), 4) << juce::newLine
           << "left: " << show (encode (90, 0, 1), 4) << "; up: " << show (encode (0, 90, 1), 4) << juce::newLine
           << "left, 3rd order: " << show (encode (90, 0, 3), 16) << juce::newLine;

    // SN3D: the sum of squares of each order's channels is 1 in every direction.
    float worst = 0.0f;
    juce::Random random (5);

    for (int i = 0; i < 200; ++i)
    {
        const auto g = encode (random.nextFloat() * 360.0f - 180.0f, random.nextFloat() * 180.0f - 90.0f, 3);

        for (int n = 0; n <= 3; ++n)
        {
            float sum = 0.0f;

            for (int c = n * n; c < (n + 1) * (n + 1); ++c)
                sum += g[(size_t) c] * g[(size_t) c];

            worst = juce::jmax (worst, std::abs (sum - 1.0f));
        }
    }

    report << "SN3D check over 200 directions: each order's energy 1 within " << juce::String (worst, 6) << juce::newLine;

    float az = 0.0f, el = 0.0f;
    directionOf (-1.0f, 0.0f, 0.0f, az, el);
    report << "room left wall -> azimuth " << az << ", elevation " << el << juce::newLine;

    // A noise burst encoded at each direction, decoded for headphones: which ear is louder.
    const double rate = 48000.0;

    for (auto [name, azimuth] : { std::pair<const char*, float> { "left", 90.0f }, { "front", 0.0f }, { "right", -90.0f }, { "left, facing left", 90.0f } })
        for (int order : { 1, 3 })
        {
            juce::AudioBuffer<float> field (channelsFor (order), 48000);
            field.clear();
            const auto g = encode (azimuth, 0.0f, order);

            for (int i = 0; i < field.getNumSamples(); ++i)
            {
                const float s = random.nextFloat() * 0.2f - 0.1f;

                for (int c = 0; c < field.getNumChannels(); ++c)
                    field.setSample (c, i, s * g[(size_t) c]);
            }

            juce::AudioBuffer<float> stereo;
            decodeBinaural (field, order, rate, juce::String (name).contains ("facing") ? 90.0f : 0.0f, stereo);
            const float l = stereo.getRMSLevel (0, 0, stereo.getNumSamples()), r = stereo.getRMSLevel (1, 0, stereo.getNumSamples());
            report << "noise at " << name << ", order " << order << ": left - right " << juce::String (juce::Decibels::gainToDecibels (l) - juce::Decibels::gainToDecibels (r), 1) << " dB" << juce::newLine;
        }

    return report;
}
}
