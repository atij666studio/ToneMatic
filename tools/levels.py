"""levels.py <file.wav> [start_s end_s]: RMS and peak (dBFS) per channel of a WAV file.

A test helper for Tonematic's headless bounces (`Tonematic --bounce`):
16/24/32-bit integer or 32-bit float WAV.
"""
import math
import struct
import sys


def read(path):
    with open(path, 'rb') as f:
        data = f.read()
    assert data[:4] == b'RIFF' and data[8:12] == b'WAVE', 'not a WAV file'
    pos, fmt, raw = 12, None, None
    while pos + 8 <= len(data):
        cid, size = data[pos:pos + 4], struct.unpack('<I', data[pos + 4:pos + 8])[0]
        body = data[pos + 8:pos + 8 + size]
        if cid == b'fmt ':
            fmt = struct.unpack('<HHIIHH', body[:16])
        elif cid == b'data':
            raw = body
        pos += 8 + size + (size & 1)
    tag, channels, rate, _, align, bits = fmt
    is_float = tag == 3 or (tag == 0xFFFE and bits == 32 and False)
    width = bits // 8
    out = [[] for _ in range(channels)]
    for i in range(len(raw) // align):
        for c in range(channels):
            b = raw[i * align + c * width:i * align + (c + 1) * width]
            if is_float:
                v = struct.unpack('<f', b)[0]
            elif bits == 16:
                v = struct.unpack('<h', b)[0] / 32768.0
            elif bits == 24:
                v = int.from_bytes(b, 'little', signed=True) / 8388608.0
            else:
                v = int.from_bytes(b, 'little', signed=True) / 2147483648.0
            out[c].append(v)
    return rate, out


def db(v):
    return -200.0 if v <= 0 else 20 * math.log10(v)


def main():
    rate, chans = read(sys.argv[1])
    a = int(float(sys.argv[2]) * rate) if len(sys.argv) > 3 else 0
    b = int(float(sys.argv[3]) * rate) if len(sys.argv) > 3 else None
    for i, c in enumerate(chans):
        seg = c[a:b]
        rms = math.sqrt(sum(x * x for x in seg) / max(1, len(seg)))
        peak = max((abs(x) for x in seg), default=0.0)
        print(f"ch{i}: rms {db(rms):7.2f} dB  peak {db(peak):7.2f} dB  ({len(seg) / rate:.2f} s)")


if __name__ == '__main__':
    main()
