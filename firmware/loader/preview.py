"""Capture native 480x320 frames from the BL2 firmware's C rendering code."""
import ctypes as ct
from pathlib import Path
import subprocess
import os
from PIL import Image
import glyphs

os.chdir(Path(__file__).resolve().parents[1])
out=Path('build/loader')
out.mkdir(parents=True,exist_ok=True)
glyphs.generate(out)
lib=out/'screen.so'
subprocess.run(['clang','-std=c11','-Wall','-Wextra','-Werror','-O2','-shared','-fPIC',
                '-DSCREEN_TEST','-Iloader','-I'+str(out),'loader/screen.c','loader/test/display.c',
                '-o',lib],check=True)
capture=ct.CDLL(str(lib.resolve())).capture
capture.argtypes=[ct.c_uint]*8
capture.restype=ct.c_void_p

def snapshot(name, *args):
    pixels=ct.string_at(capture(*args),480*320*2)
    img=Image.frombytes('RGB',(480,320),pixels,'raw','BGR;16')
    img.save(out/(name+'.png'))
    return pixels

snapshot('waiting',0,0,0,0,0,0,0,30)
snapshot('linked',1,1,0,0,0,0,0,26)
writing=snapshot('writing',2,1,0,68,661,971,127,0)
snapshot('paused',3,0,0,68,661,971,0,26)
snapshot('checking',4,1,0,100,971,971,0,0)
snapshot('verified',5,1,0,100,971,971,0,0)
for phase in range(6,12):
    snapshot('error-'+str(phase),phase,1,1,100,1648,1648,0,0)
assert writing==snapshot('resumed',2,1,0,68,661,971,127,0)
print('12 BL2 screen states, repeated frames and partial repaint OK')
