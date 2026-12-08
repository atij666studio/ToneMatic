"""Independent check of an ADM BWF file against ITU-R BS.2076 / BS.2088 essentials (stdlib only)."""
import re
import struct
import sys
import xml.etree.ElementTree as ET

path = sys.argv[1]
problems = []
data = open(path, 'rb').read()

# --- chunks -------------------------------------------------------------------
container = data[:4].decode()
pos = 12
chunks = {}
order = []
ds64 = None
while pos + 8 <= len(data):
    cid = data[pos:pos + 4].decode('latin1')
    size = struct.unpack('<I', data[pos + 4:pos + 8])[0]
    if cid == 'ds64':
        ds64 = struct.unpack('<QQQ', data[pos + 8:pos + 32])
    if cid == 'data' and size == 0xFFFFFFFF and ds64:
        size = ds64[1]
    chunks[cid] = (pos + 8, size)
    order.append(cid)
    pos += 8 + size + (size & 1)

for need in ('fmt ', 'chna', 'axml', 'data'):
    if need not in chunks:
        problems.append('missing chunk ' + need)

off, _ = chunks['fmt ']
tag, channels, rate, byte_rate, align, bits = struct.unpack('<HHIIHH', data[off:off + 16])
if rate != 48000: problems.append('sample rate %d (Dolby needs 48000)' % rate)
if bits != 24: problems.append('bit depth %d (Dolby needs 24)' % bits)
if align != channels * 3: problems.append('block align')
frames = chunks['data'][1] // align

# --- chna ---------------------------------------------------------------------------
off, size = chunks['chna']
num_tracks, num_uids = struct.unpack('<HH', data[off:off + 4])
entries = []
for i in range(num_uids):
    e = data[off + 4 + i * 40: off + 4 + (i + 1) * 40]
    idx = struct.unpack('<H', e[:2])[0]
    uid = e[2:14].decode().rstrip('\0')
    trk = e[14:28].decode().rstrip('\0')
    pck = e[28:39].decode().rstrip('\0')
    entries.append((idx, uid, trk, pck))
if num_tracks != channels: problems.append('chna numTracks %d vs %d channels' % (num_tracks, channels))
if sorted(e[0] for e in entries) != list(range(1, channels + 1)): problems.append('chna track indexes not 1..n')

# --- axml ----------------------------------------------------------------------------
off, size = chunks['axml']
root = ET.fromstring(data[off:off + size])
ns = {'e': 'urn:ebu:metadata-schema:ebuCore_2014'}
afe = root.find('.//e:audioFormatExtended', ns)
if afe is None:
    problems.append('no audioFormatExtended')
    print('\n'.join(problems)); sys.exit(1)

def tag(el): return el.tag.split('}')[1]
by_id = {}
for el in afe.iter():
    for a in ('audioProgrammeID', 'audioContentID', 'audioObjectID', 'audioPackFormatID', 'audioChannelFormatID',
              'audioStreamFormatID', 'audioTrackFormatID', 'UID', 'audioBlockFormatID'):
        if a in el.attrib:
            if el.attrib[a] in by_id: problems.append('duplicate id ' + el.attrib[a])
            by_id[el.attrib[a]] = el

patterns = {
    'audioProgrammeID': r'^APR_[0-9A-F]{4}$', 'audioContentID': r'^ACO_[0-9A-F]{4}$', 'audioObjectID': r'^AO_[0-9A-F]{4}$',
    'audioPackFormatID': r'^AP_[0-9A-F]{8}$', 'audioChannelFormatID': r'^AC_[0-9A-F]{8}$', 'audioStreamFormatID': r'^AS_[0-9A-F]{8}$',
    'audioTrackFormatID': r'^AT_[0-9A-F]{8}_[0-9A-F]{2}$', 'UID': r'^ATU_[0-9A-F]{8}$', 'audioBlockFormatID': r'^AB_[0-9A-F]{8}_[0-9A-F]{8}$',
}
for el in afe.iter():
    for a, p in patterns.items():
        if a in el.attrib and not re.match(p, el.attrib[a]):
            problems.append('bad %s %s' % (a, el.attrib[a]))

# typeLabel / typeDefinition agree, and the ID carries the type
type_codes = {'DirectSpeakers': '0001', 'Objects': '0003'}
for el in afe.iter():
    if 'typeDefinition' in el.attrib and tag(el) in ('audioPackFormat', 'audioChannelFormat'):
        code = type_codes.get(el.attrib['typeDefinition'])
        if el.attrib.get('typeLabel') != code: problems.append('typeLabel mismatch in ' + tag(el))
        the_id = el.attrib.get('audioPackFormatID') or el.attrib.get('audioChannelFormatID')
        if the_id[3:7] != code: problems.append('type not in id ' + the_id)

