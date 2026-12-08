#include "ProjectBuilder.h"
#include "../DawProject.h"
#include "../Routing.h"

// --batch import-formats: see ProjectBuilder.h.
namespace
{
    struct Checker
    {
        juce::String report;
        int failures = 0;

        void check (bool ok, const juce::String& what, const juce::String& detail = {})
        {
            report << (ok ? "  ok    " : "  FAIL  ") << what << (detail.isNotEmpty() ? "  (" + detail + ")" : juce::String()) << juce::newLine;
            failures += ok ? 0 : 1;
        }

        void near (double actual, double expected, double tolerance, const juce::String& what)
        {
            check (std::abs (actual - expected) <= tolerance, what,
                   "got " + juce::String (actual, 4) + ", expected " + juce::String (expected, 4));
        }
    };

    // A second of 440 Hz, for the audio clips.
    juce::File writeTone (const juce::File& file)
    {
        juce::AudioBuffer<float> buffer (1, 48000);

        for (int i = 0; i < buffer.getNumSamples(); ++i)
            buffer.setSample (0, i, 0.25f * (float) std::sin (juce::MathConstants<double>::twoPi * 440.0 * i / 48000.0));

        file.deleteFile();

        if (auto out = std::unique_ptr<juce::OutputStream> (file.createOutputStream()))
            if (auto writer = juce::WavAudioFormat().createWriterFor (out, juce::AudioFormatWriterOptions().withSampleRate (48000.0).withNumChannels (1).withBitsPerSample (24)))
                writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());

        return file;
    }

    juce::String writeZip (const juce::File& dest, const juce::String& projectXml)
    {
        juce::ZipFile::Builder zip;
        zip.addEntry (std::make_unique<juce::MemoryInputStream> (projectXml.toRawUTF8(), projectXml.getNumBytesAsUTF8(), true), 9, "project.xml", juce::Time::getCurrentTime());
        dest.deleteFile();
        juce::FileOutputStream out (dest);

        if (! out.openedOk() || ! zip.writeToStream (out, nullptr))
            return "couldn't write " + dest.getFullPathName();

        return {};
    }

    // Imports `file` into a fresh session beside it; nullptr (and the error in `report`) if it fails.
    std::unique_ptr<te::Edit> importInto (te::Engine& engine, const juce::File& file, Import::Project& project, juce::String& report)
    {
        if (auto error = Import::parseProjectFile (file, project); error.isNotEmpty())
        {
            report << "  FAIL  " << file.getFileName() << ": " << error << juce::newLine;
            return {};
        }

        const auto sessionFile = file.withFileExtension ("tracktionedit");
        auto edit = te::createEmptyEdit (engine, sessionFile);
        edit->editFileRetriever = [sessionFile] { return sessionFile; };
        te::EditFileOperations (*edit).writeToFile (sessionFile, false);
        report << "  " << Import::buildIntoEdit (project, *edit).replace ("\n", " ") << juce::newLine;

        for (auto& n : project.notes)
            report << "    note: " << n << juce::newLine;

        return edit;
    }

    te::Track* findTrack (te::Edit& edit, const juce::String& name)
    {
        for (auto* t : te::getAllTracks (edit))
            if (t->getName() == name)
                return t;

        return nullptr;
    }

    //==============================================================================
    // Tempo: 120 to beat 8, a step to 60, a ramp from beat 16 (60) to beat 24
    // (120), then 120. Clips at beat 12 (8.0 s) and beat 28 (after the ramp).
    // Gtr sends to Verb at -6 dB; Bass's output goes into Verb; Keys has
    // volume automation (0 dB, stepping to -6 dB at beat 8) and pan automation.
    const char* handMadeDawProject = R"(<?xml version="1.0" encoding="UTF-8"?>
