#include "Atmos.h"
#include "Ambisonics.h"
#include "SpatialPanner.h"
#include "ExportDialog.h"
#include "RenderSafety.h"
#include "EngineHelpers.h"
#include "ui/HardwareStyle.h"
#include "pt/PTColours.h"

namespace Atmos
{
namespace
{
    const juce::Identifier atmosType { "TONEMATIC_ATMOS" }, roleProp { "tonematicAtmosRole" };
    constexpr double masterRate = 48000.0;   // Dolby's: Atmos masters are 48 kHz / 24-bit
    constexpr int maxObjects = 118, bedChannels = 10;
    bool forceBW64 = false;   // (the self-test: the over-4 GB layout on a small file)

    // The 7.1.2 bed: Dolby's room-centric speaker labels, ADM polar positions (azimuth + to the left).
    struct BedChannel { const char* label; const char* name; float azimuth, elevation; };
    const BedChannel bed[bedChannels] =
    {
        { "RC_L", "RoomCentricLeft", 30.0f, 0.0f },               { "RC_R", "RoomCentricRight", -30.0f, 0.0f },
        { "RC_C", "RoomCentricCenter", 0.0f, 0.0f },              { "RC_LFE", "RoomCentricLFE", 0.0f, -30.0f },
        { "RC_Lss", "RoomCentricLeftSideSurround", 90.0f, 0.0f }, { "RC_Rss", "RoomCentricRightSideSurround", -90.0f, 0.0f },
        { "RC_Lrs", "RoomCentricLeftRearSurround", 135.0f, 0.0f },{ "RC_Rrs", "RoomCentricRightRearSurround", -135.0f, 0.0f },
        { "RC_Ltm", "RoomCentricLeftTopMiddle", 90.0f, 45.0f },   { "RC_Rtm", "RoomCentricRightTopMiddle", -90.0f, 45.0f },
    };

    SpatialPanner* findPanner (te::AudioTrack& t)
    {
        for (auto* p : t.pluginList)
            if (auto* sp = dynamic_cast<SpatialPanner*> (p))
                return sp;

        return nullptr;
    }

    juce::String admTime (double seconds)
    {
        seconds = juce::jmax (0.0, seconds);
        const int h = (int) (seconds / 3600.0), m = (int) (std::fmod (seconds, 3600.0) / 60.0);
        const double s = std::fmod (seconds, 60.0);
        return juce::String (h).paddedLeft ('0', 2) + ":" + juce::String (m).paddedLeft ('0', 2) + ":"
             + juce::String (s, 5).paddedLeft ('0', 8);
    }

    juce::String hex (int value, int digits)   { return juce::String::toHexString (value).toUpperCase().paddedLeft ('0', digits); }
    juce::String num (float v)                 { return juce::String (v, 6); }
    juce::String xmlEscape (const juce::String& s) { return s.replace ("&", "&amp;").replace ("<", "&lt;").replace (">", "&gt;").replace ("\"", "&quot;"); }
}

//==============================================================================
const juce::StringArray& roleNames()
{
    static const juce::StringArray names { "Bed: Front L/R", "Bed: Centre", "Bed: LFE", "Bed: Side Surrounds", "Bed: Rear Surrounds",
                                           "Bed: Top Pair", "Object", "Not in the Atmos mix" };
    return names;
}

Role getRole (te::AudioTrack& t)
{
    if (t.state.hasProperty (roleProp))
        return (Role) juce::jlimit (0, (int) Role::excluded, (int) t.state[roleProp]);

    return findPanner (t) != nullptr ? Role::object : Role::frontLR;   // (panned in 3D already: an object)
}

void setRole (te::AudioTrack& t, Role role)
{
    t.state.setProperty (roleProp, (int) role, &t.edit.getUndoManager());
    auto* panner = findPanner (t);

    if (role == Role::object && ! isOn (t.edit))
        setOn (t.edit, true);   // (an object means an Atmos mix)

    if (role == Role::object && panner == nullptr)
    {
        if (auto p = t.edit.getPluginCache().createNewPlugin (SpatialPanner::xmlTypeName, {}))
            t.pluginList.insertPlugin (p, juce::jmax (0, t.pluginList.indexOf (t.getVolumePlugin())), nullptr);
    }
    else if (panner != nullptr)
    {
        panner->setEnabled (role == Role::object && isOn (t.edit));   // (a bed track isn't positioned)
    }
}

bool isOn (te::Edit& e)             { return (bool) e.state.getChildWithName (atmosType).getProperty ("on", false); }
void setOn (te::Edit& e, bool on)
{
    e.state.getOrCreateChildWithName (atmosType, nullptr).setProperty ("on", on, &e.getUndoManager());

    // On: every object heard where it is (its 3D Panner); off, the plain stereo mix.
    for (auto* t : te::getAudioTracks (e))
        if (auto* p = findPanner (*t); p != nullptr && getRole (*t) == Role::object)
            p->setEnabled (on);
}

//==============================================================================
Position fromPanner (float azimuthDegrees, float elevationDegrees, float distanceMetres)
{
    // The direction onto the room's walls (a square), raised by the elevation;
    // nearer than 1 m moves it in towards the middle of the room.
    const float a = juce::degreesToRadians (azimuthDegrees), e = juce::degreesToRadians (juce::jlimit (0.0f, 90.0f, elevationDegrees));
    const float sx = std::sin (a), sy = std::cos (a);
    const float m = juce::jmax (std::abs (sx), std::abs (sy), 1.0e-6f);
    const float r = juce::jlimit (0.0f, 1.0f, distanceMetres);
    const float h = std::cos (e);

    Position p;
    p.x = juce::jlimit (-1.0f, 1.0f, sx / m * h * r);
    p.y = juce::jlimit (-1.0f, 1.0f, sy / m * h * r);
    p.z = juce::jlimit (0.0f, 1.0f, std::sin (e) * r);
    return p;
}

void toPanner (Position p, float& azimuthDegrees, float& elevationDegrees, float& distanceMetres)
{
    const float m = juce::jmax (std::abs (p.x), std::abs (p.y));
    azimuthDegrees = m > 1.0e-4f ? juce::radiansToDegrees (std::atan2 (p.x, p.y)) : azimuthDegrees;
    elevationDegrees = juce::radiansToDegrees (std::atan2 (juce::jmax (0.0f, p.z), m));
    distanceMetres = juce::jlimit (0.3f, 1.0f, std::sqrt (m * m + p.z * p.z));
}

const juce::StringArray& speakerNames()
{
    static const juce::StringArray names { "L", "R", "C", "LFE", "Lss", "Rss", "Lrs", "Rrs", "Ltf", "Rtf", "Ltr", "Rtr" };
    return names;
}

std::array<float, numSpeakers> speakerGains (Position p)
{
    // Cartesian amplitude panning (as Dolby's renderer does for its room):
    // between the ear-level and top layers by height, between the layer's
    // rows (front / side / rear) by depth, between a row's speakers by x --
    // each step constant power.
    struct Row { float y; std::vector<std::pair<float, int>> speakers; };   // x, speaker index
    static const std::vector<Row> earLayer = { { 1.0f, { { -1.0f, 0 }, { 0.0f, 2 }, { 1.0f, 1 } } },
                                               { 0.0f, { { -1.0f, 4 }, { 1.0f, 5 } } },
                                               { -1.0f, { { -1.0f, 6 }, { 1.0f, 7 } } } };
    static const std::vector<Row> topLayer = { { 0.5f, { { -1.0f, 8 }, { 1.0f, 9 } } },
                                               { -0.5f, { { -1.0f, 10 }, { 1.0f, 11 } } } };

    std::array<float, numSpeakers> g {};
    auto pair = [] (float v, float a, float b, float& wa, float& wb)   // constant-power split of v between a and b
    {
        const float t = b == a ? 0.0f : juce::jlimit (0.0f, 1.0f, (v - a) / (b - a));
        wa = std::cos (t * juce::MathConstants<float>::halfPi);
        wb = std::sin (t * juce::MathConstants<float>::halfPi);
    };

    auto panRow = [&] (const Row& row, float weight)
    {
        const auto& s = row.speakers;

        if (p.x <= s.front().first) { g[(size_t) s.front().second] += weight * weight; return; }
        if (p.x >= s.back().first)  { g[(size_t) s.back().second] += weight * weight; return; }

        for (size_t i = 0; i + 1 < s.size(); ++i)
            if (p.x >= s[i].first && p.x <= s[i + 1].first)
            {
                float wa, wb;
                pair (p.x, s[i].first, s[i + 1].first, wa, wb);
                g[(size_t) s[i].second] += (weight * wa) * (weight * wa);   // (powers, square-rooted at the end)
                g[(size_t) s[i + 1].second] += (weight * wb) * (weight * wb);
                return;
            }
    };

    auto panLayer = [&] (const std::vector<Row>& rows, float weight)
    {
        if (weight <= 0.0f)
            return;

        if (p.y >= rows.front().y) { panRow (rows.front(), weight); return; }
        if (p.y <= rows.back().y)  { panRow (rows.back(), weight); return; }

        for (size_t i = 0; i + 1 < rows.size(); ++i)
            if (p.y <= rows[i].y && p.y >= rows[i + 1].y)
            {
                float wa, wb;
                pair (p.y, rows[i].y, rows[i + 1].y, wa, wb);
                panRow (rows[i], weight * wa);
                panRow (rows[i + 1], weight * wb);
                return;
            }
    };

    float earWeight, topWeight;
    pair (juce::jlimit (0.0f, 1.0f, p.z), 0.0f, 1.0f, earWeight, topWeight);
    panLayer (earLayer, earWeight);
    panLayer (topLayer, topWeight);

    for (auto& v : g)
        v = std::sqrt (v);

    return g;
}

//==============================================================================
namespace
{
    // One object's positions over the mix: from its 3D Panner (sampled every
    // 0.1 s where automated, merged while it stays put).
    struct Block { double start, length; Position position; float size; };

    std::vector<Block> positionsOf (te::AudioTrack& t, double length, float spreadDegrees)
    {
        std::vector<Block> blocks;
        auto* p = findPanner (t);

        auto at = [&] (double seconds)
        {
            if (p == nullptr)
                return Position();

            const auto time = te::TimePosition::fromSeconds (seconds);
            return fromPanner (te::getValueAt (*p->azimuth, time) + spreadDegrees, te::getValueAt (*p->elevation, time),
                               te::getValueAt (*p->distance, time));
        };

        const bool automated = p != nullptr && (p->azimuth->hasAutomationPoints() || p->elevation->hasAutomationPoints()
                                                 || p->distance->hasAutomationPoints());
        const double step = automated ? 0.1 : length;

        for (double s = 0.0; s < length - 1.0e-9; s += step)
        {
            const auto pos = at (s);
            const double len = juce::jmin (step, length - s);

            if (! blocks.empty() && std::abs (blocks.back().position.x - pos.x) < 0.002f && std::abs (blocks.back().position.y - pos.y) < 0.002f
                 && std::abs (blocks.back().position.z - pos.z) < 0.002f)
                blocks.back().length += len;
            else
                blocks.push_back ({ s, len, pos, 0.0f });
        }

        if (blocks.empty())
            blocks.push_back ({ 0.0, length, at (0.0), 0.0f });

        return blocks;
    }

