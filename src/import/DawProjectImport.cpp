#include "DawProjectImport.h"

// DAWproject 1.0 (github.com/bitwig/dawproject, MIT): project.xml holds
//   <Transport>  <Tempo value=bpm/> <TimeSignature numerator denominator/>
//   <Structure>  <Track id name contentType="audio|notes|tracks ..."> <Channel id destination ...
//                  <Volume id unit="linear|decibel" value/> <Pan id unit="normalized" value/>
//                  <Mute value/> solo="..." <Devices>plugins</Devices>
//                  <Sends> <Send destination=channel id type="pre|post"> <Volume/> </Send> </Sends>
//                </Channel> child <Track>s for folders </Track>
//   <Arrangement> <TempoAutomation unit="bpm"> <RealPoint time value interpolation="hold|linear"/> ...
//                 <Lanes timeUnit="beats|seconds"> <Lanes track=id> <Clips> <Clip time duration
//                  playStart fadeInTime fadeOutTime name> <Audio><File path/></Audio> |
//                  <Warps><Audio/>...</Warps> | <Notes><Note time duration key vel/></Notes>
//                  | <Clips> (nested) </Clip> ... <Points><Target parameter=id/> <RealPoint/>... </Points>
//                  <Markers><Marker time name/></Markers>
// Times are in the unit of the nearest `timeUnit` above them (beats by default);
// a clip's content (playStart, notes) in its `contentTimeUnit`, else the same.
// Beats are quarter notes, turned into seconds through the tempo map
// (TempoAutomation), so clips after a tempo change stay on their bars.
namespace
{
    struct PendingSend
    {
        int source = -1;
        juce::String destination;   // a channel id
        float levelDb = 0.0f;
        bool preFader = false;
    };

    struct Context
    {
        Import::Project& project;
        std::map<juce::String, int> trackIndex;   // DAWproject track id -> Project::tracks
        std::map<juce::String, int> channelIndex; // channel id -> track (sends and lanes may name either)
        std::map<juce::String, std::pair<int, bool>> faderParams; // Volume / Pan parameter id -> track, is pan
        std::vector<PendingSend> sends;
        std::vector<std::pair<int, juce::String>> outputs;         // track -> the channel its output goes to
        std::vector<int> parentOf;                                 // track -> its folder's track (-1: none)
        juce::String masterChannel;
        juce::File audioFolder;
        juce::ZipFile* zip = nullptr;
        std::unique_ptr<Import::BeatTempoMap> tempo;
        juce::StringArray warped, missing;
        int automationLanes = 0, automationImported = 0;

        double toSeconds (double value, const juce::String& unit) const
        {
            return unit == "seconds" ? value : tempo->toSeconds (value);
        }

        // A length that starts at `start` (both in `unit`).
        double lengthSeconds (double start, double length, const juce::String& unit) const
        {
            return unit == "seconds" ? length : tempo->secondsBetween (start, start + length);
        }

        double toBeats (double value, const juce::String& unit) const
        {
            return unit == "seconds" ? tempo->toBeats (value) : value;
        }
    };

    float volumeDb (const juce::XmlElement& v, double value)
    {
        if (v.getStringAttribute ("unit") == "decibel")
            return (float) value;

        return juce::Decibels::gainToDecibels ((float) value, -100.0f);
    }

    float volumeDb (const juce::XmlElement& v)    { return volumeDb (v, v.getDoubleAttribute ("value", 1.0)); }
    float panValue (double normalized)              { return (float) juce::jlimit (-1.0, 1.0, normalized * 2.0 - 1.0); }

