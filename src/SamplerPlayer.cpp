#include "SamplerPlayer.h"
#include "ui/HardwareStyle.h"
#include "PitchDetect.h"
#include "ParamKnob.h"
#include <map>

const char* SamplerPlayer::xmlTypeName = "tonematicSampler";

namespace
{
    // Middle C (60) = C3, as in the MIDI editor (and PT).
    juce::String noteName (int midi)   { return juce::MidiMessage::getMidiNoteName (midi, true, true, 3); }

    juce::String seconds (float v)   { return v < 1.0f ? juce::String (juce::roundToInt (v * 1000.0f)) + " ms" : juce::String (v, 2) + " s"; }
    juce::String percent (float v)   { return juce::String (juce::roundToInt (v * 100.0f)) + "%"; }
    juce::String onOff (float v)     { return v >= 0.5f ? "On" : "Off"; }

    juce::NormalisableRange<float> skewed (float lo, float hi, float mid)
    {
        juce::NormalisableRange<float> r (lo, hi);
        r.setSkewForCentre (mid);
        return r;
    }

    // 4-point Hermite between frames i and i+1 of one channel.
    inline float hermite (const float* d, int len, double pos)
    {
        const int i = (int) pos;
        const float t = (float) (pos - i);
        auto at = [d, len] (int k) { return d[juce::jlimit (0, len - 1, k)]; };
        const float y0 = at (i - 1), y1 = at (i), y2 = at (i + 1), y3 = at (i + 2);
        const float c1 = 0.5f * (y2 - y0);
        const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
        const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * t + c2) * t + c1) * t + y1;
    }

    std::vector<float> peaksOf (const juce::AudioBuffer<float>& audio)
    {
        std::vector<float> peaks;
        const int len = audio.getNumSamples();

        for (int i = 0; i < len; i += 512)
        {
            float peak = 0.0f;
            for (int ch = 0; ch < audio.getNumChannels(); ++ch)
                peak = juce::jmax (peak, audio.getMagnitude (ch, i, juce::jmin (512, len - i)));
            peaks.push_back (peak);
        }

        return peaks;
    }

    //==============================================================================
    // A minimal SFZ reader: <control> <global> <group> <region> headers, the
    // opcodes that place and play samples, // and /* */ comments. Unknown
    // opcodes are ignored; #define/#include aren't followed.
    struct SfzRegion
    {
        std::map<juce::String, juce::String> opcodes;
    };

    // "c4" / "C#3" / "60" -> a MIDI note (SFZ's middle C is c4 = 60).
    int sfzNote (const juce::String& v)
    {
        auto t = v.trim().toLowerCase();

        if (t.isEmpty())
            return -1;

        if (juce::CharacterFunctions::isDigit (t[0]) || t[0] == '-')
            return t.getIntValue();

        static const int base[] = { 9, 11, 0, 2, 4, 5, 7 };   // a b c d e f g
        if (t[0] < 'a' || t[0] > 'g')
            return -1;

        int note = base[t[0] - 'a'], i = 1;
        if (t[i] == '#') { ++note; ++i; }
        else if (t[i] == 'b') { --note; ++i; }

        return juce::jlimit (0, 127, note + 12 * (t.substring (i).getIntValue() + 1));
    }

    juce::Array<SfzRegion> parseSfz (juce::String text)
    {
        // Comments out.
        juce::String clean;
        for (int i = 0; i < text.length();)
        {
            if (text[i] == '/' && text[i + 1] == '/')
            {
                while (i < text.length() && text[i] != '\n') ++i;
            }
            else if (text[i] == '/' && text[i + 1] == '*')
            {
                auto end = text.indexOf (i + 2, "*/");
                i = end < 0 ? text.length() : end + 2;
            }
            else
            {
                clean << juce::String::charToString (text[i]);
                ++i;
            }
        }

        juce::Array<SfzRegion> regions;
        std::map<juce::String, juce::String> control, global, group, current;
        juce::String section;
        bool inRegion = false;

        auto flush = [&]
        {
            if (inRegion)
            {
                SfzRegion r;
                r.opcodes = global;
                for (auto& [k, v] : group) r.opcodes[k] = v;
                for (auto& [k, v] : current) r.opcodes[k] = v;
                if (control.count ("default_path")) r.opcodes["default_path"] = control["default_path"];
                regions.add (r);
            }

            current.clear();
            inRegion = false;
        };

        auto isOpcodeStart = [&clean] (int i)
        {
            // "word=" preceded by whitespace (or the start).
            if (i > 0 && ! juce::CharacterFunctions::isWhitespace (clean[i - 1]))
                return false;

            int j = i;
            while (j < clean.length() && (juce::CharacterFunctions::isLetterOrDigit (clean[j]) || clean[j] == '_'))
                ++j;

            return j > i && j < clean.length() && clean[j] == '=';
        };

        for (int i = 0; i < clean.length();)
        {
            const auto c = clean[i];

            if (juce::CharacterFunctions::isWhitespace (c)) { ++i; continue; }

            if (c == '<')
            {
                auto end = clean.indexOfChar (i, '>');
                if (end < 0) break;
                flush();
                section = clean.substring (i + 1, end).trim().toLowerCase();
                if (section == "group" || section == "master") group.clear();
                if (section == "global") global.clear();
                inRegion = section == "region";
                i = end + 1;
                continue;
            }

            if (isOpcodeStart (i))
            {
                auto eq = clean.indexOfChar (i, '=');
                auto key = clean.substring (i, eq).trim().toLowerCase();
                int j = eq + 1;

                // The value runs to the next opcode, header or line end (sample paths can have spaces).
                while (j < clean.length() && clean[j] != '\n' && clean[j] != '\r' && clean[j] != '<' && ! isOpcodeStart (j))
                    ++j;

                auto value = clean.substring (eq + 1, j).trim();

                auto& target = section == "region" ? current : section == "group" || section == "master" ? group
                             : section == "global" ? global : control;
                target[key] = value;
                i = j;
                continue;
            }

            ++i;   // stray text
        }

        flush();
        return regions;
    }

    std::shared_ptr<juce::AudioBuffer<float>> readAudio (juce::AudioFormatManager& formats, const juce::File& f, double& rate, juce::String& error)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (f));

        if (reader == nullptr)
        {
            error = "Couldn't read " + f.getFullPathName() + " as audio.";
            return {};
        }

        if (reader->lengthInSamples <= 0 || reader->lengthInSamples > (juce::int64) (reader->sampleRate * 600.0))
        {
            error = f.getFileName() + " is empty or longer than 10 minutes.";
            return {};
        }

        auto audio = std::make_shared<juce::AudioBuffer<float>> (juce::jlimit (1, 2, (int) reader->numChannels), (int) reader->lengthInSamples);
        reader->read (audio.get(), 0, (int) reader->lengthInSamples, 0, true, audio->getNumChannels() > 1);
        rate = reader->sampleRate;
        return audio;
    }
}

