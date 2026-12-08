#include "ClipProcess.h"
#include "SessionFiles.h"

namespace ClipProcess
{
void setReversed (te::AudioClipBase& clip, bool reversed)
{
    clip.edit.getUndoManager().beginNewTransaction (reversed ? "Reverse Clip" : "Unreverse Clip");
    clip.setIsReversed (reversed);
}

float peakDb (te::AudioClipBase& clip)
{
    auto& fm = clip.edit.engine.getAudioFileFormatManager().readFormatManager;
    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (clip.getAudioFile().getFile()));

    if (reader == nullptr)
        return -100.0f;

    const auto pos = clip.getPosition();
    const double speed = clip.getSpeedRatio() > 0.0 ? clip.getSpeedRatio() : 1.0;
    const auto start = (juce::int64) (pos.getOffset().inSeconds() * speed * reader->sampleRate);
    const auto length = (juce::int64) (pos.getLength().inSeconds() * speed * reader->sampleRate);

    juce::Range<float> ranges[8];
    const int channels = juce::jmin (8, (int) reader->numChannels);
    reader->readMaxLevels (start, juce::jmin (length, reader->lengthInSamples - start), ranges, channels);
    float peak = 0.0f;

    for (int ch = 0; ch < channels; ++ch)
        peak = juce::jmax (peak, std::abs (ranges[ch].getStart()), std::abs (ranges[ch].getEnd()));

    return juce::Decibels::gainToDecibels (peak, -100.0f);
}

void normalize (te::AudioClipBase& clip, float targetDb)
{
    const auto peak = peakDb (clip);

    if (peak <= -99.0f)
        return;

    clip.edit.getUndoManager().beginNewTransaction ("Normalize Clip");
    clip.setGainDB (juce::jlimit (-100.0f, 40.0f, targetDb - peak));
}

void setGainDb (te::AudioClipBase& clip, float db)
{
    clip.edit.getUndoManager().beginNewTransaction ("Clip Gain");
    clip.setGainDB (juce::jlimit (-100.0f, 40.0f, db));
}

// Pitch and stretch need the clip played through a time-stretcher.
static void useStretcher (te::AudioClipBase& clip)
{
    if (clip.getTimeStretchMode() == te::TimeStretcher::disabled)
        clip.setTimeStretchMode (te::TimeStretcher::defaultMode);
}

void transpose (te::AudioClipBase& clip, float semitones, bool ownUndoStep)
{
    if (ownUndoStep)
        clip.edit.getUndoManager().beginNewTransaction ("Transpose Clip");

    useStretcher (clip);
    clip.setAutoPitch (false);
    clip.setPitchChange (semitones);
}

void stretchTo (te::AudioClipBase& clip, te::TimeDuration newLength)
{
    const auto old = clip.getPosition().getLength();

    if (newLength.inSeconds() < 0.01 || old.inSeconds() < 0.01)
        return;

    clip.edit.getUndoManager().beginNewTransaction ("Stretch Clip");
    useStretcher (clip);
    clip.setAutoTempo (false);
    clip.setSpeedRatio (clip.getSpeedRatio() * old.inSeconds() / newLength.inSeconds());
    clip.setLength (newLength, true);
}

te::TimePosition nearestZeroCrossing (te::Clip& clip, te::TimePosition t, double window)
{
    auto* ac = dynamic_cast<te::AudioClipBase*> (&clip);

    if (ac == nullptr || ac->getIsReversed())
        return t;

    auto& fm = clip.edit.engine.getAudioFileFormatManager().readFormatManager;
    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (ac->getAudioFile().getFile()));

    if (reader == nullptr)
        return t;

    const auto pos = clip.getPosition();
    const double speed = ac->getSpeedRatio() > 0.0 ? ac->getSpeedRatio() : 1.0;
    const double fileTime = pos.getOffset().inSeconds() + (t - pos.getStart()).inSeconds() * speed;
    const int half = (int) (window * reader->sampleRate);
    const auto centre = (juce::int64) std::llround (fileTime * reader->sampleRate);
    juce::AudioBuffer<float> audio ((int) reader->numChannels, half * 2 + 1);
    reader->read (&audio, 0, audio.getNumSamples(), centre - half, true, true);

    auto mono = [&audio] (int i)
    {
        float v = 0.0f;

        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            v += audio.getSample (ch, i);

        return v;
    };

    // The nearest sign change either side of the centre.
    for (int d = 0; d < half; ++d)
        for (int i : { half + d, half - d - 1 })
            if (i >= 0 && i + 1 < audio.getNumSamples() && (mono (i) <= 0.0f) != (mono (i + 1) <= 0.0f))
            {
                const int best = std::abs (mono (i)) <= std::abs (mono (i + 1)) ? i : i + 1;
                const double moved = (best - half) / reader->sampleRate / speed;
                const auto snapped = t + te::TimeDuration::fromSeconds (moved);
                return snapped > pos.getStart() && snapped < pos.getEnd() ? snapped : t;
            }

    return t;
}