<Project version="1.0">
  <Application name="ToneMatic test" version="1"/>
  <Transport>
    <Tempo unit="bpm" value="120" id="t0"/>
    <TimeSignature numerator="4" denominator="4" id="t1"/>
  </Transport>
  <Structure>
    <Track id="trKeys" name="Keys" contentType="notes">
      <Channel id="chKeys" destination="chMaster" role="regular">
        <Volume id="volKeys" unit="linear" value="1.0"/>
        <Pan id="panKeys" unit="normalized" value="0.5"/>
      </Channel>
    </Track>
    <Track id="trGtr" name="Gtr" contentType="audio">
      <Channel id="chGtr" destination="chMaster" role="regular">
        <Volume id="volGtr" unit="linear" value="0.5"/>
        <Pan id="panGtr" unit="normalized" value="0.25"/>
        <Sends><Send id="s1" destination="chVerb" type="post"><Volume id="sv1" unit="linear" value="0.5"/></Send></Sends>
      </Channel>
    </Track>
    <Track id="trBass" name="Bass" contentType="audio">
      <Channel id="chBass" destination="chVerb" role="regular">
        <Volume id="volBass" unit="decibel" value="-3"/>
      </Channel>
    </Track>
    <Track id="trVerb" name="Verb" contentType="audio">
      <Channel id="chVerb" destination="chMaster" role="effect">
        <Volume id="volVerb" unit="linear" value="1.0"/>
      </Channel>
    </Track>
    <Track id="trMaster" name="Master" contentType="audio">
      <Channel id="chMaster" role="master"><Volume id="volMaster" unit="linear" value="1.0"/></Channel>
    </Track>
  </Structure>
  <Arrangement id="arr">
    <TempoAutomation id="tempo" unit="bpm">
      <RealPoint time="0" value="120" interpolation="hold"/>
      <RealPoint time="8" value="60" interpolation="hold"/>
      <RealPoint time="16" value="60" interpolation="linear"/>
      <RealPoint time="24" value="120" interpolation="hold"/>
    </TempoAutomation>
    <Lanes timeUnit="beats" id="lanes">
      <Lanes track="trKeys" id="l1">
        <Clips id="c1">
          <Clip time="12" duration="4" playStart="0" name="AfterStep">
            <Notes id="n1"><Note time="0" duration="1" key="60" vel="0.8"/><Note time="2" duration="1" key="64" vel="0.5"/></Notes>
          </Clip>
          <Clip time="28" duration="4" playStart="0" name="AfterRamp">
            <Notes id="n2"><Note time="1" duration="1" key="67" vel="1.0"/></Notes>
          </Clip>
        </Clips>
        <Points id="p1" unit="linear"><Target parameter="volKeys"/>
          <RealPoint time="0" value="1.0" interpolation="hold"/>
          <RealPoint time="8" value="0.5" interpolation="hold"/>
        </Points>
        <Points id="p2" unit="normalized"><Target parameter="panKeys"/>
          <RealPoint time="0" value="0.0" interpolation="linear"/>
          <RealPoint time="8" value="1.0" interpolation="linear"/>
        </Points>
      </Lanes>
      <Lanes track="trGtr" id="l2">
        <Clips id="c2">
          <Clip time="4" duration="2" playStart="0" fadeInTime="0.5" fadeOutTime="1" name="GtrClip">
            <Audio id="a1"><File path="TONE_PATH" external="true"/></Audio>
          </Clip>
        </Clips>
      </Lanes>
      <Markers id="m"><Marker time="8" name="Slow"/><Marker time="28" name="Fast again"/></Markers>
    </Lanes>
  </Arrangement>
