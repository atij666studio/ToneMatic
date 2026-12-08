#pragma once

#include <JuceHeader.h>
#include <array>

namespace te = tracktion;

// Dolby Atmos mixing and delivery (Window > Dolby Atmos...): Logic's and Pro
// Tools' Atmos workflow on ToneMatic's stereo engine.
//
//  - Each track is part of the 7.1.2 BED (front L/R, centre, LFE, side or
//    rear surrounds, or the top pair) or an OBJECT placed in the room. An
//    object's position is its 3D Panner's (inserted when a track becomes
//    one), so while mixing every object is heard binaurally on headphones,
//    as Logic and the Dolby renderer monitor; moving it in the Atmos room
//    view moves the panner and vice versa, automation included.
//  - Export ADM BWF: the Atmos master -- one 48 kHz / 24-bit WAV with the
//    ten bed channels and every object as its own channel (a stereo track
//    becomes two objects), and the ADM metadata (ITU-R BS.2076: programme,
//    content, objects, pack / channel / stream / track formats, track UIDs,
//    each object's position over time in Dolby's cartesian room) in its
//    axml chunk, the channel map in chna (BS.2088). BW64 with a ds64 chunk
//    past 4 GB -- the standard Atmos master format. (Checked against the
//    standards by tools/admcheck.py; not yet against Dolby's own tools.)
//  - Export 7.1.4: the mix rendered to 12 speakers (L R C LFE Ls Rs Lrs Rrs
//    Ltf Rtf Ltr Rtr) by cartesian amplitude panning, for a speaker room.
//  - Export Binaural: the stereo mix as you hear it on headphones.
// Session settings stay in the session: <TONEMATIC_ATMOS on="1"/> on the
// Edit, tonematicAtmosRole on each track.
namespace Atmos
{
    // A track's place in the Atmos mix.
    enum class Role { frontLR, centre, lfe, sideSurrounds, rearSurrounds, topPair, object, excluded };

    const juce::StringArray& roleNames();
    Role getRole (te::AudioTrack&);
    void setRole (te::AudioTrack&, Role);   // (Object: a 3D Panner inserted / switched on; otherwise it's bypassed)

    bool isOn (te::Edit&);
    void setOn (te::Edit&, bool);

    // A position in Dolby's room (ADM cartesian): x -1 left .. 1 right,
    // y -1 back .. 1 front, z 0 ear level .. 1 ceiling.
    struct Position { float x = 0.0f, y = 1.0f, z = 0.0f; };

    Position fromPanner (float azimuthDegrees, float elevationDegrees, float distanceMetres);
    void toPanner (Position, float& azimuthDegrees, float& elevationDegrees, float& distanceMetres);

    // The 7.1.4 speakers: L R C LFE Lss Rss Lrs Rrs Ltf Rtf Ltr Rtr.
    constexpr int numSpeakers = 12;
    const juce::StringArray& speakerNames();
    std::array<float, numSpeakers> speakerGains (Position);   // constant power, LFE always 0

    struct Report { bool ok = false; juce::String text; juce::File file; };

    // The exports (blocking, message thread). A short report each.
    Report exportADM (te::Edit&, const juce::File& dest);
    Report exportSpeakers (te::Edit&, const juce::File& dest);
    Report exportAmbisonics (te::Edit&, const juce::File& dest, int order);   // AmbiX (ACN / SN3D), orders 1-3

    // An Atmos master (ADM BWF / BW64, from here or another DAW) into the
    // session: the bed's channels as tracks with their roles (L/R pairs
    // joined), each object a track with a 3D Panner at its position, its
    // moves as automation. The audio goes to audioFolder.
    Report importADM (te::Edit&, const juce::File& adm, const juce::File& audioFolder);

    // The window.
    void show (te::Edit&, std::function<juce::File()> defaultFolder);
    void closeWindow();

    // --batch atmos: roles set, an ADM file written and read back, a 7.1.4 render.
    juce::String test (te::Edit&, const juce::File& folder);
}
