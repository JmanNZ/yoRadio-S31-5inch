#!/usr/bin/env python3
"""Generate an Adafruit-GFX font header (same format as yoRadio's DejaVu*_HU.h fonts).

Mono (non-antialiased) FreeType rendering via Pillow, 96 dpi, chars 0x20..0x17E
(ASCII + Latin-1 + Latin Extended-A, which covers the accented characters yoRadio maps to).

usage: gen_gfxfont.py <font.ttf> <points> <name> <out.h>
"""
import sys
from PIL import ImageFont

FIRST, LAST = 0x20, 0x17E


def main():
    ttf, pts, name, out = sys.argv[1], float(sys.argv[2]), sys.argv[3], sys.argv[4]
    px = pts * 96 / 72                      # fractional, like FreeType's char size at 96 dpi
    font = ImageFont.truetype(ttf, px)
    font.fontmode = "1"
    ascent, descent = font.getmetrics()
    y_advance = ascent + descent            # matches the existing yoRadio DejaVu*_HU headers (26 for Bold16)

    bits = []          # whole-font bitstream, each glyph starts on a byte boundary
    glyphs = []
    for cp in range(FIRST, LAST + 1):
        ch = chr(cp)
        x_adv = round(font.getlength(ch))
        mask, (ox, oy) = font.getmask2(ch, mode="1", anchor="ls")
        bbox = mask.getbbox() if mask.size[0] and mask.size[1] else None
        if bbox:                             # crop to ink: side bearings go into xOffset/yOffset
            x0, y0, x1, y1 = bbox
            from PIL import Image
            img = Image.new("1", mask.size)
            img.putdata([255 if mask.getpixel((x, y)) else 0 for y in range(mask.size[1]) for x in range(mask.size[0])])
            mask = img.crop(bbox)
            ox, oy = ox + x0, oy + y0
        w, h = mask.size if bbox else (0, 0)
        if w == 0 or h == 0:
            glyphs.append((len(bits) // 8, 0, 0, x_adv, 0, 0))
            continue
        start = len(bits) // 8
        for y in range(h):
            for x in range(w):
                bits.append(1 if mask.getpixel((x, y)) else 0)
        while len(bits) % 8:
            bits.append(0)
        glyphs.append((start, w, h, x_adv, ox, oy))

    data = bytearray()
    for i in range(0, len(bits), 8):
        b = 0
        for bit in bits[i:i + 8]:
            b = (b << 1) | bit
        data.append(b)
    if len(data) > 0xFFFF:
        sys.exit(f"bitmap too large for uint16 offsets: {len(data)}")

    with open(out, "w") as f:
        f.write(f"// {ttf.split('/')[-1]} {pts:g}pt @ 96dpi  mono (Pillow/FreeType), tools/gen_gfxfont.py\n")
        f.write("// uint16_t bitmapOffset, continuous bitstream\n")
        f.write(f"// Chars: 0x{FIRST:04X}..0x{LAST:04X}  yAdvance={y_advance}px\n")
        f.write("#pragma once\n#include <Adafruit_GFX.h>\n\n")
        f.write(f"const uint8_t {name}Bitmaps[] PROGMEM = {{\n")
        for i in range(0, len(data), 16):
            f.write("  " + ", ".join(f"0x{b:02X}" for b in data[i:i + 16]) + ",\n")
        f.write("};\n\n")
        f.write(f"const GFXglyph {name}Glyphs[] PROGMEM = {{\n")
        for cp, g in zip(range(FIRST, LAST + 1), glyphs):
            f.write(f"  {{ {g[0]:5d}, {g[1]:3d}, {g[2]:3d}, {g[3]:3d}, {g[4]:4d}, {g[5]:4d} }},   // 0x{cp:04X}\n")
        f.write("};\n\n")
        f.write(f"const GFXfont {name} PROGMEM = {{\n")
        f.write(f"  (uint8_t  *){name}Bitmaps,\n  (GFXglyph *){name}Glyphs,\n")
        f.write(f"  0x{FIRST:04X}, 0x{LAST:04X}, {y_advance} }};\n")
    print(f"{name}: {px:.2f}px, yAdvance {y_advance}, {len(data)} bytes")


if __name__ == "__main__":
    main()
