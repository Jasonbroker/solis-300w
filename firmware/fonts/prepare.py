"""Refresh the bundled OFL subsets. Not required for a normal firmware build.
python3 -m pip install fonttools
python3 fonts/prepare.py <directory containing noto.ttf and inter.ttf>
"""
from pathlib import Path
import hashlib, re, sys
from fontTools import subset
from fontTools.ttLib import TTFont
from fontTools.varLib.instancer import instantiateVariableFont

dest=Path(__file__).resolve().parent
root=dest.parent/'src'
def chars():
    glyphs=set('左右键完成設定設置選擇常亮分鐘分鍾小時關闭開啟关闭長亮永不休眠秒开循环呼吸灯心跳闪烁彩虹跑馬马燈閃爍彩虹秒磷酸铁锂鋰鐵三元电池節節串显示屏幕显顯示時間关闭亮度希望普通电源容量未知确定確認取消危险保存使用默认值許可可用回復对比电气记录监测风扇启动快速输入输出电流限压保护电量不可用剩余请连接设置断开重试负载类型待机重置模式内置前后调整自动手动關閉連線參數變更手動選擇自動啟動升級診斷充放電故障充滿輸入輸出限制電流功率已發送失敗空閒電壓請先斷開後重試充電狀態記錄資料筆數')
    for p in sorted(root.rglob('*')):
        if p.suffix not in ['.c','.h','.inc']:continue
        for text in re.findall(r'"([^"\n]*)"',p.read_text()):
            glyphs.update(c for c in text if 0x4e00<=ord(c)<=0x9fff)
    from panel import ui_chars
    glyphs.update(ui_chars())
    for text in re.findall(r"'([^'\n]+)'",(dest.parent/'theme_font.py').read_text()):
        glyphs.update(c for c in text if 0x4e00<=ord(c)<=0x9fff)
    return "".join(sorted(glyphs))
def make(src,checksum,axes,family,chars):
    p=Path(sys.argv[1])/(src+'.ttf')
    assert hashlib.sha256(p.read_bytes()).hexdigest()==checksum
    font=TTFont(p,recalcTimestamp=False)
    sub=subset.Subsetter()
    sub.populate(text=chars)
    sub.subset(font)
    face=instantiateVariableFont(font,axes,inplace=True)
    face.recalcTimestamp=False
    for name in face['name'].names:
        if name.nameID in (1,2,3,4,6,16,17):
            val='Regular' if name.nameID in (2,17) else family
            name.string=val.encode(name.getEncoding())
    assert set(map(ord,chars)) <= set(face.getBestCmap())
    print(family,len(chars))
    face.save(dest/(family+'.ttf'))
make('inter','29160a80ff49ddcab2c97711247e08b1fab27a484a329ce8b813d820dc559031',
     {'wght':660,'opsz':26},'SolisDigits',''.join(map(chr,range(32,127)))+'°·')
make('noto','a3041811a78c361b1de50f953c805e0244951c21c5bd412f7232ef0d899af0da',
     {'wght':540},'SolisCJK',chars())
