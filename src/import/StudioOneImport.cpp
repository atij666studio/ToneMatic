#include "StudioOneImport.h"

// Studio One .song (reverse-engineered from the user's "Bleeding Heart", S1 5):
//   Song/song.xml       <Song><Attributes x:id="Root"> tempo map (TempoMapSegment
//                       tempo = seconds per beat), time signatures, then
//                       <List x:id="Tracks">: MarkerTrack (MarkerEvent start, name),
//                       MediaTrack mediaType="Audio|Music" name mute solo, its
//                       <UID x:id="channelID"> and <List x:id="Events"> of
//                       AudioEvent / MusicPart (start, length, offset, clipID,
//                       timeFormat: 0 = seconds, 2 = beats).
//   Song/mediapool.xml  MusicClip / AudioClip mediaID -> <Url x:id="dataPath"|"path" url>.
//   Devices/audiomixer.xml        channels by <UID x:id="uniqueID">: gain (linear),
//                                 pan (0..1), mute, solo.
//   Devices/musictrackdevice.xml  a music track's channel -> instrumentOut (the
//                                 instrument's mixer channel) and destination
//                                 (friendlyName "n - <instrument>/MIDI Input").
//   Performances/*.musicx         UBJSON: { events: [ { start, length (beats),
//                                 pitch, velocity 0..1 }, ... ] }
namespace
{
    //==============================================================================
    // A small UBJSON reader (big-endian; the subset Studio One writes).
    struct Ubjson
    {
        const juce::uint8* p;
        const juce::uint8* end;

        bool ok() const   { return p < end; }

        juce::int64 readInt (juce::uint8 type)
        {
            auto be = [this] (int bytes)
            {
                juce::int64 v = 0;
                for (int i = 0; i < bytes && p < end; ++i) v = (v << 8) | *p++;
                return v;
            };

            switch (type)
            {
                case 'i': return (juce::int8) be (1);
                case 'U': return be (1);
                case 'I': return (juce::int16) be (2);
                case 'l': return (juce::int32) be (4);
                case 'L': return be (8);
                default:  return 0;
            }
        }

        juce::var readValue (juce::uint8 type)
        {
            switch (type)
            {
                case 'i': case 'U': case 'I': case 'l': case 'L':   return (juce::int64) readInt (type);
                case 'd': { auto bits = (juce::uint32) readInt ('l'); float f; std::memcpy (&f, &bits, 4); return f; }
                case 'D': { auto bits = (juce::uint64) readInt ('L'); double d; std::memcpy (&d, &bits, 8); return d; }
                case 'T': return true;
                case 'F': return false;
                case 'Z': case 'N': return {};
                case 'C': return juce::String::charToString ((juce::juce_wchar) (p < end ? *p++ : 0));
                case 'S': return readString();
                case '{': return readObject();
                case '[': return readArray();
                default:  return {};
            }
        }

        juce::String readString()
        {
            auto length = (int) readInt (p < end ? *p++ : 'i');
            length = juce::jlimit (0, (int) (end - p), length);
            juce::String s (juce::CharPointer_UTF8 ((const char*) p), (size_t) length);
            p += length;
            return s;
        }

        juce::var readObject()
        {
            auto* obj = new juce::DynamicObject();
            juce::var result (obj);

            while (ok() && *p != '}')
            {
                auto key = readString();
                if (! ok()) break;
                auto type = *p++;
                obj->setProperty (juce::Identifier (key.isNotEmpty() ? key : juce::String ("_")), readValue (type));
            }

            if (ok()) ++p;
            return result;
        }

        juce::var readArray()
        {
            juce::Array<juce::var> items;

            while (ok() && *p != ']')
                items.add (readValue (*p++));

            if (ok()) ++p;
            return items;
        }
    };

    juce::var readUbjson (const juce::MemoryBlock& data)
    {
        Ubjson u { (const juce::uint8*) data.getData(), (const juce::uint8*) data.getData() + data.getSize() };
        return u.ok() ? u.readValue (*u.p++) : juce::var();
    }

