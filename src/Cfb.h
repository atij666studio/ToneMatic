#pragma once

#include <JuceHeader.h>

// Microsoft's Compound File Binary format (MS-CFB: "structured storage", the
// container of old Office files, MSI installers and AAF): a little file system
// inside a file -- storages (folders) and streams (files), each with a CLSID.
// Read whole into memory; written as version 3 (512-byte sectors), small
// streams in the mini stream as the format requires, each storage's entries
// in a valid red-black tree.
namespace Cfb
{
    struct Entry
    {
        juce::String name;
        bool storage = true;
        std::array<juce::uint8, 16> clsid {};
        juce::MemoryBlock data;                       // (streams)
        std::vector<std::unique_ptr<Entry>> children; // (storages)

        Entry* find (const juce::String& childName) const;
        Entry& addStorage (const juce::String& childName);
        Entry& addStream (const juce::String& childName, const void* bytes, size_t size);
        void remove (const juce::String& childName);
    };

    struct File
    {
        Entry root;   // "Root Entry"
        juce::String read (const juce::File&);          // "" or the error
        juce::String read (const void* data, size_t size);
        juce::String write (const juce::File&) const;
    };
}