# every block format ID starts with its channel format's
for cf in afe.findall('e:audioChannelFormat', ns):
    cid = cf.attrib['audioChannelFormatID']
    for bf in cf.findall('e:audioBlockFormat', ns):
        if bf.attrib['audioBlockFormatID'][3:11] != cid[3:]: problems.append('block id not under its channel ' + bf.attrib['audioBlockFormatID'])

# --- each file channel: chna -> UID -> track format -> stream format -> channel format, pack holds the channel
time_re = re.compile(r'^(\d\d):(\d\d):(\d\d\.\d{5})$')
def secs(t):
    m = time_re.match(t)
    if not m: problems.append('bad time ' + t); return 0
    return int(m.group(1)) * 3600 + int(m.group(2)) * 60 + float(m.group(3))

length = frames / rate
for idx, uid, trk, pck in entries:
    u = by_id.get(uid)
    if u is None: problems.append('chna UID %s not in axml' % uid); continue
    if u.find('e:audioTrackFormatIDRef', ns).text != trk: problems.append('UID %s track format differs from chna' % uid)
    if u.find('e:audioPackFormatIDRef', ns).text != pck: problems.append('UID %s pack differs from chna' % uid)
    tf = by_id.get(trk)
    sf = by_id.get(tf.find('e:audioStreamFormatIDRef', ns).text) if tf is not None else None
    cf = by_id.get(sf.find('e:audioChannelFormatIDRef', ns).text) if sf is not None else None
    if cf is None: problems.append('chain broken for channel %d' % idx); continue
    if sf.find('e:audioTrackFormatIDRef', ns).text != trk: problems.append('stream format does not point back to its track format')
    pack = by_id.get(pck)
    if pack is None or cf.attrib['audioChannelFormatID'] not in [r.text for r in pack.findall('e:audioChannelFormatIDRef', ns)]:
        problems.append('pack %s does not hold channel %s' % (pck, cf.attrib['audioChannelFormatID']))
    # objects: blocks cover the programme without gaps; positions in range
    if cf.attrib['typeDefinition'] == 'Objects':
        t = 0.0
        for bf in cf.findall('e:audioBlockFormat', ns):
            start, dur = secs(bf.attrib['rtime']), secs(bf.attrib['duration'])
            if abs(start - t) > 1e-4: problems.append('gap/overlap in %s at %.5f' % (cf.attrib['audioChannelFormatID'], start))
            t = start + dur
            if bf.find('e:cartesian', ns) is None or bf.find('e:cartesian', ns).text != '1': problems.append('object block not cartesian')
            for c in bf.findall('e:position', ns):
                v = float(c.text)
                lo = 0.0 if c.attrib['coordinate'] == 'Z' else -1.0
                if not (lo - 1e-6 <= v <= 1.0 + 1e-6): problems.append('position out of range %s=%f' % (c.attrib['coordinate'], v))
        if abs(t - length) > 0.01: problems.append('%s blocks end at %.3f, audio %.3f' % (cf.attrib['audioChannelFormatID'], t, length))
    else:
        if cf.find('.//e:speakerLabel', ns) is None: problems.append('DirectSpeakers without speakerLabel')

# objects reference packs and UIDs that exist; content -> objects; programme -> contents
for el in afe.iter():
    for child in el:
        if tag(child).endswith('IDRef') or tag(child) == 'audioTrackUIDRef':
            if child.text not in by_id: problems.append('dangling %s %s' % (tag(child), child.text))

print('container %s, chunks %s, %d channels, %d Hz, %d-bit, %.2f s' % (container, ' '.join(order), channels, rate, bits, length))
print('ADM: %d programme, %d contents, %d objects, %d packs, %d channel formats, %d track UIDs; %d chna entries'
      % (len(afe.findall('e:audioProgramme', ns)), len(afe.findall('e:audioContent', ns)), len(afe.findall('e:audioObject', ns)),
         len(afe.findall('e:audioPackFormat', ns)), len(afe.findall('e:audioChannelFormat', ns)), len(afe.findall('e:audioTrackUID', ns)), len(entries)))
print('PROBLEMS:' if problems else 'no problems found')
for p in problems[:30]:
    print('  ' + p)