//==============================================================================
struct SamplerPlayer::Voice
{
    bool active = false;
    int note = -1;
    int zoneIndex = -1;
    float level = 1.0f, gainL = 1.0f, gainR = 1.0f;
    double pos = 0.0;          // in play order (reversed samples count from the end)
    double increment = 1.0;
    bool oneShot = false;
    juce::uint32 age = 0;
    juce::ADSR env;
    float ic1[2] {}, ic2[2] {};
};

//==============================================================================
SamplerPlayer::SamplerPlayer (te::PluginCreationInfo info) : Plugin (info)
{
    for (auto& p : voicePositions) p = -1.0f;
    for (auto& z : voiceZones) z = -1;

    root      = makeParam ("root", "Root Note", { 0.0f, 127.0f, 1.0f }, 60.0f, [] (float v) { return noteName (juce::roundToInt (v)); });
    tune      = makeParam ("tune", "Tune", { -24.0f, 24.0f, 1.0f }, 0.0f, [] (float v) { return (v > 0 ? "+" : "") + juce::String (juce::roundToInt (v)) + " st"; });
    fine      = makeParam ("fine", "Fine", { -100.0f, 100.0f, 1.0f }, 0.0f, [] (float v) { return (v > 0 ? "+" : "") + juce::String (juce::roundToInt (v)) + " ct"; });
    gain      = makeParam ("gain", "Gain", { -36.0f, 12.0f }, 0.0f, [] (float v) { return juce::String (v, 1) + " dB"; });
    velocity  = makeParam ("velocity", "Velocity", { 0.0f, 1.0f }, 0.7f, percent);
    attack    = makeParam ("attack", "Attack", skewed (0.0f, 5.0f, 0.3f), 0.002f, seconds);
    decay     = makeParam ("decay", "Decay", skewed (0.0f, 5.0f, 0.5f), 0.3f, seconds);
    sustain   = makeParam ("sustain", "Sustain", { 0.0f, 1.0f }, 1.0f, percent);
    release   = makeParam ("release", "Release", skewed (0.0f, 10.0f, 0.8f), 0.15f, seconds);
    start     = makeParam ("start", "Start", { 0.0f, 0.99f }, 0.0f, percent);
    loopOn    = makeParam ("loop", "Loop", { 0.0f, 1.0f, 1.0f }, 0.0f, onOff);
    loopStart = makeParam ("loopStart", "Loop Start", { 0.0f, 0.99f }, 0.0f, percent);
    loopEnd   = makeParam ("loopEnd", "Loop End", { 0.01f, 1.0f }, 1.0f, percent);
    oneShot   = makeParam ("oneShot", "One-Shot", { 0.0f, 1.0f, 1.0f }, 0.0f, onOff);
    reverse   = makeParam ("reverse", "Reverse", { 0.0f, 1.0f, 1.0f }, 0.0f, onOff);
    cutoff    = makeParam ("cutoff", "Cutoff", skewed (40.0f, 20000.0f, 1500.0f), 20000.0f,
                           [] (float v) { return v >= 1000.0f ? juce::String (v / 1000.0f, 1) + " kHz" : juce::String (juce::roundToInt (v)) + " Hz"; });
    resonance = makeParam ("resonance", "Resonance", { 0.0f, 1.0f }, 0.1f, percent);

    for (int i = 0; i < maxVoices; ++i)
        voices.push_back (std::make_unique<Voice>());

    if (auto f = getFile(); f.existsAsFile())
        loadFile (f, false);
}

