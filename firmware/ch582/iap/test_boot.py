"""Execute the compiled CH582 loader selection, handoff and app startup on RV32."""
from pathlib import Path
from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_RISCV, UC_MODE_RISCV32
from unicorn.riscv_const import (UC_RISCV_REG_SP, UC_RISCV_REG_RA, UC_RISCV_REG_PC,
    UC_RISCV_REG_GP, UC_RISCV_REG_A0, UC_RISCV_REG_A1)
import model as m

out = Path(__file__).resolve().parents[1]/'build/iap'
ram = 0x20000000
stop = 0x7f000


def symbols(name):
    with (out/(name+'.elf')).open('rb') as f:
        return {s.name:s['st_value'] for s in ELFFile(f).get_section_by_name('.symtab').iter_symbols()}


def prepare(u, sym):
    u.reg_write(UC_RISCV_REG_SP, sym['_eusrstack'])
    u.reg_write(UC_RISCV_REG_GP, sym['__global_pointer$'])
    u.mem_write(ram, bytes(u.mem_read(sym['_highcode_lma'], sym['_highcode_vma_end']-ram)))


def run(u, pc, end):
    u.reg_write(UC_RISCV_REG_RA, stop)
    u.emu_start(pc, end, timeout=10000000)
    assert u.reg_read(UC_RISCV_REG_PC)==end, hex(u.reg_read(UC_RISCV_REG_PC))


def check(corrupt):
    data = bytearray((out/'install.bin').read_bytes().ljust(0x70000, m.PAD))
    if corrupt:
        data[m.BASE[0]+40] ^= 1
    u = Uc(UC_ARCH_RISCV, UC_MODE_RISCV32)
    u.mem_map(0, 0x80000)
    u.mem_map(ram, 32768)
    u.mem_map(0x40000000, 0x10000)
    u.mem_map(0xe0000000, 0x10000)
    u.mem_write(0, bytes(data))
    sym = symbols('boot')
    prepare(u,sym)
    ctx = sym['_ZN6updateL6engineE']
    u.reg_write(UC_RISCV_REG_A0,ctx)
    u.reg_write(UC_RISCV_REG_A1,0xffffffff)
    run(u,sym['_ZN6update6Engine4bootEi'],stop)
    state = m.STATUS.unpack(bytes(u.mem_read(ctx,44)))
    if corrupt:
        assert state[3]==255 and state[2]==m.LOADER
        print('RV32: corrupt image rejected, recovery only')
        return
    assert state[3:5]==(0,1) and state[8]>0
    u.reg_write(UC_RISCV_REG_A0,0)
    run(u,sym['_ZN6updateL6launchEb'],m.BASE[0])
    status=bytes(u.mem_read(ram+32640,48))
    assert status==m.checked(status[:44]) and status[3]==m.APP
    app = symbols('host-A')
    prepare(u,app)
    # Model data/bss setup of the WCH entry stub, omitting vendor-specific CSRs.
    u.mem_write(app['_data_vma'],bytes(u.mem_read(app['_data_lma'],app['_edata']-app['_data_vma'])))
    u.mem_write(app['_sbss'],bytes(app['_ebss']-app['_sbss']))
    run(u,app['main'],app['SetSysClock'])
    assert bytes(u.mem_read(app['_ZN6updateL3appE'],48))==status
    print('RV32: signature, SHA-512, A selection, handoff and application init passed')


if __name__=='__main__':
    check(False)
    check(True)