    //==============================================================================
    std::unique_ptr<juce::XmlElement> readXml (juce::ZipFile& zip, const juce::String& path)
    {
        if (auto* entry = zip.getEntry (path))
            if (std::unique_ptr<juce::InputStream> in (zip.createStreamForEntry (*entry)); in != nullptr)
                return juce::parseXML (in->readEntireStreamAsString());

        return {};
    }

    juce::MemoryBlock readData (juce::ZipFile& zip, const juce::String& path)
    {
        juce::MemoryBlock block;

        if (auto* entry = zip.getEntry (path))
            if (std::unique_ptr<juce::InputStream> in (zip.createStreamForEntry (*entry)); in != nullptr)
                in->readIntoMemoryBlock (block);

        return block;
    }

    // Every element (at any depth) with this tag.
    void collect (const juce::XmlElement& e, const juce::String& tag, juce::Array<const juce::XmlElement*>& out)
    {
        for (auto* c : e.getChildIterator())
        {
            if (c->hasTagName (tag)) out.add (c);
            collect (*c, tag, out);
        }
    }

    juce::String uidOf (const juce::XmlElement& e, const juce::String& id)
    {
        for (auto* c : e.getChildWithTagNameIterator ("UID"))
            if (c->getStringAttribute ("x:id") == id)
                return c->getStringAttribute ("uid");

        return {};
    }

    const juce::XmlElement* childWithId (const juce::XmlElement& e, const juce::String& tag, const juce::String& id)
    {
        for (auto* c : e.getChildWithTagNameIterator (tag))
            if (c->getStringAttribute ("x:id") == id)
                return c;

        return nullptr;
    }

    juce::String urlToPath (juce::String url)
    {
        url = juce::URL::removeEscapeChars (url);

        if (url.startsWith ("file:///")) return url.substring (8);
        if (url.startsWith ("file://"))  return url.substring (7);
        if (url.startsWith ("media:///")) return url.substring (9);
        return url;
    }
}

