# 16-bit RGB565 BMP (from the radio's port 8081) -> PNG, no extra modules. usage: bmp565_to_png.py in.bmp out.png [norot]
# The panel is mounted upside down (framebuffer holds the picture turned 180 deg): turned back unless 'norot'.
import struct, sys, zlib
d = open(sys.argv[1], 'rb').read()
off, = struct.unpack_from('<I', d, 10); w, h = struct.unpack_from('<ii', d, 18)
top_down = h < 0; h = abs(h); stride = (w * 2 + 3) & ~3
rows = []
for y in range(h):
    sy = y if top_down else h - 1 - y
    rot = len(sys.argv) < 4
    if rot: sy = h - 1 - sy
    px = struct.unpack_from('<%dH' % w, d, off + sy * stride)
    if rot: px = px[::-1]
    r = bytearray(1 + w * 3)
    for x, c in enumerate(px):
        r[1 + x*3] = (c >> 11) * 255 // 31; r[2 + x*3] = ((c >> 5) & 63) * 255 // 63; r[3 + x*3] = (c & 31) * 255 // 31
    rows.append(bytes(r))
ch = lambda t, c: struct.pack('>I', len(c)) + t + c + struct.pack('>I', zlib.crc32(t + c))
open(sys.argv[2], 'wb').write(b'\x89PNG\r\n\x1a\n' + ch(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) + ch(b'IDAT', zlib.compress(b''.join(rows), 6)) + ch(b'IEND', b''))