    // A stem: these tracks alone (their folder parents too), no master
    // plugins, 3D Panners off (an object's position is metadata, not baked in),
    // 48 kHz float stereo.
    bool renderStem (te::Edit& edit, const juce::Array<te::AudioTrack*>& tracks, const juce::File& out, te::TimeRange range)
    {
        auto all = te::getAllTracks (edit);
        juce::BigInteger bits;

        for (auto* t : tracks)
        {
            bits.setBit (all.indexOf (t));

            for (auto* parent = t->getParentFolderTrack(); parent != nullptr; parent = parent->getParentFolderTrack())
                bits.setBit (all.indexOf (parent));
        }

        std::vector<te::Plugin::Ptr> switchedOff;

        for (auto* t : tracks)
            if (auto* p = findPanner (*t); p != nullptr && p->isEnabled())
            {
                p->setEnabled (false);
                switchedOff.push_back (p);
            }

        Export::flushPendingPluginUpdates (edit);
        bool ok = false;

        {
            const te::Edit::ScopedRenderStatus renderStatus (edit, true);
            te::Renderer::Parameters p (edit);
            p.tracksToDo = bits;
            p.destFile = out;
            p.audioFormat = edit.engine.getAudioFileFormatManager().getWavFormat();
            p.bitDepth = 32;
            RenderSafety::prepare (p, edit);
            p.sampleRateForAudio = masterRate;
            p.time = range;
            p.usePlugins = true;
            p.useMasterPlugins = false;
            p.canRenderInMono = false;
            p.checkNodesForAudio = false;   // (a silent stem is still a stem)
            p.channelConfig = te::ChannelConfiguration::stereo();
            out.deleteFile();
            ok = te::Renderer::renderToFile ("Atmos stem", p).existsAsFile();
        }

        for (auto& p : switchedOff)
            p->setEnabled (true);

        return ok;
    }

    // A rendered stem, read whole (float stereo at 48 kHz), to the mix's length.
    juce::AudioBuffer<float> readStem (te::Engine& engine, const juce::File& f, juce::int64 frames)
    {
        juce::AudioBuffer<float> b (2, (int) frames);
        b.clear();

        if (std::unique_ptr<juce::AudioFormatReader> r { engine.getAudioFileFormatManager().readFormatManager.createReaderFor (f) })
        {
            const int n = (int) juce::jmin<juce::int64> (frames, r->lengthInSamples);
            r->read (&b, 0, n, 0, true, true);
        }

        return b;
    }

    // Everything the exports need: bed stems (by role) and object stems, read in.
    struct Mix
    {
        juce::int64 frames = 0;
        std::array<juce::AudioBuffer<float>, 6> beds;   // frontLR, centre, lfe, side, rear, top
        std::array<bool, 6> hasBed {};

        struct Object
        {
            juce::String name;
            juce::AudioBuffer<float> audio;   // one channel
            std::vector<Block> blocks;
        };

        std::vector<Object> objects;
        juce::StringArray notes;
    };

    bool gather (te::Edit& edit, Mix& mix, const juce::File& work)
    {
        const double length = edit.getLength().inSeconds();

        if (length <= 0.0)
            return false;

        const te::TimeRange range { te::TimePosition(), te::TimePosition::fromSeconds (length) };
        mix.frames = (juce::int64) std::ceil (length * masterRate);
        work.createDirectory();

        std::array<juce::Array<te::AudioTrack*>, 6> bedTracks;
        juce::Array<te::AudioTrack*> objectTracks;

        for (auto* t : te::getAudioTracks (edit))
        {
            if (! t->shouldBePlayed())
                continue;

            const auto role = getRole (*t);

            if (role == Role::object)
                objectTracks.add (t);
            else if (role != Role::excluded)
                bedTracks[(size_t) role].add (t);
        }

        for (size_t i = 0; i < bedTracks.size(); ++i)
        {
            if (bedTracks[i].isEmpty())
                continue;

            auto f = work.getChildFile ("bed" + juce::String ((int) i) + ".wav");

            if (renderStem (edit, bedTracks[i], f, range))
            {
                mix.beds[i] = readStem (edit.engine, f, mix.frames);
                mix.hasBed[i] = true;
            }

            f.deleteFile();
        }

        for (auto* t : objectTracks)
        {
            auto f = work.getChildFile ("object" + juce::String (objectTracks.indexOf (t)) + ".wav");

            if (! renderStem (edit, { t }, f, range))
                continue;

            auto audio = readStem (edit.engine, f, mix.frames);
            f.deleteFile();

            // A stereo track is two objects, its halves either side (the panner's Width); a mono one, one.
            const float peak = audio.getMagnitude (0, audio.getNumSamples());
            float difference = 0.0f;

            for (int i = 0; i < audio.getNumSamples(); ++i)
                difference = juce::jmax (difference, std::abs (audio.getSample (0, i) - audio.getSample (1, i)));

            const float spread = findPanner (*t) != nullptr ? findPanner (*t)->width->getCurrentValue() * 30.0f : 0.0f;

            if (difference <= peak * 1.0e-3f)
            {
                Mix::Object o { t->getName(), juce::AudioBuffer<float> (1, audio.getNumSamples()), positionsOf (*t, length, 0.0f) };
                o.audio.copyFrom (0, 0, audio, 0, 0, audio.getNumSamples());
                mix.objects.push_back (std::move (o));
            }
            else
            {
                for (int ch = 0; ch < 2; ++ch)
                {
                    Mix::Object o { t->getName() + (ch == 0 ? " L" : " R"), juce::AudioBuffer<float> (1, audio.getNumSamples()),
                                    positionsOf (*t, length, ch == 0 ? -spread : spread) };
                    o.audio.copyFrom (0, 0, audio, ch, 0, audio.getNumSamples());
                    o.audio.applyGain (0.7071f);   // (the panner plays each half at half power)
                    mix.objects.push_back (std::move (o));
                }
            }
        }

        if ((int) mix.objects.size() > maxObjects)
        {
            mix.notes.add (juce::String ((int) mix.objects.size() - maxObjects) + " objects past Dolby's " + juce::String (maxObjects) + " were left out");
            mix.objects.resize ((size_t) maxObjects);
        }

        work.deleteRecursively();
        return true;
    }

    //==============================================================================
    // A 24-bit PCM WAV, RIFF -- or BW64 with a ds64 chunk past 4 GB -- with any
    // extra chunks before the audio. `fill` gives the audio a block at a time.
    struct Chunk { juce::String id; juce::MemoryBlock data; };

    bool writeWave (const juce::File& dest, int channels, juce::int64 frames, juce::uint32 channelMask, const std::vector<Chunk>& chunks,
                    const std::function<void (juce::int64 start, int n, juce::AudioBuffer<float>&)>& fill)
    {
        const int blockAlign = channels * 3;
        const juce::uint64 dataBytes = (juce::uint64) frames * (juce::uint64) blockAlign;
        const bool extensible = channelMask != 0;
        const juce::uint32 fmtSize = extensible ? 40 : 16;
        juce::uint64 riffBytes = 4 + (8 + fmtSize);

        for (auto& c : chunks)
            riffBytes += 8 + c.data.getSize() + (c.data.getSize() & 1);

        riffBytes += 8 + dataBytes + (dataBytes & 1);
        const bool big = riffBytes + 36 > 0xffffffffull || forceBW64;   // (then BW64, with the ds64 chunk)

        if (big)
            riffBytes += 8 + 28;

        dest.deleteFile();
        juce::FileOutputStream out (dest);

        if (! out.openedOk())
            return false;

        auto id = [&] (const char* s) { out.write (s, 4); };
        out.setPosition (0);
        id (big ? "BW64" : "RIFF");
        out.writeInt (big ? (int) 0xffffffff : (int) (juce::uint32) riffBytes);
        id ("WAVE");

        if (big)
        {
            id ("ds64");
            out.writeInt (28);
            out.writeInt64 ((juce::int64) riffBytes);
            out.writeInt64 ((juce::int64) dataBytes);
            out.writeInt64 (frames);
            out.writeInt (0);   // (no table)
        }

        id ("fmt ");
        out.writeInt ((int) fmtSize);
        out.writeShort ((short) (extensible ? 0xfffe : 1));
        out.writeShort ((short) channels);
        out.writeInt ((int) masterRate);
        out.writeInt ((int) masterRate * blockAlign);
        out.writeShort ((short) blockAlign);
        out.writeShort (24);

        if (extensible)
        {
            static const juce::uint8 pcmGuid[16] = { 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 };
            out.writeShort (22);
            out.writeShort (24);
            out.writeInt ((int) channelMask);
            out.write (pcmGuid, 16);
        }

        for (auto& c : chunks)
        {
            out.write (c.id.toRawUTF8(), 4);
            out.writeInt ((int) c.data.getSize());
            out.write (c.data.getData(), c.data.getSize());

            if (c.data.getSize() & 1)
                out.writeByte (0);
        }

        id ("data");
        out.writeInt (big ? (int) 0xffffffff : (int) (juce::uint32) dataBytes);

        const int blockFrames = 4096;
        juce::AudioBuffer<float> block (channels, blockFrames);
        juce::HeapBlock<juce::uint8> bytes ((size_t) blockFrames * (size_t) blockAlign);

        for (juce::int64 pos = 0; pos < frames; pos += blockFrames)
        {
            const int n = (int) juce::jmin<juce::int64> (blockFrames, frames - pos);
            block.clear();
            fill (pos, n, block);
            auto* b = bytes.get();

            for (int i = 0; i < n; ++i)
                for (int ch = 0; ch < channels; ++ch)
                {
                    const auto v = (juce::int32) juce::roundToInt (juce::jlimit (-1.0f, 8388607.0f / 8388608.0f, block.getSample (ch, i)) * 8388608.0f);
                    *b++ = (juce::uint8) (v & 0xff);
                    *b++ = (juce::uint8) ((v >> 8) & 0xff);
                    *b++ = (juce::uint8) ((v >> 16) & 0xff);
                }

            if (! out.write (bytes.get(), (size_t) n * (size_t) blockAlign))
                return false;
        }

        if (dataBytes & 1)
            out.writeByte (0);

        out.flush();
        return out.getStatus().wasOk();
    }