    // One <Track> (recursively: a folder's children follow it).
    void addTrack (Context& ctx, const juce::XmlElement& xml, int parent)
    {
        auto* channel = xml.getChildByName ("Channel");

        if (channel != nullptr && channel->getStringAttribute ("role") == "master")
        {
            ctx.masterChannel = channel->getStringAttribute ("id");
            return;   // the master: ToneMatic has its own
        }

        Import::Track t;
        t.name = xml.getStringAttribute ("name", "Track");
        const int index = (int) ctx.project.tracks.size();

        if (channel != nullptr)
        {
            if (auto* v = channel->getChildByName ("Volume"))
            {
                t.volumeDb = volumeDb (*v);
                ctx.faderParams[v->getStringAttribute ("id")] = { index, false };
            }

            if (auto* p = channel->getChildByName ("Pan"))
            {
                t.pan = panValue (p->getDoubleAttribute ("value", 0.5));
                ctx.faderParams[p->getStringAttribute ("id")] = { index, true };
            }

            if (auto* m = channel->getChildByName ("Mute"))    t.muted = m->getBoolAttribute ("value");
            t.solo = channel->getBoolAttribute ("solo");

            if (auto* devices = channel->getChildByName ("Devices"))
                for (auto* d : devices->getChildIterator())
                    t.pluginNames.add (d->getStringAttribute ("deviceName", d->getTagName()));

            if (auto* sends = channel->getChildByName ("Sends"))
                for (auto* s : sends->getChildWithTagNameIterator ("Send"))
                {
                    if (! s->getBoolAttribute ("enable", true))
                        continue;

                    PendingSend send;
                    send.source = index;
                    send.destination = s->getStringAttribute ("destination");
                    send.preFader = s->getStringAttribute ("type") == "pre";

                    if (auto* v = s->getChildByName ("Volume"))
                        send.levelDb = volumeDb (*v);

                    ctx.sends.push_back (send);
                }

            if (channel->hasAttribute ("destination"))
                ctx.outputs.push_back ({ index, channel->getStringAttribute ("destination") });
        }

        ctx.trackIndex[xml.getStringAttribute ("id")] = index;

        if (channel != nullptr)
            ctx.channelIndex[channel->getStringAttribute ("id")] = index;

        // Folder: its child tracks follow it (it becomes a Track Stack).
        juce::Array<juce::XmlElement*> children;

        for (auto* c : xml.getChildWithTagNameIterator ("Track"))
            children.add (c);

        ctx.project.tracks.push_back (t);
        ctx.parentOf.push_back (parent);

        if (children.isEmpty())
            return;

        const auto before = ctx.project.tracks.size();
        ctx.project.tracks[(size_t) index].folderDepth = 1;

        for (auto* c : children)
            addTrack (ctx, *c, index);

        if (ctx.project.tracks.size() == before)
            ctx.project.tracks[(size_t) index].folderDepth = 0;   // only a master inside
        else
            ctx.project.tracks.back().folderDepth -= 1;           // its last child closes it
    }

    // The audio file a clip names: unpacked from the zip (or found beside it).
    juce::File resolveAudio (Context& ctx, const juce::String& path, bool external)
    {
        if (external)
        {
            juce::File f (path);
            return f.existsAsFile() ? f : ctx.audioFolder.getParentDirectory().getChildFile (path);
        }

        auto dest = ctx.audioFolder.getChildFile (path.replaceCharacter ('\\', '/').fromLastOccurrenceOf ("/", false, false));

        if (! dest.existsAsFile() && ctx.zip != nullptr)
            if (auto* entry = ctx.zip->getEntry (path))
            {
                ctx.audioFolder.createDirectory();

                if (auto in = std::unique_ptr<juce::InputStream> (ctx.zip->createStreamForEntry (*entry)))
                {
                    dest.deleteFile();
                    juce::FileOutputStream out (dest);

                    if (out.openedOk())
                        out.writeFromInputStream (*in, -1);
                }
            }

        if (! dest.existsAsFile())
            ctx.missing.addIfNotAlreadyThere (path);

        return dest;
    }

    void addClips (Context& ctx, const juce::XmlElement& clips, int track, const juce::String& unit, double offset);