SamplerPlayer::~SamplerPlayer()
{
    notifyListenersOfDeletion();

    for (auto* p : getAutomatableParameters())
        p->detachFromCurrentValue();
}

te::AutomatableParameter::Ptr SamplerPlayer::makeParam (const juce::String& id, const juce::String& name, juce::NormalisableRange<float> range,
                                                        float defaultValue, std::function<juce::String (float)> toText)
{
    auto* value = values.add (new juce::CachedValue<float>());
    value->referTo (state, id, getUndoManager(), defaultValue);

    auto p = addParam (id, name, range, std::move (toText), [] (const juce::String& s) { return s.getFloatValue(); });
    p->attachToCurrentValue (*value);
    return p;
}

void SamplerPlayer::restorePluginStateFromValueTree (const juce::ValueTree& v)
{
    for (auto* p : getAutomatableParameters())
        if (v.hasProperty (p->paramID))
            p->setParameter ((float) v[p->paramID], juce::dontSendNotification);

    if (auto path = v["file"].toString(); path.isNotEmpty() && juce::File (path) != getFile())
        loadFile (juce::File (path), false);
}

juce::File SamplerPlayer::getFile() const
{
    auto path = state["file"].toString();
    return path.isNotEmpty() ? juce::File (path) : juce::File();
}

std::shared_ptr<const SamplerPlayer::Sample> SamplerPlayer::getSample() const
{
    const juce::SpinLock::ScopedLockType sl (sampleLock);
    return sample;
}

