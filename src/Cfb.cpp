#include "Cfb.h"

namespace Cfb
{
namespace
{
    constexpr juce::uint32 freeSect = 0xFFFFFFFF, endOfChain = 0xFFFFFFFE, fatSect = 0xFFFFFFFD, difSect = 0xFFFFFFFC, noStream = 0xFFFFFFFF;
    constexpr juce::uint32 miniCutoff = 4096;
    constexpr int miniSectorSize = 64;

    juce::uint16 rd16 (const juce::uint8* p)   { return (juce::uint16) (p[0] | (p[1] << 8)); }
    juce::uint32 rd32 (const juce::uint8* p)   { return (juce::uint32) p[0] | ((juce::uint32) p[1] << 8) | ((juce::uint32) p[2] << 16) | ((juce::uint32) p[3] << 24); }
    void wr16 (juce::uint8* p, juce::uint32 v) { p[0] = (juce::uint8) v; p[1] = (juce::uint8) (v >> 8); }
    void wr32 (juce::uint8* p, juce::uint32 v) { for (int i = 0; i < 4; ++i) p[i] = (juce::uint8) (v >> (8 * i)); }

    // CFB's order of names within a storage: shorter first, then by upper-cased UTF-16 units.
    int compareNames (const juce::String& a, const juce::String& b)
    {
        const auto ua = a.toUpperCase().toUTF16(), ub = b.toUpperCase().toUTF16();
        const auto la = (int) juce::CharPointer_UTF16::getBytesRequiredFor (a.getCharPointer()) / 2;
        const auto lb = (int) juce::CharPointer_UTF16::getBytesRequiredFor (b.getCharPointer()) / 2;

        if (la != lb)
            return la < lb ? -1 : 1;

        auto pa = ua.getAddress(), pb = ub.getAddress();

        for (int i = 0; i < la; ++i)
            if (pa[i] != pb[i])
                return pa[i] < pb[i] ? -1 : 1;

        return 0;
    }
}

Entry* Entry::find (const juce::String& childName) const
{
    for (auto& c : children)
        if (c->name == childName)
            return c.get();

    return nullptr;
}

Entry& Entry::addStorage (const juce::String& childName)
{
    remove (childName);
    children.push_back (std::make_unique<Entry>());
    children.back()->name = childName;
    children.back()->storage = true;
    return *children.back();
}

Entry& Entry::addStream (const juce::String& childName, const void* bytes, size_t size)
{
    remove (childName);
    children.push_back (std::make_unique<Entry>());
    auto& e = *children.back();
    e.name = childName;
    e.storage = false;
    e.data.append (bytes, size);
    return e;
}

void Entry::remove (const juce::String& childName)
{
    children.erase (std::remove_if (children.begin(), children.end(), [&] (auto& c) { return c->name == childName; }), children.end());
}

//==============================================================================
juce::String File::read (const juce::File& f)
{
    juce::MemoryBlock block;

    if (! f.loadFileAsData (block))
        return "Can't read " + f.getFullPathName();

    return read (block.getData(), block.getSize());
}

juce::String File::read (const void* bytes, size_t size)
{
    const auto* d = static_cast<const juce::uint8*> (bytes);
    static const juce::uint8 signature[] = { 0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1 };

    if (size < 512 || std::memcmp (d, signature, 8) != 0)
        return "Not a compound file (no CFB signature).";

    const int sectorShift = rd16 (d + 30), miniShift = rd16 (d + 32);
    const size_t sectorSize = (size_t) 1 << sectorShift;

    if (sectorShift != 9 && sectorShift != 12)
        return "Unknown sector size.";

    const juce::uint32 numFat = rd32 (d + 44), firstDir = rd32 (d + 48), cutoff = rd32 (d + 56), firstMiniFat = rd32 (d + 60),
                       firstDifat = rd32 (d + 68);
    auto sector = [&] (juce::uint32 n) -> const juce::uint8* { const size_t off = ((size_t) n + 1) * sectorSize; return off + sectorSize <= size ? d + off : nullptr; };

    // The FAT, from the DIFAT (109 in the header, then its own chain).
    std::vector<juce::uint32> fatSectors;

    for (int i = 0; i < 109 && fatSectors.size() < numFat; ++i)
        fatSectors.push_back (rd32 (d + 76 + i * 4));

    for (juce::uint32 s = firstDifat; s != endOfChain && s != freeSect && fatSectors.size() < numFat;)
    {
        auto* p = sector (s);

        if (p == nullptr)
            return "Broken DIFAT.";

        const size_t perSector = sectorSize / 4 - 1;

        for (size_t i = 0; i < perSector && fatSectors.size() < numFat; ++i)
            fatSectors.push_back (rd32 (p + i * 4));

        s = rd32 (p + perSector * 4);
    }

    std::vector<juce::uint32> fat;

    for (auto fs : fatSectors)
    {
        auto* p = sector (fs);

        if (p == nullptr)
            return "Broken FAT.";

        for (size_t i = 0; i < sectorSize / 4; ++i)
            fat.push_back (rd32 (p + i * 4));
    }

    auto readChain = [&] (juce::uint32 start, juce::MemoryBlock& out, size_t limit) -> bool
    {
        size_t guard = 0;

        for (juce::uint32 s = start; s != endOfChain && out.getSize() < limit; s = fat[s])
        {
            auto* p = sector (s);

            if (p == nullptr || s >= fat.size() || ++guard > fat.size())
                return false;

            out.append (p, juce::jmin (sectorSize, limit - out.getSize()));
        }

        return true;
    };

    juce::MemoryBlock dir;

    if (! readChain (firstDir, dir, (size_t) -1 / 2))
        return "Broken directory.";

    const int entryCount = (int) (dir.getSize() / 128);
    auto* de = static_cast<const juce::uint8*> (dir.getData());

    if (entryCount == 0)
        return "Empty directory.";

    // The mini stream (the root entry's chain) and its FAT.
    juce::MemoryBlock miniStream, miniFatBytes;
    const juce::uint64 miniSize = rd32 (de + 120);
    readChain (rd32 (de + 116), miniStream, (size_t) miniSize);
    readChain (firstMiniFat, miniFatBytes, (size_t) -1 / 2);
    std::vector<juce::uint32> miniFat;

    for (size_t i = 0; i + 4 <= miniFatBytes.getSize(); i += 4)
        miniFat.push_back (rd32 (static_cast<const juce::uint8*> (miniFatBytes.getData()) + i));

    const size_t miniSector = (size_t) 1 << miniShift;

    auto readMini = [&] (juce::uint32 start, size_t length, juce::MemoryBlock& out) -> bool
    {
        size_t guard = 0;

        for (juce::uint32 s = start; s != endOfChain && out.getSize() < length; s = miniFat[s])
        {
            if (s >= miniFat.size() || (s + 1) * miniSector > miniStream.getSize() || ++guard > miniFat.size())
                return false;

            out.append (static_cast<const juce::uint8*> (miniStream.getData()) + s * miniSector, juce::jmin (miniSector, length - out.getSize()));
        }

        return true;
    };

    // Each entry; then the tree, from the root's child.
    std::function<bool (juce::uint32, Entry&, int)> addSiblings;

    auto readEntry = [&] (juce::uint32 index, Entry& e) -> bool
    {
        auto* p = de + index * 128;
        const int nameBytes = rd16 (p + 64);
        e.name = juce::String (juce::CharPointer_UTF16 (reinterpret_cast<const juce::CharPointer_UTF16::CharType*> (p)), (size_t) juce::jmax (0, nameBytes / 2 - 1));
        e.storage = p[66] == 1 || p[66] == 5;
        std::memcpy (e.clsid.data(), p + 80, 16);

        if (p[66] == 2)
        {
            const juce::uint32 start = rd32 (p + 116);
            const size_t length = rd32 (p + 120);

            if (length < cutoff ? ! readMini (start, length, e.data) : ! readChain (start, e.data, length))
                return false;
        }

        return true;
    };

    addSiblings = [&] (juce::uint32 index, Entry& parent, int depth) -> bool
    {
        if (index == noStream)
            return true;

        if ((int) index >= entryCount || depth > 64)
            return false;

        auto* p = de + index * 128;

        if (! addSiblings (rd32 (p + 68), parent, depth + 1))
            return false;

        parent.children.push_back (std::make_unique<Entry>());
        auto& e = *parent.children.back();

        if (! readEntry (index, e) || (e.storage && ! addSiblings (rd32 (p + 76), e, 0)))
            return false;

        return addSiblings (rd32 (p + 72), parent, depth + 1);
    };

    root = Entry();
    readEntry (0, root);
    root.data.reset();

    if (! addSiblings (rd32 (de + 76), root, 0))
        return "Broken directory tree.";

    return {};
}

//==============================================================================
juce::String File::write (const juce::File& dest) const
{
    constexpr int sectorSize = 512;

    // Every entry, the root first, numbered in order.
    struct Flat { const Entry* e; juce::uint32 left = noStream, right = noStream, child = noStream; bool black = true; juce::uint32 start = endOfChain; juce::uint32 size = 0; };
    std::vector<Flat> flat;
    flat.push_back ({ &root });

    std::function<juce::uint32 (const Entry&)> addTree = [&] (const Entry& storage) -> juce::uint32
    {
        if (storage.children.empty())
            return noStream;

        std::vector<const Entry*> sorted;

        for (auto& c : storage.children)
            sorted.push_back (c.get());

        std::sort (sorted.begin(), sorted.end(), [] (auto* a, auto* b) { return compareNames (a->name, b->name) < 0; });

        const juce::uint32 first = (juce::uint32) flat.size();

        for (auto* c : sorted)
            flat.push_back ({ c });

        // A balanced tree over them: black, except the nodes on an incomplete last level (red),
        // which keeps every path's black count equal.
        const int n = (int) sorted.size();
        int fullDepth = 0;

        while ((1 << (fullDepth + 1)) - 1 <= n)
            ++fullDepth;   // levels that are complete

        std::function<int (int, int, int)> build = [&] (int lo, int hi, int depth) -> int
        {
            if (lo > hi)
                return -1;

            const int mid = (lo + hi + 1) / 2;
            auto& node = flat[first + (size_t) mid];
            node.black = depth < fullDepth;
            const int l = build (lo, mid - 1, depth + 1), r = build (mid + 1, hi, depth + 1);
            node.left = l < 0 ? noStream : first + (juce::uint32) l;
            node.right = r < 0 ? noStream : first + (juce::uint32) r;
            return mid;
        };

        const int top = build (0, n - 1, 0);

        for (int i = 0; i < n; ++i)
            if (sorted[(size_t) i]->storage)
                flat[first + (size_t) i].child = addTree (*sorted[(size_t) i]);

        return first + (juce::uint32) top;
    };

    flat[0].child = addTree (root);

    // The mini stream (streams under the cutoff), then the sectors for the rest.
    juce::MemoryBlock mini;
    std::vector<juce::uint32> miniFat;
    std::vector<juce::uint32> fat;
    std::vector<const juce::MemoryBlock*> sectorData;   // in order, the regular streams' bytes

    auto chain = [] (std::vector<juce::uint32>& table, size_t count) -> juce::uint32
    {
        if (count == 0)
            return endOfChain;

        const auto start = (juce::uint32) table.size();

        for (size_t i = 0; i < count; ++i)
            table.push_back (i + 1 < count ? start + (juce::uint32) i + 1 : endOfChain);

        return start;
    };

    std::vector<std::pair<juce::uint32, const juce::MemoryBlock*>> big;   // (start sector, data)

    for (auto& f : flat)
    {
        if (f.e->storage || f.e == &root)
            continue;

        f.size = (juce::uint32) f.e->data.getSize();

        if (f.size == 0)
            f.start = endOfChain;
        else if (f.size < miniCutoff)
        {
            const size_t count = (f.size + miniSectorSize - 1) / miniSectorSize;
            f.start = chain (miniFat, count);
            mini.append (f.e->data.getData(), f.size);
            mini.setSize (miniFat.size() * miniSectorSize, true);
        }
        else
        {
            f.start = chain (fat, (f.size + sectorSize - 1) / sectorSize);
            big.push_back ({ f.start, &f.e->data });
        }
    }

    const juce::uint32 miniStart = chain (fat, (mini.getSize() + sectorSize - 1) / sectorSize);
    flat[0].start = mini.getSize() > 0 ? miniStart : endOfChain;
    flat[0].size = (juce::uint32) mini.getSize();

    // (The mini FAT's last sector filled out with free entries.)
    std::vector<juce::uint32> miniFatPadded (miniFat);
    miniFatPadded.resize (((miniFat.size() + 127) / 128) * 128, freeSect);
    juce::MemoryBlock miniFatBytes (miniFatPadded.size() * 4);

    for (size_t i = 0; i < miniFatPadded.size(); ++i)
        wr32 (static_cast<juce::uint8*> (miniFatBytes.getData()) + i * 4, miniFatPadded[i]);
    const juce::uint32 miniFatStart = chain (fat, miniFatBytes.getSize() / sectorSize);

    // The directory.
    juce::MemoryBlock dir (((flat.size() * 128 + sectorSize - 1) / sectorSize) * sectorSize, true);

    for (size_t i = 0; i < flat.size(); ++i)
    {
        auto* p = static_cast<juce::uint8*> (dir.getData()) + i * 128;
        auto& f = flat[i];
        const auto name = f.e == &root ? juce::String ("Root Entry") : f.e->name;
        const auto utf16 = name.toUTF16();
        const int units = juce::jmin (31, (int) juce::CharPointer_UTF16::getBytesRequiredFor (name.getCharPointer()) / 2);
        std::memcpy (p, utf16.getAddress(), (size_t) units * 2);
        wr16 (p + 64, (juce::uint32) (units + 1) * 2);
        p[66] = f.e == &root ? 5 : f.e->storage ? 1 : 2;
        p[67] = f.black ? 1 : 0;
        wr32 (p + 68, f.left);
        wr32 (p + 72, f.right);
        wr32 (p + 76, f.child);
        std::memcpy (p + 80, f.e->clsid.data(), 16);
        wr32 (p + 116, f.start);
        wr32 (p + 120, f.size);
    }

    // Unused directory slots: empty entries.
    for (size_t i = flat.size(); i < dir.getSize() / 128; ++i)
    {
        auto* p = static_cast<juce::uint8*> (dir.getData()) + i * 128;
        wr32 (p + 68, noStream);
        wr32 (p + 72, noStream);
        wr32 (p + 76, noStream);
    }

    const juce::uint32 dirStart = chain (fat, dir.getSize() / sectorSize);

    // The FAT covers every sector, its own included (and the DIFAT's past 109 FAT sectors).
    const size_t dataSectors = fat.size();
    size_t numFat = 1, numDifat = 0;

    for (;;)
    {
        numDifat = numFat > 109 ? (numFat - 109 + 126) / 127 : 0;
        const size_t needed = (dataSectors + numFat + numDifat + 127) / 128;

        if (needed <= numFat)
            break;

        numFat = needed;
    }

    const auto fatStart = (juce::uint32) fat.size();

    for (size_t i = 0; i < numFat; ++i)
        fat.push_back (fatSect);

    const auto difatStart = (juce::uint32) fat.size();

    for (size_t i = 0; i < numDifat; ++i)
        fat.push_back (difSect);

    fat.resize (numFat * 128, freeSect);

    // Out.
    dest.deleteFile();
    juce::FileOutputStream out (dest);

    if (! out.openedOk())
        return "Can't write " + dest.getFullPathName();

    juce::uint8 header[512] {};
    const juce::uint8 signature[] = { 0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1 };
    std::memcpy (header, signature, 8);
    wr16 (header + 24, 0x3E);
    wr16 (header + 26, 3);
    wr16 (header + 28, 0xFFFE);
    wr16 (header + 30, 9);
    wr16 (header + 32, 6);
    wr32 (header + 44, (juce::uint32) numFat);
    wr32 (header + 48, dirStart);
    wr32 (header + 56, miniCutoff);
    wr32 (header + 60, miniFat.empty() ? endOfChain : miniFatStart);
    wr32 (header + 64, (juce::uint32) (miniFatBytes.getSize() / sectorSize));
    wr32 (header + 68, numDifat > 0 ? difatStart : endOfChain);
    wr32 (header + 72, (juce::uint32) numDifat);

    for (int i = 0; i < 109; ++i)
        wr32 (header + 76 + i * 4, i < (int) numFat ? fatStart + (juce::uint32) i : freeSect);

    out.write (header, 512);

    auto writePadded = [&out] (const void* data, size_t size)
    {
        out.write (data, size);
        const size_t pad = (sectorSize - size % sectorSize) % sectorSize;
        juce::HeapBlock<char> zeros (pad + 1, true);
        out.write (zeros, pad);
    };

    for (auto& [start, data] : big)
        writePadded (data->getData(), data->getSize());

    if (mini.getSize() > 0)
        writePadded (mini.getData(), mini.getSize());

    if (miniFatBytes.getSize() > 0)
        out.write (miniFatBytes.getData(), miniFatBytes.getSize());

    out.write (dir.getData(), dir.getSize());

    juce::MemoryBlock fatBytes (fat.size() * 4);

    for (size_t i = 0; i < fat.size(); ++i)
        wr32 (static_cast<juce::uint8*> (fatBytes.getData()) + i * 4, fat[i]);

    out.write (fatBytes.getData(), fatBytes.getSize());

    for (size_t d = 0; d < numDifat; ++d)
    {
        juce::uint8 s[sectorSize];

        for (int i = 0; i < 127; ++i)
        {
            const size_t fatIndex = 109 + d * 127 + (size_t) i;
            wr32 (s + i * 4, fatIndex < numFat ? fatStart + (juce::uint32) fatIndex : freeSect);
        }

        wr32 (s + 127 * 4, d + 1 < numDifat ? difatStart + (juce::uint32) d + 1 : endOfChain);
        out.write (s, sectorSize);
    }

    out.flush();
    return out.getStatus().failed() ? out.getStatus().getErrorMessage() : juce::String();
}
}