</Project>
)";

    void testHandMadeDawProject (te::Engine& engine, const juce::File& folder, Checker& c)
    {
        c.report << "DAWproject, made by hand (tempo step and ramp, sends, a bus output, automation):" << juce::newLine;
        const auto tone = writeTone (folder.getChildFile ("tone.wav"));
        const auto file = folder.getChildFile ("HandMade.dawproject");

        if (auto error = writeZip (file, juce::String (handMadeDawProject).replace ("TONE_PATH", tone.getFullPathName())); error.isNotEmpty())
            return c.check (false, error);

        Import::Project project;
        auto edit = importInto (engine, file, project, c.report);

        if (edit == nullptr)
            return c.check (false, "import");

        auto& tempo = edit->tempoSequence;
        c.check (tempo.getNumTempos() == 4, "four tempo points", juce::String (tempo.getNumTempos()));

        auto clipStart = [&] (const juce::String& track, const juce::String& clip) -> double
        {
            if (auto* t = dynamic_cast<te::ClipTrack*> (findTrack (*edit, track)))
                for (auto* cl : t->getClips())
                    if (cl->getName() == clip)
                        return cl->getPosition().getStart().inSeconds();

            return -1.0;
        };

        // Beat 12: 8 beats at 120 (4 s) + 4 at 60 (4 s).
        const auto afterStep = clipStart ("Keys", "AfterStep");
        c.near (afterStep, 8.0, 0.001, "clip after the tempo step at 8.0 s");
        c.near (tempo.toBeats (te::TimePosition::fromSeconds (afterStep)).inBeats(), 12.0, 0.001, "...on beat 12 of the session");

        // Beat 28: after the ramp -- wherever Tracktion's ramp puts it, it must sit on beat 28.
        const auto afterRamp = clipStart ("Keys", "AfterRamp");
        c.near (tempo.toBeats (te::TimePosition::fromSeconds (afterRamp)).inBeats(), 28.0, 0.001, "clip after the ramp on beat 28 of the session");
        // A true linear ramp takes 8 ln 2 s; Tracktion plays it as 32 quarter-beat steps,
        // each at the tempo of its start, which comes out ~0.06 s longer (19.61 s).
        c.near (afterRamp, 4.0 + 8.0 + 8.0 * std::log (2.0) + 2.0, 0.1, "...about 19.5 s (the ramp's integral, as Tracktion steps it)");

        c.near (tempo.toBeats (te::TimePosition::fromSeconds (clipStart ("Gtr", "GtrClip"))).inBeats(), 4.0, 0.001, "audio clip on beat 4");

        if (auto* gtr = dynamic_cast<te::AudioTrack*> (findTrack (*edit, "Gtr")))
            if (auto* wave = dynamic_cast<te::WaveAudioClip*> (gtr->getClips().getFirst()))
            {
                c.near (wave->getFadeIn().inSeconds(), 0.25, 0.001, "fade in, half a beat at 120");
                c.near (wave->getFadeOut().inSeconds(), 0.5, 0.001, "fade out, a beat at 120");
            }

        auto* keys = dynamic_cast<te::AudioTrack*> (findTrack (*edit, "Keys"));
        auto* gtr = findTrack (*edit, "Gtr");
        auto* bass = dynamic_cast<te::AudioTrack*> (findTrack (*edit, "Bass"));
        auto* verb = dynamic_cast<te::AudioTrack*> (findTrack (*edit, "Verb"));
        c.check (keys != nullptr && gtr != nullptr && bass != nullptr && verb != nullptr, "all four tracks (no Master track)",
                 juce::String (te::getAudioTracks (*edit).size()) + " audio tracks");

        if (keys == nullptr || gtr == nullptr || bass == nullptr || verb == nullptr)
            return;

        if (auto* midi = dynamic_cast<te::MidiClip*> (keys->getClips().getFirst()))
            c.check (midi->getSequence().getNotes().size() == 2, "two notes in the first MIDI clip");

        auto sends = Routing::getSends (*gtr, *verb);
        c.check (sends.size() == 1, "Gtr sends to Verb", juce::String (sends.size()) + " sends");

        if (! sends.isEmpty())
            c.near (sends.getFirst()->getGainDb(), -6.02, 0.05, "send level");

        c.check (bass->getOutput().getDestinationTrack() == verb, "Bass's output goes into Verb");
        c.check (Routing::getSends (*bass, *verb).isEmpty(), "...as its output, not a send");

        if (auto vp = keys->getVolumePlugin())
        {
            auto& vol = vp->volParam->getCurve();
            c.check (vol.getNumPoints() >= 2, "Keys has volume automation", juce::String (vol.getNumPoints()) + " points");
            c.near (te::volumeFaderPositionToDB (vol.getValueAt (te::TimePosition::fromSeconds (2.0), 0.0f)), 0.0, 0.05, "volume 0 dB before the step (hold)");
            c.near (te::volumeFaderPositionToDB (vol.getValueAt (te::TimePosition::fromSeconds (6.0), 0.0f)), -6.02, 0.05, "volume -6 dB after it");

            auto& pan = vp->panParam->getCurve();
            c.near (pan.getValueAt (te::TimePosition::fromSeconds (2.0), 0.0f), 0.0, 0.02, "pan glides through the centre half way");
            c.near (pan.getValueAt (te::TimePosition::fromSeconds (4.0), 0.0f), 1.0, 0.02, "pan right at beat 8");
        }

        if (auto vp = dynamic_cast<te::AudioTrack*> (gtr)->getVolumePlugin())
        {
            c.near (vp->getVolumeDb(), -6.02, 0.05, "Gtr fader -6 dB");
            c.near (vp->getPan(), -0.5, 0.01, "Gtr pan half left");
        }

        if (auto vp = bass->getVolumePlugin())
            c.near (vp->getVolumeDb(), -3.0, 0.05, "Bass fader -3 dB (decibel unit)");

        auto markers = edit->getMarkerManager().getMarkers();
        c.check (markers.size() == 2, "two markers", juce::String (markers.size()));

        if (markers.size() == 2)
            c.near (markers[1]->getPosition().getStart().inSeconds(), afterRamp, 0.001, "\"Fast again\" marker where the beat-28 clip is");
    }

    //==============================================================================
    // The session out to DAWproject and back: every audio / MIDI clip where it was.
    void testRoundTrip (te::Edit& session, const juce::File& folder, Checker& c)
    {
        c.report << "The session, exported to DAWproject and imported back:" << juce::newLine;
        const auto file = folder.getChildFile ("RoundTrip.dawproject");

        if (auto error = DawProject::exportTo (session, file); error.isNotEmpty())
            return c.check (false, "export", error);

        Import::Project project;
        auto edit = importInto (session.engine, file, project, c.report);

        if (edit == nullptr)
            return c.check (false, "import");

        int compared = 0, moved = 0, missingClips = 0;
        juce::StringArray problems;

        for (auto* original : te::getAudioTracks (session))
        {
            auto* copy = dynamic_cast<te::AudioTrack*> (findTrack (*edit, original->getName()));

            for (auto* clip : original->getClips())
            {
                if (dynamic_cast<te::WaveAudioClip*> (clip) == nullptr && dynamic_cast<te::MidiClip*> (clip) == nullptr)
                    continue;

                const auto pos = clip->getPosition();
                te::Clip* match = nullptr;

                if (copy != nullptr)
                    for (auto* other : copy->getClips())
                        if (std::abs (other->getPosition().getStart().inSeconds() - pos.getStart().inSeconds()) < 0.002)
                            match = other;

                if (match == nullptr)
                {
                    ++missingClips;
                    problems.add (original->getName() + " / " + clip->getName() + " @ " + juce::String (pos.getStart().inSeconds(), 3));
                    continue;
                }

                ++compared;
                const auto m = match->getPosition();

                if (std::abs (m.getLength().inSeconds() - pos.getLength().inSeconds()) > 0.002
                    || (dynamic_cast<te::WaveAudioClip*> (clip) != nullptr && std::abs (m.getOffset().inSeconds() - pos.getOffset().inSeconds()) > 0.002))
                {
                    ++moved;
                    problems.add (original->getName() + " / " + clip->getName() + ": length " + juce::String (pos.getLength().inSeconds(), 3)
                                  + " -> " + juce::String (m.getLength().inSeconds(), 3) + ", offset " + juce::String (pos.getOffset().inSeconds(), 3)
                                  + " -> " + juce::String (m.getOffset().inSeconds(), 3));
                }
            }
        }

        c.check (compared > 0, "clips compared", juce::String (compared));
        c.check (missingClips == 0 && moved == 0, "every clip at the same place, length and offset",
                 juce::String (missingClips) + " missing, " + juce::String (moved) + " changed" + (problems.isEmpty() ? juce::String() : ": " + problems.joinIntoString ("; ").substring (0, 600)));
        c.near (edit->tempoSequence.getTempo (0)->getBpm(), session.tempoSequence.getTempo (0)->getBpm(), 0.01, "tempo");
        c.check (edit->tempoSequence.getNumTempos() == session.tempoSequence.getNumTempos(), "tempo changes",
                 juce::String (edit->tempoSequence.getNumTempos()) + " vs " + juce::String (session.tempoSequence.getNumTempos()));
    }
}

juce::String Import::test (te::Edit& session, const juce::File& folder)
{
    folder.createDirectory();
    Checker c;
    testHandMadeDawProject (session.engine, folder, c);
    testRoundTrip (session, folder, c);
    c.report << (c.failures == 0 ? juce::String ("all passed") : juce::String (c.failures) + " FAILED") << juce::newLine;
    return c.report;
}