juce::String SamplerPlayer::loadFile (const juce::File& file, bool detectRoot)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    auto s = std::make_shared<Sample>();
    s->file = file;

    if (file.hasFileExtension ("sfz"))
    {
        auto regions = parseSfz (file.loadFileAsString());

        if (regions.isEmpty())
            return file.getFileName() + " has no <region> to play.";

        std::map<juce::String, std::pair<std::shared_ptr<juce::AudioBuffer<float>>, double>> loaded;
        juce::int64 totalBytes = 0;
        juce::StringArray problems;

        for (auto& region : regions)
        {
            auto& o = region.opcodes;
            auto get = [&o] (const char* k, const juce::String& fallback = {}) { auto it = o.find (k); return it != o.end() ? it->second : fallback; };

            if (get ("trigger", "attack") != "attack" || get ("sample").isEmpty() || get ("sample").startsWithChar ('*'))
                continue;   // release triggers and generated waveforms aren't played

            auto path = (get ("default_path") + get ("sample")).replaceCharacter ('\\', '/');
            auto sampleFile = file.getParentDirectory().getChildFile (path);
            auto& entry = loaded[sampleFile.getFullPathName()];

            if (entry.first == nullptr)
            {
                juce::String error;
                entry.first = readAudio (formats, sampleFile, entry.second, error);

                if (entry.first == nullptr)
                {
                    problems.addIfNotAlreadyThere (error);
                    continue;
                }

                totalBytes += (juce::int64) entry.first->getNumSamples() * entry.first->getNumChannels() * (juce::int64) sizeof (float);

                if (totalBytes > ((juce::int64) 3 << 30))
                    return file.getFileName() + " needs more than 3 GB of memory -- too big to load whole.";
            }

            Zone z;
            z.audio = entry.first;
            z.rate = entry.second;
            z.name = sampleFile.getFileNameWithoutExtension();

            if (auto k = sfzNote (get ("key")); k >= 0)
                z.loKey = z.hiKey = z.centre = k;

            if (auto v = sfzNote (get ("lokey")); v >= 0) z.loKey = v;
            if (auto v = sfzNote (get ("hikey")); v >= 0) z.hiKey = v;
            if (auto v = sfzNote (get ("pitch_keycenter")); v >= 0) z.centre = v;
            if (z.centre < 0) z.centre = 60;   // SFZ's default

            z.loVel = get ("lovel", "0").getIntValue();
            z.hiVel = get ("hivel", "127").getIntValue();
            z.gainDb = get ("volume", "0").getFloatValue();
            z.tuneCents = get ("tune", "0").getFloatValue() + 100.0f * get ("transpose", "0").getFloatValue();
            z.pan = juce::jlimit (-1.0f, 1.0f, get ("pan", "0").getFloatValue() / 100.0f);

            const auto mode = get ("loop_mode", get ("loopmode"));
            z.loopStart = get ("loop_start", get ("loopstart", "-1")).getIntValue();
            z.loopEnd = get ("loop_end", get ("loopend", "-1")).getIntValue();
            z.loops = (mode == "loop_continuous" || mode == "loop_sustain") && z.loopEnd > z.loopStart && z.loopStart >= 0;
            z.oneShot = mode == "one_shot";
            z.seqLength = juce::jmax (1, get ("seq_length", "1").getIntValue());
            z.seqPosition = juce::jlimit (1, z.seqLength, get ("seq_position", "1").getIntValue());
            z.loRand = get ("lorand", "0").getFloatValue();
            z.hiRand = get ("hirand", "1").getFloatValue();
            s->zones.push_back (std::move (z));
        }

        if (s->zones.empty())
            return "Nothing in " + file.getFileName() + " could be loaded.\n" + problems.joinIntoString ("\n");

        // Peaks once per sample file (zones can share one).
        std::map<const juce::AudioBuffer<float>*, std::vector<float>> peaks;
        for (auto& z : s->zones)
        {
            auto& p = peaks[z.audio.get()];
            if (p.empty()) p = peaksOf (*z.audio);
            z.peaks = p;
        }

        s->multi = true;
    }
    else
    {
        Zone z;
        juce::String error;
        z.audio = readAudio (formats, file, z.rate, error);

        if (z.audio == nullptr)
            return error;

        z.name = file.getFileNameWithoutExtension();
        z.peaks = peaksOf (*z.audio);
        const auto& audio = *z.audio;
        const int len = audio.getNumSamples();

        // The root from the sample's pitch: 4096 frames from its loudest stretch.
        if (len >= 4096)
        {
            int best = 0;
            float bestPeak = 0.0f;

            for (size_t i = 0; i + 8 < z.peaks.size(); ++i)
                if (z.peaks[i] > bestPeak)
                {
                    bestPeak = z.peaks[i];
                    best = (int) i * 512;
                }

            best = juce::jlimit (0, len - 4096, best + 1024);   // just past the attack
            std::vector<float> mono (4096);

            for (int i = 0; i < 4096; ++i)
            {
                float sum = 0.0f;
                for (int ch = 0; ch < audio.getNumChannels(); ++ch)
                    sum += audio.getSample (ch, best + i);
                mono[(size_t) i] = sum;
            }

            PitchDetector detector;
            detector.prepare (4096);

            if (auto hz = detector.detect (mono.data(), 4096, z.rate, 30.0f, 2000.0f, 0.12f); hz > 0.0f)
            {
                const int midi = juce::roundToInt (69.0 + 12.0 * std::log2 (hz / 440.0));
                s->detectedRoot = noteName (midi);

                if (detectRoot)
                    root->setParameter ((float) juce::jlimit (0, 127, midi), juce::sendNotification);
            }
        }

        s->zones.push_back (std::move (z));
    }

    state.setProperty ("file", file.getFullPathName(), nullptr);
    shownZone = 0;

    std::shared_ptr<const Sample> old;

    {
        const juce::SpinLock::ScopedLockType sl (sampleLock);
        old = std::exchange (sample, std::move (s));
    }

    // The audio thread may hold the old sound for the rest of a block; if it let
    // go last, a whole kit would be freed there. Held here a moment instead.
    if (old != nullptr)
        juce::Timer::callAfterDelay (1000, [old] {});

    return {};
}

//==============================================================================
void SamplerPlayer::initialise (const te::PluginInitialisationInfo& info)
{
    outputRate = info.sampleRate;
    reset();
}

void SamplerPlayer::reset()
{
    for (int i = 0; i < maxVoices; ++i)
    {
        voices[(size_t) i]->active = false;
        voicePositions[(size_t) i] = -1.0f;
        voiceZones[(size_t) i] = -1;
    }
}

