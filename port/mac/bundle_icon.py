"""Package the existing launcher artwork losslessly as a Finder icon."""
# SPDX-License-Identifier: GPL-2.0-or-later
import struct


def icns(ico):
    if len(ico) < 6:
        raise ValueError('Truncated launcher icon')
    reserved, kind, count = struct.unpack_from('<HHH', ico)
    if reserved or kind != 1 or not 1 <= count <= 32 or len(ico) < 6+16*count:
        raise ValueError('Invalid launcher icon')
    images = {}
    for i in range(count):
        w, h, _, _, _, _, n, offset = struct.unpack_from('<BBBBHHII', ico, 6+i*16)
        data = ico[offset:offset+n]
        size = w or 256
        if (w != h or size in images or offset < 6+16*count or len(data) != n or n < 33
                or data[12:16] != b'IHDR' or not data.endswith(b'IEND\xaeB\x60\x82')
                or not data.startswith(b'\x89PNG\r\n\x1a\n')
                or struct.unpack_from('>II', data, 16) != (size, size)):
            raise ValueError('Invalid launcher icon frame')
        images[size] = data
    def chunk(code, data):
        return struct.pack('>4sI', code, len(data) + 8) + data
    sizes = [(b'icp4', 16), (b'icp5', 32), (b'icp6', 64), (b'ic07', 128), (b'ic08', 256),
             (b'ic11', 32), (b'ic12', 64), (b'ic13', 256)]
    if any(size not in images for _, size in sizes):
        raise ValueError('Missing launcher icon sizes')
    return chunk(b'icns', b''.join(chunk(code, images[size]) for code, size in sizes))
