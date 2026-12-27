"""Bake the homepage's heavier 4-bit glyphs from the local OpenPt fonts."""
import re
from string import digits

# Keep only the characters used at each size. Protocols use arbitrary ASCII.
SUBSETS = {
    "OPPO_12": "".join(map(chr, range(33, 123))),
    "OPPO_16": digits + ".%W-",
    "montserrat_12": digits + "-ACEMNIOSTU°",
    "montserrat_14": digits + ".NAVmh-",
    "montserrat_16": digits + ".VW-",
    "montserrat_24": digits + ".%WXTSUB-",
    "montserrat_36": digits + ".W-",
}


def embolden(data, width, height, line_height, char):
    # A one-pixel margin lets strokes grow without moving the text baseline.
    stride = width + 2
    mask = bytearray(stride * (height + 2))
    for i in range(width * height):
        y, x = divmod(i, width)
        mask[(y + 1) * stride + x + 1] = (data[i // 2] >> (0 if i % 2 else 4)) & 15

    # Strengths in fifteenths of a pixel, horizontal first.
    if line_height >= 40:
        sx, sy = 12, 9
    elif line_height >= 26:
        sx, sy = 8, 6
    elif line_height >= 18:
        sx, sy = 6, 5
    else:
        sx, sy = 4, 3
    if char == "°":
        sx, sy = 1, 1
    elif char == ".":
        sx, sy = (sx * 3 + 1) // 4, (sy * 3 + 1) // 4

    out = bytearray((len(mask) + 1) // 2)
    for i, value in enumerate(mask):
        # The padding is zero, including across a row boundary.
        horizontal = max(mask[i - 1], mask[i + 1] if i + 1 < len(mask) else 0)
        vertical = max(mask[i - stride] if i >= stride else 0,
                       mask[i + stride] if i + stride < len(mask) else 0)
        dx = sx * max(0, min(15, 2 * (value + horizontal) - 15))
        dy = sy * max(0, min(15, 2 * (value + vertical) - 15))
        result = min(15, value + (max(dx, dy) + 7) // 15)
        out[i // 2] |= result << (0 if i % 2 else 4)
    return out


def font_header(path, name, chars):
    src = path.read_text(encoding="utf-8")

    def field(key):
        return int(re.search(r"\." + key + r"\s*=\s*(\d+)", src)[1])

    if field("bpp") != 4 or field("bitmap_format") != 0:
        raise ValueError(f"{path}: expected uncompressed 4bpp glyphs")
    line_height = field("line_height")
    bitmap = src.split("glyph_bitmap[] = {", 1)[1].split("};", 1)[0]
    codes = re.findall(r"/\*\s*U\+([0-9a-fA-F]+)", bitmap)
    bitmap = re.sub(r"/\*.*?\*/", "", bitmap, flags=re.S)
    data = bytes(int(x, 16) for x in re.findall(r"0x[\da-fA-F]+", bitmap))
    metrics = re.findall(r"\.bitmap_index\s*=\s*(\d+),\s*\.adv_w\s*=\s*\d+,\s*"
                         r"\.box_w\s*=\s*(\d+),\s*\.box_h\s*=\s*(\d+)", src)[1:]
    if len(codes) != len(metrics):
        raise ValueError(f"{path}: bitmap and glyph descriptor counts differ")
    glyphs = dict(zip((chr(int(code, 16)) for code in codes), metrics))
    pixels = bytearray([0])  # Offset zero selects the SDK font.
    offsets = []
    for char in sorted(chars):
        start, w, h = map(int, glyphs[char])
        offsets.append(f"[{ord(char)}]={len(pixels)}")
        pixels.extend(embolden(data[start:start + (w*h + 1)//2], w, h, line_height, char))
    if len(pixels) > 65535:
        raise ValueError(f"{name}: glyph offsets exceed uint16_t")
    rows = ",\n".join(",".join(map(str, pixels[i:i+32])) for i in range(0, len(pixels), 32))
    base = "solis_number_36" if name == "montserrat_36" else "lv_font_" + name
    return f"""
static const uint8_t pixels_{name}[] = {{
{rows}
}};
static const home_masks_t masks_{name} = {{
    .pixels = pixels_{name}, .offset = {{ {', '.join(offsets)} }}
}};
static const lv_font_t home_{name} = {{
    .get_glyph_dsc = home_dsc, .get_glyph_bitmap = home_bitmap,
    .line_height = {line_height}, .base_line = {field('base_line')},
    .dsc = &masks_{name}, .fallback = &{base}
}};
"""


def write_home_fonts(sdk, destination, *, panel=False):
    lvgl = sdk / "LVGL"
    headers = []
    if panel:
        from fonts.compact import compact_fonts
        headers.append(compact_fonts(lvgl))
    for name, chars in SUBSETS.items():
        root = "src/generated/guider_fonts" if name.startswith("OPPO") else "GUI/lvgl/src/font"
        headers.append(font_header(lvgl / root / f"lv_font_{name}.c", name, chars))
    destination.write_text("".join(headers), encoding="ascii")
