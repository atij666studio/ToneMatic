"""Reads an AAF with pyaaf2 (an independent reader) and prints its composition:
each audio slot's clips with their positions and the files they link to.
Used by tools/regress.sh to check the AAF Tonematic writes.

    python tools/aaf/check.py <file.aaf>
"""
import os
import sys

if os.environ.get('PYAAF2_PATH'):
    sys.path.insert(0, os.environ['PYAAF2_PATH'])

import aaf2

with aaf2.open(sys.argv[1], 'r') as f:
    ident = f.header['IdentificationList'][0]
    print('pyaaf2 read it: made by %s, %d mobs' % (ident['ProductName'].value, len(list(f.content.mobs))))
    for comp in f.content.compositionmobs():
        print('composition "%s"' % comp.name)
        for slot in comp.slots:
            rate = float(slot.edit_rate)
            pos = 0
            clips = []
            for c in slot.segment.components:
                if isinstance(c, aaf2.components.SourceClip):
                    master = c.mob
                    src_clip = master.slot_at(c.slot_id).segment
                    src = src_clip.mob
                    url = src.descriptor['Locator'][0]['URLString'].value
                    master_rate = float(master.slot_at(c.slot_id).edit_rate)
                    clips.append('%s @%.3f +%.3f from %.3f' % (os.path.basename(url.replace('%20', ' ')), pos / rate, c.length / rate, c.start / master_rate))
                pos += c.length
            print('  slot %d "%s": %s' % (slot.slot_id, slot['SlotName'].value if 'SlotName' in slot.keys() else '', ' | '.join(clips)))
