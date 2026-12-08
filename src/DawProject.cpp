#include "DawProject.h"
#include "AppInfo.h"

namespace DawProject
{
namespace
{
    juce::String num (double v)   { return juce::String (v, 6); }

    struct Writer
    {
        te::Edit& edit;
        int nextId = 0;
        std::map<juce::String, juce::String> audioPaths;   // file -> path in the zip
        juce::Array<std::pair<juce::File, juce::String>> audioFiles;

        juce::String id()   { return "id" + juce::String (nextId++); }

        double beatsAt (te::TimePosition t) const   { return edit.tempoSequence.toBeats (t).inBeats(); }

        juce::String pathFor (const juce::File& f)
        {
            if (auto it = audioPaths.find (f.getFullPathName()); it != audioPaths.end())
                return it->second;

            // Unique names inside the zip (two "Take 1.wav"s from different folders).
            auto name = f.getFileName();

            for (int n = 2; std::any_of (audioFiles.begin(), audioFiles.end(), [&name] (auto& a) { return a.second == "audio/" + name; }); ++n)
                name = f.getFileNameWithoutExtension() + " " + juce::String (n) + f.getFileExtension();

            const auto path = "audio/" + name;
            audioPaths[f.getFullPathName()] = path;
            audioFiles.add ({ f, path });
            return path;
        }

        juce::XmlElement* param (juce::XmlElement& parent, const char* tag, double value, double min, double max, const char* unit)
        {
            auto* p = parent.createNewChildElement (tag);
            p->setAttribute ("max", num (max));
            p->setAttribute ("min", num (min));
            p->setAttribute ("unit", unit);
            p->setAttribute ("value", num (value));
            p->setAttribute ("id", id());
            p->setAttribute ("name", tag);
            return p;
        }

        void channel (juce::XmlElement& track, const juce::String& role, const juce::String& destination, float db, float pan, bool mute, bool solo)
        {
            auto* ch = track.createNewChildElement ("Channel");
            ch->setAttribute ("audioChannels", 2);

            if (destination.isNotEmpty())
                ch->setAttribute ("destination", destination);

            ch->setAttribute ("role", role);
            ch->setAttribute ("solo", solo ? "true" : "false");
            ch->setAttribute ("id", id());

            auto* m = ch->createNewChildElement ("Mute");
            m->setAttribute ("value", mute ? "true" : "false");
            m->setAttribute ("id", id());
            m->setAttribute ("name", "Mute");

            param (*ch, "Pan", (pan + 1.0f) * 0.5f, 0.0, 1.0, "normalized");
            param (*ch, "Volume", juce::Decibels::decibelsToGain (db, -100.0f), 0.0, 2.0, "linear");
        }

