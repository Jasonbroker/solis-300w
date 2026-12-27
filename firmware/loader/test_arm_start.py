"""Trace the built BL's slot selection and handoff, stopping before peripheral init.

Optional: Unicorn 2.1.4, pyelftools and a completed A/B build. This cannot
test the factory BL, physical state journal, hardware UID or clock startup.
"""
import os
from pathlib import Path
import struct
from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS
from unicorn.arm_const import (UC_CPU_ARM_CORTEX_M4, UC_ARM_REG_SP, UC_ARM_REG_LR,
                               UC_ARM_REG_R0, UC_ARM_REG_PC)

os.chdir(Path(__file__).resolve().parents[1])
out = Path('build/loader')
if not __debug__: raise RuntimeError('Requires asserts')


def symbols(path):
    with path.open('rb') as stream:
        table = ELFFile(stream).get_section_by_name('.symtab')
        # Local data symbols can share a name with a static function.
        return {s.name: s['st_value'] for s in table.iter_symbols()
                if s.name and (s.name != 'start' or s['st_info']['type'] == 'STT_FUNC')}


def factory_trace():
    """Boot the published V7 vector table, with HICK ready in simulated CRM."""
    root = Path('build/beta-services-release')
    data = (root/'publish/APP.BIN').read_bytes()
    assert data == (root/'app.bin').read_bytes()
    app = symbols(root/'app.elf')
    base = 0x08020000
    sp, reset = struct.unpack_from('<II',data)
    assert app['g_pfnVectors']==base and sp==app['_estack'] and reset==app['Reset_Handler']|1
    with (root/'app.elf').open('rb') as stream:
        table = ELFFile(stream).get_section_by_name('.symtab')
        # The slot test reads page 18 via startup_page. Factory has no
        # diagnostic USB endpoint, so read the same four rows of counters in RAM.
        stats, = [s['st_value'] for s in table.iter_symbols() if s.name=='stats' and s['st_size']==256]
        app['port_stats']=stats
    cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M4)
    for addr,size in [(0x08000000,0x400000),(0x20000000,0x60000),(0xe000e000,0x2000),(0x40023000,0x2000)]:
        cpu.mem_map(addr,size)
    cpu.mem_write(base,data)
    cpu.mem_write(0x40023800,struct.pack('<I',3))
    cpu.reg_write(UC_ARM_REG_SP,sp)
    end=app['wk_system_clock_config']&~1
    cpu.emu_start(reset,end,count=1000000)
    assert cpu.reg_read(UC_ARM_REG_PC)==end
    assert struct.unpack('<I',cpu.mem_read(0xe000ed08,4))[0]==base
    size=app['_edata']-app['_sdata']
    assert size>0 and cpu.mem_read(app['_sdata'],size)==cpu.mem_read(app['_sidata'],size)
    return cpu,app


def trace(slot,loader=out,before_jump=None):
    if slot is None:
        return factory_trace()
    boot = symbols(loader/'boot.elf')
    app = symbols(out/'AB'[slot]/'app.elf')
    base = (0x08040000, 0x08200000)[slot]
    cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M4)
    cpu.mem_map(0x08000000, 0x400000)
    cpu.mem_map(0x20000000, 0x60000)
    cpu.mem_map(0xe000e000, 0x2000)
    # The resident ELF includes a 4 KiB fixed entry before its vector table.
    origin=boot['g_pfnVectors']
    assert origin in (0x08002000,0x08020000)
    if origin==0x08002000:
        cpu.mem_write(0x08001000,(loader/'Next-BL-U02-08001000.bin').read_bytes())
        # Keep the whole flash mapping for later MPU tests. No secondary access during handoff.
        cpu.mem_write(0x08020000,b'\xff'*0x20000)
        cpu.mem_protect(0x08020000,0x20000,0)
    else:
        cpu.mem_write(origin,(loader/'boot.bin').read_bytes())
    cpu.mem_write(base, (out/f"slot-{'AB'[slot]}.sdev").read_bytes())
    cpu.mem_write(boot['_sdata'], bytes(cpu.mem_read(boot['_sidata'],boot['_edata']-boot['_sdata'])))
    cpu.reg_write(UC_ARM_REG_SP, 0x2005fff8)
    cpu.reg_write(UC_ARM_REG_LR, 0x08000101)
    cpu.reg_write(UC_ARM_REG_R0, 0x20050000)
    # Entry point for this test is a decoded STABLE record. The real
    # choose_image() still has to validate the entire signed slot.
    cpu.mem_write(0x20050000, struct.pack('<3I',0,slot,0))
    cpu.emu_start(boot['choose_image']|1, 0x08000100, timeout=12000000)
    assert cpu.reg_read(UC_ARM_REG_PC)==0x08000100 and cpu.reg_read(UC_ARM_REG_R0)==slot
    cpu.mem_map(0x40023000,0x2000)
    if before_jump:
        before_jump(cpu,boot)
        cpu.reg_write(UC_ARM_REG_R0,slot)
    init = app['__wrap_SystemInit'] & ~1
    cpu.emu_start(boot['start']|1, init, timeout=2000000)
    vtor, = struct.unpack('<I', cpu.mem_read(0xe000ed08,4))
    assert vtor == base+1024 and cpu.reg_read(UC_ARM_REG_PC)==init
    assert cpu.reg_read(UC_ARM_REG_SP)==app['_estack']
    # Feed the BL clock configuration to the real application startup.
    # Model the HICK PLL as stable. Actual analogue stability needs a board.
    crm=struct.pack('<3I',3|(3<<24),1|(144<<6)|(2<<16),10|(4<<10)|(4<<13))
    cpu.mem_write(0x40023800,crm)
    map_fan='fan_pin_init' in app and not any(lo<=0x40021c00<=hi for lo,hi,_ in cpu.mem_regions())
    if map_fan:
        cpu.mem_map(0x40021000,0x1000)
    end=app['crm_flag_clear']&~1
    copy_size=app['_edata']-app['_sdata']
    cpu.emu_start(init|1,end,count=30000+copy_size*2)
    if 'fan_pin_init' in app:
        assert cpu.mem_read(0x40021c00,1)[0] & 0x30 == 0x10
    if map_fan:
        cpu.mem_unmap(0x40021000,0x1000)
    if app.get('lv_obj_get_style_prop',0)>=0x20000000:
        # Compare the actual SRAM instructions after Reset_Handler, before
        # changing any state for the peripheral tests.
        size=ELFFile(open(out/'AB'[slot]/'app.elf','rb')).get_section_by_name('.ui_fast')['sh_size']
        assert 0<size<=46080
        assert cpu.mem_read(app['_sdata'],size)==cpu.mem_read(app['_sidata'],size)
    assert cpu.reg_read(UC_ARM_REG_PC)==end
    assert cpu.mem_read(0x40023800,len(crm))==crm
    assert struct.unpack('<I',cpu.mem_read(app['system_core_clock'],4))[0]==288000000
    assert struct.unpack('<I',cpu.mem_read(0xe000ed08,4))[0]==vtor
    print('slot', 'AB'[slot], 'VTOR', hex(vtor), 'reached main with inherited 288 MHz')
    return cpu,app


if __name__=='__main__':
    trace(0)
    trace(1)