    // The ADM metadata (ITU-R BS.2076) for the bed and the objects, channels in file order.
    juce::String admXml (const juce::String& title, const Mix& mix, double length)
    {
        juce::String x;
        const auto duration = admTime (length);
        auto line = [&x] (int indent, const juce::String& s) { x << juce::String::repeatedString (" ", indent * 2) << s << "\n"; };

        line (0, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>");
        line (0, "<ebuCoreMain xmlns:dc=\"http://purl.org/dc/elements/1.1/\" xmlns=\"urn:ebu:metadata-schema:ebuCore_2014\" "
                 "xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\" "
                 "xsi:schemaLocation=\"urn:ebu:metadata-schema:ebuCore_2014 eBuCore.xsd\" xml:lang=\"en\">");
        line (1, "<coreMetadata>");
        line (2, "<format>");
        line (3, "<audioFormatExtended version=\"ITU-R_BS.2076-2\">");

        const int numObjects = (int) mix.objects.size();
        auto objectChannel = [] (int i) { return "0003" + hex (0x1001 + i, 4); };   // yyyyxxxx of object i's formats
        auto bedChannel = [] (int i)    { return "0001" + hex (0x1001 + i, 4); };

        // Programme and contents: the bed, then one per object (as Dolby's files do).
        line (4, "<audioProgramme audioProgrammeID=\"APR_1001\" audioProgrammeName=\"" + xmlEscape (title) + "\" start=\"00:00:00.00000\" end=\"" + duration + "\">");
        line (5, "<audioContentIDRef>ACO_1001</audioContentIDRef>");

        for (int i = 0; i < numObjects; ++i)
            line (5, "<audioContentIDRef>ACO_" + hex (0x1002 + i, 4) + "</audioContentIDRef>");

        line (4, "</audioProgramme>");
        line (4, "<audioContent audioContentID=\"ACO_1001\" audioContentName=\"Bed\"><audioObjectIDRef>AO_1001</audioObjectIDRef></audioContent>");

        for (int i = 0; i < numObjects; ++i)
            line (4, "<audioContent audioContentID=\"ACO_" + hex (0x1002 + i, 4) + "\" audioContentName=\"" + xmlEscape (mix.objects[(size_t) i].name)
                     + "\"><audioObjectIDRef>AO_" + hex (0x1002 + i, 4) + "</audioObjectIDRef></audioContent>");

        // Objects: the bed (its ten track UIDs), then each object (its one).
        line (4, "<audioObject audioObjectID=\"AO_1001\" audioObjectName=\"Bed\" start=\"00:00:00.00000\" duration=\"" + duration + "\">");
        line (5, "<audioPackFormatIDRef>AP_00011001</audioPackFormatIDRef>");

        for (int i = 0; i < bedChannels; ++i)
            line (5, "<audioTrackUIDRef>ATU_" + hex (1 + i, 8) + "</audioTrackUIDRef>");

        line (4, "</audioObject>");

        for (int i = 0; i < numObjects; ++i)
        {
            line (4, "<audioObject audioObjectID=\"AO_" + hex (0x1002 + i, 4) + "\" audioObjectName=\"" + xmlEscape (mix.objects[(size_t) i].name)
                     + "\" start=\"00:00:00.00000\" duration=\"" + duration + "\">");
            line (5, "<audioPackFormatIDRef>AP_" + objectChannel (i) + "</audioPackFormatIDRef>");
            line (5, "<audioTrackUIDRef>ATU_" + hex (1 + bedChannels + i, 8) + "</audioTrackUIDRef>");
            line (4, "</audioObject>");
        }

        // Pack formats.
        line (4, "<audioPackFormat audioPackFormatID=\"AP_00011001\" audioPackFormatName=\"RoomCentric_7.1.2\" typeLabel=\"0001\" typeDefinition=\"DirectSpeakers\">");

        for (int i = 0; i < bedChannels; ++i)
            line (5, "<audioChannelFormatIDRef>AC_" + bedChannel (i) + "</audioChannelFormatIDRef>");

        line (4, "</audioPackFormat>");

        for (int i = 0; i < numObjects; ++i)
            line (4, "<audioPackFormat audioPackFormatID=\"AP_" + objectChannel (i) + "\" audioPackFormatName=\"" + xmlEscape (mix.objects[(size_t) i].name)
                     + "\" typeLabel=\"0003\" typeDefinition=\"Objects\"><audioChannelFormatIDRef>AC_" + objectChannel (i)
                     + "</audioChannelFormatIDRef></audioPackFormat>");

        // Channel formats: the bed's speakers, then each object's positions over time.
        for (int i = 0; i < bedChannels; ++i)
        {
            line (4, "<audioChannelFormat audioChannelFormatID=\"AC_" + bedChannel (i) + "\" audioChannelFormatName=\"" + bed[i].name
                     + "\" typeLabel=\"0001\" typeDefinition=\"DirectSpeakers\">");

            if (i == 3)
                line (5, "<frequency typeDefinition=\"lowPass\">120</frequency>");

            line (5, "<audioBlockFormat audioBlockFormatID=\"AB_" + bedChannel (i) + "_00000001\">");
            line (6, "<speakerLabel>" + juce::String (bed[i].label) + "</speakerLabel>");
            line (6, "<position coordinate=\"azimuth\">" + num (bed[i].azimuth) + "</position>");
            line (6, "<position coordinate=\"elevation\">" + num (bed[i].elevation) + "</position>");
            line (6, "<position coordinate=\"distance\">1.000000</position>");
            line (5, "</audioBlockFormat>");
            line (4, "</audioChannelFormat>");
        }

        for (int i = 0; i < numObjects; ++i)
        {
            const auto& o = mix.objects[(size_t) i];
            line (4, "<audioChannelFormat audioChannelFormatID=\"AC_" + objectChannel (i) + "\" audioChannelFormatName=\"" + xmlEscape (o.name)
                     + "\" typeLabel=\"0003\" typeDefinition=\"Objects\">");

            for (size_t b = 0; b < o.blocks.size(); ++b)
            {
                const auto& block = o.blocks[b];
                line (5, "<audioBlockFormat audioBlockFormatID=\"AB_" + objectChannel (i) + "_" + hex ((int) b + 1, 8) + "\" rtime=\""
                         + admTime (block.start) + "\" duration=\"" + admTime (block.length) + "\">");
                line (6, "<cartesian>1</cartesian>");
                line (6, "<position coordinate=\"X\">" + num (block.position.x) + "</position>");
                line (6, "<position coordinate=\"Y\">" + num (block.position.y) + "</position>");
                line (6, "<position coordinate=\"Z\">" + num (block.position.z) + "</position>");
                line (6, "<width>" + num (block.size) + "</width>");
                line (6, "<depth>" + num (block.size) + "</depth>");
                line (6, "<height>" + num (block.size) + "</height>");
                line (6, "<gain>1.000000</gain>");
                line (5, "</audioBlockFormat>");
            }

            line (4, "</audioChannelFormat>");
        }

        // Stream and track formats (PCM), and the track UIDs (one per file channel).
        const int total = bedChannels + numObjects;

        for (int c = 0; c < total; ++c)
        {
            const auto yx = c < bedChannels ? bedChannel (c) : objectChannel (c - bedChannels);
            line (4, "<audioStreamFormat audioStreamFormatID=\"AS_" + yx + "\" audioStreamFormatName=\"PCM_" + yx
                     + "\" formatLabel=\"0001\" formatDefinition=\"PCM\"><audioChannelFormatIDRef>AC_" + yx
                     + "</audioChannelFormatIDRef><audioTrackFormatIDRef>AT_" + yx + "_01</audioTrackFormatIDRef></audioStreamFormat>");
        }

        for (int c = 0; c < total; ++c)
        {
            const auto yx = c < bedChannels ? bedChannel (c) : objectChannel (c - bedChannels);
            line (4, "<audioTrackFormat audioTrackFormatID=\"AT_" + yx + "_01\" audioTrackFormatName=\"PCM_" + yx
                     + "\" formatLabel=\"0001\" formatDefinition=\"PCM\"><audioStreamFormatIDRef>AS_" + yx + "</audioStreamFormatIDRef></audioTrackFormat>");
        }

        for (int c = 0; c < total; ++c)
        {
            const auto yx = c < bedChannels ? bedChannel (c) : objectChannel (c - bedChannels);
            const auto pack = c < bedChannels ? juce::String ("00011001") : objectChannel (c - bedChannels);
            line (4, "<audioTrackUID UID=\"ATU_" + hex (1 + c, 8) + "\" sampleRate=\"48000\" bitDepth=\"24\"><audioTrackFormatIDRef>AT_" + yx
                     + "_01</audioTrackFormatIDRef><audioPackFormatIDRef>AP_" + pack + "</audioPackFormatIDRef></audioTrackUID>");
        }

        line (3, "</audioFormatExtended>");
        line (2, "</format>");
        line (1, "</coreMetadata>");
        line (0, "</ebuCoreMain>");
        return x;
    }

    // The chna chunk (BS.2088): each file channel's track UID, track format and pack format.
    juce::MemoryBlock chnaChunk (int bedCount, int objectCount)
    {
        juce::MemoryOutputStream m;
        const int total = bedCount + objectCount;
        m.writeShort ((short) total);
        m.writeShort ((short) total);

        auto fixed = [&m] (const juce::String& s, int length)
        {
            for (int i = 0; i < length; ++i)
                m.writeByte (i < s.length() ? (char) s[i] : (char) 0);
        };

        for (int c = 0; c < total; ++c)
        {
            const auto yx = c < bedCount ? "0001" + hex (0x1001 + c, 4) : "0003" + hex (0x1001 + c - bedCount, 4);
            m.writeShort ((short) (c + 1));
            fixed ("ATU_" + hex (1 + c, 8), 12);
            fixed ("AT_" + yx + "_01", 14);
            fixed ("AP_" + (c < bedCount ? juce::String ("00011001") : yx), 11);
            m.writeByte (0);
        }

        return m.getMemoryBlock();
    }

    // The bed's six stems into the ten bed channels (L R C LFE Lss Rss Lrs Rrs Ltm Rtm).
    void fillBed (const Mix& mix, juce::int64 start, int n, juce::AudioBuffer<float>& out, int firstChannel)
    {
        auto copy = [&] (int stem, int stemChannel, int channel)
        {
            if (mix.hasBed[(size_t) stem])
                out.addFrom (firstChannel + channel, 0, mix.beds[(size_t) stem], stemChannel, (int) start, n);
        };

        auto mono = [&] (int stem, int channel)
        {
            if (mix.hasBed[(size_t) stem])
                for (int ch = 0; ch < 2; ++ch)
                    out.addFrom (firstChannel + channel, 0, mix.beds[(size_t) stem], ch, (int) start, n, 0.5f);
        };

        copy (0, 0, 0); copy (0, 1, 1);   // front L / R
        mono (1, 2);                      // centre
        mono (2, 3);                      // LFE
        copy (3, 0, 4); copy (3, 1, 5);   // side surrounds
        copy (4, 0, 6); copy (4, 1, 7);   // rear surrounds
        copy (5, 0, 8); copy (5, 1, 9);   // tops
    }

    Position positionAt (const std::vector<Block>& blocks, double seconds)
    {
        for (auto& b : blocks)
            if (seconds < b.start + b.length)
                return b.position;

        return blocks.empty() ? Position() : blocks.back().position;
    }
}

//==============================================================================
Report exportADM (te::Edit& edit, const juce::File& dest)
{
    Report r;
    Mix mix;

    if (! gather (edit, mix, dest.getSiblingFile (dest.getFileNameWithoutExtension() + " stems")))
    {
        r.text = "The session is empty.";
        return r;
    }

    const double length = (double) mix.frames / masterRate;
    const int channels = bedChannels + (int) mix.objects.size();

    std::vector<Chunk> chunks;
    chunks.push_back ({ "chna", chnaChunk (bedChannels, (int) mix.objects.size()) });
    const auto xml = admXml (edit.getName().isNotEmpty() ? edit.getName() : dest.getFileNameWithoutExtension(), mix, length);
    chunks.push_back ({ "axml", juce::MemoryBlock (xml.toRawUTF8(), xml.getNumBytesAsUTF8()) });

    r.ok = writeWave (dest, channels, mix.frames, 0, chunks, [&] (juce::int64 start, int n, juce::AudioBuffer<float>& out)
    {
        fillBed (mix, start, n, out, 0);

        for (size_t i = 0; i < mix.objects.size(); ++i)
            out.copyFrom (bedChannels + (int) i, 0, mix.objects[i].audio, 0, (int) start, n);
    });

    r.file = dest;
    int blocks = 0;

    for (auto& o : mix.objects)
        blocks += (int) o.blocks.size();

    r.text << (r.ok ? "Dolby Atmos master (ADM BWF) written: " : "Couldn't write ") << dest.getFileName() << "\n"
           << channels << " channels -- the 7.1.2 bed (10) and " << (int) mix.objects.size() << " objects, " << blocks
           << " position blocks; 48 kHz / 24-bit, " << juce::String (length, 1) << " s";

    for (auto& n : mix.notes)
        r.text << "\n" << n;

    return r;
}

Report exportSpeakers (te::Edit& edit, const juce::File& dest)
{
    Report r;
    Mix mix;

    if (! gather (edit, mix, dest.getSiblingFile (dest.getFileNameWithoutExtension() + " stems")))
    {
        r.text = "The session is empty.";
        return r;
    }

    // WAVE_FORMAT_EXTENSIBLE order: FL FR FC LFE BL BR SL SR TFL TFR TBL TBR.
    const int fileIndexOf[numSpeakers] = { 0, 1, 2, 3, 6, 7, 4, 5, 8, 9, 10, 11 };   // ours (L R C LFE Lss Rss Lrs Rrs Ltf Rtf Ltr Rtr) -> file
    const juce::uint32 mask = 0x1 | 0x2 | 0x4 | 0x8 | 0x10 | 0x20 | 0x200 | 0x400 | 0x1000 | 0x4000 | 0x8000 | 0x20000;

    r.ok = writeWave (dest, numSpeakers, mix.frames, mask, {}, [&] (juce::int64 start, int n, juce::AudioBuffer<float>& out)
    {
        juce::AudioBuffer<float> bedBlock (bedChannels, n);
        bedBlock.clear();
        fillBed (mix, start, n, bedBlock, 0);

        // The bed straight onto its speakers (the top middles split front / rear).
        for (int s = 0; s < 8; ++s)
            out.addFrom (fileIndexOf[s], 0, bedBlock, s, 0, n);

        out.addFrom (fileIndexOf[8], 0, bedBlock, 8, 0, n, 0.7071f);
        out.addFrom (fileIndexOf[10], 0, bedBlock, 8, 0, n, 0.7071f);
        out.addFrom (fileIndexOf[9], 0, bedBlock, 9, 0, n, 0.7071f);
        out.addFrom (fileIndexOf[11], 0, bedBlock, 9, 0, n, 0.7071f);

        // Objects panned, the gains glided across the block.
        for (auto& o : mix.objects)
        {
            const auto g0 = speakerGains (positionAt (o.blocks, (double) start / masterRate));
            const auto g1 = speakerGains (positionAt (o.blocks, (double) (start + n) / masterRate));

            for (int s = 0; s < numSpeakers; ++s)
                if (g0[(size_t) s] > 0.0f || g1[(size_t) s] > 0.0f)
                    out.addFromWithRamp (fileIndexOf[s], 0, o.audio.getReadPointer (0, (int) start), n, g0[(size_t) s], g1[(size_t) s]);
        }
    });

    r.file = dest;
    r.text << (r.ok ? "7.1.4 speaker render written: " : "Couldn't write ") << dest.getFileName() << "\n"
           << "12 channels (L R C LFE Ls Rs Lrs Rrs Ltf Rtf Ltr Rtr in WAV order), the bed and " << (int) mix.objects.size() << " objects";
    return r;
}

Report exportAmbisonics (te::Edit& edit, const juce::File& dest, int order)
{
    Report r;
    Mix mix;
    order = juce::jlimit (1, Ambisonics::maxOrder, order);
    const int channels = Ambisonics::channelsFor (order);

    if (! gather (edit, mix, dest.getSiblingFile (dest.getFileNameWithoutExtension() + " stems")))
    {
        r.text = "The session is empty.";
        return r;
    }

    // The bed at its speakers (ambisonic azimuth counts to the left; the LFE has no direction and stays out).
    const std::array<std::pair<float, float>, bedChannels> bedDirections { { { 30, 0 }, { -30, 0 }, { 0, 0 }, { 0, 0 }, { 90, 0 }, { -90, 0 },
                                                                              { 135, 0 }, { -135, 0 }, { 45, 45 }, { -45, 45 } } };

    r.ok = writeWave (dest, channels, mix.frames, 0, {}, [&] (juce::int64 start, int n, juce::AudioBuffer<float>& out)
    {
        juce::AudioBuffer<float> bedBlock (bedChannels, n);
        bedBlock.clear();
        fillBed (mix, start, n, bedBlock, 0);

        for (int b = 0; b < bedChannels; ++b)
        {
            if (b == 3)
                continue;

            const auto g = Ambisonics::encode (bedDirections[(size_t) b].first, bedDirections[(size_t) b].second, order);

            for (int c = 0; c < channels; ++c)
                out.addFrom (c, 0, bedBlock, b, 0, n, g[(size_t) c]);
        }

        // Objects where they are, the gains glided across the block as they move.
        for (auto& o : mix.objects)
        {
            auto gainsAt = [&] (juce::int64 frame)
            {
                const auto p = positionAt (o.blocks, (double) frame / masterRate);
                float az = 0.0f, el = 0.0f;
                Ambisonics::directionOf (p.x, p.y, p.z, az, el);
                return Ambisonics::encode (az, el, order);
            };

            const auto g0 = gainsAt (start), g1 = gainsAt (start + n);

            for (int c = 0; c < channels; ++c)
                out.addFromWithRamp (c, 0, o.audio.getReadPointer (0, (int) start), n, g0[(size_t) c], g1[(size_t) c]);
        }
    });

    r.file = dest;
    r.text << (r.ok ? "Ambisonics written: " : "Couldn't write ") << dest.getFileName() << "\n"
           << "AmbiX (ACN / SN3D), order " << order << ", " << channels << " channels at 48 kHz: the bed at its speakers and "
           << (int) mix.objects.size() << " objects where they are. For YouTube 360 / VR players use order 1.";
    return r;
}

//==============================================================================
namespace
{
    // "00:01:02.50000" or BS.2076-2's sample form "00:01:02.24000S48000".
    double parseAdmTime (const juce::String& t)
    {
        const auto parts = juce::StringArray::fromTokens (t.upToFirstOccurrenceOf ("S", false, false), ":", {});

        if (parts.size() != 3)
            return 0.0;

        const double h = parts[0].getDoubleValue(), m = parts[1].getDoubleValue();
        double s = parts[2].getDoubleValue();

        if (t.containsChar ('S'))   // seconds, then samples over a rate
        {
            const auto whole = parts[2].upToFirstOccurrenceOf (".", false, false).getDoubleValue();
            const auto samples = parts[2].fromFirstOccurrenceOf (".", false, false).getDoubleValue();
            const auto rate = t.fromFirstOccurrenceOf ("S", false, false).getDoubleValue();
            s = whole + (rate > 0.0 ? samples / rate : 0.0);
        }

        return h * 3600.0 + m * 60.0 + s;
    }

