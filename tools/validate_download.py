#!/usr/bin/env python3
"""Reject HTML/error downloads, wrong architecture and non-RP2040 UF2 files."""
import pathlib
import struct
import sys

def validate(kind, path):
    data = pathlib.Path(path).read_bytes()
    if kind == 'appimage':
        if len(data) < 1024 or data[:5] != b'\x7fELF\x02':
            raise ValueError('not a 64-bit ELF executable')
        if data[5] != 1 or struct.unpack_from('<H', data, 18)[0] != 62:
            raise ValueError('not an x86-64 little-endian executable')
        if data[8:11] != b'AI\x02':
            raise ValueError('not a type-2 AppImage')
    elif kind == 'uf2':
        if not data or len(data) % 512:
            raise ValueError('UF2 must contain complete 512-byte blocks')
        count = len(data) // 512
        seen = set()
        for offset in range(0, len(data), 512):
            block = data[offset:offset+512]
            m0, m1, flags, address, size, number, total, family = struct.unpack_from('<8I', block)
            if (m0, m1, struct.unpack_from('<I', block, 508)[0]) != (0x0A324655, 0x9E5D5157, 0x0AB16F30):
                raise ValueError('invalid UF2 magic')
            if not flags & 0x2000 or family != 0xE48BFF56:
                raise ValueError('firmware is not identified as RP2040')
            if flags & 1 or not 0 < size <= 476 or total != count or number >= count:
                raise ValueError('invalid UF2 block metadata')
            if not 0x10000000 <= address < 0x10200000 or address + size > 0x10200000:
                raise ValueError('block outside the original Pico 2 MB flash range')
            seen.add(number)
        if len(seen) != count:
            raise ValueError('missing or duplicated UF2 blocks')
    else:
        raise ValueError('unknown validation mode')

if __name__ == '__main__':
    try:
        validate(sys.argv[1], sys.argv[2])
    except (ValueError, OSError, IndexError, struct.error) as exc:
        sys.exit(f'Validation failed: {exc}')
