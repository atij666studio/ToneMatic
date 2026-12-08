#pragma once

#include <JuceHeader.h>
#include <array>

namespace te = tracktion;

// Ambisonics (Reaper's and Nuendo's ambisonic busses, Pro Tools' Ambisonics
// tracks): the whole sound field, for VR, 360 video and YouTube spatial
// audio, in AmbiX (ACN channel order, SN3D normalisation), orders 1-3
// (4, 9 or 16 channels). ToneMatic's engine is stereo, so like the Atmos
// export the field is made when exporting: Window > Dolby Atmos > Export
// Ambisonics encodes each track where it sits in the room (bed channels at
// their speakers, objects at their 3D Panner positions, moving with them).
// File > Import Ambisonics brings an AmbiX recording or mix in decoded for
// headphones (virtual speakers on a sphere, each heard through the 3D
// Panner's binaural model), turned to face any direction.
namespace Ambisonics
{
    constexpr int maxOrder = 3;
    constexpr int maxChannels = (maxOrder + 1) * (maxOrder + 1);
    inline int channelsFor (int order)   { return (order + 1) * (order + 1); }

    // The encoding gains for a direction (degrees; azimuth anticlockwise from the front, left positive;
    // elevation up), ACN order, SN3D -- the first channelsFor (order) are meaningful.
    std::array<float, maxChannels> encode (float azimuthDegrees, float elevationDegrees, int order);

    // Direction of a point in Dolby's room (x -1 left .. 1 right, y -1 back .. 1 front, z up).
    void directionOf (float x, float y, float z, float& azimuthDegrees, float& elevationDegrees);

    // An AmbiX signal (channelsFor (order) channels) to binaural stereo, the listener turned by yaw degrees (left positive).
    void decodeBinaural (const juce::AudioBuffer<float>& ambix, int order, double rate, float yawDegrees, juce::AudioBuffer<float>& stereo);

    // File > Import Ambisonics: decoded, onto a new track at the playhead. "" or the error.
    juce::String importDecoded (te::Edit&, const juce::File& ambixFile, const juce::File& audioFolder, float yawDegrees);
    void importWithChooser (te::Edit&, const juce::File& audioFolder);

    // --batch ambisonics: encoding gains checked, a field encoded and decoded (left louder for a source on the left).
    juce::String test();
}
