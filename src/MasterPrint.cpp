#include "MasterPrint.h"
#include "MasterTap.h"

namespace MasterPrint
{
namespace
{
    const juce::Identifier printProperty { "tonematicMasterPrint" };

    te::AudioTrack* printTrack (te::Edit& edit)
    {
        for (auto* t : te::getAudioTracks (edit))
            if (t->state.getProperty (printProperty, false))
                return t;

        auto t = edit.insertNewAudioTrack (te::TrackInsertPoint (nullptr, te::getAllTracks (edit).getLast()), nullptr);

        if (t == nullptr)
            return nullptr;

        t->setName ("Master Print");
        t->state.setProperty (printProperty, true, nullptr);
        t->setMute (true);   // (never doubles the mix it's a print of)
        return t.get();
    }
}

Recorder::Recorder (std::function<te::Edit*()> ge, std::function<juce::File()> folder)
    : getEdit (std::move (ge)), getAudioFolder (std::move (folder))
{
    writerThread.startThread();
}

Recorder::~Recorder()
{
    stopTimer();

    if (writing)
        MasterTap::stopCapture();

    writerThread.stopThread (2000);
}

void Recorder::setArmed (bool on)
{
    armed = on;

    if (on)
        startTimerHz (30);
    else if (! writing)
        stopTimer();
}

juce::String Recorder::begin (te::Edit& edit, double rate)
{
    auto folder = getAudioFolder ? getAudioFolder() : juce::File();

    if (folder == juce::File())
        folder = juce::File::getSpecialLocation (juce::File::tempDirectory);

    folder.createDirectory();
    file = folder.getNonexistentChildFile ("Master Print", ".wav", true);
    std::unique_ptr<juce::OutputStream> stream (file.createOutputStream().release());

    if (stream == nullptr)
        return "Couldn't write " + file.getFullPathName();

    auto writer = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (2).withBitsPerSample (24));

    if (writer == nullptr)
        return "Couldn't start the take";

    start = edit.getTransport().getPosition();
    MasterTap::startCapture (std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (writer.release(), writerThread, 1 << 18));
    writing = true;
    return {};
}

te::Clip* Recorder::finish (te::Edit& edit)
{
    MasterTap::stopCapture();
    writing = false;

    const te::AudioFile audio (edit.engine, file);
    const double length = audio.getLength();

    if (length <= 0.01)
    {
        file.deleteFile();
        return nullptr;
    }

    auto* track = printTrack (edit);

    if (track == nullptr)
        return nullptr;

    edit.getUndoManager().beginNewTransaction ("Print Master Output");
    auto clip = track->insertWaveClip (file.getFileNameWithoutExtension(), file, { { start, start + te::TimeDuration::fromSeconds (length) }, {} }, false);
    return clip.get();
}

void Recorder::timerCallback()
{
    auto* edit = getEdit ? getEdit() : nullptr;

    if (edit == nullptr)
        return;

    const bool playing = edit->getTransport().isPlaying();

    if (armed && playing && ! writing)
    {
        if (begin (*edit, MasterTap::getSampleRate()).isNotEmpty())
            setArmed (false);
    }
    else if (writing && ! playing)
    {
        finish (*edit);
        armed = false;
        stopTimer();
    }
}

juce::String test (te::Edit& edit, const juce::File& folder, std::function<float (const juce::File&)> renderRmsDb)
{
    juce::String report;
    Recorder recorder ([&edit] { return &edit; }, [folder] { return folder; });

    // (Renders don't pass the live output's tap, so the rendered mix is played into it here, block by block, as the audio thread would.)
    const auto mix = renderRmsDb (folder.getChildFile ("print-source.wav"));
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> source (fm.createReaderFor (folder.getChildFile ("print-source.wav")));

    if (source == nullptr)
        return "no rendered mix\n";

    edit.getTransport().setPosition (te::TimePosition::fromSeconds (1.0));
    const auto error = recorder.begin (edit, source->sampleRate);
    juce::AudioBuffer<float> block (2, 512);
    int blocks = 0;

    for (juce::int64 pos = 0; pos < source->lengthInSamples; pos += 512, ++blocks)
    {
        const int n = (int) juce::jmin ((juce::int64) 512, source->lengthInSamples - pos);
        block.setSize (2, n, false, false, true);
        source->read (&block, 0, n, pos, true, true);
        MasterTap::captureForTest (block);

        if ((blocks & 63) == 0)
            juce::Thread::sleep (2);   // (about as fast as it plays, so the writer keeps up)
    }

    auto* clip = recorder.finish (edit);
    report << "begin: " << (error.isEmpty() ? juce::String ("ok") : error) << "; " << blocks << " blocks played into the tap; the mix " << juce::String (mix, 2) << " dB" << juce::newLine;

    if (clip == nullptr)
        return report + "no take\n";

    auto* ac = dynamic_cast<te::WaveAudioClip*> (clip);
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (ac->getAudioFile().getFile()));
    float printDb = -999.0f;

    if (r != nullptr)
    {
        juce::AudioBuffer<float> b ((int) r->numChannels, (int) r->lengthInSamples);
        r->read (&b, 0, b.getNumSamples(), 0, true, true);
        printDb = juce::Decibels::gainToDecibels (b.getRMSLevel (0, 0, b.getNumSamples()), -150.0f);
    }

    report << "take: " << ac->getAudioFile().getFile().getFileName() << ", " << juce::String (ac->getPosition().getLength().inSeconds(), 2) << " s at "
           << juce::String (ac->getPosition().getStart().inSeconds(), 2) << " s on \"" << ac->getTrack()->getName() << "\" (muted: "
           << (dynamic_cast<te::AudioTrack*> (ac->getTrack())->isMuted (false) ? "yes" : "no") << "); its level " << juce::String (printDb, 2) << " dB" << juce::newLine;

    const auto after = renderRmsDb (folder.getChildFile ("print-after.wav"));
    report << "the mix with the print in the session: " << juce::String (after, 2) << " dB (" << (std::abs (after - mix) < 0.05f ? "unchanged" : "CHANGED") << ")" << juce::newLine;
    return report;
}
}