void SamplerPlayer::startNote (const Sample& s, int note, float vel)
{
    static juce::uint32 counter = 0;
    const int vel127 = juce::roundToInt (vel * 127.0f);
    const float rnd = random.nextFloat();
    const int rr = roundRobin[note]++;

    for (int zi = 0; zi < (int) s.zones.size(); ++zi)
    {
        const auto& z = s.zones[(size_t) zi];

        if (note < z.loKey || note > z.hiKey || vel127 < z.loVel || vel127 > z.hiVel
             || rnd < z.loRand || rnd >= z.hiRand || (rr % z.seqLength) + 1 != z.seqPosition || z.length() < 2)
            continue;

        Voice* v = nullptr;

        for (auto& candidate : voices)
            if (! candidate->active) { v = candidate.get(); break; }

        if (v == nullptr)   // all busy: take over the oldest
            for (auto& candidate : voices)
                if (v == nullptr || candidate->age < v->age)
                    v = candidate.get();

        const int len = z.length();
        const double centre = z.centre >= 0 ? (double) z.centre : (double) root->getCurrentValue();
        const double semis = note - centre + tune->getCurrentValue() + (fine->getCurrentValue() + z.tuneCents) / 100.0;

        v->active = true;
        v->note = note;
        v->zoneIndex = zi;
        v->age = ++counter;
        v->pos = s.multi ? 0.0 : start->getCurrentValue() * (len - 1);
        v->increment = z.rate / outputRate * std::pow (2.0, semis / 12.0);
        v->level = juce::jmap (velocity->getCurrentValue(), 1.0f, vel) * juce::Decibels::decibelsToGain (z.gainDb);
        v->gainL = z.pan > 0.0f ? 1.0f - z.pan : 1.0f;
        v->gainR = z.pan < 0.0f ? 1.0f + z.pan : 1.0f;
        v->oneShot = z.oneShot;
        v->ic1[0] = v->ic1[1] = v->ic2[0] = v->ic2[1] = 0.0f;
        v->env.setSampleRate (outputRate);
        v->env.setParameters ({ attack->getCurrentValue(), decay->getCurrentValue(), sustain->getCurrentValue(), release->getCurrentValue() });
        v->env.reset();
        v->env.noteOn();
        shownZone = zi;
    }
}

void SamplerPlayer::stopNote (int note)
{
    if (oneShot->getCurrentValue() >= 0.5f)
        return;

    for (auto& v : voices)
        if (v->active && v->note == note && ! v->oneShot)
            v->env.noteOff();
}

void SamplerPlayer::applyToBuffer (const te::PluginRenderContext& fc)
{
    if (fc.destBuffer == nullptr)
        return;

    auto& out = *fc.destBuffer;
    out.clear (fc.bufferStartSample, fc.bufferNumSamples);

    std::shared_ptr<const Sample> s;
    {
        const juce::SpinLock::ScopedTryLockType sl (sampleLock);
        if (! sl.isLocked())
            return;
        s = sample;
    }

    // A newly loaded sound: the old voices' zones are gone.
    if (s.get() != playing)
    {
        for (auto& v : voices)
            v->active = false;

        playing = s.get();
    }

    // Render up to each MIDI event, then apply it.
    int rendered = 0;

    auto renderTo = [&] (int end)
    {
        if (s == nullptr || end <= rendered)
        {
            rendered = juce::jmax (rendered, end);
            return;
        }

        const bool rev = ! s->multi && reverse->getCurrentValue() >= 0.5f;
        const bool loopKnob = ! s->multi && loopOn->getCurrentValue() >= 0.5f && oneShot->getCurrentValue() < 0.5f;
        const float gainLin = juce::Decibels::decibelsToGain (gain->getCurrentValue());
        const float fc_ = juce::jmin (cutoff->getCurrentValue(), (float) outputRate * 0.45f);
        const bool filtering = fc_ < 19000.0f;
        const float g = std::tan (juce::MathConstants<float>::pi * fc_ / (float) outputRate);
        const float k = 2.0f - 1.9f * resonance->getCurrentValue();
        const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
        const int outChans = juce::jmin (2, out.getNumChannels());

        for (auto& v : voices)
        {
            if (! v->active)
                continue;

            const auto& z = s->zones[(size_t) v->zoneIndex];
            const auto& audio = *z.audio;
            const int len = audio.getNumSamples();
            const int chans = audio.getNumChannels();
            bool looping = loopKnob;
            double ls = loopStart->getCurrentValue() * (len - 1);
            double le = juce::jmax (ls + 64.0, (double) loopEnd->getCurrentValue() * (len - 1));

            if (s->multi)
            {
                looping = z.loops && v->env.isActive();
                ls = z.loopStart;
                le = juce::jmin ((double) len - 1, (double) z.loopEnd + 1.0);
            }

            const float panGain[2] = { v->gainL, v->gainR };

            for (int i = rendered; i < end; ++i)
            {
                if (looping && v->pos >= le && le - ls > 1.0)
                    v->pos -= (le - ls);

                if (v->pos >= len - 1)
                {
                    v->active = false;
                    break;
                }

                const float e = v->env.getNextSample();

                if (! v->env.isActive())
                {
                    v->active = false;
                    break;
                }

                const double frame = rev ? (len - 1) - v->pos : v->pos;

                for (int ch = 0; ch < outChans; ++ch)
                {
                    float x = hermite (audio.getReadPointer (juce::jmin (ch, chans - 1)), len, frame);

                    if (filtering)
                    {
                        const float v3 = x - v->ic2[ch];
                        const float v1 = a1 * v->ic1[ch] + a2 * v3;
                        const float v2 = v->ic2[ch] + a2 * v->ic1[ch] + a3 * v3;
                        v->ic1[ch] = 2.0f * v1 - v->ic1[ch];
                        v->ic2[ch] = 2.0f * v2 - v->ic2[ch];
                        x = v2;
                    }

                    out.addSample (ch, fc.bufferStartSample + i, x * e * v->level * gainLin * panGain[ch]);
                }

                v->pos += v->increment;
            }
        }

        rendered = end;
    };

    if (fc.bufferForMidiMessages != nullptr)
    {
        if (fc.bufferForMidiMessages->isAllNotesOff)
            for (auto& v : voices)
                if (v->active)
                    v->env.noteOff();

        for (auto& m : *fc.bufferForMidiMessages)
        {
            renderTo (juce::jlimit (0, fc.bufferNumSamples, juce::roundToInt (m.getTimeStamp() * outputRate)));

            if (m.isNoteOn() && s != nullptr)
                startNote (*s, m.getNoteNumber(), m.getFloatVelocity());
            else if (m.isNoteOff())
                stopNote (m.getNoteNumber());
            else if (m.isAllNotesOff() || m.isAllSoundOff())
                for (auto& v : voices)
                    if (v->active)
                        v->env.noteOff();
        }
    }

    renderTo (fc.bufferNumSamples);

    const bool rev = s != nullptr && ! s->multi && reverse->getCurrentValue() >= 0.5f;

    for (int i = 0; i < maxVoices; ++i)
    {
        auto& v = *voices[(size_t) i];
        const int len = v.active && s != nullptr ? juce::jmax (1, s->zones[(size_t) v.zoneIndex].length()) : 1;
        voicePositions[(size_t) i] = v.active ? (float) ((rev ? (len - 1) - v.pos : v.pos) / len) : -1.0f;
        voiceZones[(size_t) i] = v.active ? v.zoneIndex : -1;
    }
}

