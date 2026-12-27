"""Generate only the glyphs used by the service image, at build time."""
from pathlib import Path
import re
from PIL import Image, ImageFont

here=Path(__file__).resolve().parent
ALPHA_4BPP = [v & 0xf0 for v in range(256)]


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

def character_map(name, chars):
    first=ord(chars[0])
    codes=','.join(str(ord(ch)-first) for ch in chars)
    return f"""
static const uint16_t {name}_codes[]={{ {codes} }};
static const lv_font_fmt_txt_cmap_t {name}_map={{
 .range_start={first},.range_length={ord(chars[-1])-first+1},.glyph_id_start=1,
 .unicode_list={name}_codes,.list_length={len(chars)},.type=LV_FONT_FMT_TXT_CMAP_SPARSE_TINY
}};
"""


def face(size,chars,charset):
    latin=ImageFont.truetype(str(here/'SolisDigits.ttf'), size)
    cjk=ImageFont.truetype(str(here/'SolisCJK.ttf'), size)
    name=f'meter_{size}'
    bits=bytearray()
    glyphs=['{0}']
    for ch in chars:
        f=latin if ord(ch)<=255 else cjk
        x,y,x2,y2=f.getbbox(ch,anchor='ls')
        pix=bytes(f.getmask(ch,mode='L'))
        if f==cjk and pix==bytes(f.getmask(chr(0),mode='L')):
            raise ValueError(f'Add {ch!r} with fonts/prepare.py')
        assert len(pix)==(x2-x)*(y2-y)
        # Trim only fully transparent pixels after 4bpp quantization. Preserve
        # both the advance and the origin of every visible pixel.
        if pix:
            mask=Image.frombytes('L',(x2-x,y2-y),pix).point(ALPHA_4BPP)
            bounds=mask.getbbox()
            if bounds is None:
                raise ValueError(f'Blank glyph {ch!r} at {size}px')
            left,top,right,bottom=bounds
            pix=mask.crop(bounds).tobytes()
            x,y,x2,y2=x+left,y+top,x+right,y+bottom
        adv=int(f.getlength(ch)*16+.5)
        glyphs.append(f'{{.bitmap_index={len(bits)},.adv_w={adv},.box_w={x2-x},.box_h={y2-y},.ofs_x={x},.ofs_y={-y2}}}')
        pix+=bytes(1)
        bits.extend((a&240)|(b>>4) for a,b in zip(pix[::2],pix[1::2]))
    height=size+4 if size<22 else size+5
    base=round(size*.15)+2
    return f"""
static const uint8_t {name}_bits[]={{ {','.join(map(str,bits))} }};
static const lv_font_fmt_txt_glyph_dsc_t {name}_glyphs[]={{ {','.join(glyphs)} }};
static const lv_font_fmt_txt_dsc_t {name}_data={{
 .glyph_bitmap={name}_bits,.glyph_dsc={name}_glyphs,.cmaps=&{charset}_map,.cmap_num=1,.bpp=4
}};
const lv_font_t {name}={{
 .get_glyph_dsc=lv_font_get_glyph_dsc_fmt_txt,.get_glyph_bitmap=lv_font_get_bitmap_fmt_txt,
 .line_height={height},.base_line={base},.dsc=&{name}_data,.fallback=&lv_font_montserrat_16
}};
"""

def generate(dest,extra):
    latin=set(map(chr,range(32,127)))|set('°·')
    groups=[
        ('meter_latin',latin,(12,)),
        ('meter_text',latin|ui_chars()|set(extra),(14,16,20)),
        ('meter_value',set(' 0123456789.-%WAaVhms:°+/→'),(24,28,32,36)),
    ]
    parts=[]
    for name,chars,sizes in groups:
        ordered=sorted(chars)
        parts.append(character_map(name,ordered))
        parts.extend(face(s,ordered,name) for s in sizes)
    dest.with_name('meter_font.h').write_text(''.join(parts))
    for name,prefix in [('bq_settings_font.h','cfg'),('bq_font.h','bq')]:
        dest.with_name(name).write_text(''.join(f'#define {prefix}{s}_font meter_{s}\n' for s in (14,16,20)))
    dest.write_text('#define picker_font meter_20\n')