    // A bed speaker label's place: its role and side (0 left / mono, 1 right); -1 when unknown.
    std::pair<Role, int> bedSlotFor (const juce::String& rawLabel)
    {
        auto l = rawLabel.toLowerCase().trim();

        if (l.startsWith ("rc_"))
            l = l.substring (3);

        static const std::pair<const char*, std::pair<Role, int>> table[] =
        {
            { "l", { Role::frontLR, 0 } },   { "m+030", { Role::frontLR, 0 } }, { "r", { Role::frontLR, 1 } },   { "m-030", { Role::frontLR, 1 } },
            { "c", { Role::centre, 0 } },    { "m+000", { Role::centre, 0 } },  { "lfe", { Role::lfe, 0 } },     { "lfe1", { Role::lfe, 0 } },
            { "lss", { Role::sideSurrounds, 0 } }, { "ls", { Role::sideSurrounds, 0 } }, { "m+090", { Role::sideSurrounds, 0 } }, { "m+110", { Role::sideSurrounds, 0 } },
            { "rss", { Role::sideSurrounds, 1 } }, { "rs", { Role::sideSurrounds, 1 } }, { "m-090", { Role::sideSurrounds, 1 } }, { "m-110", { Role::sideSurrounds, 1 } },
            { "lrs", { Role::rearSurrounds, 0 } }, { "m+135", { Role::rearSurrounds, 0 } }, { "m+150", { Role::rearSurrounds, 0 } },
            { "rrs", { Role::rearSurrounds, 1 } }, { "m-135", { Role::rearSurrounds, 1 } }, { "m-150", { Role::rearSurrounds, 1 } },
            { "ltm", { Role::topPair, 0 } }, { "ltf", { Role::topPair, 0 } }, { "ltr", { Role::topPair, 0 } }, { "u+045", { Role::topPair, 0 } }, { "u+090", { Role::topPair, 0 } },
            { "rtm", { Role::topPair, 1 } }, { "rtf", { Role::topPair, 1 } }, { "rtr", { Role::topPair, 1 } }, { "u-045", { Role::topPair, 1 } }, { "u-090", { Role::topPair, 1 } },
        };

        for (auto& [label, slot] : table)
            if (l == label)
                return slot;

        return { Role::frontLR, -1 };
    }