//==============================================================================
namespace
{
    const juce::Colour samplerAccent (0xff4fb3d9);

    class SamplerEditor : public te::Plugin::EditorComponent,
                          public juce::FileDragAndDropTarget,
                          private juce::Timer
    {
    public:
        explicit SamplerEditor (SamplerPlayer& p) : plugin (p)
        {
            const std::pair<te::AutomatableParameter*, const char*> knobs[] =
            {
                { plugin.root.get(), "ROOT" }, { plugin.tune.get(), "TUNE" }, { plugin.fine.get(), "FINE" },
                { plugin.gain.get(), "GAIN" }, { plugin.velocity.get(), "VELOCITY" },
                { plugin.attack.get(), "ATTACK" }, { plugin.decay.get(), "DECAY" }, { plugin.sustain.get(), "SUSTAIN" },
                { plugin.release.get(), "RELEASE" }, { plugin.cutoff.get(), "CUTOFF" }, { plugin.resonance.get(), "RESO" },
            };

            for (auto& [param, label] : knobs)
                addAndMakeVisible (paramKnobs.add (new ParamKnob (*param, label, samplerAccent, HardwareStyle::makeLook (HardwareStyle::Look::Finish::oxblood, HardwareStyle::Look::Knob::machined))));

            addAndMakeVisible (loadButton);
            loadButton.onClick = [this] { browse(); };

            for (auto& [button, param, tip] : { std::tuple { &loopButton, plugin.loopOn.get(), "Loop between the loop markers while the key is held" },
                                                std::tuple { &oneShotButton, plugin.oneShot.get(), "Play the whole sample whatever the note length (drums, hits)" },
                                                std::tuple { &reverseButton, plugin.reverse.get(), "Play the sample backwards" } })
            {
                button->setClickingTogglesState (true);
                button->setColour (juce::TextButton::buttonOnColourId, samplerAccent.darker (0.3f));
                button->setTooltip (tip);
                button->onClick = [button, param] { param->setParameter (button->getToggleState() ? 1.0f : 0.0f, juce::sendNotification); };
                addAndMakeVisible (button);
            }

            setSize (720, 400);
            startTimerHz (30);
        }

        bool allowWindowResizing() override                               { return false; }
        juce::ComponentBoundsConstrainer* getBoundsConstrainer() override { return nullptr; }

        void resized() override
        {
            auto r = getLocalBounds().reduced (12);
            auto top = r.removeFromTop (28);
            loadButton.setBounds (top.removeFromRight (110));
            top.removeFromRight (16);
            reverseButton.setBounds (top.removeFromRight (80));
            top.removeFromRight (6);
            oneShotButton.setBounds (top.removeFromRight (80));
            top.removeFromRight (6);
            loopButton.setBounds (top.removeFromRight (60));

            r.removeFromTop (10);
            auto knobArea = r.removeFromBottom (170);
            waveArea = r;

            auto row1 = knobArea.removeFromTop (84), row2 = knobArea.withTrimmedTop (2);
            const int w = row1.getWidth() / 6;

            for (int i = 0; i < paramKnobs.size(); ++i)
            {
                auto& row = i < 5 ? row1 : row2;
                paramKnobs[i]->setBounds (row.removeFromLeft (i == 5 ? w : w).reduced (4, 0));
            }
        }

        void paint (juce::Graphics& g) override
        {
            HardwareStyle::drawFaceplate (g, getLocalBounds(), HardwareStyle::makeLook (HardwareStyle::Look::Finish::oxblood, HardwareStyle::Look::Knob::machined));   // its own box
            auto s = plugin.getSample();

            g.setColour (PT::textPrimary);
            g.setFont (juce::FontOptions (16.0f, juce::Font::bold));
            auto title = getLocalBounds().reduced (12).removeFromTop (28).withTrimmedRight (380);
            g.drawText (s != nullptr ? s->file.getFileNameWithoutExtension() : juce::String ("No sample"), title, juce::Justification::centredLeft, true);

            auto wave = waveArea.toFloat();
            HardwareStyle::drawDisplayWindow (g, wave, juce::Colour (0xff0c0f0e));

            if (s == nullptr)
            {
                g.setColour (PT::textDimmed);
                g.setFont (juce::FontOptions (14.0f));
                g.drawText (plugin.getFile().getFullPathName().isNotEmpty() ? "Missing: " + plugin.getFile().getFullPathName()
                                                                             : "Drop a WAV, AIFF, FLAC, MP3 or an .sfz instrument here, or click Load Sample",
                            waveArea, juce::Justification::centred);
                return;
            }

            const bool multi = s->multi;
            const int shown = juce::jlimit (0, (int) s->zones.size() - 1, plugin.getShownZone());
            const auto& zone = s->zones[(size_t) shown];
            const bool rev = ! multi && plugin.reverse->getCurrentValue() >= 0.5f;
            const bool looping = multi ? zone.loops : plugin.loopOn->getCurrentValue() >= 0.5f && plugin.oneShot->getCurrentValue() < 0.5f;
            auto xOf = [&] (float frac) { return wave.getX() + wave.getWidth() * frac; };

            // Loop region.
            if (looping)
            {
                float a = multi ? (float) zone.loopStart / (float) zone.length() : plugin.loopStart->getCurrentValue();
                float b = multi ? (float) zone.loopEnd / (float) zone.length() : plugin.loopEnd->getCurrentValue();
                if (rev) std::tie (a, b) = std::pair (1.0f - b, 1.0f - a);
                g.setColour (samplerAccent.withAlpha (0.12f));
                g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xOf (a), wave.getY(), xOf (b), wave.getBottom()));
            }