    // One <Clip>, on `track`, its times in `unit` (plus `offset`, in the same
    // unit, for a clip inside a container clip).
    void addClip (Context& ctx, const juce::XmlElement& xml, int track, const juce::String& unit, double offset)
    {
        if (! juce::isPositiveAndBelow (track, (int) ctx.project.tracks.size()) || ! xml.getBoolAttribute ("enable", true))
            return;

        const auto contentUnit = xml.getStringAttribute ("contentTimeUnit", unit);
        const auto fadeUnit = xml.getStringAttribute ("fadeTimeUnit", unit);
        const double time = xml.getDoubleAttribute ("time") + offset;
        const double playStart = xml.getDoubleAttribute ("playStart");

        Import::Clip c;
        c.name = xml.getStringAttribute ("name");
        c.startSeconds = ctx.toSeconds (time, unit);
        c.lengthSeconds = ctx.lengthSeconds (time, xml.getDoubleAttribute ("duration"), unit);

        // Where the clip starts and ends in beats (for its content and fades).
        const double clipStartBeats = ctx.toBeats (c.startSeconds, "seconds");
        const double clipEndBeats = ctx.toBeats (c.startSeconds + c.lengthSeconds, "seconds");

        // Fades: in from the clip's start, out back from its end.
        const double fadeIn = xml.getDoubleAttribute ("fadeInTime"), fadeOut = xml.getDoubleAttribute ("fadeOutTime");
        c.fadeInSeconds  = fadeUnit == "seconds" ? fadeIn  : ctx.tempo->secondsBetween (clipStartBeats, clipStartBeats + fadeIn);
        c.fadeOutSeconds = fadeUnit == "seconds" ? fadeOut : ctx.tempo->secondsBetween (clipEndBeats - fadeOut, clipEndBeats);

        for (auto* content : xml.getChildIterator())
        {
            auto tag = content->getTagName();

            if (tag == "Clips")   // a container clip: its clips are offset by this one's start
            {
                addClips (ctx, *content, track, unit, time - playStart);
                continue;
            }

            auto* audio = tag == "Audio" ? content : tag == "Warps" ? content->getChildByName ("Audio") : nullptr;

            if (audio != nullptr)
            {
                if (tag == "Warps" && content->getNumChildElements() > 2)
                    ctx.warped.addIfNotAlreadyThere (c.name.isNotEmpty() ? c.name : ctx.project.tracks[(size_t) track].name);

                if (auto* file = audio->getChildByName ("File"))
                {
                    auto clip = c;
                    clip.audioFile = resolveAudio (ctx, file->getStringAttribute ("path"), file->getBoolAttribute ("external"));

                    // Into the file: seconds as written, or beats at the clip's own tempo.
                    const auto offsetUnit = tag == "Warps" ? content->getStringAttribute ("contentTimeUnit", "seconds") : contentUnit;
                    clip.sourceOffsetSeconds = offsetUnit == "seconds" ? playStart : ctx.tempo->secondsBetween (clipStartBeats, clipStartBeats + playStart);

                    if (clip.name.isEmpty())
                        clip.name = clip.audioFile.getFileNameWithoutExtension();

                    ctx.project.tracks[(size_t) track].clips.push_back (clip);
                }
            }
            else if (tag == "Notes")
            {
                auto clip = c;
                clip.isMidi = true;
                const auto noteUnit = content->getStringAttribute ("timeUnit", contentUnit);

                // A note's time in the clip's content -> beats from the clip's start.
                auto beatsInClip = [&] (double t)
                {
                    if (noteUnit != "seconds")
                        return t - playStart;

                    const auto contentStartSeconds = c.startSeconds - playStart;
                    return ctx.toBeats (contentStartSeconds + t, "seconds") - clipStartBeats;
                };

                for (auto* n : content->getChildWithTagNameIterator ("Note"))
                {
                    Import::MidiNote note;
                    const double t = n->getDoubleAttribute ("time");
                    note.pitch = juce::jlimit (0, 127, n->getIntAttribute ("key", 60));
                    note.startBeats = beatsInClip (t);
                    note.lengthBeats = beatsInClip (t + n->getDoubleAttribute ("duration", 0.25)) - note.startBeats;
                    note.velocity = juce::jlimit (1, 127, juce::roundToInt (n->getDoubleAttribute ("vel", 0.8) * 127.0));

                    if (note.startBeats + note.lengthBeats > 0.0)
                        clip.notes.push_back (note);
                }

                if (clip.name.isEmpty())
                    clip.name = ctx.project.tracks[(size_t) track].name;

                ctx.project.tracks[(size_t) track].clips.push_back (clip);
            }
        }
    }

    void addClips (Context& ctx, const juce::XmlElement& clips, int track, const juce::String& unit, double offset)
    {
        const auto u = clips.getStringAttribute ("timeUnit", unit);

        for (auto* c : clips.getChildWithTagNameIterator ("Clip"))
            addClip (ctx, *c, track, u, offset);
    }

