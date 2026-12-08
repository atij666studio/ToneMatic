#pragma once

#include <JuceHeader.h>

// DDP 2.00 audio CD masters, the fileset CD plants replicate from: DDPID,
// DDPMS (the map), SD (the PQ descriptor: tracks, indexes, ISRCs, UPC),
// CDTEXT.BIN (titles, performers, songwriters), IMAGE.DAT (the audio) and
// the CHECKSUM.MD5 / CHECKSUM.TXT plants check. DCA's specification isn't
// public; this follows the open, byte-level description of the format by
// the ddp-reverse-eng project (MIT; spec/ddp2.md), written to match
// cue2ddp's output byte for byte -- and the --batch ddp test checks it
// against cue2ddp's own files for the same discs (tools/ddp-reference).
namespace Ddp
{
    struct Track
    {
        juce::int64 index0 = -1;              // sectors from the start of the audio; -1: no pregap index
        juce::int64 index1 = 0;
        std::vector<juce::int64> moreIndexes; // index 02, 03...
        juce::String isrc, title, performer, songwriter;
    };

    struct Disc
    {
        juce::String upc, title, performer, songwriter;
        std::vector<Track> tracks;
    };

    // `audio`: raw CD audio (16-bit little-endian stereo, 2352-byte sectors) whose sector 0 is
    // the tracks' time 0. When track 1 has no index 00, the 2 s pregap is put before it (and every
    // time moves 150 sectors on), as mastering tools do. "" or the error.
    juce::String write (const Disc&, const juce::File& audio, const juce::File& folder);

    // The records alone (the test compares them with cue2ddp's).
    juce::MemoryBlock ddpid (const Disc&);
    juce::MemoryBlock ddpms (const Disc&, juce::int64 imageSectors, int pqBytes, int cdTextBytes);
    juce::MemoryBlock pqDescriptor (const Disc&, juce::int64 imageSectors);
    juce::MemoryBlock cdText (const Disc&);   // empty when there's no text

    // --batch ddp: four discs written and compared with cue2ddp's files in tools/ddp-reference.
    juce::String test (const juce::File& referenceFolder, const juce::File& work);
}
