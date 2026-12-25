#!/usr/bin/env python3
#
# Makes the tests' CD: an ISO 9660 image with one file from a test ZIP in its
# root folder.
#
#   make_test_iso.py TEST.ZIP PROGRAM.COM OUT.ISO [VOLUME]
#
# This file is part of BMDOS, a bare metal MS-DOS PC emulator for the
# Raspberry Pi. See LICENSE for licensing details.

import struct
import sys
import zipfile

SECTOR = 2048


def both16(v):
    return struct.pack('<H', v) + struct.pack('>H', v)


def both32(v):
    return struct.pack('<I', v) + struct.pack('>I', v)


def record(name, sector, size, folder):
    date = bytes([126, 1, 1, 0, 0, 0, 0])
    r = both32(sector) + both32(size) + date + bytes([2 if folder else 0, 0, 0]) \
        + both16(1) + bytes([len(name)]) + name
    if len(r) % 2 == 1:      # with the two length bytes, an even number
        r += b'\0'
    return bytes([len(r) + 2, 0]) + r


def pad(data):
    return data + bytes(-len(data) % SECTOR)


def main():
    program = zipfile.ZipFile(sys.argv[1]).read(sys.argv[2])
    volume = (sys.argv[4] if len(sys.argv) > 4 else 'BMDOSTEST').encode()
    # 0-15 empty, 16 and 17 descriptors, 18 and 19 path tables, 20 the root
    # folder, 21 on the file.
    root = record(b'\0', 20, SECTOR, True)
    files = record(sys.argv[2].upper().encode() + b';1', 21, len(program), False)
    folder = root + record(b'\1', 20, SECTOR, True) + files
    body = pad(program)
    total = 21 + len(body) // SECTOR
    # Drives read a little past the end.
    total += 150
    path_l = struct.pack('<BBIH', 1, 0, 20, 1) + b'\0\0'
    path_m = struct.pack('>BBIH', 1, 0, 20, 1) + b'\0\0'
    pvd = b'\1CD001\1\0' + b' ' * 32 + volume.ljust(32) + bytes(8) + both32(total) \
        + bytes(32) + both16(1) + both16(1) + both16(SECTOR) + both32(len(path_l)) \
        + struct.pack('<II', 18, 0) + struct.pack('>II', 19, 0) + root
    pvd += b' ' * (813 - len(pvd)) + (b'0' * 16 + b'\0') * 4 + b'\1'
    end = b'\xffCD001\1'
    with open(sys.argv[3], 'wb') as f:
        f.write(bytes(16 * SECTOR) + pad(pvd) + pad(end) + pad(path_l) + pad(path_m)
                + pad(folder) + body + bytes(150 * SECTOR))


main()
