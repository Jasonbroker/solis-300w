"""Generate only the status lines used before the first LVGL frame on trace B."""
from pathlib import Path
import os
from PIL import ImageFont

STAGES = [
    '应用入口', '系统时钟', '配置读取', '定时器', '实时时钟', '片外存储',
    '启动记录', 'USB 初始化', '应用初始化', '创建任务', '启动调度',
    '界面任务', '显示初始化', '触摸初始化', '首页布局', '首屏刷新'
]

def generate(out):
    font=ImageFont.truetype(str(os.getenv('SOLIS_FONT',Path.home()/'Library/Fonts/SourceHanSerifSC-VF.ttf')),20)
    font.set_variation_by_name('Bold')
    lines=[]
    for i,title in enumerate(STAGES,1):
        pixels=bytearray(320*32//8)
        mask=font.getmask(f'B{i:02d}    {title}', mode='L')
        w,h=mask.size
        if w>320 or h>32:raise ValueError('trace glyph bounds')
        for pos,a in enumerate(bytes(mask)):
            if a>=108:
                bit=(pos//w+(32-h)//2)*320+pos%w+(320-w)//2
                pixels[bit//8]|=1<<(bit%8)
        lines.append('{'+','.join(map(str,pixels))+'}')
    (out/'trace_lines.h').write_text('static const uint8_t lines[][1280]={\n'+',\n'.join(lines)+'};\n')
