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
                '-DSCREEN_TEST','-DBL2_PROBE','-Iloader','-I'+str(out),'loader/screen.c','loader/test/display.c',
                '-o',lib],check=True)
module=ct.CDLL(str(lib.resolve()))
capture=module.capture
capture.argtypes=[ct.c_uint]*8
capture.restype=ct.c_void_p

def snapshot(name, *args):
    pixels=ct.string_at(capture(*args),480*320*2)
    img=Image.frombytes('RGB',(480,320),pixels,'raw','BGR;16')
    img.save(out/(name+'.png'))
    return pixels

snapshot('waiting',0,0,0,0,0,0,0,0)
snapshot('linked',1,1,0,0,0,0,0,0)
snapshot('linked-b',1,1,1,0,0,0,0,0)
snapshot('rewrite-b',1,1,3,0,0,0,0,0)
writing=snapshot('writing',2,1,0,68,661,971,127,0)
snapshot('paused',3,0,0,68,661,971,0,26)
snapshot('checking',4,1,0,100,971,971,0,0)
snapshot('verified',5,1,0,100,971,971,0,0)
for phase in range(6,12):
    snapshot('error-'+str(phase),phase,1,1,100,1648,1648,0,0)
assert writing==snapshot('resumed',2,1,0,68,661,971,127,0)
print('12 BL2 screen states, repeated frames and partial repaint OK')

snapshot('first',1,1,2,0,0,0,0,0)
snapshot('first-write',2,1,2,68,656,971,127,0)
snapshot('first-fail',9,1,2,50,480,971,0,0)
probe=module.probe_frame
probe.argtypes=[ct.c_uint]*3
probe.restype=ct.c_void_p
for step in range(1,7):
    pixels=ct.string_at(probe(1,step,3),480*320*2)
Image.frombytes('RGB',(480,320),pixels,'raw','BGR;16').save(out/'probe.png')
pixels=ct.string_at(probe(1,6,1),480*320*2)
Image.frombytes('RGB',(480,320),pixels,'raw','BGR;16').save(out/'probe-valid.png')

splash=module.splash_snapshot
splash.argtypes=[ct.c_uint]*2
splash.restype=ct.c_void_p
frames=[]
for ms in range(0,1751,50):
    pixels=ct.string_at(splash(ms,max(0,ms-750)),480*320*2)
    img=Image.frombytes('RGB',(480,320),pixels,'raw','BGR;16')
    frames.append(img)
    if ms==750:img.save(out/'start.png')
    if ms==1450:img.save(out/'hold.png')
frames.append(Image.open(out/'first.png'))
frames[0].save(out/'key0.gif',save_all=True,append_images=frames[1:],
    duration=[50]*(len(frames)-1)+[2300],disposal=1,loop=0)