    // One track the import makes: its file channels (1 or 2), name, role, and an object's positions.
    struct ImportTrack
    {
        juce::String name;
        Role role = Role::frontLR;
        std::vector<int> channels;        // file channel indexes (0-based)
        std::vector<Block> blocks;        // objects
        juce::File file;
        std::unique_ptr<juce::AudioFormatWriter> writer;
    };
}

Report importADM (te::Edit& edit, const juce::File& file, const juce::File& audioFolder)
{
    Report r;
    r.file = file;
    juce::FileInputStream in (file);

    if (! in.openedOk())
    {
        r.text = "Couldn't open " + file.getFullPathName();
        return r;
    }

    char id[4];
    in.read (id, 4);
    const juce::String container (id, 4);
    in.readInt();
    in.read (id, 4);

    if ((container != "RIFF" && container != "RF64" && container != "BW64") || juce::String (id, 4) != "WAVE")
    {
        r.text = file.getFileName() + " isn't a WAV / BW64 file.";
        return r;
    }

    int formatTag = 1, channels = 0, bits = 0;
    double rate = 0.0;
    juce::int64 dataStart = 0, dataSize = 0, dataSize64 = 0;
    juce::MemoryBlock chna, axml;

    while (! in.isExhausted())
    {
        if (in.read (id, 4) != 4)
            break;

        auto size = (juce::int64) (juce::uint32) in.readInt();
        const juce::String chunk (id, 4);
        const auto start = in.getPosition();

        if (chunk == "ds64")
        {
            in.readInt64();
            dataSize64 = in.readInt64();
        }
        else if (chunk == "fmt ")
        {
            formatTag = (juce::uint16) in.readShort();
            channels = in.readShort();
            rate = (double) in.readInt();
            in.readInt();
            in.readShort();
            bits = in.readShort();

            if (formatTag == 0xfffe && size >= 40)
            {
                in.readShort();
                in.readShort();
                in.readInt();
                formatTag = (juce::uint16) in.readShort();   // (the sub-format GUID starts with the real tag)
            }
        }
        else if (chunk == "chna") in.readIntoMemoryBlock (chna, size);
        else if (chunk == "axml") in.readIntoMemoryBlock (axml, size);
        else if (chunk == "data")
        {
            dataStart = start;
            dataSize = size == 0xffffffff && dataSize64 > 0 ? dataSize64 : size;
            size = dataSize;
        }

        in.setPosition (start + size + (size & 1));
    }

    if (channels <= 0 || dataStart == 0 || axml.isEmpty() || chna.getSize() < 4)
    {
        r.text = file.getFileName() + " has no ADM metadata (axml / chna) -- it isn't an Atmos master.";
        return r;
    }

    auto xml = juce::parseXML (axml.toString());

    if (xml == nullptr)
    {
        r.text = "Couldn't read the ADM metadata in " + file.getFileName();
        return r;
    }

    // Every element by its ID.
    std::map<juce::String, juce::XmlElement*> byId;
    std::function<void (juce::XmlElement&)> index = [&] (juce::XmlElement& e)
    {
        for (int i = 0; i < e.getNumAttributes(); ++i)
            if (e.getAttributeName (i).endsWith ("ID") || e.getAttributeName (i) == "UID")
                byId[e.getAttributeValue (i)] = &e;

        for (auto* c : e.getChildIterator())
            index (*c);
    };
    index (*xml);

    auto child = [] (juce::XmlElement* e, const juce::String& name) -> juce::XmlElement*
    {
        if (e != nullptr)
            for (auto* c : e->getChildIterator())
                if (c->getTagNameWithoutNamespace() == name)
                    return c;

        return nullptr;
    };

    // Each file channel: its channel format, through the chna entry's UID.
    const auto* c = (const juce::uint8*) chna.getData();
    const int entries = (int) c[2] | ((int) c[3] << 8);
    std::map<int, juce::XmlElement*> channelFormat;   // file channel -> audioChannelFormat

    for (int i = 0; i < entries && 4 + (i + 1) * 40 <= (int) chna.getSize(); ++i)
    {
        const auto* e = c + 4 + i * 40;
        const int trackIndex = (int) e[0] | ((int) e[1] << 8);
        const juce::String uid ((const char*) e + 2, 12);
        auto* u = byId[uid.trimCharactersAtEnd (juce::String::charToString (0))];
        juce::XmlElement* cf = nullptr;

        if (auto* direct = child (u, "audioChannelFormatIDRef"))   // (BS.2076-2 lets a UID name its channel format)
            cf = byId[direct->getAllSubText().trim()];
        else if (auto* tfRef = child (u, "audioTrackFormatIDRef"))
            if (auto* sfRef = child (byId[tfRef->getAllSubText().trim()], "audioStreamFormatIDRef"))
                if (auto* cfRef = child (byId[sfRef->getAllSubText().trim()], "audioChannelFormatIDRef"))
                    cf = byId[cfRef->getAllSubText().trim()];

        if (cf != nullptr && trackIndex >= 1 && trackIndex <= channels)
            channelFormat[trackIndex - 1] = cf;
    }

    // The tracks: bed channels paired by role (L / R...), each object its own.
    const double length = (double) (dataSize / juce::jmax (1, channels * (bits / 8))) / juce::jmax (1.0, rate);
    std::vector<std::unique_ptr<ImportTrack>> tracks;
    std::map<int, ImportTrack*> bedGroups;

    for (auto& [channel, cf] : channelFormat)
    {
        const auto type = cf->getStringAttribute ("typeDefinition");
        const auto name = cf->getStringAttribute ("audioChannelFormatName");

        if (type == "DirectSpeakers")
        {
            juce::String label;

            for (auto* b : cf->getChildIterator())
                if (auto* s = child (b, "speakerLabel"))
                    label = s->getAllSubText().trim();

            auto [role, side] = bedSlotFor (label);

            if (side >= 0 && bedGroups.count ((int) role) > 0 && (int) bedGroups[(int) role]->channels.size() == 1 && side == 1)
            {
                bedGroups[(int) role]->channels.push_back (channel);   // (its right side)
                bedGroups[(int) role]->name << "/" << label.fromFirstOccurrenceOf ("RC_", false, true);
                continue;
            }

            auto t = std::make_unique<ImportTrack>();
            t->name = "Bed " + (label.isNotEmpty() ? label.fromFirstOccurrenceOf ("RC_", false, true) : name);
            t->role = side >= 0 ? role : Role::frontLR;
            t->channels.push_back (channel);

            if (side == 0 && role != Role::centre && role != Role::lfe && bedGroups.count ((int) role) == 0)
                bedGroups[(int) role] = t.get();

            tracks.push_back (std::move (t));
        }
        else if (type == "Objects")
        {
            auto t = std::make_unique<ImportTrack>();
            t->name = name.isNotEmpty() ? name : "Object " + juce::String ((int) tracks.size() + 1);
            t->role = Role::object;
            t->channels.push_back (channel);

            for (auto* b : cf->getChildIterator())
            {
                if (b->getTagNameWithoutNamespace() != "audioBlockFormat")
                    continue;

                Block block { b->hasAttribute ("rtime") ? parseAdmTime (b->getStringAttribute ("rtime")) : 0.0,
                              b->hasAttribute ("duration") ? parseAdmTime (b->getStringAttribute ("duration")) : length, {}, 0.0f };
                const auto* cart = child (b, "cartesian");
                const bool cartesian = cart != nullptr && cart->getAllSubText().trim() == "1";
                float x = 0, y = 1, z = 0, az = 0, el = 0, dist = 1;

                for (auto* p : b->getChildIterator())
                    if (p->getTagNameWithoutNamespace() == "position")
                    {
                        const auto coord = p->getStringAttribute ("coordinate");
                        const float v = p->getAllSubText().getFloatValue();

                        if (coord == "X") x = v; else if (coord == "Y") y = v; else if (coord == "Z") z = v;
                        else if (coord == "azimuth") az = v; else if (coord == "elevation") el = v; else if (coord == "distance") dist = v;
                    }

                block.position = cartesian ? Position { x, y, juce::jlimit (0.0f, 1.0f, z) } : fromPanner (-az, el, dist);   // (ADM's azimuth turns left)
                t->blocks.push_back (block);
            }

            tracks.push_back (std::move (t));
        }
    }

    if (tracks.empty())
    {
        r.text = "No bed channels or objects found in " + file.getFileName();
        return r;
    }

    // The audio: each track's channels to a WAV in the session's audio folder.
    audioFolder.createDirectory();
    const auto base = file.getFileNameWithoutExtension();

    for (auto& t : tracks)
    {
        t->file = audioFolder.getChildFile (juce::File::createLegalFileName (base + " - " + t->name) + ".wav").getNonexistentSibling();
        std::unique_ptr<juce::OutputStream> out (t->file.createOutputStream().release());
        auto options = juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels ((int) t->channels.size()).withBitsPerSample (24);

        if (out != nullptr)
            t->writer = juce::WavAudioFormat().createWriterFor (out, options);
    }

    const int bytes = bits / 8, align = channels * bytes;
    const juce::int64 frames = dataSize / juce::jmax (1, align);
    const int blockFrames = 8192;
    juce::HeapBlock<juce::uint8> raw ((size_t) blockFrames * (size_t) align);
    juce::AudioBuffer<float> all (channels, blockFrames);
    in.setPosition (dataStart);

    for (juce::int64 pos = 0; pos < frames; pos += blockFrames)
    {
        const int n = (int) juce::jmin<juce::int64> (blockFrames, frames - pos);
        in.read (raw.get(), n * align);

        for (int i = 0; i < n; ++i)
            for (int ch = 0; ch < channels; ++ch)
            {
                const auto* s = raw.get() + (size_t) i * (size_t) align + (size_t) ch * (size_t) bytes;
                float v = 0.0f;

                if (formatTag == 3 && bytes == 4)  { std::memcpy (&v, s, 4); }
                else if (bytes == 2)               v = (float) (juce::int16) (s[0] | s[1] << 8) / 32768.0f;
                else if (bytes == 3)               v = (float) ((juce::int32) ((juce::uint32) s[0] << 8 | (juce::uint32) s[1] << 16 | (juce::uint32) s[2] << 24) >> 8) / 8388608.0f;
                else if (bytes == 4)               v = (float) (juce::int32) ((juce::uint32) s[0] | (juce::uint32) s[1] << 8 | (juce::uint32) s[2] << 16 | (juce::uint32) s[3] << 24) / 2147483648.0f;

                all.setSample (ch, i, v);
            }

        for (auto& t : tracks)
            if (t->writer != nullptr)
            {
                const float* chans[2] = { all.getReadPointer (t->channels[0]), all.getReadPointer (t->channels.size() > 1 ? t->channels[1] : t->channels[0]) };
                t->writer->writeFromFloatArrays (chans, (int) t->channels.size(), n);
            }
    }

    for (auto& t : tracks)
        t->writer.reset();

    // The tracks themselves: a clip each, its role, an object's panner and its moves.
    edit.getUndoManager().beginNewTransaction ("Import ADM");
    setOn (edit, true);
    int objects = 0, moves = 0;

    for (auto& t : tracks)
    {
        auto* track = AtijEngine::getOrAddAudioTrack (edit, (int) te::getAudioTracks (edit).size());

        if (track == nullptr)
            continue;

        track->setName (t->name);
        track->insertWaveClip (t->name, t->file, { { te::TimePosition(), te::TimeDuration::fromSeconds (length) }, {} }, false);
        setRole (*track, t->role);

        if (t->role != Role::object)
            continue;

        ++objects;

        if (auto* p = findPanner (*track))
        {
            p->width->setParameter (0.0f, juce::dontSendNotification);
            float az = 0.0f, el = 0.0f, dist = 1.0f;

            if (! t->blocks.empty())
            {
                toPanner (t->blocks.front().position, az, el, dist);
                p->azimuth->setParameter (az, juce::dontSendNotification);
                p->elevation->setParameter (el, juce::dontSendNotification);
                p->distance->setParameter (dist, juce::dontSendNotification);
            }

            if (t->blocks.size() > 1)   // moving: each block's position as automation
                for (auto& b : t->blocks)
                {
                    toPanner (b.position, az, el, dist);
                    const auto when = te::TimePosition::fromSeconds (b.start);
                    p->azimuth->getCurve().addPoint (when, az, 0.0f, nullptr);
                    p->elevation->getCurve().addPoint (when, el, 0.0f, nullptr);
                    p->distance->getCurve().addPoint (when, dist, 0.0f, nullptr);
                    ++moves;
                }
        }
    }

    r.ok = true;
    r.text << "Imported " << file.getFileName() << ": " << (int) tracks.size() - objects << " bed tracks and " << objects << " objects ("
           << channels << " channels, " << juce::String (length, 1) << " s" << (moves > 0 ? ", " + juce::String (moves) + " position points" : juce::String()) << ")";
    return r;
}

//==============================================================================
namespace
{
    // The room from above (x, y) and from the side (y, z): every object a dot
    // to drag; the track list with each track's role beside it.
    class AtmosEditor : public juce::Component,
                        private juce::Timer
    {
    public:
        AtmosEditor (te::Edit& e, std::function<juce::File()> folder) : edit (e), defaultFolder (std::move (folder))
        {
            look = HardwareStyle::makeLook (HardwareStyle::Look::Finish::anodised, HardwareStyle::Look::Knob::machined, false);

            onButton.setClickingTogglesState (true);
            onButton.setToggleState (isOn (edit), juce::dontSendNotification);
            onButton.onClick = [this] { setOn (edit, onButton.getToggleState()); };
            onButton.setTooltip ("On: objects heard in 3D on headphones (their 3D Panners). Off: the plain stereo mix.");
            addAndMakeVisible (onButton);

            for (auto* b : { &admButton, &speakersButton, &binauralButton, &importButton, &ambisonicsButton })
                addAndMakeVisible (b);

            importButton.setTooltip ("Open an Atmos master (ADM BWF) into this session: the bed as tracks, each object a track with its moves");
            importButton.onClick = [this]
            {
                chooser = std::make_unique<juce::FileChooser> ("Import an Atmos master (ADM BWF)", defaultFolder(), "*.wav");
                chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
                {
                    if (! fc.getResult().existsAsFile())
                        return;

                    status = "Importing...";
                    repaint();
                    const auto r = importADM (edit, fc.getResult(), defaultFolder().getSiblingFile ("Audio Files"));
                    status = r.text;
                    onButton.setToggleState (isOn (edit), juce::dontSendNotification);
                    repaint();
                });
            };

            admButton.onClick = [this] { exportTo ("ADM", ".wav", [this] (const juce::File& f) { return exportADM (edit, f); }); };
            speakersButton.onClick = [this] { exportTo ("7.1.4", ".wav", [this] (const juce::File& f) { return exportSpeakers (edit, f); }); };
            ambisonicsButton.onClick = [this]
            {
                juce::PopupMenu m;

                for (int order = 1; order <= Ambisonics::maxOrder; ++order)
                    m.addItem (juce::String (order) + (order == 1 ? "st" : order == 2 ? "nd" : "rd") + " order (" + juce::String (Ambisonics::channelsFor (order))
                                   + " channels)" + (order == 1 ? " -- YouTube 360, most VR players" : ""),
                               [this, order]
                               {
                                   exportTo ("Ambisonics " + juce::String (order) + (order == 1 ? "st" : order == 2 ? "nd" : "rd") + " order", ".wav",
                                             [this, order] (const juce::File& f) { return exportAmbisonics (edit, f, order); });
                               });

                m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&ambisonicsButton));
            };
            ambisonicsButton.setTooltip ("The whole sound field as AmbiX (ACN / SN3D), for VR, 360 video and YouTube spatial audio");
            binauralButton.onClick = [this]
            {
                Export::Settings s;
                s.folder = defaultFolder();
                s.name = (edit.getName().isNotEmpty() ? edit.getName() : juce::String ("Mix")) + " (binaural)";
                auto files = Export::render (edit, s, {}, nullptr);
                status = files.isEmpty() ? juce::String ("Couldn't write the binaural mix")
                                         : "Binaural (headphones) mix written: " + files[0].getFullPathName();
                repaint();
            };

