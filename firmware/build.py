from pathlib import Path
import xml.etree.ElementTree as ET,struct,subprocess
import os
os.chdir(Path(__file__).resolve().parents[2])
v2=Path('solis-300w/firmware')
p=Path.home()/'Downloads/LBDZ_300W_APP_OpenPt/LBDZ_APP_300W/mdk_v5'
t=ET.parse(next(p.glob('*.uvprojx')))
fix=lambda s:p/s.replace(chr(92),'/')
files=[fix(e.text) for e in t.iter('FilePath')]
missing=[f.name for f in files if not f.exists()]
print(len(files),len(missing),missing[:20])
a=next(p.glob('objects/*.axf'))
d=a.read_bytes()
img=a.with_suffix('.bin').read_bytes()
buf=bytearray(b'\xff'*len(img))
off=struct.unpack_from('<I',d,28)[0]
size,n=struct.unpack_from('<HH',d,42)
for i in range(n):
 typ,start,v,addr,count=struct.unpack_from('<5I',d,off+i*size)
 if typ==1 and count:
  print(hex(addr),count)
  k=addr-0x8020000
  if 0<=k and k+count<=len(img):buf[k:k+count]=d[start:start+count]
print('AXF == BIN',buf==img)
incs=max((e.text or '' for e in t.iter('IncludePath')),key=len)
flags=['-I'+str(fix(s)) for s in incs.split(';')]+['-D'+s for s in t.find('.//Define').text.split(',')]
from concurrent.futures import ThreadPoolExecutor
out=Path('build/solis3')
out.mkdir(exist_ok=True)
subprocess.run(['python3',str(v2/'theme_font.py'),str(out/'picker_font.h')],check=True)
subprocess.run(['python3',str(v2/'fit565.py'),str(out/'palette565.h')],check=True)
prefix=str(next(Path('build').glob('arm-gnu-*/bin/arm-none-eabi-gcc')))[:-3]
cc=prefix+'gcc'
cpu=['-mcpu=cortex-m4','-mthumb','-mfloat-abi=hard','-mfpu=fpv4-sp-d16']
def compile_source(src):
 if src.name=='port.c':src=Path('build/port/port.c')
 override=v2/'src'/src.name
 if override.is_file():src=override
 obj=out/(src.name+'.o')
 args=[cc,*cpu,'-Os','-fshort-enums','-fshort-wchar','-fno-strict-aliasing','-ffunction-sections','-fdata-sections','-fcommon','-Ibuild/port','-I'+str(out),*flags]
 if src.name=='ui_interact.c':args+=['-include','input_ctrl.h']
 subprocess.run([*args,'-c',str(src),'-o',str(obj)],check=True)
 return str(obj)
sources=[f for f in files if f.suffix.lower()=='.c' and f.name not in ('games_menu.c','power_waveform.c','battery_soc_ui.c','flip_clock.c') and not f.name.startswith('setup_scr_screen_')]+[Path('build/math_abi.c'),Path('build/heap_limit.c'),p.parent.parent/'libraries/cmsis/cm4/device_support/startup/gcc/startup_at32f435_437.s']
assert len(set(f.name.lower() for f in sources))==len(sources)
sources.append(v2/'src/usb_upgrade.c')
with ThreadPoolExecutor(6) as pool: objects=list(pool.map(compile_source,sources))
subprocess.run([cc,*cpu,'-Tbuild/app.ld','-Wl,--gc-sections,-Map=build/solis3/app.map','--specs=nosys.specs',*objects,'build/power.a','-lm','-o',str(out/'app.elf')],check=True)
subprocess.run([prefix+'size',str(out/'app.elf')],check=True)
subprocess.run([prefix+'objcopy','-O','binary',str(out/'app.elf'),str(out/'app.bin')],check=True)

exec(Path('build/verify.py').read_text().replace('build/gnu','build/solis3'),{})
symbols=subprocess.check_output([prefix+'nm',str(out/'app.elf')],text=True)
for name in ['cdc_msc_class_handler','msc_disk_write','hid_iap_class_handler','games_menu','icon_settings_games','lang_games','setup_scr_screen_', 'ui_interact_init','bg_selector_set_target','battery_soc_ui_init','power_waveform_init','flip_clock_init']:
 if name in symbols:raise RuntimeError('Unexpected UI symbol '+name)
(v2/'SOLIS3.BIN').write_bytes((out/'app.bin').read_bytes())