            // Peaks.
            g.setColour (samplerAccent.withAlpha (0.85f));
            const int n = (int) zone.peaks.size();
            const float mid = wave.getCentreY(), half = wave.getHeight() * 0.45f;

            for (int x = 0; x < (int) wave.getWidth(); ++x)
            {
                int a = n * x / (int) wave.getWidth(), b = juce::jmax (a + 1, n * (x + 1) / (int) wave.getWidth());
                float peak = 0.0f;
                for (int i = a; i < b && i < n; ++i)
                    peak = juce::jmax (peak, zone.peaks[(size_t) (rev ? n - 1 - i : i)]);
                g.fillRect (wave.getX() + (float) x, mid - peak * half, 1.0f, juce::jmax (1.0f, peak * half * 2.0f));
            }

            // Markers (a single sound's): start and loop ends, in play order.
            auto marker = [&] (float frac, juce::Colour c, const juce::String& label, float labelRow = 0.0f)
            {
                const float x = xOf (rev ? 1.0f - frac : frac);
                g.setColour (c);
                g.fillRect (x - 1.0f, wave.getY(), 2.0f, wave.getHeight());
                g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
                g.drawText (label, juce::Rectangle<float> (x + 3.0f, wave.getY() + 2.0f + 13.0f * labelRow, 50.0f, 12.0f), juce::Justification::centredLeft);
            };

            if (! multi)
            {
                marker (plugin.start->getCurrentValue(), juce::Colour (0xff7ad37a), "START");

                if (looping)
                {
                    marker (plugin.loopStart->getCurrentValue(), samplerAccent, "LOOP", 1.0f);   // under START when they meet
                    marker (plugin.loopEnd->getCurrentValue(), samplerAccent, "");
                }
            }

            // Playheads of the voices playing the zone shown.
            g.setColour (PT::textPrimary.withAlpha (0.8f));
            for (int i = 0; i < SamplerPlayer::maxVoices; ++i)
                if (auto pos = plugin.getVoicePosition (i); pos >= 0.0f && plugin.getVoiceZone (i) == shown)
                    g.fillRect (xOf (pos) - 0.5f, wave.getY(), 1.0f, wave.getHeight());

            g.setColour (PT::textDimmed);
            g.setFont (juce::FontOptions (11.0f));
            juce::String info;