juce::String Import::importStudioOne (const juce::File& file, Project& project)
{
    juce::ZipFile zip (file);
    auto song = readXml (zip, "Song/song.xml");

    if (song == nullptr)
        return file.getFileName() + " isn't a Studio One song (no Song/song.xml inside).";

    project.name = file.getFileNameWithoutExtension();
    project.sourceFormat = "Studio One";

    if (auto meta = readXml (zip, "metainfo.xml"))
        for (auto* a : meta->getChildIterator())
            if (a->getStringAttribute ("id") == "Document:Generator")
                project.sourceFormat = a->getStringAttribute ("value", project.sourceFormat);

    juce::Array<const juce::XmlElement*> found;

    // The tempo map: segments from `start` (beats) at `tempo` (seconds per
    // beat). Studio One writes a ramp as many short steps. Segments millions
    // of beats out belong to its scratch pads, not the song.
    collect (*song, "TempoMapSegment", found);
    std::vector<BeatTempoMap::Point> tempoPoints;

    for (auto* s : found)
        if (const auto start = s->getDoubleAttribute ("start"); start >= 0.0 && start < 1.0e6)
            tempoPoints.push_back ({ start, 60.0 / juce::jlimit (0.1, 3.0, s->getDoubleAttribute ("tempo", 0.5)), false });

    const BeatTempoMap tempoMap (tempoPoints.empty() ? 120.0 : tempoPoints.front().bpm, tempoPoints);
    tempoMap.fillProject (project);

    found.clearQuick();
    collect (*song, "TimeSignatureMapSegment", found);

    if (auto* sig = found.getFirst())
    {
        project.timeSigNumerator = sig->getIntAttribute ("numerator", 4);
        project.timeSigDenominator = sig->getIntAttribute ("denominator", 4);
    }

    // A position on the timeline (seconds, or beats through the tempo map)...
    auto toSeconds = [&tempoMap] (const juce::XmlElement& e, const juce::String& attribute)
    {
        const double v = e.getDoubleAttribute (attribute);
        return e.getIntAttribute ("timeFormat", 0) == 2 ? tempoMap.toSeconds (v) : v;
    };

    // ...and a length measured from the event's start (or back from its end).
    auto lengthSeconds = [&tempoMap] (const juce::XmlElement& e, const juce::String& attribute, bool fromEnd = false)
    {
        const double v = e.getDoubleAttribute (attribute);

        if (e.getIntAttribute ("timeFormat", 0) != 2)
            return v;

        const double edge = e.getDoubleAttribute ("start") + (fromEnd ? e.getDoubleAttribute ("length") : 0.0);
        return fromEnd ? tempoMap.secondsBetween (edge - v, edge) : tempoMap.secondsBetween (edge, edge + v);
    };

    // The media pool: clip id -> the file it points at.
    std::map<juce::String, juce::String> media;

    if (auto pool = readXml (zip, "Song/mediapool.xml"))
        for (auto tag : { "MusicClip", "AudioClip" })
        {
            juce::Array<const juce::XmlElement*> clips;
            collect (*pool, tag, clips);

            for (auto* c : clips)
                for (auto* url : c->getChildWithTagNameIterator ("Url"))
                    media[c->getStringAttribute ("mediaID")] = urlToPath (url->getStringAttribute ("url"));
        }

    // Mixer channels by id, and each music track's instrument and its channel.
    std::map<juce::String, const juce::XmlElement*> channels;
    auto mixer = readXml (zip, "Devices/audiomixer.xml");

    if (mixer != nullptr)
        for (auto* group : mixer->getChildByName ("Attributes") != nullptr ? mixer->getChildByName ("Attributes")->getChildIterator()
                                                                            : mixer->getChildIterator())
            for (auto* ch : group->getChildIterator())
                if (auto id = uidOf (*ch, "uniqueID"); id.isNotEmpty())
                    channels[id] = ch;

    struct MusicRouting { juce::String mixerChannel, instrument; };
    std::map<juce::String, MusicRouting> musicRouting;

    if (auto music = readXml (zip, "Devices/musictrackdevice.xml"))
    {
        juce::Array<const juce::XmlElement*> list;
        collect (*music, "MusicTrackChannel", list);

        for (auto* ch : list)
        {
            MusicRouting r;

            for (auto* c : ch->getChildWithTagNameIterator ("Connection"))
            {
                if (c->getStringAttribute ("x:id") == "instrumentOut")
                    r.mixerChannel = c->getStringAttribute ("objectID").upToFirstOccurrenceOf ("/", false, false);
                else if (c->getStringAttribute ("x:id") == "destination")
                    r.instrument = c->getStringAttribute ("friendlyName").upToLastOccurrenceOf ("/", false, false)
                                                                        .fromFirstOccurrenceOf (" - ", false, false);
            }

            musicRouting[uidOf (*ch, "uniqueID")] = r;
        }
    }

    auto applyChannel = [] (Track& t, const juce::XmlElement& ch)
    {
        t.volumeDb = juce::Decibels::gainToDecibels ((float) ch.getDoubleAttribute ("gain", 1.0), -100.0f);
        t.pan = (float) juce::jlimit (-1.0, 1.0, ch.getDoubleAttribute ("pan", 0.5) * 2.0 - 1.0);
        t.muted = t.muted || ch.getBoolAttribute ("mute");
        t.solo = t.solo || ch.getBoolAttribute ("solo");

        juce::Array<const juce::XmlElement*> inserts;
        collect (ch, "Attributes", inserts);

        for (auto* a : inserts)
            if (a->getStringAttribute ("x:id") == "classInfo" && a->getStringAttribute ("name").isNotEmpty())
                t.pluginNames.addIfNotAlreadyThere (a->getStringAttribute ("name"));
    };

    const auto songFolder = file.getParentDirectory();
    juce::StringArray missing, instruments;
    int audioEvents = 0;

    juce::Array<const juce::XmlElement*> tracks;
    collect (*song, "MediaTrack", tracks);

    for (auto* xml : tracks)
    {
        Track t;
        t.name = xml->getStringAttribute ("name", "Track");
        t.muted = xml->getBoolAttribute ("mute");
        t.solo = xml->getBoolAttribute ("solo");
        const bool isMusic = xml->getStringAttribute ("mediaType") == "Music";
        const auto channelId = uidOf (*xml, "channelID");

        if (isMusic)
        {
            auto& r = musicRouting[channelId];

            if (channels.count (r.mixerChannel))
                applyChannel (t, *channels[r.mixerChannel]);

            if (r.instrument.isNotEmpty())
            {
                instruments.add ("\"" + t.name + "\" played " + r.instrument);
                t.instrument = r.instrument;
                t.pluginNames.removeString (r.instrument);
            }
        }
        else if (channels.count (channelId))
        {
            applyChannel (t, *channels[channelId]);
        }

        if (auto* events = childWithId (*xml, "List", "Events"))
            for (auto* e : events->getChildIterator())
            {
                Clip c;
                c.name = e->getStringAttribute ("name");
                c.startSeconds = toSeconds (*e, "start");
                c.lengthSeconds = lengthSeconds (*e, "length");
                const double startBeats = tempoMap.toBeats (c.startSeconds);
                const double lengthBeats = tempoMap.toBeats (c.startSeconds + c.lengthSeconds) - startBeats;
                const double localSecondsPerBeat = tempoMap.secondsBetween (startBeats, startBeats + 1.0);
                c.muted = e->getBoolAttribute ("mute");
                const auto path = media[e->getStringAttribute ("clipID")];

                if (e->hasTagName ("MusicPart"))
                {
                    c.isMidi = true;
                    const auto events = readUbjson (readData (zip, path))["events"];
                    const double offsetBeats = e->getDoubleAttribute ("offset") / (e->getIntAttribute ("timeFormat") == 2 ? 1.0 : localSecondsPerBeat);
                    const int transpose = e->getIntAttribute ("transpose");

                    if (auto* list = events.getArray())
                        for (auto& n : *list)
                        {
                            if (! n.hasProperty ("pitch"))
                                continue;

                            MidiNote note;
                            note.pitch = juce::jlimit (0, 127, (int) n["pitch"] + transpose);
                            note.startBeats = (double) n["start"] - offsetBeats;
                            note.lengthBeats = juce::jmax (1.0 / 64.0, (double) n["length"]);
                            note.velocity = juce::jlimit (1, 127, juce::roundToInt ((double) n["velocity"] * 127.0));

                            if (note.startBeats >= 0.0 && note.startBeats < lengthBeats)
                                c.notes.push_back (note);
                        }

                    t.clips.push_back (c);
                }
                else if (e->hasTagName ("AudioEvent"))
                {
                    c.sourceOffsetSeconds = e->getIntAttribute ("timeFormat", 0) == 2 ? e->getDoubleAttribute ("offset") * localSecondsPerBeat
                                                                                      : e->getDoubleAttribute ("offset");
                    juce::File f (path);

                    // Moved since: try the song's own Media folder, then beside it.
                    for (auto candidate : { f, songFolder.getChildFile ("Media").getChildFile (f.getFileName()), songFolder.getChildFile (f.getFileName()) })
                        if (candidate.existsAsFile()) { f = candidate; break; }

                    if (! f.existsAsFile())
                        missing.addIfNotAlreadyThere (f.getFileName());

                    c.audioFile = f;
                    c.gainDb = juce::Decibels::gainToDecibels ((float) e->getDoubleAttribute ("gain", 1.0), -100.0f);
                    c.fadeInSeconds = lengthSeconds (*e, "fadeInLength");
                    c.fadeOutSeconds = lengthSeconds (*e, "fadeOutLength", true);
                    t.clips.push_back (c);
                    ++audioEvents;
                }
            }

        project.tracks.push_back (t);
    }

    // Markers.
    found.clearQuick();
    collect (*song, "MarkerEvent", found);

    for (auto* m : found)
        if (m->getIntAttribute ("markerType", 0) < 2)   // 2 / 3: the song's start and end
            project.markers.push_back ({ m->getStringAttribute ("name"), toSeconds (*m, "start") });

    if (! instruments.isEmpty())
        project.notes.add ("Instruments: " + instruments.joinIntoString ("; ") + " -- the tracks got a General MIDI sound for now.");

    if (! missing.isEmpty())
        project.notes.add ("Audio not found (imported as offline clips): " + missing.joinIntoString (", ") + ".");

    return {};
}