    // An automation lane: a track's volume or pan comes across, anything else is counted.
    void addPoints (Context& ctx, const juce::XmlElement& points, const juce::String& unit)
    {
        const auto u = points.getStringAttribute ("timeUnit", unit);
        auto* target = points.getChildByName ("Target");
        const auto id = target != nullptr ? target->getStringAttribute ("parameter") : juce::String();
        auto found = ctx.faderParams.find (id);

        if (found == ctx.faderParams.end())
        {
            ++ctx.automationLanes;
            return;
        }

        auto [track, isPan] = found->second;
        auto& lane = isPan ? ctx.project.tracks[(size_t) track].panAutomation : ctx.project.tracks[(size_t) track].volumeAutomation;
        const auto pointUnit = points.getStringAttribute ("unit", isPan ? "normalized" : "linear");

        for (auto* p : points.getChildWithTagNameIterator ("RealPoint"))
        {
            Import::AutomationPoint a;
            a.seconds = ctx.toSeconds (p->getDoubleAttribute ("time"), u);
            a.hold = p->getStringAttribute ("interpolation") == "hold";
            const double v = p->getDoubleAttribute ("value");

            if (isPan)
                a.value = pointUnit == "normalized" ? panValue (v) : (float) juce::jlimit (-1.0, 1.0, v);
            else
                a.value = pointUnit == "decibel" ? (float) v : juce::Decibels::gainToDecibels ((float) v, -100.0f);

            lane.push_back (a);
        }

        std::stable_sort (lane.begin(), lane.end(), [] (auto& a, auto& b) { return a.seconds < b.seconds; });
        ++ctx.automationImported;
    }

    // A <Lanes> (recursively): which track it's for, and its clips and markers.
    void addLanes (Context& ctx, const juce::XmlElement& lanes, int track, const juce::String& unit)
    {
        const auto u = lanes.getStringAttribute ("timeUnit", unit);

        if (lanes.hasAttribute ("track"))
        {
            auto id = lanes.getStringAttribute ("track");
            track = ctx.trackIndex.count (id) ? ctx.trackIndex[id] : ctx.channelIndex.count (id) ? ctx.channelIndex[id] : -1;
        }

        for (auto* child : lanes.getChildIterator())
        {
            auto tag = child->getTagName();

            if (tag == "Lanes")         addLanes (ctx, *child, track, u);
            else if (tag == "Clips")    addClips (ctx, *child, track, u, 0.0);
            else if (tag == "Points")   addPoints (ctx, *child, u);
            else if (tag == "Markers")
                for (auto* m : child->getChildWithTagNameIterator ("Marker"))
                    ctx.project.markers.push_back ({ m->getStringAttribute ("name"),
                                                     ctx.toSeconds (m->getDoubleAttribute ("time"), child->getStringAttribute ("timeUnit", u)) });
        }
    }

    // The tempo map: TempoAutomation's points (beats; or seconds, read as
    // steps), else the Transport's steady tempo.
    std::unique_ptr<Import::BeatTempoMap> readTempo (const juce::XmlElement* arrangement, double startBpm)
    {
        std::vector<Import::BeatTempoMap::Point> points;
        auto* tempo = arrangement != nullptr ? arrangement->getChildByName ("TempoAutomation") : nullptr;

        if (tempo != nullptr)
        {
            const auto unit = tempo->getStringAttribute ("timeUnit", arrangement->getStringAttribute ("timeUnit", "beats"));
            double lastSeconds = 0.0, lastBeat = 0.0, lastBpm = startBpm;

            for (auto* p : tempo->getChildWithTagNameIterator ("RealPoint"))
            {
                Import::BeatTempoMap::Point point;
                const double t = juce::jmax (0.0, p->getDoubleAttribute ("time"));
                point.bpm = p->getDoubleAttribute ("value", startBpm);
                point.rampToNext = p->getStringAttribute ("interpolation", "hold") == "linear";

                if (unit == "seconds")
                {
                    point.beat = lastBeat + (t - lastSeconds) * lastBpm / 60.0;
                    lastSeconds = t;
                    lastBeat = point.beat;
                    lastBpm = point.bpm;
                    point.rampToNext = false;   // (only steps can be placed exactly from seconds)
                }
                else
                {
                    point.beat = t;
                }

                points.push_back (point);
            }
        }

        return std::make_unique<Import::BeatTempoMap> (startBpm, std::move (points));
    }
}

