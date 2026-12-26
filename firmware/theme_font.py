"""Build just the missing picker glyphs from a local Source Han Serif font."""
import os
from pathlib import Path
import sys
from PIL import ImageFont

font_path=Path(os.getenv("SOLIS_FONT",Path.home()/"Library/Fonts/SourceHanSerifSC-VF.ttf"))
chars=sorted(set('单体單體採覆蓋充放电電记录錄曲线線明细細均压壓累计計采樣样點点开始開停止暂无暫無等待首个個下一组組覆盖舊旧資料数据數據当前當前取錄製制间間隔分秒端口功率监測測量溫度温度感知器传傳感芯片电池電池小流輸入输出協议協議关閉开启開啟记錄本次最新通道风扇風扇启動启动关闭电芯详詳情清空已满滿次序号號从從量測'+'的将丢失將丟风扇启动啟動显示顯示配色浅淺深界面样樣式经典經典苹果蘋風格电源電源高级高級语言語言简体中文簡體繁體中文放弃變更修改未保存捨棄離開要嗎是否變更？继续編輯繼續编辑返回设置設定温度溫度容量充电串全关閉充電選項亮度風扇杏粉麦麥芽炭橙砂岩减減原微彩暖米仅限可信电脑僅電腦卡片白柔'))

def subset(font,chars,size,height,base,prefix,fallback):
    bitmap=bytearray()
    glyphs=['{0}']
    for ch in chars:
        left,top,right,bottom=font.getbbox(ch,anchor='ls')
        pixels=bytes(font.getmask(ch,mode='L'))
        assert len(pixels)==(right-left)*(bottom-top) and any(pixels)
        glyphs.append(f'{{.bitmap_index={len(bitmap)},.adv_w={size*16},.box_w={right-left},.box_h={bottom-top},.ofs_x={left},.ofs_y={-bottom}}}')
        pixels+=b'\0'
        bitmap.extend((hi&240)|(lo>>4) for hi,lo in zip(pixels[::2],pixels[1::2]))
    first=ord(chars[0])
    last=ord(chars[-1])
    offsets=','.join(str(ord(ch)-first) for ch in chars)
    return f"""
    static const uint8_t {prefix}_bits[]={{ {','.join(map(str,bitmap))} }};
    static const lv_font_fmt_txt_glyph_dsc_t {prefix}_glyphs[]={{ {','.join(glyphs)} }};
    static const uint16_t {prefix}_codes[]={{ {offsets} }};
    static const lv_font_fmt_txt_cmap_t {prefix}_mapping={{
     .range_start={first},.range_length={last-first+1},.glyph_id_start=1,
     .unicode_list={prefix}_codes,.list_length={len(chars)},.type=LV_FONT_FMT_TXT_CMAP_SPARSE_TINY
    }};
    static const lv_font_fmt_txt_dsc_t {prefix}_data={{
     .glyph_bitmap={prefix}_bits,.glyph_dsc={prefix}_glyphs,.cmaps=&{prefix}_mapping,.cmap_num=1,.bpp=4
    }};
    static const lv_font_t {prefix}_font={{
     .get_glyph_dsc=lv_font_get_glyph_dsc_fmt_txt,.get_glyph_bitmap=lv_font_get_bitmap_fmt_txt,
     .line_height={height},.base_line={base},.dsc=&{prefix}_data,.fallback=&{fallback}
    }};
    """

dest=Path(sys.argv[1])
options=''.join((Path(__file__).parent/'src'/name).read_text()
                for name in ('receiver_ui.inc','bms_menu.inc','developer_settings.inc','xt30_settings.inc','limits_ui.inc','dc_ui.inc','wall_clock.c'))
chars=sorted(set(chars) | set('保护板保護板开发者选项開發者選項通用進階？') |
             {ch for ch in options if 0x4e00<=ord(ch)<=0x9fff})
if '--panel' in sys.argv:
    from fonts.panel import generate
    generate(dest, chars)
    sys.exit()
font=ImageFont.truetype(str(font_path),20)
font.set_variation_by_name('Regular')
dest.write_text(subset(font,chars,20,20,2,"picker","lv_font_SourceHanSerifSC_Regular_20"))
source=(Path(__file__).parent/'src/bq_details.inc').read_text()
detail_chars=sorted({ch for ch in source if 0x4e00<=ord(ch)<=0x9fff or ch=='，'})
def detail_font(size):
    face=ImageFont.truetype(str(font_path),size)
    face.set_variation_by_name('SemiBold')
    return subset(face,detail_chars,size,size+4,3,f'bq{size}','home_OPPO_16' if size>=16 else 'home_OPPO_12')
dest.with_name('bq_font.h').write_text(''.join(detail_font(size) for size in (14,16,20)))

# The BQ editor uses compact mixed labels. Keep its glyphs out of the main
# menu and let Montserrat handle the ASCII units and numeric keypad.
ui = ''.join((Path(__file__).parent/'src'/name).read_text()
             for name in ('bq_config_ui.c','bms_menu.inc','bq_fields.inc','bq_editor.inc','lian_ui.inc','lian_fields.inc','lian_editor.inc'))
import re
labels = ''.join(re.findall(r'"([^"\n]*)"', ui))
settings_chars = sorted({ch for ch in labels if 0x4e00 <= ord(ch) <= 0x9fff or ch=='，'})
def settings_font(size):
    face = ImageFont.truetype(str(font_path),size)
    face.set_variation_by_name('SemiBold')
    return subset(face,settings_chars,size,size+4,4,f'cfg{size}',f'lv_font_montserrat_{size}')
dest.with_name('bq_settings_font.h').write_text(''.join(settings_font(n) for n in (14,16,20)))
