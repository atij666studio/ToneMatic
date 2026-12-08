"""Resolves the "Tonematic.exe+0x..." frames in a crash.log to function names,
using the linker map the build writes next to the exe (CMake: /MAP).

    python tools/crashmap.py [crash.log] [Tonematic.map]

Defaults: %APPDATA%/Tonematic/crash.log and the map whose timestamp matches the
crash's "build" line -- build-win/Tonematic_artefacts/Release/Tonematic.map, or one
the packager kept in build-win/dist/symbols/. Only the last crash in the log is resolved. Names are shown as the linker
wrote them (MSVC-decorated); undname.exe can demangle them further.
"""
import bisect, os, re, sys

here = os.path.dirname(os.path.abspath(__file__))
log = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.environ.get("APPDATA", ""), "Tonematic", "crash.log")

with open(log, encoding="utf-8", errors="replace") as f:
    text = f.read()

last = text.rsplit("====", 1)[-1]
m = re.search(r"^build ([0-9a-fA-F]{8})", last, re.M)
build = m.group(1).lower() if m else None


def map_stamp(path):
    with open(path, encoding="latin-1") as f:
        for _, line in zip(range(10), f):
            m = re.match(r"\s*Timestamp is ([0-9a-fA-F]+)", line)
            if m:
                return m.group(1).lower().rjust(8, "0")
    return None


if len(sys.argv) > 2:
    mapfile = sys.argv[2]
else:
    candidates = [os.path.join(here, "..", "build-win", "Tonematic_artefacts", "Release", "Tonematic.map")]
    symbols_dir = os.path.join(here, "..", "build-win", "dist", "symbols")
    if os.path.isdir(symbols_dir):
        candidates += [os.path.join(symbols_dir, n) for n in sorted(os.listdir(symbols_dir)) if n.endswith(".map")]
    candidates = [c for c in candidates if os.path.exists(c)]
    matching = [c for c in candidates if build and map_stamp(c) == build]
    mapfile = (matching or candidates or [None])[0]
    if mapfile is None:
        sys.exit("No Tonematic.map found -- pass one.")

if build and map_stamp(mapfile) != build:
    print("WARNING: the crash is from build %s but %s is build %s -- the names below are wrong."
          % (build, mapfile, map_stamp(mapfile)), file=sys.stderr)
elif not build:
    print("(This crash.log predates build stamps; the map may not match.)", file=sys.stderr)

base = None
symbols = []   # (rva+base address, name)

with open(mapfile, encoding="latin-1") as f:
    for line in f:
        m = re.match(r"\s*Preferred load address is ([0-9a-fA-F]+)", line)
        if m:
            base = int(m.group(1), 16)
            continue
        m = re.match(r"\s*[0-9a-fA-F]{4}:[0-9a-fA-F]{8}\s+(\S+)\s+([0-9a-fA-F]{16})\s", line)
        if m:
            symbols.append((int(m.group(2), 16), m.group(1)))

symbols.sort()
addresses = [a for a, _ in symbols]

def resolve(offset):
    address = base + offset
    i = bisect.bisect_right(addresses, address) - 1
    if i < 0:
        return "?"
    return "%s + 0x%x" % (symbols[i][1], address - symbols[i][0])

for line in last.splitlines():
    m = re.search(r"Tonematic\.exe\+0x([0-9a-fA-F]+)", line)
    print(line + ("    " + resolve(int(m.group(1), 16)) if m else ""))
