"""Build the common PD300 APP. Default: service firmware for signed slot B."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
from home_icons import write_icons
from home_fonts import write_home_fonts
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET

from prepare import linker_script, power_archive
from loader import layout

if not __debug__:
    raise RuntimeError('Build verification requires Python assertions')

parser = argparse.ArgumentParser(description=__doc__)
flavor=parser.add_mutually_exclusive_group()
flavor.add_argument('--dev',action='store_true',help='Same B app as release. Legacy standalone mode adds calibration.')
flavor.add_argument('--release',action='store_true',help='Same signed slot and payload as development')
parser.add_argument('--power',choices=['vendor','beta'])
parser.add_argument('--core-dist', type=Path, help='Verified private build/dist package, beta only')
targets=parser.add_mutually_exclusive_group()
targets.add_argument('--slot',choices=['A','B'],help='Service app slot (default B, A is for verified stable firmware only)')
targets.add_argument('--dev-slot',choices=['A','B'],help='Historical low-level diagnostic build option')
targets.add_argument('--legacy-factory',action='store_true',help='Explicit compatibility build for the original IAP at 0x08020000')
parser.add_argument('--key',type=Path,help='Sign the common app with an external Ed25519 PEM')
parser.add_argument('--out',type=Path,help='New directory for the signed slot file, signer.pub and SHA256SUMS')
parser.add_argument('--trace-boot',action='store_true',help='Isolated slot B diagnostic build with startup stage labels')
parser.add_argument('--sw1-probe',action='store_true',help='Next BL only: bounded SW1 port-read timing comparison')
parser.add_argument('--sw1-trace',action='store_true',help='Next BL only: compare SW1 timing and sample the end of both port reads')
parser.add_argument('--sw1-gap',action='store_true',help='Next BL only: isolate SW1 register-to-read timing')
parser.add_argument('--sw1-sample',action='store_true',help='Next BL only: compare SW1 timing across acquisition rounds')
parser.add_argument('--bus-profile',action='store_true',help='Next BL +51, profile scheduled USB and gauge reads')
parser.add_argument('--sw1-guard',action='store_true',help='Next BL +52, defer task switches only during the SW1 register-to-read transition')
parser.add_argument('--sw1-completion',action='store_true',help='Next BL +53, retain the USB1 read identity through an early STOP')
parser.add_argument('--services',action='store_true',help='Current Beta services for factory V7 or a Next BL slot')
parser.add_argument('--bq-paced',action='store_true',help='Next BL +56, independent BQ field intervals')
parser.add_argument('--bq-deadline',action='store_true',help='Next BL +55, time-limit BQ telemetry waits')
parser.add_argument('--bq-profile',action='store_true',help='Next BL +54, profile individual SBS transfers')
parser.add_argument('--scheduled',action='store_true',help='Beta +50 with independent sampling deadlines')
args = parser.parse_args()
if bool(args.key)!=bool(args.out):
    parser.error('Use --key and --out together')
if args.legacy_factory:
    if args.key or args.release:
        parser.error('Legacy IAP does not use a signed slot or the release target')
    args.power=args.power or ('beta' if args.services else 'vendor')
else:
    if args.power=='vendor':
        parser.error('Vendor power code requires --legacy-factory')
    if args.dev_slot and (args.key or args.dev or args.release):
        parser.error('Use --slot for service builds and signing')
    args.power='beta'
    if not args.dev_slot:
        args.dev_slot=args.slot or layout.DEFAULT_SLOT
        args.dev=False  # identical image regardless of the distribution channel
        args.services=True
        if os.getenv('SOLIS_LIAN_BINDING'):
            parser.error('Unit-specific binding is prohibited in a shared image')
    if args.key:
        from loader.package_app import load_key, publish
        args.out=args.out.resolve()
        if args.out.exists():
            parser.error('Choose a new output directory')
        key=load_key(args.key)
if args.services:
    args.bq_paced=True
if args.bq_paced:
    if args.bq_deadline:
        parser.error('Select only one BQ diagnostic build')
    args.bq_deadline=True
if args.bq_deadline:
    if args.bq_profile:
        parser.error('Select only one BQ diagnostic build')
    args.bq_profile=True
if args.bq_profile:
    if args.sw1_completion:
        parser.error('Select only one scheduled diagnostic build')
    args.sw1_completion=True
if args.sw1_completion:
    if args.sw1_guard:
        parser.error('Select only one SW1 diagnostic build')
    args.sw1_guard=True
if args.sw1_guard:
    if args.bus_profile or args.scheduled:
        parser.error('Select only one scheduled diagnostic build')
    args.bus_profile=True
if args.bus_profile:
    args.scheduled=True
probes = sum((args.sw1_probe,args.sw1_trace,args.sw1_gap,args.sw1_sample))
if args.scheduled and ((not args.dev_slot and not args.services) or args.power!='beta' or probes or args.trace_boot):
    parser.error('Use --power beta and --services or --dev-slot without timing experiments')
if probes and (not args.dev_slot or args.trace_boot or probes>1):
    parser.error('The SW1 probe requires a dedicated Next BL slot build')
if args.trace_boot and (args.dev_slot!='B' or args.dev):
    parser.error('Boot diagnostics require a dedicated BL2 B application')
if args.dev_slot and args.power!='beta':
    parser.error('BL2 requires --power beta')
if args.core_dist and args.power!='beta':
    parser.error('--core-dist requires --power beta')
beta = args.power == 'beta'
package = args.core_dist.resolve() if args.core_dist else None
root = Path(__file__).resolve().parent
os.chdir(root)
out = Path('build') / (('beta-services-' if args.services else 'beta-' if beta else '') + ('dev' if args.dev else 'release'))
if args.dev_slot:
    out = Path('build/loader')/('trace-B' if args.trace_boot else args.dev_slot)
out.mkdir(parents=True, exist_ok=True)
sdk = Path(os.environ.get('SOLIS_SDK', Path.home()/'Downloads/LBDZ_300W_APP_OpenPt')).expanduser().resolve()
mdk = sdk/'LBDZ_APP_300W/mdk_v5'
startup = sdk/'libraries/cmsis/cm4/device_support/startup/gcc'
projects = list(mdk.glob('*.uvprojx'))
if len(projects) != 1:
    parser.error('Set SOLIS_SDK to the OpenPt directory containing LBDZ_APP_300W')
cc = shutil.which('arm-none-eabi-gcc')
if not cc:
    cc = next((root.parents[1]/'build').glob('arm-gnu-*/bin/arm-none-eabi-gcc'), None)
if not cc:
    parser.error('Add Arm GNU Toolchain 14.2.Rel1 to PATH')
prefix = str(cc)[:-3]
cpu = ['-mcpu=cortex-m4','-mthumb','-mfloat-abi=hard','-mfpu=fpv4-sp-d16']
project = ET.parse(projects[0])


def sdk_path(s):
    return (mdk / s.replace(chr(92), '/')).resolve()


includes = max((e.text or '' for e in project.iter('IncludePath')), key=len)
flags = ['-I'+str(sdk_path(s)) for s in includes.split(';')]
flags += ['-D'+s for s in project.find('.//Define').text.split(',')]
flags += [f'-DSOLIS_DEV_MODE={int(args.dev)}']
if args.dev_slot:
    slot=int(args.dev_slot=='B')
    origin=layout.vector(args.dev_slot)
    flags+=['-Iloader',f'-DSOLIS_DEV_SLOT={slot}']
exclude = {'games_menu.c','power_waveform.c','battery_soc_ui.c','flip_clock.c'}
sources = [Path('storage/journal.c'),Path('storage/worker.c')]
for entry in project.iter('FilePath'):
    src = sdk_path(entry.text)
    if src.suffix.lower() != '.c' or src.name in exclude or src.name.startswith('setup_scr_screen_'):
        continue
    if src.name == 'port.c':
        src = Path('platform/port/port.c')
    if beta and src.name == 'lv_port_indev_template.c':
        src = Path('platform/touch_input.c')
    override = Path('src') / src.name
    sources.append(override if override.exists() else src)
sources += [Path('platform/math_abi.c'), Path('platform/heap_limit.c'),
            startup/'startup_at32f435_437.s', Path('src/usb_upgrade.c'), Path('src/xt30.c')]
if len({s.name.lower() for s in sources}) != len(sources):
    raise ValueError('Duplicate object names in SDK project')

template=startup/'linker/AT32F435xM_FLASH.ld'
if args.dev_slot:
    linker_script(template,out/'app.ld',origin=origin,length=layout.SLOT_LEN-layout.HEADER, fast_ui=args.services)
    sources.extend([Path('loader/state.c'), Path('src/startup_stats.c')])
    if args.sw1_probe:
        flags.append('-DSOLIS_SW1_PROBE=1')
        sources.append(Path('src/sw1_probe.c'))
    if args.sw1_trace or args.sw1_gap:
        flags.append('-DSOLIS_SW1_TRACE=1')
        sources.append(Path('src/sw1_trace.c'))
    if args.sw1_gap:
        flags.append('-DSOLIS_SW1_GAP=1')
    if args.sw1_sample:
        flags.append('-DSOLIS_SW1_SAMPLE=1')
        sources.append(Path('src/sw1_sample.c'))
    if args.trace_boot:
        from loader.trace_boot import generate
        generate(out)
        flags.append('-DSOLIS_BOOT_TRACE=1')
        sources.append(Path('loader/trace_boot.c'))
    else:
        sources.extend([Path('loader/inherit_clock.c'),Path('loader/panel_handoff.c')])
else:
    linker_script(template,out/'app.ld',fast_ui=args.services)
    if args.services:
        sources.append(Path('src/startup_stats.c'))
if beta:
    sources.append(Path('src/bq_view.c'))
    from power_dependency import beta_library
    variant='power-core-scheduled' if args.scheduled else 'power-core'
    if args.bq_deadline:
        flags.append('-DSOLIS_BQ_DEADLINE=1')
    if args.bq_profile:
        variant='power-core-bq-profile'
        flags.append('-DSOLIS_BQ_PROFILE=1')
    if args.bq_paced:
        variant='power-core-bq-paced'
        flags.append('-DSOLIS_BQ_PACED=1')
    if args.services:
        from mono_source import crypto
        mono=crypto()
        flags.append('-I'+str(mono))
        sources.extend([mono/'monocypher.c',mono/'optional/monocypher-ed25519.c',Path('service/phone_settings.c')])
        variant='power-core-services'
        flags.extend(['-DSOLIS_SERVICES=1','-Iservice',
                      '-Iplatform','-DLV_CONF_PATH=solis_lv_conf.h'])
        sources.extend([Path('src/bms_link.c'),Path('src/wall_clock.c'),Path('service/acquisition.c'),Path('service/xt30_counter.c'),Path('service/subscriptions.c'),Path('service/channel_limits.c'),Path('service/port_settings.c'),Path('service/incidents.c'),Path('service/energy_log.c')])
    library = beta_library(package or root/'deps'/variant, mdk.parent/'api', prefix, args.scheduled, args.bq_profile, args.bq_paced, args.services)
    if args.scheduled:
        flags.append('-DSOLIS_SCHEDULED=1')
        sources.append(Path('src/port_sample.c'))
    if args.bus_profile:
        flags.append('-DSOLIS_BUS_PROFILE=1')
        sources.append(Path('src/bus_profile.c'))
    if args.sw1_guard:
        flags.append('-DSOLIS_SW1_GUARD=1')
    if args.sw1_completion:
        flags.append('-DSOLIS_SW1_COMPLETION=1')
    flags.append('-DSOLIS_BETA=1')
else:
    power_archive(mdk/'power_mgr.lib', out, prefix+'ar')
    library = out/'power.a'
write_icons(out/'home_icons.h')
write_home_fonts(sdk/'LBDZ_APP_300W', out / 'home_fonts.h', panel=args.services)
subprocess.run(['python3','theme_font.py',out/'picker_font.h']+(['--panel'] if args.services else []),check=True)
subprocess.run([sys.executable,'fit565.py',out/'palette565.h'],check=True)


def bounded_dma_source(src):
    # The SDK defines and calls i2c_wait_flag in the same translation unit,
    # so --wrap cannot intercept it. Adapt only these two DMA entry points
    # in the ignored build directory. Leave the installed SDK untouched.
    import re
    code=src.read_bytes()
    if not re.search(rb'^#define I2C_END[ \t]+1\s*$',code,re.M):
        raise ValueError('Unsupported SDK DMA completion state')
    for op, last in ((b'read',b'TDC'),(b'write',b'TCRLD')):
        start=code.index(b'i2c_status_type i2c_memory_'+op+b'_dma(')
        end=code.index(b'\n}',start)
        function=code[start:end]
        calls=re.findall(rb'i2c_wait_flag\(hi2c, I2C_(\w+)_FLAG, I2C_EVENT_CHECK_(\w+), timeout\)',function)
        if calls != [(b'BUSYF',b'NONE'),(b'TDIS',b'ACKFAIL'),(last,b'NONE')]:
            raise ValueError('Unsupported SDK DMA wait sequence')
        if args.services and op==b'read':
            # Only prepare the disabled channel while the register byte is
            # on the wire. Keep the SDK's wait and all failure exits intact.
            wait=b'if (i2c_wait_flag(hi2c, I2C_TDC_FLAG,'
            begin=b'i2c_start_transfer_dma(hi2c, hi2c->dma_rx_channel, address, I2C_GEN_START_READ);'
            if function.count(wait)!=1 or function.count(begin)!=1 or function.index(wait)>function.index(begin):
                raise ValueError('Unsupported SDK RX DMA setup')
            function=function.replace(wait,b'bool prepared = solis_sw1_prepare_dma(hi2c, address);\n  '+wait)
            function=function.replace(begin,b'''if(prepared) {
    hi2c->psize = hi2c->pcount;
    dma_interrupt_enable(hi2c->dma_rx_channel, DMA_FDT_INT, TRUE);
    dma_channel_enable(hi2c->dma_rx_channel, TRUE);
    i2c_transmit_set(hi2c->i2cx, address, hi2c->psize, I2C_AUTO_STOP_MODE, I2C_GEN_START_READ);
  } else '''+begin)
        code=code[:start]+function.replace(b'i2c_wait_flag(hi2c,',b'solis_bq_wait_flag(hi2c, address,')+code[end:]
    target=out/src.name
    target.write_bytes(code)
    return target


def compile_source(src):
    # The SDK SystemInit runs before main, so relocate its VTOR too.
    if args.dev_slot and src.name=='system_at32f435_437.c':
        import re
        code,count=re.subn(rb'(#define VECT_TAB_OFFSET[ \t]+)0x0\b',
                           lambda m:m.group(1)+hex(origin-0x08000000).encode(),src.read_bytes())
        if count!=1: raise RuntimeError('Unexpected SDK vector offset')
        src=out/src.name
        src.write_bytes(code)
    obj = out/(src.name+'.o')
    options = [cc,*cpu,'-Os','-fshort-enums','-fshort-wchar','-fno-strict-aliasing',
               '-ffunction-sections','-fdata-sections','-fcommon','-Iplatform/port','-I'+str(out),*flags]
    # Optional per-unit verifier for a private signed B image only. Never
    # import a developer's provisioned settings in the factory build.
    if args.services and args.dev_slot=='B' and src.name=='bms_link.c' and os.getenv('SOLIS_LIAN_BINDING'):
        seed=Path(os.environ['SOLIS_LIAN_BINDING']).read_bytes()
        if len(seed)!=19:raise ValueError('Expected 3-byte suffix and 16-byte verifier')
        header=out/'local_binding.h'
        header.write_text('#define LA_LOCAL_BINDING {'+','.join(map(str,seed))+'}\n')
        options+=['-include',str(header)]
    if args.services and src.name=='sys_config.c':
        code=src.read_bytes()
        if code.count(b'flash_lock();')!=1 or code.count(b'flash_sector_erase(SYS_CONFIG_FLASH_ADDR);')!=1:
            raise ValueError('Unexpected V7 settings writer')
        options += ['-include','service/channel_limits.h']
        src=out/src.name
        src.write_bytes(code.replace(b'flash_lock();',b'limits_store(); flash_lock();'))
    if args.services and src.name.startswith('lv_') and 'lvgl' in src.parts:
        options += ['-O2']
    if args.services and src.name=='lv_port_disp_template.c':
        # Both buffers and the LVGL pixel count must change together.
        code=src.read_bytes()
        if code.count(b'LCD_Width * 40') != 3:
            raise ValueError('Unexpected SDK display buffer layout')
        options += ['-I'+str(src.parent)]
        src=out/src.name
        src.write_bytes(code.replace(b'LCD_Width * 40', b'LCD_Width * 16'))
    if args.bus_profile and src.name=='tasks.c':
        options += ['-include','src/profile_switch.h']
    if args.sw1_guard and src.name=='i2c_application.c':
        # Preserve the SDK's TDC polling and error path. Check the deferral
        # budget inside that loop, without changing the peripheral driver.
        options += ['-Di2c_flag_get=solis_guard_flag_get']
        if args.bq_deadline:
            options += ['-include','src/bq_deadline.h','-I'+str(src.parent)]
            src=bounded_dma_source(src)
    if src.name == 'ui_interact.c':
        options += ['-include','input_ctrl.h']
    subprocess.run([*options,'-c',src,'-o',obj],check=True)
    return obj


with ThreadPoolExecutor(6) as pool:
    objects = list(pool.map(compile_source, sources))
elf = out/'app.elf'
slot_flags=[]
if args.dev_slot or args.services:
    slot_flags=['-Wl,--wrap=i2c_wait_end','-Wl,--wrap=i2c_err_irq_handler']
    if args.bus_profile:
        slot_flags += ['-Wl,--wrap=i2c_data_send','-Wl,--wrap=i2c_transmit_set']
    if args.sw1_guard:
        slot_flags += ['-Wl,--wrap=i2c_memory_read_dma']
if args.dev_slot:
    # The diagnostic trace build reproduces the original startup. All other
    # BL2 children reuse the verified P02 clock tree, like the PB2 probe.
    slot_flags += ['-Wl,-z,max-page-size=1024','-Wl,--wrap=SystemInit']
    if args.sw1_probe:
        slot_flags.append('-Wl,--wrap=gpio_bits_set')
    if args.sw1_gap:
        slot_flags.append('-Wl,--wrap=i2c_transmit_set')
    if not args.trace_boot:
        slot_flags.extend(['-Wl,--wrap=wk_system_clock_config','-Wl,--wrap=LCD_Init'])
subprocess.run([cc,*cpu,*slot_flags,'-T'+str(out/'app.ld'),f'-Wl,--gc-sections,-Map={out}/app.map',
                '--specs=nosys.specs',*objects,library,'-lm','-o',elf],check=True)
subprocess.run([prefix+'size',elf],check=True)
subprocess.run([prefix+'objcopy','-O','binary',elf,out/'app.bin'],check=True)
subprocess.run([sys.executable,'platform/verify.py',out]+([args.dev_slot] if args.dev_slot else []),check=True)
symbols = subprocess.check_output([prefix+'nm',elf],text=True)
names={line.split()[-1] for line in symbols.splitlines() if line.split()}
if args.services:
    # Check the linked image, not the list of files compiled from the SDK.
    unwanted = names & {'lv_fs_fatfs_init', 'ff_oem2uni', 'ff_uni2oem', 'oem2uni936', 'uni2oem936',
                        'lv_font_SourceHanSerifSC_Regular_20', 'lv_font_montserrat_36'}
    if unwanted:
        raise RuntimeError(f'Full SDK resources linked into the app: {sorted(unwanted)}')
    if not {'solis_countdown_20','solis_number_36','journal_append','spi_flash_read','spi_flash_write'} <= names:
        raise RuntimeError('Missing compact fonts or SPI archive support')
if args.dev_slot:
    used=layout.HEADER+(out/'app.bin').stat().st_size
    print(f'Slot {args.dev_slot} including header: {used}/{layout.SLOT_LEN} bytes, '
          f'{layout.SLOT_LEN-used} bytes free ({(layout.SLOT_LEN-used)/1024:.2f} KiB)')
excluded = ['cdc_msc_class_handler','msc_disk_write','hid_iap_class_handler','games_menu',
            'icon_settings_games','lang_games','setup_scr_screen_', 'ui_interact_init',
            'bg_selector_set_target','battery_soc_ui_init','power_waveform_init','flip_clock_init']
if not args.dev:
    excluded += ['photo_chart','photo_open','photo_draw','tone_open','tone_preview','white_open',
                 'solis_set_white','solis_set_surface','solis_set_balance','solis_native',
                 'to565','solis_gray','fixes565','offsets565','theme_cache']
for name in excluded:
    if name in symbols:
        raise RuntimeError('Unexpected UI symbol '+name)
link = (out/'app.map').read_text()
uses_core = 'libsolis_power.a(spc.o)' in link
uses_vendor = 'power.a(' in link.replace('libsolis_power.a(', '')
if (uses_vendor, uses_core) != (not beta, beta):
    raise RuntimeError('Wrong or mixed power library')
if args.bus_profile and not {'bus_switch','__wrap_i2c_transmit_set','__wrap_i2c_data_send'} <= names:
    raise RuntimeError('Missing bus instrumentation')
if args.sw1_guard and not {'__wrap_i2c_memory_read_dma','solis_guard_flag_get'} <= names:
    raise RuntimeError('Missing bounded SW1 scheduling hooks')
if args.bq_deadline and not {'solis_bq_wait_flag','solis_bq_wait_end'} <= names:
    raise RuntimeError('Missing BQ wait hooks')
if 'app_uid_verify_check' not in symbols:
    raise RuntimeError('Missing board verification')
if args.dev_slot:
    if not args.trace_boot:
        if names & {'SystemInit','wk_system_clock_config','crm_reset','trace_boot'} or not {
            '__wrap_SystemInit','__wrap_wk_system_clock_config'}<=names:
            raise RuntimeError('Unexpected BL2 clock startup')
        if not {'__wrap_LCD_Init','slot_panel_begin','slot_panel_first_frame','LCD_GPIO_Init'}<=names:
            raise RuntimeError('Missing BL2 display handoff')
    import json
    # A slot APP must use the journal for both panel and USB requests.
    if ('developer_request' not in symbols or 'factory_bl_restart' in symbols or
        bytes.fromhex('00e03908') in (out/'app.bin').read_bytes()):
        raise RuntimeError('Unexpected legacy IAP flag or missing BL request')
    if args.dev_slot=='A':
        (out/'inputs.json').write_text(json.dumps(dict(cc=str(cc),cpu=cpu,
            flags=[f for f in flags if not f.startswith('-DSOLIS_DEV_SLOT')],
            objects=list(map(str,objects)),template=str(template),library=str(library))))
    print('Verified APP slot',args.dev_slot,hex(origin))
    if args.key:
        publish(key,args.dev_slot,(out/'app.bin').read_bytes(),args.out)
    sys.exit()
dest = Path('SOLIS3' + ('-BETA' if beta else '') + ('-DEV' if args.dev else '') + '.BIN')
if args.services:
    if not {'SystemInit','wk_system_clock_config','LCD_Init','bt_poll','phone_poll',
            '__wrap_i2c_wait_end','__wrap_i2c_err_irq_handler'} <= names or names & {
            'slot_panel_begin','__wrap_SystemInit','developer_request','receiver_service','startup_page'}:
        raise RuntimeError('Wrong factory startup or missing Bluetooth services')
    dest=out/'publish'/('DEV.BIN' if args.dev else 'APP.BIN')
    dest.parent.mkdir(exist_ok=True)
shutil.copyfile(out/'app.bin',dest)
print('Verified',dest)
