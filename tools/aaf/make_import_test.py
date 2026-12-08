"""An AAF from outside Tonematic, for --batch aaf: made by pyaaf2 with the audio
embedded (two tones), on two tracks, the second clip starting 0.5 s into its file
and placed at 3 s, the composition at 25 fps (as video editors make them).

    python tools/aaf/make_import_test.py <out.aaf> <work folder>
"""
import math
import os
import struct
import sys
import wave

if os.environ.get('PYAAF2_PATH'):
    sys.path.insert(0, os.environ['PYAAF2_PATH'])

import aaf2

out, work = sys.argv[1], sys.argv[2]
os.makedirs(work, exist_ok=True)

def tone(path, hz, seconds, rate=48000):
    with wave.open(path, 'wb') as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        frames = b''.join(struct.pack('<h', int(8000 * math.sin(2 * math.pi * hz * i / rate))) for i in range(int(seconds * rate)))
        w.writeframes(frames)

a = os.path.join(work, 'tone_a.wav')
b = os.path.join(work, 'tone_b.wav')
tone(a, 440, 2.0)
tone(b, 660, 3.0)

with aaf2.open(out, 'w') as f:
    comp = f.create.CompositionMob('Edit from elsewhere')
    f.content.mobs.append(comp)
    fps = 25
    for i, (path, at, start, length) in enumerate([(a, 0.0, 0.0, 2.0), (b, 3.0, 0.5, 2.0)]):
        master = f.create.MasterMob(os.path.basename(path))
        f.content.mobs.append(master)
        slot = master.import_audio_essence(path, 48000)
        cslot = comp.create_sound_slot(fps)
        cslot['SlotName'].value = 'Dialog %d' % (i + 1)
        if at > 0:
            cslot.segment.components.append(f.create.Filler('sound', int(at * fps)))
        clip = master.create_source_clip(slot_id=slot.slot_id, start=int(start * 48000), length=int(length * fps), media_kind='sound')
        cslot.segment.components.append(clip)

print(out)
