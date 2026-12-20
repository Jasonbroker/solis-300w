"""Exercise PB1/PB2 against the compiled boot handoff, with simulated MMIO."""
import struct
from test_arm_start import symbols, out, Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, UC_CPU_ARM_CORTEX_M4
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R2, UC_ARM_REG_PC, UC_ARM_REG_SP
from unicorn import UC_HOOK_MEM_WRITE


def run(clock):
    boot=symbols(out/'boot.elf')
    p=out/('clock-B' if clock else 'entry-B')
    pb=symbols(p/'boot.elf')
    cpu=Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M4)
    for addr,size in [(0x08000000,0x400000),(0x20000000,0x60000),(0xe000e000,0x2000),(0x40020000,0x4000)]:
        cpu.mem_map(addr,size)
    cpu.mem_write(0x08020000,(out/'boot.bin').read_bytes())
    cpu.mem_write(0x08200000,(p/'slot-B.sdev').read_bytes())
    cpu.reg_write(UC_ARM_REG_SP,0x2005fff8)
    cpu.reg_write(UC_ARM_REG_R0,1)
    events=[]
    cpu.hook_add(UC_HOOK_MEM_WRITE,lambda u,t,a,s,v,d:events.append((a,v)),begin=0x40020000,end=0x40023fff)
    start=pb['Reset_Handler']&~1
    cpu.emu_start(boot['start']|1,start+28,count=150)
    assert cpu.reg_read(UC_ARM_REG_PC)==start+28
    # Fast-forward only the two spin loops in entry_b.inc.
    for n in range(5):
        cpu.reg_write(UC_ARM_REG_R2,1)
        begin=start+(28 if n%2==0 else 42)
        stop=start+(42 if n%2==0 else 28) if n<4 else pb['__wrap_SystemInit' if clock else 'SystemInit']&~1
        cpu.emu_start(begin|1,stop,count=800000)
        assert cpu.reg_read(UC_ARM_REG_PC)==stop
    assert [a&255 for a,v in events]==[24,0,24,40,24,40,24]
    assert struct.unpack('<I',cpu.mem_read(0xe000ed08,4))[0]==0x8200400
    if clock:
        # P02 HICK PLL 144 / 1 / 4, APB1 and APB2 at HCLK / 2.
        cpu.mem_write(0x40023800,struct.pack('<3I',3|(3<<24),1|(144<<6)|(2<<16),10|(4<<10)|(4<<13)))
        cpu.emu_start(stop|1,pb['probe_run']&~1,count=30000)
        assert cpu.reg_read(UC_ARM_REG_PC)==pb['probe_run']&~1
        assert len(events)==7 and struct.unpack('<I',cpu.mem_read(pb['system_core_clock'],4))[0]==288000000
    print(p,'PA8, CRT, VTOR', 'and simulated P02 clock OK' if clock else 'OK')


if __name__=='__main__':
    run(False)
    run(True)