        std::unique_ptr<juce::XmlElement> project()
        {
            auto root = std::make_unique<juce::XmlElement> ("Project");
            root->setAttribute ("version", "1.0");

            auto* app = root->createNewChildElement ("Application");
            app->setAttribute ("name", "ToneMatic");
            app->setAttribute ("version", juce::JUCEApplicationBase::getInstance() != nullptr ? juce::JUCEApplicationBase::getInstance()->getApplicationVersion() : juce::String ("0.1.0"));

            auto& ts = edit.tempoSequence;
            auto* transport = root->createNewChildElement ("Transport");
            param (*transport, "Tempo", ts.getTempos()[0]->getBpm(), 20.0, 666.0, "bpm");
            auto* sig = transport->createNewChildElement ("TimeSignature");
            sig->setAttribute ("denominator", ts.getTimeSigs()[0]->denominator.get());
            sig->setAttribute ("numerator", ts.getTimeSigs()[0]->numerator.get());
            sig->setAttribute ("id", id());

            // The master first gets its id; the tracks send to it.
            const juce::String masterTrackId = id(), masterChannelId = "master-channel";
            auto* structure = root->createNewChildElement ("Structure");
            auto* arrangement = root->createNewChildElement ("Arrangement");
            arrangement->setAttribute ("id", id());

            // Tempo changes and markers.
            if (ts.getNumTempos() > 1)
            {
                auto* tempo = arrangement->createNewChildElement ("TempoAutomation");
                tempo->setAttribute ("id", id());
                tempo->setAttribute ("unit", "bpm");

                for (auto* t : ts.getTempos())
                {
                    auto* p = tempo->createNewChildElement ("RealPoint");
                    p->setAttribute ("time", num (t->getStartBeat().inBeats()));
                    p->setAttribute ("value", num (t->getBpm()));
                    p->setAttribute ("interpolation", t->getCurve() == 1.0f ? "hold" : "linear");
                }
            }

            auto markers = edit.getMarkerManager().getMarkers();

            if (! markers.isEmpty())
            {
                auto* list = arrangement->createNewChildElement ("Markers");
                list->setAttribute ("id", id());

                for (auto* m : markers)
                {
                    auto* x = list->createNewChildElement ("Marker");
                    x->setAttribute ("time", num (beatsAt (m->getPosition().getStart())));
                    x->setAttribute ("name", m->getName());
                    x->setAttribute ("id", id());
                }
            }

            auto* lanes = arrangement->createNewChildElement ("Lanes");
            lanes->setAttribute ("timeUnit", "beats");
            lanes->setAttribute ("id", id());

            for (auto* t : te::getAudioTracks (edit))
            {
                bool hasMidi = false;

                for (auto* c : t->getClips())
                    hasMidi = hasMidi || dynamic_cast<te::MidiClip*> (c) != nullptr;

                const auto trackId = id();
                auto* track = structure->createNewChildElement ("Track");
                track->setAttribute ("contentType", hasMidi ? "notes" : "audio");
                track->setAttribute ("loaded", "true");
                track->setAttribute ("id", trackId);
                track->setAttribute ("name", t->getName());
                track->setAttribute ("color", "#" + t->getColour().toDisplayString (false));

                auto* vp = t->getVolumePlugin();
                channel (*track, "regular", masterChannelId, vp != nullptr ? vp->getVolumeDb() : 0.0f, vp != nullptr ? vp->getPan() : 0.0f,
                         t->isMuted (false), t->isSolo (false));

                auto* lane = lanes->createNewChildElement ("Lanes");
                lane->setAttribute ("track", trackId);
                lane->setAttribute ("id", id());
                auto* clips = lane->createNewChildElement ("Clips");
                clips->setAttribute ("id", id());

                for (auto* c : t->getClips())
                    clip (*clips, *c);
            }

            auto* master = structure->createNewChildElement ("Track");
            master->setAttribute ("contentType", "audio notes");
            master->setAttribute ("loaded", "true");
            master->setAttribute ("id", masterTrackId);
            master->setAttribute ("name", "Master");
            auto* mvp = edit.getMasterVolumePlugin().get();
            channel (*master, "master", {}, mvp != nullptr ? mvp->getVolumeDb() : 0.0f, mvp != nullptr ? mvp->getPan() : 0.0f, false, false);

            if (auto* ch = master->getChildByName ("Channel"))
                ch->setAttribute ("id", masterChannelId);

            root->createNewChildElement ("Scenes");
            return root;
        }

