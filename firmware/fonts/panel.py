"""Generate only the glyphs used by the service image, at build time."""
from pathlib import Path
import re
from PIL import ImageFont

here=Path(__file__).resolve().parent
def ui_chars():
    chars=set("三不串于亮休保儲元入压取同型壓大存容屏度式形息意指数數於时時模欠池注消源灯燈电眠确確磷示简类繁能認认輸输酸量鐵铁锂門間门间限電類，。；：！、？（）／·→")
    root=here.parent/"src"
    for p in sorted(root.rglob('*')):
        if p.suffix not in ('.c','.inc','.h'):continue
        for text in re.findall(r'"([^"\n]*)"',p.read_text()):
            chars.update(c for c in text if 0x4e00<=ord(c)<=0x9fff)
            # Legacy option lists are C strings encoded as UTF-8 hex escapes.
            for escaped in re.findall(r'(?:\\x[0-9a-fA-F]{2}){3,}', text):
                decoded=bytes.fromhex(escaped.replace('\\x','')).decode('utf-8',errors='ignore')
                chars.update(c for c in decoded if 0x4e00<=ord(c)<=0x9fff)
    return chars

def face(size,han):
    latin=ImageFont.truetype(str(here/'SolisDigits.ttf'), size)
    cjk=ImageFont.truetype(str(here/'SolisCJK.ttf'), size)
    chars=set(map(chr,range(32,127)))|set('°·') if size<=20 else set(' 0123456789.-%WAaVhms:°+/→')
    if size in (14,16,20):chars.update(han)
    name=f'meter_{size}'
    chars=sorted(chars)
    bits=bytearray()
    glyphs=['{0}']
    for ch in chars:
        f=latin if ord(ch)<=255 else cjk
        x,y,x2,y2=f.getbbox(ch,anchor='ls')
        pix=bytes(f.getmask(ch,mode='L'))
        if f==cjk and pix==bytes(f.getmask(chr(0),mode='L')):
            raise ValueError(f'Add {ch!r} with fonts/prepare.py')
        assert len(pix)==(x2-x)*(y2-y)
        adv=int(f.getlength(ch)*16+.5)
        glyphs.append(f'{{.bitmap_index={len(bits)},.adv_w={adv},.box_w={x2-x},.box_h={y2-y},.ofs_x={x},.ofs_y={-y2}}}')
        pix+=bytes(1)
        bits.extend((a&240)|(b>>4) for a,b in zip(pix[::2],pix[1::2]))
    first=ord(chars[0])
    codes=','.join(str(ord(ch)-first) for ch in chars)
    height=size+4 if size<22 else size+5
    base=round(size*.15)+2
    return f"""
static const uint8_t {name}_bits[]={{ {','.join(map(str,bits))} }};
static const lv_font_fmt_txt_glyph_dsc_t {name}_glyphs[]={{ {','.join(glyphs)} }};
static const uint16_t {name}_codes[]={{ {codes} }};
static const lv_font_fmt_txt_cmap_t {name}_map={{
 .range_start={first},.range_length={ord(chars[-1])-first+1},.glyph_id_start=1,
 .unicode_list={name}_codes,.list_length={len(chars)},.type=LV_FONT_FMT_TXT_CMAP_SPARSE_TINY
}};
static const lv_font_fmt_txt_dsc_t {name}_data={{
 .glyph_bitmap={name}_bits,.glyph_dsc={name}_glyphs,.cmaps=&{name}_map,.cmap_num=1,.bpp=4
}};
const lv_font_t {name}={{
 .get_glyph_dsc=lv_font_get_glyph_dsc_fmt_txt,.get_glyph_bitmap=lv_font_get_bitmap_fmt_txt,
 .line_height={height},.base_line={base},.dsc=&{name}_data,.fallback=&lv_font_montserrat_16
}};
"""

def generate(dest,extra):
    chars=ui_chars()|set(extra)
    dest.with_name('meter_font.h').write_text(''.join(face(s,chars) for s in (12,14,16,20,24,28,32,36)))
    for name,prefix in [('bq_settings_font.h','cfg'),('bq_font.h','bq')]:
        dest.with_name(name).write_text(''.join(f'#define {prefix}{s}_font meter_{s}\n' for s in (14,16,20)))
    dest.write_text('#define picker_font meter_20\n')