//==============================================================================
static bool needsProxy (te::AudioClipBase& clip)
{
    return clip.canUseProxy() && (clip.getIsReversed() || std::abs (clip.getPitchChange()) > 0.001f || std::abs (clip.getSpeedRatio() - 1.0) > 1.0e-6);
}

bool proxiesReady (te::Edit& edit)
{
    if (edit.engine.getRenderManager().getNumJobs() > 0)
        return false;

    for (auto* t : te::getAudioTracks (edit))
        for (auto* c : t->getClips())
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (c); ac != nullptr && needsProxy (*ac))
                if (auto f = ac->getPlaybackFile().getFile(); ! f.existsAsFile() || f.getSize() < 64)
                    return false;

    return true;
}

void whenProxiesReady (te::Edit& edit, std::function<void()> then, int timeoutMs)
{
    for (auto* t : te::getAudioTracks (edit))
        for (auto* c : t->getClips())
            if (auto* ac = dynamic_cast<te::AudioClipBase*> (c); ac != nullptr && needsProxy (*ac))
                ac->beginRenderingNewProxyIfNeeded();

    struct Waiter : private juce::Timer
    {
        Waiter (te::Edit& e, std::function<void()> f, int timeout) : edit (e), then (std::move (f)), deadline (juce::Time::getMillisecondCounter() + (juce::uint32) timeout)
        {
            startTimer (100);
        }

        void timerCallback() override
        {
            if (! proxiesReady (edit) && juce::Time::getMillisecondCounter() < deadline)
                return;

            stopTimer();
            auto f = std::move (then);
            delete this;
            f();
        }

        te::Edit& edit;
        std::function<void()> then;
        juce::uint32 deadline;
    };

    if (proxiesReady (edit))
        then();
    else
        new Waiter (edit, std::move (then), timeoutMs);
}

//==============================================================================
static void askNumber (const juce::String& title, const juce::String& message, const juce::String& initial,
                       std::function<void (const juce::String&)> onOk)
{
    auto* w = new juce::AlertWindow (title, message, juce::MessageBoxIconType::NoIcon);
    w->addTextEditor ("v", initial);
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, onOk] (int r)
    {
        if (r == 1)
            onOk (w->getTextEditorContents ("v").trim());
    }), true);
}

void askGain (te::AudioClipBase& clip)
{
    te::Clip::Ptr cp (&clip);
    askNumber ("Clip Gain - " + clip.getName(), "The clip's gain in dB (-100 to +40; the clip's peak is "
                   + juce::String (peakDb (clip) + clip.getGainDB(), 1) + " dB now).",
               juce::String (clip.getGainDB(), 1), [cp] (const juce::String& text)
    {
        if (auto* ac = dynamic_cast<te::AudioClipBase*> (cp.get()))
            setGainDb (*ac, text.getFloatValue());
    });
}

void askTranspose (te::AudioClipBase& clip)
{
    te::Clip::Ptr cp (&clip);
    askNumber ("Transpose - " + clip.getName(), "Semitones (-48 to +48), with cents after a dot if you like: \"-2\", \"7\", \"0.25\" for +25 cents. "
                   "The timing stays as it is.",
               juce::String (clip.getPitchChange(), 2), [cp] (const juce::String& text)
    {
        if (auto* ac = dynamic_cast<te::AudioClipBase*> (cp.get()))
            transpose (*ac, juce::jlimit (-48.0f, 48.0f, text.getFloatValue()));
    });
}

void askStretch (te::AudioClipBase& clip)
{
    te::Clip::Ptr cp (&clip);
    askNumber ("Stretch - " + clip.getName(), "New length as a percentage of now (200 = twice as long, 50 = half), pitch kept.", "100",
               [cp] (const juce::String& text)
    {
        if (auto* ac = dynamic_cast<te::AudioClipBase*> (cp.get()); ac != nullptr && text.getDoubleValue() > 0.0)
            stretchTo (*ac, ac->getPosition().getLength() * (text.getDoubleValue() / 100.0));
    });
}

