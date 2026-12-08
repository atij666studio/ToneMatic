"""Makes resources/aaf/template.aaf, the start of every AAF Tonematic writes.

Run once at development time with pyaaf2 (MIT; pip install pyaaf2, or PYAAF2_PATH
pointing at its package folder):

    python tools/aaf/make_template.py resources/aaf/template.aaf

The file holds AAF's MetaDictionary and Dictionary (the class, type and data
definitions every AAF reader needs) and an identification naming Tonematic.
Its Content has one of each object Tonematic writes -- so every definition and
weak-reference path they use is in the file -- and src/Aaf.cpp replaces the
Content with the session's own.
"""
import os
import sys

if os.environ.get('PYAAF2_PATH'):
    sys.path.insert(0, os.environ['PYAAF2_PATH'])

import aaf2

out = sys.argv[1]
os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)

with aaf2.open(out, 'w') as f:
    ident = f.header['IdentificationList'][0]
    ident['CompanyName'].value = 'Tonematic'
    ident['ProductName'].value = 'Tonematic'
    ident['ProductVersionString'].value = '0.1.0'

    rate = 48000
    comp = f.create.CompositionMob('Template')
    f.content.mobs.append(comp)
    master = f.create.MasterMob('clip')
    f.content.mobs.append(master)
    src = f.create.SourceMob()
    desc = f.create.PCMDescriptor()
    desc['SampleRate'].value = rate
    desc['AudioSamplingRate'].value = rate
    desc['Channels'].value = 1
    desc['QuantizationBits'].value = 24
    desc['BlockAlign'].value = 3
    desc['AverageBPS'].value = rate * 3
    desc['Length'].value = rate
    loc = f.create.NetworkLocator()
    loc['URLString'].value = 'file:///C:/clip.wav'
    desc['Locator'].append(loc)
    src.descriptor = desc
    f.content.mobs.append(src)
    src_slot = src.create_empty_sequence_slot(rate, media_kind='sound')
    src_slot.segment.components.append(f.create.SourceClip(length=rate, media_kind='sound'))
    mslot = master.create_timeline_slot(rate)
    mslot.segment = src.create_source_clip(slot_id=src_slot.slot_id, length=rate, media_kind='sound')
    cslot = comp.create_sound_slot(rate)
    cslot.segment.components.append(f.create.Filler('sound', rate))
    cslot.segment.components.append(master.create_source_clip(slot_id=mslot.slot_id, start=0, length=rate, media_kind='sound'))

print(os.path.getsize(out), 'bytes')
