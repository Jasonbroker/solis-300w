"""Build just the missing picker glyphs from a local Source Han Serif font."""
import os
from pathlib import Path
import sys
from PIL import ImageFont

font_path=Path(os.getenv("SOLIS_FONT",Path.home()/"Library/Fonts/SourceHanSerifSC-VF.ttf"))
font=ImageFont.truetype(str(font_path),20)
font.set_variation_by_name('Regular')
chars=sorted(set('单体單體採覆蓋充放电電记录錄曲线線明细細均压壓累计計采樣样點点开始開停止暂无暫無等待首个個下一组組覆盖舊旧資料数据數據当前當前取錄製制间間隔分秒端口功率监測測量溫度温度感知器传傳感芯片电池電池小流輸入输出協议協議关閉开启開啟记錄本次最新通道风扇風扇启動启动关闭电芯详詳情清空已满滿次序号號从從量測'+'的将丢失將丟风扇启动啟動显示顯示主题題电源電源高级高級语言語言简体中文簡體繁體中文放弃變更修改未保存捨棄離開要嗎是否變更？继续編輯繼續编辑返回设置設定温度溫度容量充电串全关閉充電選項亮度風扇杏粉麦麥芽炭橙砂岩减減原微彩暖米仅限可信电脑僅電腦卡片白柔'))
bitmap=bytearray()
glyphs=['{0}']
for ch in chars:
    left,top,right,bottom=font.getbbox(ch,anchor='ls')
    pixels=bytes(font.getmask(ch,mode='L'))
    assert len(pixels)==(right-left)*(bottom-top) and any(pixels)
    glyphs.append(f'{{.bitmap_index={len(bitmap)},.adv_w=320,.box_w={right-left},.box_h={bottom-top},.ofs_x={left},.ofs_y={-bottom}}}')
    pixels+=b'\0'
    bitmap.extend((hi&240)|(lo>>4) for hi,lo in zip(pixels[::2],pixels[1::2]))
first=ord(chars[0])
last=ord(chars[-1])
offsets=','.join(str(ord(ch)-first) for ch in chars)
Path(sys.argv[1]).write_text(f"""
static const uint8_t picker_bits[]={{ {','.join(map(str,bitmap))} }};
static const lv_font_fmt_txt_glyph_dsc_t picker_glyphs[]={{ {','.join(glyphs)} }};
static const uint16_t picker_codes[]={{ {offsets} }};
static const lv_font_fmt_txt_cmap_t picker_mapping={{
 .range_start={first},.range_length={last-first+1},.glyph_id_start=1,
 .unicode_list=picker_codes,.list_length={len(chars)},.type=LV_FONT_FMT_TXT_CMAP_SPARSE_TINY
}};
static const lv_font_fmt_txt_dsc_t picker_data={{
 .glyph_bitmap=picker_bits,.glyph_dsc=picker_glyphs,.cmaps=&picker_mapping,.cmap_num=1,.bpp=4
}};
static const lv_font_t picker_font={{
 .get_glyph_dsc=lv_font_get_glyph_dsc_fmt_txt,.get_glyph_bitmap=lv_font_get_bitmap_fmt_txt,
 .line_height=20,.base_line=2,.dsc=&picker_data,.fallback=&lv_font_SourceHanSerifSC_Regular_20
}};
""")