        void clip (juce::XmlElement& clips, te::Clip& c)
        {
            const auto pos = c.getPosition();
            const double start = beatsAt (pos.getStart()), end = beatsAt (pos.getEnd());

            if (auto* mc = dynamic_cast<te::MidiClip*> (&c))
            {
                auto* x = clips.createNewChildElement ("Clip");
                x->setAttribute ("time", num (start));
                x->setAttribute ("duration", num (end - start));
                x->setAttribute ("playStart", num (mc->getOffsetInBeats().inBeats()));
                x->setAttribute ("name", c.getName());

                auto* notes = x->createNewChildElement ("Notes");
                notes->setAttribute ("id", id());

                for (auto* n : mc->getSequence().getNotes())
                {
                    auto* note = notes->createNewChildElement ("Note");
                    note->setAttribute ("time", num (n->getStartBeat().inBeats()));
                    note->setAttribute ("duration", num (n->getLengthBeats().inBeats()));
                    note->setAttribute ("channel", juce::jmax (0, mc->getMidiChannel().getChannelNumber() - 1));
                    note->setAttribute ("key", n->getNoteNumber());
                    note->setAttribute ("vel", num (n->getVelocity() / 127.0));
                    note->setAttribute ("rel", num (n->getVelocity() / 127.0));
                }

                return;
            }

            auto* ac = dynamic_cast<te::WaveAudioClip*> (&c);

            if (ac == nullptr || ! ac->getAudioFile().getFile().existsAsFile())
                return;

            const auto file = ac->getAudioFile().getFile();
            const auto info = ac->getAudioFile().getInfo();
            const double speed = juce::jmax (0.01, ac->getSpeedRatio());
            const double sourceStart = pos.getOffset().inSeconds() * speed;
            const double sourceEnd = sourceStart + pos.getLength().inSeconds() * speed;

            // Outer clip: where it sits, its fades; inner: the audio, warped from the file's seconds to the session's beats.
            auto* outer = clips.createNewChildElement ("Clip");
            outer->setAttribute ("time", num (start));
            outer->setAttribute ("duration", num (end - start));
            outer->setAttribute ("playStart", num (0.0));
            outer->setAttribute ("fadeTimeUnit", "beats");
            outer->setAttribute ("fadeInTime", num (beatsAt (pos.getStart() + ac->getFadeIn()) - start));
            outer->setAttribute ("fadeOutTime", num (end - beatsAt (pos.getEnd() - ac->getFadeOut())));
            outer->setAttribute ("name", c.getName());

            auto* innerClips = outer->createNewChildElement ("Clips");
            innerClips->setAttribute ("id", id());
            auto* inner = innerClips->createNewChildElement ("Clip");
            inner->setAttribute ("time", num (0.0));
            inner->setAttribute ("duration", num (end - start));
            inner->setAttribute ("contentTimeUnit", "beats");
            inner->setAttribute ("playStart", num (0.0));

            auto* warps = inner->createNewChildElement ("Warps");
            warps->setAttribute ("contentTimeUnit", "seconds");
            warps->setAttribute ("timeUnit", "beats");
            warps->setAttribute ("id", id());

            auto* audio = warps->createNewChildElement ("Audio");
            audio->setAttribute ("algorithm", "stretch");
            audio->setAttribute ("channels", juce::jmax (1, info.numChannels));
            audio->setAttribute ("duration", num ((double) info.lengthInSamples / juce::jmax (1.0, info.sampleRate)));
            audio->setAttribute ("sampleRate", (int) info.sampleRate);
            audio->setAttribute ("id", id());
            audio->createNewChildElement ("File")->setAttribute ("path", pathFor (file));

            auto* w0 = warps->createNewChildElement ("Warp");
            w0->setAttribute ("time", num (0.0));
            w0->setAttribute ("contentTime", num (sourceStart));
            auto* w1 = warps->createNewChildElement ("Warp");
            w1->setAttribute ("time", num (end - start));
            w1->setAttribute ("contentTime", num (sourceEnd));
        }
    };

    juce::String nameOf (te::Edit& edit)
    {
        if (edit.editFileRetriever)
            if (auto f = edit.editFileRetriever(); f != juce::File())
                return f.getFileNameWithoutExtension();

        return edit.getName();
    }
}

juce::String exportTo (te::Edit& edit, const juce::File& dest)
{
    Writer w { edit };
    const auto project = w.project();

    juce::XmlElement meta ("MetaData");
    meta.createNewChildElement ("Title")->addTextElement (nameOf (edit));
    meta.createNewChildElement ("Comment")->addTextElement ("Exported from ToneMatic " + juce::String (juce::JUCEApplicationBase::getInstance() != nullptr ? juce::JUCEApplicationBase::getInstance()->getApplicationVersion() : juce::String ("0.1.0")));

    const auto format = juce::XmlElement::TextFormat();
    juce::ZipFile::Builder builder;
    const auto projectText = project->toString (format), metaText = meta.toString (format);
    builder.addEntry (std::make_unique<juce::MemoryInputStream> (projectText.toRawUTF8(), projectText.getNumBytesAsUTF8(), true), 9, "project.xml", juce::Time::getCurrentTime());
    builder.addEntry (std::make_unique<juce::MemoryInputStream> (metaText.toRawUTF8(), metaText.getNumBytesAsUTF8(), true), 9, "metadata.xml", juce::Time::getCurrentTime());

    for (auto& [file, path] : w.audioFiles)
        builder.addFile (file, 0, path);   // (audio stored as it is: it barely compresses)

    dest.deleteFile();
    juce::FileOutputStream out (dest);

    if (! out.openedOk())
        return "Couldn't write " + dest.getFullPathName();

    if (! builder.writeToStream (out, nullptr))
        return "Couldn't write the DAWproject file";

    return {};
}

void exportWithChooser (te::Edit& edit, const juce::File& sessionFile)
{
    auto start = sessionFile != juce::File() ? sessionFile.withFileExtension (".dawproject")
                                             : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (nameOf (edit) + ".dawproject");
    auto chooser = std::make_shared<juce::FileChooser> ("Export DAWproject (Studio One, Cubase, Bitwig...)", start, "*.dawproject");
    auto* e = &edit;

    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting, [chooser, e] (const juce::FileChooser& fc)
    {
        auto f = fc.getResult();

        if (f == juce::File())
            return;

        f = f.withFileExtension (".dawproject");
        const auto error = exportTo (*e, f);
        juce::AlertWindow::showMessageBoxAsync (error.isEmpty() ? juce::MessageBoxIconType::InfoIcon : juce::MessageBoxIconType::WarningIcon, "Export DAWproject",
                                                error.isEmpty() ? f.getFileName() + " written: open it in Studio One, Cubase, Bitwig or another DAW that reads DAWproject.\n\nPlugins aren't carried over." : error);
    });
}

