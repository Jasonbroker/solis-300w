from pathlib import Path
from home_icons import write_icons
from home_fonts import write_home_fonts
import subprocess as sp,os,argparse
parser=argparse.ArgumentParser()
parser.add_argument('--next',choices=['A','B'],help='Run Next BL slot UI instead of regular and calibration modes')
parser.add_argument('--panel-only',action='store_true',help='Iterate the service UI without running the compatibility suite')
parser.add_argument('--public-panel', action='store_true',
                    help='Run the dashboard scenarios with the public factory-BL settings screen')
parser.add_argument('--port-allowance',action='store_true',
                    help='Enable one-time USB output reminders in the simulator (no power control)')
args=parser.parse_args()
if args.port_allowance and not (args.next or args.public_panel):
    parser.error('--port-allowance requires --next or --public-panel')
if args.public_panel and args.next:
    parser.error('--public-panel and --next are mutually exclusive')
# The service fixtures use a simulated slot. The public settings translation
# unit below must have the same build switches as the downloadable APP.BIN.
slot='B' if args.public_panel else args.next
if args.public_panel:args.panel_only=True
if args.panel_only and not slot:parser.error('--panel-only requires --next')
v=Path(__file__).resolve().parent
os.chdir(v)
import concurrent.futures as cf
root=Path(os.environ.get("SOLIS_SDK",Path.home()/"Downloads/LBDZ_300W_APP_OpenPt")).expanduser().resolve()/"LBDZ_APP_300W"
if not root.is_dir(): raise SystemExit("Set SOLIS_SDK to LBDZ_300W_APP_OpenPt")
lv=root/'LVGL/GUI/lvgl'
out=v/'build/host'
if args.public_panel:out=out/'public'
elif slot:out=out/('next-'+slot)
if args.port_allowance:out=out/'allowance'
out.mkdir(parents=True,exist_ok=True)
fonts=root/'LVGL/src/generated/guider_fonts'
files=[*lv.glob('src/**/*.c'),*fonts.glob('lv_font_OPPO_*.c'),fonts/'lv_font_CJK_10.c']
flags=['clang','-DSIM','-O1','-w','-DLV_CONF_INCLUDE_SIMPLE','-I'+str(lv),'-I'+str(lv.parent),'-I'+str(lv/'src'),'-I'+str(root/'LVGL/src/custom'),'-I'+str(root/'src')]
flags+=['-Iplatform','-DLV_CONF_PATH=solis_lv_conf.h']
config_time=max(p.stat().st_mtime for p in (Path(__file__),v/'platform/solis_lv_conf.h',lv/'lv_conf.h'))
def compile(f):
 obj=out/(f.name+'.o')
 if not obj.exists() or obj.stat().st_mtime<max(config_time,f.stat().st_mtime):
  sp.run([*flags,'-c',str(f),'-o',str(obj)],check=True)
 return str(obj)
with cf.ThreadPoolExecutor(8) as pool: objs=list(pool.map(compile,files))
write_icons(out/'home_icons.h')
write_home_fonts(root, out / 'home_fonts.h', panel=bool(slot))
sp.run(['python3',str(v/'theme_font.py'),str(out/'picker_font.h')]+(['--panel'] if slot else []),check=True)
sp.run(['python3',str(v/'fit565.py'),str(out/'palette565.h')],check=True)
flags+=['-I'+str(out),'-include',str(v/'sim'/'common.h'),'-DSOLIS_SIM','-I'+str(v/'src'),'-I'+str(v/'sim'),'-include','input_ctrl.h','-Wno-implicit-function-declaration','-Wno-int-conversion']
for d in ['api','inc','LVGL/src/generated','Component/BQ40Z80','Component/BatterySOC','../middlewares/3rd_party/fatfs/source']:flags.append('-I'+str(root/d))
files=[f for f in (v/'src').glob('*.c') if f.name not in {'main.c','port_sample.c','bus_profile.c','sw1_probe.c','sw1_trace.c','sw1_sample.c'}]+[root/'src/custom_icons.c',root/'src/language.c',root/'Component/BQ40Z80/bq_cat_icons.c',fonts/'lv_font_SourceHanSerifSC_Regular_20.c',*list((v/'sim').glob('*.c'))]
if slot:
 from mono_source import crypto
 mono=crypto()
 objs.append(compile(mono/'monocypher.c'))
 flags.append('-I'+str(mono))
 files.extend([v/'service/channel_limits.c',v/'service/port_settings.c',v/'service/incidents.c',v/'service/energy_log.c',v/'service/xt30_counter.c'])
 flags+=['-I'+str(v/'service'),'-DSOLIS_BETA','-DSOLIS_DEV_SLOT='+str(int(slot=='B')),'-I'+str(v/'loader')]
if args.port_allowance:
    files.append(v/'service/port_allowance.c')
    flags.append('-DSOLIS_PORT_ALLOWANCE')
if args.public_panel:
    settings = v/'src/bg_selector.c'
    files.remove(settings)
    obj = out/'public-settings.o'
    public_flags = [f for f in flags if not f.startswith('-DSOLIS_DEV_SLOT=')]
    sp.run([*public_flags,'-DSOLIS_SERVICES=1','-DSOLIS_DEV_MODE=0','-c',str(settings),'-o',str(obj)],check=True)
    objs.append(str(obj))
for dev in ((0,) if slot else (0,1)):
 work=v if dev else out/'release'
 (work/'preview').mkdir(parents=True,exist_ok=True)
 binary=out/('sim-dev' if dev else 'sim-release')
 print('SOLIS_DEV_MODE =',dev,flush=True)
 sp.run([*flags,f'-DSOLIS_DEV_MODE={dev}',*files,*objs,'-Wl,-dead_strip','-o',str(binary)],check=True)
 if slot:
  for tag in (0x5506,0x5507):
   sp.run([str(binary),'0xd3','4',hex(tag)],cwd=work,check=True,timeout=5)
  sp.run([str(binary),"--meter"],cwd=work,check=True,timeout=45)
  sp.run([str(binary),"--meter-bench"],cwd=work,check=True,timeout=8)
  if args.panel_only:continue
 for stored,theme in [(0,0),(0xd2,0),(0xd3,4),(0xd4,5),(0xd5,4),(0xd6,1),(0xe0,1),(0xe2,1),(0xe3,1),(0xe4,0),(0xb1,1),(0xc5,1),(0xb6,0),(0xd7,2),(0xd8,3),(0xd9,6),(0xda,7),(0xdb,0),(255,0)]:
  sp.run([str(binary),hex(stored),str(theme)],cwd=work,check=True,timeout=5)
 for tag in (0x5501,0x5502,0x5503,0x5504,0xffff,0x5500,0x0001):
  sp.run([str(binary),'0xd3','4',hex(tag)],cwd=work,check=True,timeout=5)
 for code,blue,green in [(0x00,4,3),(0xff,4,3),(0x80,0,0),(0x95,2,5),(0xd5,2,5),(0xa3,4,3),(0xb6,6,6),(0xb7,4,3)]:
  sp.run([str(binary),'0xd6','1',hex(code),str(blue),str(green)],cwd=work,check=True,timeout=5)
 if slot:sp.run([str(binary),"--slices"],cwd=work,check=True,timeout=5)
 sp.run([str(binary)],cwd=work,check=True,timeout=120)
