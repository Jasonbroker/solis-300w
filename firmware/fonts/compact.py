"""Extract fixed-purpose LVGL fonts from the local OpenPt SDK at build time.

Copy the original 4bpp pixels, bearings, advances and kerning. The MCU can
draw the smaller tables directly, with no decompression or font file I/O.
"""
import re


def numbers(values):
    return ','.join(map(str, values))


def array(source, name):
    match = re.search(r'\b' + re.escape(name) + r'\[\]\s*=\s*\{([^}]*)\}', source)
    if not match:
        raise ValueError(f'Missing SDK font array {name}')
    return [int(x, 0) for x in match[1].split(',') if x.strip()]


def field(source, key):
    match = re.search(r'\.' + re.escape(key) + r'\s*=\s*(-?\d+)', source)
    if not match:
        raise ValueError(f'Missing SDK font field {key}')
    return int(match[1])


def glyph_ids(source, chars):
    """OpenPt's two source fonts use dense and sparse TINY cmaps."""
    ids = {}
    maps = re.findall(
            r'\.range_start\s*=\s*(\d+),\s*\.range_length\s*=\s*(\d+),\s*'
            r'\.glyph_id_start\s*=\s*(\d+),\s*\.unicode_list\s*=\s*(\w+),\s*'
            r'\.glyph_id_ofs_list\s*=\s*NULL,\s*\.list_length\s*=\s*\d+,\s*'
            r'\.type\s*=\s*LV_FONT_FMT_TXT_CMAP_(\w+)', source)
    if len(maps) != field(source, 'cmap_num'):
        raise ValueError('Unsupported SDK font character map layout')
    for start, length, first, table, kind in maps:
        if kind == 'FORMAT0_TINY' and table == 'NULL':
            offsets = range(int(length))
        elif kind == 'SPARSE_TINY':
            offsets = array(source, table)
        else:
            raise ValueError('Unexpected SDK character map')
        for i, offset in enumerate(offsets):
            char = chr(int(start) + offset)
            # The SDK repeats an unrelated codepoint in the CJK map. Only
            # require an unambiguous glyph for characters we actually use.
            if char in chars and char in ids:
                raise ValueError(f'Ambiguous SDK glyph for {char!r}')
            ids[char] = int(first) + i
    return ids


def kerning(source, name, ids):
    left = array(source, 'kern_left_class_mapping')
    right = array(source, 'kern_right_class_mapping')
    pairs = array(source, 'kern_class_values')
    stride = field(source, 'right_class_cnt')
    # One class per retained character. Keep class 0 for the missing glyph.
    values = [pairs[(left[a]-1)*stride + right[b]-1] if left[a] and right[b] else 0
              for a in ids for b in ids]
    return f"""
static const uint8_t {name}_ids[] = {{ {numbers(range(len(ids)+1))} }};
static const int8_t {name}_pairs[] = {{ {numbers(values)} }};
static const lv_font_fmt_txt_kern_classes_t {name}_kern = {{
    .class_pair_values={name}_pairs,
    .left_class_mapping={name}_ids, .right_class_mapping={name}_ids,
    .left_class_cnt={len(ids)}, .right_class_cnt={len(ids)}
}};
"""


def subset(path, name, chars):
    source = re.sub(r'/\*.*?\*/', '', path.read_text(encoding='utf-8'), flags=re.S)
    if field(source, 'bpp') != 4 or field(source, 'bitmap_format') != 0:
        raise ValueError(f'Expected uncompressed 4bpp glyphs in {path}')
    bitmap = bytes(array(source, 'glyph_bitmap'))
    glyphs = re.findall(r'\.bitmap_index\s*=\s*(\d+),\s*\.adv_w\s*=\s*(\d+),\s*'
                        r'\.box_w\s*=\s*(\d+),\s*\.box_h\s*=\s*(\d+),\s*'
                        r'\.ofs_x\s*=\s*(-?\d+),\s*\.ofs_y\s*=\s*(-?\d+)', source)
    chars = sorted(set(chars))
    lookup = glyph_ids(source, chars)
    missing = set(chars) - lookup.keys()
    if missing:
        raise ValueError(f'{path}: missing glyphs {sorted(missing)}')
    if len(glyphs) != source.count('.bitmap_index') or max(lookup.values()) >= len(glyphs):
        raise ValueError(f'{path}: character map and glyph descriptors differ')
    ids = [lookup[c] for c in chars]
    data = bytearray()
    records = ['{0}']
    for index in ids:
        start, adv, w, h, x, y = map(int, glyphs[index])
        length = (w*h+1)//2
        if start+length > len(bitmap):
            raise ValueError(f'Invalid glyph index in {path}')
        records.append(f'{{.bitmap_index={len(data)},.adv_w={adv},.box_w={w},'
                       f'.box_h={h},.ofs_x={x},.ofs_y={y}}}')
        data.extend(bitmap[start:start+length])
    formatting = kern = ''
    if field(source, 'kern_classes'):
        kern = kerning(source, name, ids)
        formatting = f".kern_dsc=&{name}_kern, .kern_classes=1, .kern_scale={field(source, 'kern_scale')},"
    elif not re.search(r'\.kern_dsc\s*=\s*NULL', source):
        raise ValueError(f'Unsupported kerning in {path}')
    base = ord(chars[0])
    return f"""
{kern}
static const uint8_t {name}_bits[] = {{ {numbers(data)} }};
static const lv_font_fmt_txt_glyph_dsc_t {name}_glyphs[] = {{ {','.join(records)} }};
static const uint16_t {name}_codes[] = {{ {numbers(ord(c)-base for c in chars)} }};
static const lv_font_fmt_txt_cmap_t {name}_map = {{
    .range_start={base}, .range_length={ord(chars[-1])-base+1}, .glyph_id_start=1,
    .unicode_list={name}_codes, .list_length={len(chars)}, .type=LV_FONT_FMT_TXT_CMAP_SPARSE_TINY
}};
static lv_font_fmt_txt_glyph_cache_t {name}_cache;
static const lv_font_fmt_txt_dsc_t {name}_data = {{
    .glyph_bitmap={name}_bits, .glyph_dsc={name}_glyphs, .cmaps=&{name}_map,
    .cmap_num=1, .bpp=4, {formatting} .cache=&{name}_cache
}};
const lv_font_t {name} = {{
    .get_glyph_dsc=lv_font_get_glyph_dsc_fmt_txt, .get_glyph_bitmap=lv_font_get_bitmap_fmt_txt,
    .line_height={field(source, 'line_height')}, .base_line={field(source, 'base_line')},
    .underline_position={field(source, 'underline_position')}, .underline_thickness={field(source, 'underline_thickness')},
    .dsc=&{name}_data
}};
"""


def compact_fonts(lvgl):
    # Only the shutdown warning, the classic power totals and BQ number editor.
    countdown = lvgl/'src/generated/guider_fonts/lv_font_SourceHanSerifSC_Regular_20.c'
    numeric = lvgl/'GUI/lvgl/src/font/lv_font_montserrat_36.c'
    return (subset(countdown, 'solis_countdown_20', '123秒断电 点屏取消') +
            subset(numeric, 'solis_number_36', ' 0123456789.-+W'))