juce::String test (te::Edit& edit, const juce::File& folder)
{
    juce::String report;
    folder.createDirectory();
    const auto file = folder.getChildFile ("Test.dawproject");
    edit.getMarkerManager().createMarker (-1, te::TimePosition::fromSeconds (2.0), {}, nullptr)->setName ("Verse");

    if (auto error = exportTo (edit, file); error.isNotEmpty())
        return error;

    juce::ZipFile zip (file);
    juce::StringArray entries;

    for (int i = 0; i < zip.getNumEntries(); ++i)
        entries.add (zip.getEntry (i)->filename);

    report << file.getFileName() << ": " << juce::String (file.getSize() / 1024) << " KB, " << entries.size() << " entries: " << entries.joinIntoString (", ").substring (0, 200) << juce::newLine;

    std::unique_ptr<juce::InputStream> in (zip.createStreamForEntry (zip.getIndexOfFileName ("project.xml")));
    auto xml = in != nullptr ? juce::XmlDocument::parse (in->readEntireStreamAsString()) : nullptr;

    if (xml == nullptr)
        return report + "project.xml unreadable\n";

    int tracks = 0, clips = 0, notes = 0, audio = 0, warps = 0;
    juce::StringArray names, missing;

    for (auto* t : xml->getChildByName ("Structure")->getChildIterator())
    {
        ++tracks;
        names.add (t->getStringAttribute ("name") + " (" + t->getStringAttribute ("contentType") + ")");
    }

    std::function<void (const juce::XmlElement&)> walk = [&] (const juce::XmlElement& e)
    {
        for (auto* c : e.getChildIterator())
        {
            if (c->hasTagName ("Note"))   ++notes;
            if (c->hasTagName ("Warp"))   ++warps;
            if (c->hasTagName ("File"))
            {
                ++audio;

                if (zip.getIndexOfFileName (c->getStringAttribute ("path")) < 0)
                    missing.add (c->getStringAttribute ("path"));
            }
            if (c->hasTagName ("Clips"))
                for (auto* clip : c->getChildWithTagNameIterator ("Clip"))
                    if (clip->getChildByName ("Warps") == nullptr)   // (count each clip once: the outer audio clip, or the MIDI one)
                        ++clips;

            walk (*c);
        }
    };

    walk (*xml->getChildByName ("Arrangement"));

    report << "project.xml: " << tracks << " tracks (" << names.joinIntoString (", ").substring (0, 240) << ")" << juce::newLine
           << "  " << clips << " clips, " << notes << " notes, " << audio << " audio clips (" << warps << " warp points); audio missing from the zip: "
           << (missing.isEmpty() ? juce::String ("none") : missing.joinIntoString (", ")) << juce::newLine
           << "  tempo " << xml->getChildByName ("Transport")->getChildByName ("Tempo")->getStringAttribute ("value")
           << ", markers " << (xml->getChildByName ("Arrangement")->getChildByName ("Markers") != nullptr ? xml->getChildByName ("Arrangement")->getChildByName ("Markers")->getNumChildElements() : 0)
           << juce::newLine;
    return report;
}
}