            admButton.setTooltip ("The Atmos master: one 48 kHz / 24-bit WAV with the 7.1.2 bed and every object, and its ADM metadata (ITU-R BS.2076)");
            speakersButton.setTooltip ("The mix on twelve speakers (7.1.4), for an Atmos speaker room");
            binauralButton.setTooltip ("The mix as heard on headphones (every object through its 3D Panner)");

            rebuildRows();
            setSize (980, 600);
            startTimerHz (10);
        }

        void paint (juce::Graphics& g) override
        {
            HardwareStyle::drawFaceplate (g, getLocalBounds(), look);
            HardwareStyle::drawNameplate (g, getLocalBounds().removeFromTop (HardwareStyle::panelHeaderHeight), "Dolby Atmos",
                                          "7.1.2 bed + objects  /  monitored binaurally", accent, look);

            paintRoom (g, topView, true);
            paintRoom (g, sideView, false);

            g.setColour (look.ink.withAlpha (0.8f));
            g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)).withExtraKerningFactor (0.15f));
            g.drawText ("TRACKS", listArea.withHeight (14).translated (0, -16), juce::Justification::centredLeft);
            g.drawText ("THE ROOM FROM ABOVE", topView.withHeight (14).translated (0, -16), juce::Justification::centredLeft);
            g.drawText ("FROM THE SIDE (FRONT TO THE LEFT)", sideView.withHeight (14).translated (0, -16), juce::Justification::centredLeft);
            g.setFont (juce::FontOptions (12.0f));
            g.drawFittedText (status, statusArea, juce::Justification::centredLeft, 3);
        }

        void resized() override
        {
            auto r = getLocalBounds().reduced (24, 12).withTrimmedTop (HardwareStyle::panelHeaderHeight);
            auto bottom = r.removeFromBottom (36);
            onButton.setBounds (bottom.removeFromLeft (160).reduced (2));
            binauralButton.setBounds (bottom.removeFromRight (150).reduced (2));
            importButton.setBounds (bottom.removeFromLeft (120).reduced (2));
            ambisonicsButton.setBounds (bottom.removeFromRight (150).reduced (2));
            speakersButton.setBounds (bottom.removeFromRight (130).reduced (2));
            admButton.setBounds (bottom.removeFromRight (200).reduced (2));
            r.removeFromBottom (6);
            statusArea = r.removeFromBottom (36);
            r.removeFromTop (18);

            listArea = r.removeFromLeft (420);
            viewport.setBounds (listArea);
            list.setSize (listArea.getWidth() - 14, juce::jmax (listArea.getHeight(), rows.size() * 32));

            for (int i = 0; i < rows.size(); ++i)
                rows[i]->setBounds (0, i * 32, list.getWidth(), 30);

            r.removeFromLeft (20);
            topView = r.removeFromTop (juce::jmin (r.getWidth(), r.getHeight() - 140));
            topView = topView.withSizeKeepingCentre (topView.getHeight(), topView.getHeight());
            r.removeFromTop (22);
            sideView = r.withSizeKeepingCentre (topView.getWidth(), juce::jmin (r.getHeight(), 110));
        }

    private:
        te::Edit& edit;
        std::function<juce::File()> defaultFolder;
        HardwareStyle::Look look;
        const juce::Colour accent { 0xff58a6f5 };
        juce::ToggleButton onButton { "Atmos mix on" };
        juce::TextButton admButton { "Export ADM BWF (master)..." }, speakersButton { "Export 7.1.4..." }, binauralButton { "Export Binaural..." },
                         importButton { "Import ADM..." }, ambisonicsButton { "Export Ambisonics..." };
        juce::Component list;
        juce::Viewport viewport;
        juce::Rectangle<int> listArea, topView, sideView, statusArea;
        juce::String status { "With the Atmos mix on, objects are heard in 3D on headphones (their 3D Panners). The ADM file is the standard "
                              "Atmos master format (ITU-R BS.2076 / BS.2088) -- open it in the Dolby Atmos Renderer or an Atmos-capable DAW." };
        std::unique_ptr<juce::FileChooser> chooser;
        te::AudioTrack* dragged = nullptr;
        bool draggingTop = true;
        juce::String rowSignature;

        struct Row : public juce::Component
        {
            Row (te::AudioTrack& t, std::function<void()> changed) : track (&t)
            {
                name.setText (t.getName(), juce::dontSendNotification);
                name.setColour (juce::Label::textColourId, juce::Colour (0xffe8e6df));
                addAndMakeVisible (name);
                role.addItemList (roleNames(), 1);
                role.setSelectedItemIndex ((int) getRole (t), juce::dontSendNotification);
                role.onChange = [this, changed]
                {
                    if (track != nullptr)
                    {
                        track->edit.getUndoManager().beginNewTransaction ("Atmos Role");
                        setRole (*track, (Role) role.getSelectedItemIndex());
                    }

                    changed();
                };
                addAndMakeVisible (role);
            }

            void resized() override
            {
                auto r = getLocalBounds();
                role.setBounds (r.removeFromRight (190).reduced (2));
                name.setBounds (r);
            }

            te::AudioTrack::Ptr track;
            juce::Label name;
            juce::ComboBox role;
        };

        juce::OwnedArray<Row> rows;

        void rebuildRows()
        {
            rows.clear();
            juce::StringArray sig;

            for (auto* t : te::getAudioTracks (edit))
            {
                rows.add (new Row (*t, [this] { repaint(); }));
                list.addAndMakeVisible (rows.getLast());
                sig.add (t->itemID.toString());
            }

            rowSignature = sig.joinIntoString (",");
            viewport.setViewedComponent (&list, false);
            viewport.setScrollBarsShown (true, false);
            addAndMakeVisible (viewport);
            resized();
        }

        void exportTo (const juce::String& what, const juce::String& ext, std::function<Report (const juce::File&)> run)
        {
            const auto base = (edit.getName().isNotEmpty() ? edit.getName() : juce::String ("Mix")) + (what == "ADM" ? " (Atmos ADM)" : " (7.1.4)");
            chooser = std::make_unique<juce::FileChooser> ("Export " + what, defaultFolder().getChildFile (base + ext), "*" + ext);
            chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                                  [this, run] (const juce::FileChooser& fc)
            {
                if (fc.getResult() == juce::File())
                    return;

                status = "Rendering...";
                repaint();
                const auto r = run (fc.getResult().withFileExtension ("wav"));
                status = r.text;
                repaint();
            });
        }

        juce::Point<float> toView (Position p, juce::Rectangle<int> view, bool top) const
        {
            const auto r = view.toFloat().reduced (16.0f);

            if (top)
                return { r.getCentreX() + p.x * r.getWidth() * 0.5f, r.getCentreY() - p.y * r.getHeight() * 0.5f };

            return { r.getCentreX() - p.y * r.getWidth() * 0.5f, r.getBottom() - p.z * r.getHeight() };
        }

        void paintRoom (juce::Graphics& g, juce::Rectangle<int> view, bool top)
        {
            const auto rf = view.toFloat();
            HardwareStyle::drawDisplayWindow (g, rf, juce::Colour (0xff0d0f11));
            const auto r = rf.reduced (16.0f);
            g.setColour (juce::Colours::white.withAlpha (0.12f));
            g.drawRect (r, 1.0f);

            // The speakers (7.1.4), as small squares.
            g.setColour (juce::Colours::white.withAlpha (0.35f));
            const Position speakerPos[] = { { -1, 1, 0 }, { 1, 1, 0 }, { 0, 1, 0 }, { -1, 0, 0 }, { 1, 0, 0 }, { -1, -1, 0 }, { 1, -1, 0 },
                                            { -1, 0.5f, 1 }, { 1, 0.5f, 1 }, { -1, -0.5f, 1 }, { 1, -0.5f, 1 } };

            for (auto& s : speakerPos)
                g.fillRect (juce::Rectangle<float> (7.0f, 7.0f).withCentre (toView (s, view, top)));

            if (top)
            {
                g.setColour (juce::Colour (0xff3a3d42));
                g.fillEllipse (juce::Rectangle<float> (16.0f, 18.0f).withCentre (r.getCentre()));
            }

            // The objects: each track's position, labelled.
            g.setFont (juce::FontOptions (10.5f));

            for (auto* t : te::getAudioTracks (edit))
                if (getRole (*t) == Role::object)
                    if (auto* p = findPanner (*t))
                    {
                        const auto pos = fromPanner (p->azimuth->getCurrentValue(), p->elevation->getCurrentValue(), p->distance->getCurrentValue());
                        const auto c = toView (pos, view, top);
                        const auto colour = PT::trackColourFor (t->getColour(), AtijEngine::trackColourSeed (*t));
                        g.setColour (colour.withAlpha (0.35f));
                        g.fillEllipse (juce::Rectangle<float> (26.0f, 26.0f).withCentre (c));
                        g.setColour (colour);
                        g.fillEllipse (juce::Rectangle<float> (12.0f, 12.0f).withCentre (c));
                        g.setColour (juce::Colour (0xffe8e6df));
                        g.drawText (t->getName(), juce::Rectangle<float> (120.0f, 14.0f).withCentre (c.translated (0.0f, 16.0f)), juce::Justification::centred);
                    }
        }

        te::AudioTrack* objectAt (juce::Point<float> p, juce::Rectangle<int> view, bool top)
        {
            for (auto* t : te::getAudioTracks (edit))
                if (getRole (*t) == Role::object)
                    if (auto* sp = findPanner (*t))
                        if (toView (fromPanner (sp->azimuth->getCurrentValue(), sp->elevation->getCurrentValue(), sp->distance->getCurrentValue()), view, top)
                                .getDistanceFrom (p) < 14.0f)
                            return t;

            return nullptr;
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            draggingTop = topView.contains (e.getPosition());
            dragged = objectAt (e.position, draggingTop ? topView : sideView, draggingTop);
        }

        void mouseDrag (const juce::MouseEvent& e) override
        {
            auto* sp = dragged != nullptr ? findPanner (*dragged) : nullptr;

            if (sp == nullptr)
                return;

            auto pos = fromPanner (sp->azimuth->getCurrentValue(), sp->elevation->getCurrentValue(), sp->distance->getCurrentValue());
            const auto r = (draggingTop ? topView : sideView).toFloat().reduced (16.0f);

            if (draggingTop)
            {
                pos.x = juce::jlimit (-1.0f, 1.0f, (e.position.x - r.getCentreX()) / (r.getWidth() * 0.5f));
                pos.y = juce::jlimit (-1.0f, 1.0f, (r.getCentreY() - e.position.y) / (r.getHeight() * 0.5f));
            }
            else
            {
                pos.y = juce::jlimit (-1.0f, 1.0f, (r.getCentreX() - e.position.x) / (r.getWidth() * 0.5f));
                pos.z = juce::jlimit (0.0f, 1.0f, (r.getBottom() - e.position.y) / r.getHeight());
            }

            float az = sp->azimuth->getCurrentValue(), el = 0.0f, dist = 1.0f;
            toPanner (pos, az, el, dist);
            sp->azimuth->setParameter (az, juce::sendNotification);
            sp->elevation->setParameter (el, juce::sendNotification);
            sp->distance->setParameter (dist, juce::sendNotification);
            repaint();
        }

        void mouseUp (const juce::MouseEvent&) override   { dragged = nullptr; }

        void timerCallback() override
        {
            juce::StringArray sig;

            for (auto* t : te::getAudioTracks (edit))
                sig.add (t->itemID.toString());

            if (sig.joinIntoString (",") != rowSignature)
                rebuildRows();

            onButton.setToggleState (isOn (edit), juce::dontSendNotification);
            repaint (topView);
            repaint (sideView);
        }
    };

    struct AtmosWindow : public juce::DocumentWindow
    {
        AtmosWindow (te::Edit& e, std::function<juce::File()> folder)
            : DocumentWindow ("Dolby Atmos", PT::panelBg, DocumentWindow::closeButton), edit (&e)
        {
            setUsingNativeTitleBar (true);
            setContentOwned (new AtmosEditor (e, std::move (folder)), true);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }

        void closeButtonPressed() override;
        te::Edit* edit;
    };

    std::unique_ptr<AtmosWindow>& window()
    {
        static std::unique_ptr<AtmosWindow> w;
        return w;
    }

    void AtmosWindow::closeButtonPressed()   { juce::MessageManager::callAsync ([] { window().reset(); }); }
}