bool readAudio (te::AudioClipBase& clip, juce::AudioBuffer<float>& audio, double& rate)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();

    if (std::unique_ptr<juce::AudioFormatReader> reader { formats.createReaderFor (clip.getSourceFileReference().getFile()) })
    {
        rate = reader->sampleRate;
        const auto start = (juce::int64) (clip.getPosition().getOffset().inSeconds() * rate);
        const auto length = juce::jmin ((juce::int64) (clip.getPosition().getLength().inSeconds() * rate), reader->lengthInSamples - start);
        audio.setSize ((int) reader->numChannels, (int) juce::jmax ((juce::int64) 1, length));
        reader->read (&audio, 0, audio.getNumSamples(), start, true, true);
        return true;
    }

    return false;
}

juce::String replaceAudio (te::AudioClipBase& clip, const juce::AudioBuffer<float>& audio, double rate,
                           const juce::String& suffix, const juce::String& undoName)
{
    auto& edit = clip.edit;
    auto sessionFile = edit.editFileRetriever ? edit.editFileRetriever() : juce::File();
    auto source = clip.getSourceFileReference().getFile();
    auto folder = sessionFile != juce::File() ? SessionFiles::getAudioFolder (sessionFile) : source.getParentDirectory();
    folder.createDirectory();
    const auto tag = " (" + suffix + ")";
    auto dest = folder.getNonexistentChildFile (source.getFileNameWithoutExtension() + tag, ".wav", false);

    {
        std::unique_ptr<juce::OutputStream> stream (dest.createOutputStream().release());
        auto options = juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (audio.getNumChannels()).withBitsPerSample (24);
        auto writer = stream != nullptr ? juce::WavAudioFormat().createWriterFor (stream, options) : nullptr;

        if (writer == nullptr || ! writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()))
            return "Couldn't write " + dest.getFullPathName();
    }

    edit.getUndoManager().beginNewTransaction (undoName);
    const auto position = clip.getPosition();
    clip.getSourceFileReference().setToFile (dest, te::SourceFileReference::PathStyle::alwaysAbsolute, false);
    clip.setPosition ({ position.time, te::TimeDuration() });
    clip.setName (clip.getName().upToFirstOccurrenceOf (tag, false, false) + tag);
    return {};
}

void addMenuItems (juce::PopupMenu& menu, te::AudioClipBase& clip, te::TimeRange selection)
{
    te::Clip::Ptr cp (&clip);
    auto with = [cp] (std::function<void (te::AudioClipBase&)> f)
    {
        return [cp, f] { if (auto* ac = dynamic_cast<te::AudioClipBase*> (cp.get())) f (*ac); };
    };

    juce::PopupMenu process;
    process.addItem ("Reverse", true, clip.getIsReversed(), with ([] (te::AudioClipBase& c) { setReversed (c, ! c.getIsReversed()); }));
    process.addItem ("Normalize (loudest peak to -0.1 dB)", with ([] (te::AudioClipBase& c) { normalize (c, -0.1f); }));
    process.addItem ("Normalize to -6 dB", with ([] (te::AudioClipBase& c) { normalize (c, -6.0f); }));
    process.addItem ("Clip Gain... (" + juce::String (clip.getGainDB(), 1) + " dB)", with ([] (te::AudioClipBase& c) { askGain (c); }));
    process.addSeparator();
    process.addItem ("Transpose..." + (std::abs (clip.getPitchChange()) > 0.001f ? " (" + juce::String (clip.getPitchChange(), 2) + " st)" : juce::String()),
                     with ([] (te::AudioClipBase& c) { askTranspose (c); }));
    process.addItem ("Stretch to Time Selection (" + juce::String (selection.getLength().inSeconds(), 2) + " s)",
                     selection.getLength().inSeconds() > 0.01, false,
                     with ([selection] (te::AudioClipBase& c) { stretchTo (c, selection.getLength()); }));
    process.addItem ("Stretch by Percentage...", with ([] (te::AudioClipBase& c) { askStretch (c); }));
    menu.addSubMenu ("Process (reverse, normalize, gain, transpose, stretch)", process);
}
}
