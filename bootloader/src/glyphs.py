"""Generate U02 glyphs, as 4-bit coverage masks in the build folder."""
import os
from pathlib import Path
import re
from PIL import ImageFont


def generate(out):
    fonts = Path.home()/'Library/Fonts'
    han = os.getenv('SOLIS_FONT', fonts/'SourceHanSerifSC-VF.ttf')
    latin = os.getenv('SOLIS_BL2_LATIN', fonts/'Arimo-VariableFont_wght.ttf')
    source = Path(__file__).with_name('screen.c').read_text()
    titles = ''.join(re.findall(r'BIG\("([^"]+)"\)', source))
    labels = ''.join(re.findall(r'u"([^"]+)"', source))
    # Preserve the installed U02 atlas when omitting the old diagnostic renderer.
    titles += '引导程序已启动'
    labels += '通过未发现空白区待检查硬件授权片外存储启动记录验签只读诊断正在验证授权初始化读取固件'
    atlas, glyphs = bytearray(), []
    for face, chars, size, weight, file in (
        ('HAN', titles, 25, 'Bold', han),
        ('NOTE', (c for c in labels if ord(c)>127), 16, 'SemiBold', han),
        ('TEXT', '0123456789ABLUSBKib/s.- MPNextEIYTXOdesv', 17, 'Bold', latin),
        ('LOGO', 'SOLIS', 21, 'Bold', latin),
        ('DIGIT', '0123456789', 64, 'Bold', latin),
        ('PERCENT', '%', 32, 'Bold', latin),
        ('SLOT', 'AB', 18, 'Bold', latin),
    ):
        font = ImageFont.truetype(str(file),size)
        font.set_variation_by_name(weight)
        for ch in sorted(set(chars)):
            mask, (left,top) = font.getmask2(ch, mode='L', anchor='ls')
            w,h = mask.size
            data = bytes(mask)
            if ch!=' ' and not any(data): raise ValueError(ch)
            if len(atlas)>65535: raise ValueError('Font atlas overflow')
            glyphs.append(f'{{{ord(ch)},{len(atlas)},{face},{w},{h},{left},{top},{round(font.getlength(ch))}}}')
            data += b'\0'
            atlas.extend((hi&0xf0)|(lo>>4) for hi,lo in zip(data[::2],data[1::2]))
    (out/'screen_font.h').write_text(
        'static const glyph glyphs[]={\n'+',\n'.join(glyphs)+'};\n'
        'static const uint8_t atlas[]={'+','.join(map(str,atlas))+'};\n')