juce::String Import::importDawProject (const juce::File& file, Project& project)
{
    juce::ZipFile zip (file);
    auto* entry = zip.getEntry ("project.xml");

    if (entry == nullptr)
        return file.getFileName() + " isn't a DAWproject (no project.xml inside).";

    std::unique_ptr<juce::InputStream> stream (zip.createStreamForEntry (*entry));
    auto xml = stream != nullptr ? juce::parseXML (stream->readEntireStreamAsString()) : nullptr;

    if (xml == nullptr || ! xml->hasTagName ("Project"))
        return "Couldn't read the project inside " + file.getFileName() + ".";

    project.name = file.getFileNameWithoutExtension();
    project.sourceFormat = "DAWproject";

    if (auto* app = xml->getChildByName ("Application"))
        project.sourceFormat << " (" << app->getStringAttribute ("name") << " " << app->getStringAttribute ("version") << ")";

    if (auto* transport = xml->getChildByName ("Transport"))
    {
        if (auto* tempo = transport->getChildByName ("Tempo"))
            project.bpm = juce::jlimit (20.0, 400.0, tempo->getDoubleAttribute ("value", 120.0));

        if (auto* sig = transport->getChildByName ("TimeSignature"))
        {
            project.timeSigNumerator = juce::jlimit (1, 64, sig->getIntAttribute ("numerator", 4));
            project.timeSigDenominator = juce::jlimit (1, 64, sig->getIntAttribute ("denominator", 4));
        }
    }

    auto* arrangement = xml->getChildByName ("Arrangement");

    Context ctx { project };
    ctx.zip = &zip;
    ctx.audioFolder = file.getSiblingFile (file.getFileNameWithoutExtension() + " Audio");
    ctx.tempo = readTempo (arrangement, project.bpm);
    ctx.tempo->fillProject (project);

    if (auto* structure = xml->getChildByName ("Structure"))
        for (auto* t : structure->getChildWithTagNameIterator ("Track"))
            addTrack (ctx, *t, -1);

    if (arrangement != nullptr)
    {
        const auto unit = arrangement->getStringAttribute ("timeUnit", "beats");

        for (auto* child : arrangement->getChildIterator())
        {
            if (child->hasTagName ("Lanes"))
                addLanes (ctx, *child, -1, unit);
            else if (child->hasTagName ("Markers"))
                for (auto* m : child->getChildWithTagNameIterator ("Marker"))
                    project.markers.push_back ({ m->getStringAttribute ("name"),
                                                 ctx.toSeconds (m->getDoubleAttribute ("time"), child->getStringAttribute ("timeUnit", unit)) });
        }
    }

    // Sends, now every channel is known.
    int unresolvedSends = 0;

    for (auto& s : ctx.sends)
    {
        auto dest = ctx.channelIndex.find (s.destination);

        if (dest == ctx.channelIndex.end() || dest->second == s.source)
        {
            ++unresolvedSends;
            continue;
        }

        project.tracks[(size_t) dest->second].receives.push_back ({ s.source, s.levelDb, s.preFader });
    }

    // A channel whose output goes to a bus (not the master, not its own folder).
    for (auto& [index, destination] : ctx.outputs)
    {
        if (destination.isEmpty() || destination == ctx.masterChannel)
            continue;

        auto dest = ctx.channelIndex.find (destination);

        if (dest != ctx.channelIndex.end() && dest->second != index && dest->second != ctx.parentOf[(size_t) index])
            project.tracks[(size_t) index].outputTo = dest->second;
    }

    if (unresolvedSends > 0)
        project.notes.add (juce::String (unresolvedSends) + " send(s) went to channels that weren't in the project.");

    if (! ctx.warped.isEmpty())
        project.notes.add ("Warped (stretched) audio came in unstretched: " + ctx.warped.joinIntoString (", ") + ".");

    if (ctx.automationLanes > 0)
        project.notes.add (juce::String (ctx.automationLanes) + " automation lane(s) for plugins or other parameters weren't brought in "
                           "(volume and pan automation was).");

    if (! ctx.missing.isEmpty())
        project.notes.add ("Audio not found (imported as offline clips): " + ctx.missing.joinIntoString (", ") + ".");

    return {};
}