            if (multi)
            {
                int lo = 127, hi = 0;
                for (auto& z : s->zones) { lo = juce::jmin (lo, z.loKey); hi = juce::jmax (hi, z.hiKey); }

                info = "SFZ  |  " + juce::String ((int) s->zones.size()) + " zones on " + noteName (lo) + " - " + noteName (hi)
                       + "  |  showing " + zone.name + " (" + noteName (zone.loKey) + " - " + noteName (zone.hiKey)
                       + ", vel " + juce::String (zone.loVel) + "-" + juce::String (zone.hiVel) + ")";
            }
            else
            {
                info = juce::String (zone.length() / zone.rate, 2) + " s  |  " + juce::String (zone.rate / 1000.0, 1) + " kHz  |  "
                       + (zone.audio->getNumChannels() > 1 ? "stereo" : "mono")
                       + (s->detectedRoot.isNotEmpty() ? "  |  pitch " + s->detectedRoot : juce::String())
                       + "    drag the START / LOOP lines";
            }

            g.drawText (info, waveArea.reduced (8, 4), juce::Justification::bottomLeft, true);
        }

        // Dragging the nearest marker.
        void mouseDown (const juce::MouseEvent& e) override
        {
            dragging = nullptr;

            if (! waveArea.contains (e.getPosition()) || plugin.getSample() == nullptr || plugin.getSample()->multi)
                return;

            const bool rev = plugin.reverse->getCurrentValue() >= 0.5f;
            const bool looping = plugin.loopOn->getCurrentValue() >= 0.5f && plugin.oneShot->getCurrentValue() < 0.5f;
            const float frac = fracAt (e.x, rev);
            float best = 1.0e9f;

            for (auto* p : { plugin.start.get(), plugin.loopStart.get(), plugin.loopEnd.get() })
            {
                if (p != plugin.start.get() && ! looping)
                    continue;

                if (auto d = std::abs (p->getCurrentValue() - frac); d < best)
                {
                    best = d;
                    dragging = p;
                }
            }

            if (dragging != nullptr)
            {
                dragging->parameterChangeGestureBegin();
                mouseDrag (e);
            }
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            if (dragging != nullptr)
                dragging->setParameter (dragging->getValueRange().clipValue (fracAt (e.x, plugin.reverse->getCurrentValue() >= 0.5f)),
                                        juce::sendNotification);
        }

        void mouseUp (const juce::MouseEvent&) override
        {
            if (dragging != nullptr)
                dragging->parameterChangeGestureEnd();

            dragging = nullptr;
        }

        bool isInterestedInFileDrag (const juce::StringArray& files) override
        {
            return files.size() == 1 && juce::File (files[0]).hasFileExtension ("wav;aif;aiff;flac;mp3;ogg;sfz");
        }

        void filesDropped (const juce::StringArray& files, int, int) override   { load (juce::File (files[0])); }

    private:
        SamplerPlayer& plugin;
        juce::OwnedArray<ParamKnob> paramKnobs;
        juce::TextButton loadButton { "Load Sample..." }, loopButton { "Loop" }, oneShotButton { "One-Shot" }, reverseButton { "Reverse" };
        juce::Rectangle<int> waveArea;
        te::AutomatableParameter* dragging = nullptr;
        std::unique_ptr<juce::FileChooser> chooser;

        float fracAt (int x, bool rev) const
        {
            auto f = juce::jlimit (0.0f, 1.0f, (float) (x - waveArea.getX()) / (float) waveArea.getWidth());
            return rev ? 1.0f - f : f;
        }

        void load (const juce::File& f)
        {
            if (auto error = plugin.loadFile (f); error.isNotEmpty())
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Sampler", error);

            repaint();
        }

        void browse()
        {
            chooser = std::make_unique<juce::FileChooser> ("Load a sample", plugin.getFile().existsAsFile() ? plugin.getFile().getParentDirectory()
                                                                                                             : juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                           "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.ogg;*.sfz");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [sp = juce::Component::SafePointer<SamplerEditor> (this)] (const juce::FileChooser& fc)
            {
                if (sp != nullptr && fc.getResult().existsAsFile())
                    sp->load (fc.getResult());
            });
        }

        void timerCallback() override
        {
            for (auto* k : paramKnobs)
                k->refresh();

            loopButton.setToggleState (plugin.loopOn->getCurrentValue() >= 0.5f, juce::dontSendNotification);
            oneShotButton.setToggleState (plugin.oneShot->getCurrentValue() >= 0.5f, juce::dontSendNotification);
            reverseButton.setToggleState (plugin.reverse->getCurrentValue() >= 0.5f, juce::dontSendNotification);

            // An .sfz sets each zone's root, loop and one-shot itself.
            const auto current = plugin.getSample();
            const bool single = current == nullptr || ! current->multi;

            for (juce::Component* c : { (juce::Component*) &loopButton, (juce::Component*) &oneShotButton, (juce::Component*) &reverseButton, (juce::Component*) paramKnobs[0] })
                c->setEnabled (single);
            repaint (waveArea);
        }
    };
}

std::unique_ptr<te::Plugin::EditorComponent> SamplerPlayer::createEditor()
{
    return std::make_unique<SamplerEditor> (*this);
}