void show (te::Edit& edit, std::function<juce::File()> defaultFolder)
{
    if (window() != nullptr && window()->edit == &edit)
    {
        window()->toFront (true);
        return;
    }

    window() = std::make_unique<AtmosWindow> (edit, std::move (defaultFolder));
}

void closeWindow()   { window().reset(); }

//==============================================================================
juce::String test (te::Edit& edit, const juce::File& folder)
{
    juce::String r;

    // The panner: a few positions onto the speakers.
    for (auto& [name, p] : { std::pair<const char*, Position> { "front centre", { 0, 1, 0 } }, { "front left", { -1, 1, 0 } },
                             { "right side", { 1, 0, 0 } }, { "overhead", { 0, 0, 1 } }, { "half left, rear", { -0.5f, -1, 0 } } })
    {
        const auto g = speakerGains (p);
        float power = 0.0f;
        juce::StringArray loud;

        for (int s = 0; s < numSpeakers; ++s)
        {
            power += g[(size_t) s] * g[(size_t) s];

            if (g[(size_t) s] > 0.05f)
                loud.add (speakerNames()[s] + " " + juce::String (g[(size_t) s], 2));
        }

        r << "  " << juce::String (name).paddedRight (' ', 17) << loud.joinIntoString (", ") << "  (power " << juce::String (power, 3) << ")" << juce::newLine;
    }

    // Round trips between the panner and the room.
    for (auto [az, el, d] : { std::tuple<float, float, float> { 0, 0, 1 }, { -90, 0, 1 }, { 45, 30, 1 }, { 135, 0, 0.5f } })
    {
        const auto p = fromPanner (az, el, d);
        float a2 = 0, e2 = 0, d2 = 0;
        toPanner (p, a2, e2, d2);
        r << "  panner " << az << "/" << el << "/" << d << " -> room " << juce::String (p.x, 2) << ", " << juce::String (p.y, 2) << ", " << juce::String (p.z, 2)
          << " -> panner " << juce::String (a2, 0) << "/" << juce::String (e2, 0) << "/" << juce::String (d2, 2) << juce::newLine;
    }

    // A session's tracks: the drums and bass in the bed, the pad and lead objects.
    auto tracks = te::getAudioTracks (edit);
    setOn (edit, true);

    for (auto* t : tracks)
    {
        const auto n = t->getName();
        setRole (*t, n == "Pad" || n == "Lead" ? Role::object : n == "Bass" ? Role::centre : Role::frontLR);
    }

    for (auto* t : tracks)
        if (auto* p = findPanner (*t))
        {
            if (t->getName() == "Pad")
            {
                p->azimuth->setParameter (60.0f, juce::dontSendNotification);
                p->elevation->setParameter (30.0f, juce::dontSendNotification);
            }
            else   // the lead flies from left to right over 4 s
            {
                p->azimuth->getCurve().addPoint (te::TimePosition::fromSeconds (0.0), -90.0f, 0.0f, nullptr);
                p->azimuth->getCurve().addPoint (te::TimePosition::fromSeconds (4.0), 90.0f, 0.0f, nullptr);
            }
        }

    const auto adm = folder.getChildFile ("Atmos test (ADM).wav");
    const auto rep = exportADM (edit, adm);
    r << rep.text << juce::newLine;

    // Read it back: the chunks, the chna entries, the XML's cross-references, the audio.
    juce::FileInputStream in (adm);
    juce::MemoryBlock chna, axml;
    juce::int64 dataSize = 0, dataStart = 0;
    int channels = 0, bits = 0, rate = 0;
    char head[4];
    in.read (head, 4);
    r << "  container " << juce::String (head, 4);
    in.readInt();
    in.read (head, 4);

    while (! in.isExhausted())
    {
        char id[4];

        if (in.read (id, 4) != 4)
            break;

        const auto size = (juce::int64) (juce::uint32) in.readInt();
        const auto chunk = juce::String (id, 4);
        const auto start = in.getPosition();

        if (chunk == "fmt ")
        {
            in.readShort();
            channels = in.readShort();
            rate = in.readInt();
            in.readInt();
            in.readShort();
            bits = in.readShort();
        }
        else if (chunk == "chna") in.readIntoMemoryBlock (chna, size);
        else if (chunk == "axml") in.readIntoMemoryBlock (axml, size);
        else if (chunk == "data") { dataSize = size; dataStart = start; }

        r << " " << chunk.trim();
        in.setPosition (start + size + (size & 1));
    }

    r << "; " << channels << " channels, " << rate << " Hz, " << bits << "-bit, data " << (dataSize / juce::jmax (1, channels * 3)) << " frames" << juce::newLine;

    const int chnaTracks = chna.getSize() >= 4 ? (int) ((const juce::uint8*) chna.getData())[0] | ((int) ((const juce::uint8*) chna.getData())[1] << 8) : 0;
    r << "  chna: " << chnaTracks << " tracks, " << (int) ((chna.getSize() - 4) / 40) << " entries" << juce::newLine;

    if (auto xml = juce::parseXML (axml.toString()))
    {
        juce::StringArray ids, refs;
        int objects = 0, blocks = 0, uids = 0;

        std::function<void (const juce::XmlElement&)> walk = [&] (const juce::XmlElement& e)
        {
            for (int i = 0; i < e.getNumAttributes(); ++i)
                if (e.getAttributeName (i).endsWith ("ID") || e.getAttributeName (i) == "UID")
                    ids.add (e.getAttributeValue (i));

            if (e.getTagName().endsWith ("IDRef") || e.getTagName() == "audioTrackUIDRef")
                refs.add (e.getAllSubText().trim());

            if (e.getTagName() == "audioObject")      ++objects;
            if (e.getTagName() == "audioBlockFormat") ++blocks;
            if (e.getTagName() == "audioTrackUID")    ++uids;

            for (auto* c : e.getChildIterator())
                walk (*c);
        };

        walk (*xml);
        int dangling = 0;

        for (auto& ref : refs)
            if (! ids.contains (ref))
                ++dangling;

        r << "  axml: " << axml.getSize() << " bytes, " << objects << " audioObjects, " << uids << " track UIDs, " << blocks << " block formats, "
          << refs.size() << " references, " << dangling << " pointing nowhere" << juce::newLine;
    }
    else
    {
        r << "  axml: NOT XML" << juce::newLine;
    }

    // Each channel's level (the bed's front pair, centre... and the objects).
    if (dataStart > 0 && channels > 0)
    {
        in.setPosition (dataStart);
        const int frames = (int) juce::jmin<juce::int64> (dataSize / (channels * 3), (juce::int64) masterRate * 8);
        std::vector<double> energy ((size_t) channels, 0.0);
        juce::HeapBlock<juce::uint8> buffer ((size_t) frames * (size_t) channels * 3);
        in.read (buffer.get(), frames * channels * 3);

        for (int i = 0; i < frames; ++i)
            for (int ch = 0; ch < channels; ++ch)
            {
                const auto* b = buffer.get() + ((size_t) i * (size_t) channels + (size_t) ch) * 3;
                const int v = (int) ((juce::uint32) b[0] << 8 | (juce::uint32) b[1] << 16 | (juce::uint32) b[2] << 24) >> 8;
                energy[(size_t) ch] += (double) v * v;
            }

        r << "  levels:";

        for (int ch = 0; ch < channels; ++ch)
        {
            const double rms = std::sqrt (energy[(size_t) ch] / frames) / 8388608.0;
            r << " " << (ch < bedChannels ? juce::String (bed[ch].label).fromFirstOccurrenceOf ("_", false, false) : "obj" + juce::String (ch - bedChannels + 1))
              << " " << (rms > 1.0e-7 ? juce::String (juce::roundToInt (juce::Decibels::gainToDecibels ((float) rms))) : juce::String ("-inf"));
        }

        r << juce::newLine;
    }

    // The first chna entry and the first object's first block, as written.
    if (chna.getSize() >= 44)
        r << "  chna[1]: track " << (int) ((const juce::uint8*) chna.getData())[4] << ", " << juce::String ((const char*) chna.getData() + 6, 12) << ", "
          << juce::String ((const char*) chna.getData() + 18, 14) << ", " << juce::String ((const char*) chna.getData() + 32, 11) << juce::newLine;

    {
        const auto text = axml.toString();
        const auto block = text.fromFirstOccurrenceOf ("audioChannelFormatID=\"AC_00031001\"", false, false).fromFirstOccurrenceOf ("<audioBlockFormat", true, false)
                               .upToFirstOccurrenceOf ("</audioBlockFormat>", true, false);
        r << "  first object block: " << block.replaceCharacters (juce::String::charToString ((juce::juce_wchar) 10), " ").replace ("  ", " ").substring (0, 330) << juce::newLine;
    }

    {
        const auto ambi = exportAmbisonics (edit, folder.getChildFile ("Atmos test (ambix 3rd).wav"), 3);
        r << ambi.text << juce::newLine;

        if (std::unique_ptr<juce::AudioFormatReader> reader { juce::WavAudioFormat().createReaderFor (ambi.file.createInputStream().release(), true) })
        {
            const int frames = (int) juce::jmin<juce::int64> (reader->lengthInSamples, (juce::int64) masterRate * 8);
            juce::AudioBuffer<float> b ((int) reader->numChannels, frames);
            reader->read (&b, 0, frames, 0, true, true);
            r << "  " << (int) reader->numChannels << " channels; W " << juce::String (juce::Decibels::gainToDecibels (b.getRMSLevel (0, 0, frames)), 1)
              << " dB, Y (left-right) " << juce::String (juce::Decibels::gainToDecibels (b.getRMSLevel (1, 0, frames)), 1)
              << " dB, Z (up) " << juce::String (juce::Decibels::gainToDecibels (b.getRMSLevel (2, 0, frames)), 1) << " dB" << juce::newLine;

            juce::AudioBuffer<float> stereo;
            Ambisonics::decodeBinaural (b, 3, masterRate, 0.0f, stereo);
            r << "  decoded back for headphones: L " << juce::String (juce::Decibels::gainToDecibels (stereo.getRMSLevel (0, 0, frames)), 1)
              << " dB, R " << juce::String (juce::Decibels::gainToDecibels (stereo.getRMSLevel (1, 0, frames)), 1) << " dB" << juce::newLine;
        }
    }

    const auto speakers = exportSpeakers (edit, folder.getChildFile ("Atmos test (7.1.4).wav"));
    r << speakers.text << juce::newLine;

    // Its fmt chunk's channel mask, and where the sound went.
    {
        juce::FileInputStream s (speakers.file);
        s.setPosition (12 + 8 + 16);   // (RIFF header, fmt header, the plain fmt fields: then cbSize, valid bits, the mask)
        s.readShort();
        s.readShort();
        const auto mask = (juce::uint32) s.readInt();
        r << "  channel mask 0x" << juce::String::toHexString ((int) mask) << (mask == 0x2d63f ? " (FL FR FC LFE BL BR SL SR TFL TFR TBL TBR: 7.1.4)" : " (UNEXPECTED)") << juce::newLine;
    }

    if (std::unique_ptr<juce::AudioFormatReader> reader { juce::WavAudioFormat().createReaderFor (speakers.file.createInputStream().release(), true) })
    {
        const int frames = (int) juce::jmin<juce::int64> (reader->lengthInSamples, (juce::int64) masterRate * 8);
        juce::AudioBuffer<float> b ((int) reader->numChannels, frames);
        reader->read (&b, 0, frames, 0, true, true);
        const char* fileOrder[] = { "L", "R", "C", "LFE", "Lrs", "Rrs", "Lss", "Rss", "Ltf", "Rtf", "Ltr", "Rtr" };
        r << "  7.1.4 levels:";

        for (int ch = 0; ch < b.getNumChannels(); ++ch)
        {
            const float rms = b.getRMSLevel (ch, 0, frames);
            r << " " << fileOrder[ch] << " " << (rms > 1.0e-7f ? juce::String (juce::roundToInt (juce::Decibels::gainToDecibels (rms))) : juce::String ("-inf"));
        }

        r << juce::newLine;
    }

    // The round trip: the master imported into an empty session, and what came back.
    {
        const auto sessionFile = folder.getChildFile ("Imported.tracktionedit");
        auto imported = te::createEmptyEdit (edit.engine, sessionFile);
        imported->editFileRetriever = [sessionFile] { return sessionFile; };
        te::EditFileOperations (*imported).writeToFile (sessionFile, false);

        for (auto* t : te::getAudioTracks (*imported))   // (no starter track)
            imported->deleteTrack (t);

        const auto back = importADM (*imported, adm, folder.getChildFile ("Imported Audio"));
        r << back.text << juce::newLine;

        for (auto* t : te::getAudioTracks (*imported))
        {
            r << "  " << t->getName().paddedRight (' ', 12) << roleNames()[(int) getRole (*t)];

            if (auto* p = findPanner (*t))
            {
                auto at = [p] (double s)
                {
                    const auto time = te::TimePosition::fromSeconds (s);
                    return juce::String (te::getValueAt (*p->azimuth, time), 0) + "/" + juce::String (te::getValueAt (*p->elevation, time), 0)
                         + "/" + juce::String (te::getValueAt (*p->distance, time), 2);
                };

                r << ", panner at 0 s " << at (0.0) << ", at 2 s " << at (2.0) << ", at 4 s " << at (4.0);
            }

            r << juce::newLine;
        }

        // Exported again from there: the same channels at the same levels?
        const auto again = exportADM (*imported, folder.getChildFile ("Atmos test (again).wav"));
        auto levels = [] (const juce::File& f)
        {
            juce::StringArray out;

            if (std::unique_ptr<juce::AudioFormatReader> rd { juce::WavAudioFormat().createReaderFor (f.createInputStream().release(), true) })
            {
                juce::AudioBuffer<float> b ((int) rd->numChannels, (int) juce::jmin<juce::int64> (rd->lengthInSamples, 48000 * 8));
                rd->read (&b, 0, b.getNumSamples(), 0, true, true);

                for (int ch = 0; ch < b.getNumChannels(); ++ch)
                {
                    const float rms = b.getRMSLevel (ch, 0, b.getNumSamples());
                    out.add (rms > 1.0e-7f ? juce::String (juce::Decibels::gainToDecibels (rms), 1) : juce::String ("-"));
                }
            }

            return out.joinIntoString (" ");
        };

        r << "  levels, first export: " << levels (adm) << juce::newLine << "  levels, re-exported:  " << levels (again.file) << juce::newLine;
    }

    // The window, as it looks with this mix.
    {
        AtmosEditor editor (edit, [folder] { return folder; });
        editor.setSize (980, 600);
        juce::FileOutputStream png (folder.getChildFile ("Atmos window.png"));
        juce::PNGImageFormat().writeImageToStream (editor.createComponentSnapshot (editor.getLocalBounds()), png);
    }

    // The over-4 GB layout (BW64 + ds64), forced on a small file and read back.
    forceBW64 = true;
    const auto big = exportADM (edit, folder.getChildFile ("Atmos test (BW64).wav"));
    forceBW64 = false;
    {
        juce::FileInputStream s (big.file);
        char id[4];
        s.read (id, 4);
        const auto riffSize = (juce::uint32) s.readInt();
        s.read (id, 4);
        char ds[4];
        s.read (ds, 4);
        s.readInt();
        const auto riff64 = s.readInt64(), data64 = s.readInt64(), frames64 = s.readInt64();
        r << "  BW64: " << juce::String (big.file.loadFileAsData (*std::make_unique<juce::MemoryBlock>()) ? "" : "") << juce::String (ds, 4)
          << " chunk, RIFF size field 0x" << juce::String::toHexString ((int) riffSize) << ", 64-bit sizes: file " << riff64 << " (actual "
          << (big.file.getSize() - 8) << "), data " << data64 << ", frames " << frames64 << juce::newLine;
    }

    return r;
}
}
