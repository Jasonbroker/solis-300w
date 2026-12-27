"""Exercise opt-in receiver OTA using the actual A/B and fixed-loader binaries."""
from struct import pack
from unicorn import Uc, UC_ARCH_RISCV, UC_MODE_RISCV32, UC_HOOK_CODE
from unicorn.riscv_const import (UC_RISCV_REG_RA, UC_RISCV_REG_PC, UC_RISCV_REG_A0,
                                 UC_RISCV_REG_A1, UC_RISCV_REG_A2, UC_RISCV_REG_A3)
from test_boot import prepare, symbols, out, ram, run, stop
import model as m


def test(active):
    target=1-active
    name='host-'+'AB'[active]
    sym=symbols(name)
    def air(s):
        return next(v for k,v in sym.items() if k.startswith('_ZN6update3airL'+str(len(s))+s))
    u=Uc(UC_ARCH_RISCV, UC_MODE_RISCV32)
    for start,size in [(0,0x80000),(ram,32768),(0xe0000000,65536),(0x40000000,65536)]:
        u.mem_map(start,size)
    boot=(out/'boot.raw').read_bytes()
    u.mem_write(0,boot)
    original=(out/(name+'.raw')).read_bytes()
    u.mem_write(m.BASE[active],original)
    package=(out/('host-'+'AB'[target]+'.s582')).read_bytes()
    version=int.from_bytes(package[24:28],'little')
    masked=package[:8]+bytes(8)+package[16:]
    assert version>1
    status=m.checked(m.STATUS.pack(b'SR',1,m.APP,active,target,1,0,0,version-1,package[8:16],
                                    pack('<IIII',0,version-1,1,0)))
    prepare(u,sym)
    u.mem_write(sym['_data_vma'],bytes(u.mem_read(sym['_data_lma'],sym['_edata']-sym['_data_vma'])))
    u.mem_write(sym['_sbss'],bytes(sym['_ebss']-sym['_sbss']))
    u.mem_write(sym['_ZN6updateL3appE'],status)
    scratch=ram+0x5f80
    blank=bytes.fromhex('a9bdf9f5')
    fault=False
    writes=[]
    def flash(cpu,pc,size,data):
        cmd,addr,buf,n=[cpu.reg_read(r) for r in regs]
        assert (m.BASE[target]<=addr<addr+n<=m.BASE[target]+m.SLOT or
                (cmd==1 and addr==0x6e000+4096*target))
        writes.append(addr)
        if cmd==1:
            assert n==4096 and not addr%4096
            cpu.mem_write(addr,blank*(n//4))
        else:
            assert cmd==2 and cpu.mem_read(addr,n)==blank*(n//4)
            cpu.mem_write(addr,bytes(cpu.mem_read(buf,n)))
            if fault:cpu.mem_write(addr,b'BAD!')
        cpu.reg_write(UC_RISCV_REG_A0,0)
        cpu.reg_write(UC_RISCV_REG_PC,cpu.reg_read(UC_RISCV_REG_RA))
    regs=(UC_RISCV_REG_A0,UC_RISCV_REG_A1,UC_RISCV_REG_A2,UC_RISCV_REG_A3)
    command=sym['FLASH_EEPROM_CMD']
    u.hook_add(UC_HOOK_CODE,flash,begin=command,end=command)
    def call(s,*args):
        for reg,arg in zip(regs,args):u.reg_write(reg,arg)
        run(u,air(s),stop)
        return u.reg_read(regs[0])
    def state():return u.mem_read(air('state'),1)[0]
    def send(pos,p):
        u.mem_write(scratch,pack('<I',pos)+p)
        call('packet',scratch,len(p)+4,100)
    def send_header(pkg):
        for i in range(0,160,64):send(i,pkg[i:min(160,i+64)])
        call('tick',100,1,1)
    def start():
        call('tick',90,0,0)
        call('tick',95,1,1)
        send_header(masked)
        assert state()==1,state()
    call('init')
    assert state()==0,state()
    call('tick',50,1,1)
    send_header(masked[:104]+bytes([masked[104]^1])+masked[105:160])
    assert state()==3 and not writes
    call('stop')
    wrong=(out/(name+'.s582')).read_bytes()
    send_header(wrong[:8]+bytes(8)+wrong[16:])
    assert state()==3 and not writes
    start()
    send(160,masked[160:224])
    call('tick',110,1,0)
    assert state()==0 and not call('prepareTrial')
    start()
    fault=True
    send(160,masked[160:224])
    send(224,masked[224:288])
    call('tick',120,1,1)
    assert state()==3 and not call('prepareTrial')
    assert not call('armed',121)
    fault=False
    for corrupt in (True,False):
        start()
        for i in range(160,len(masked),64):
            send(i,masked[i:i+64])
            if state()==5:call('tick',110,1,1)
            assert state()==1,(i,state())
        if corrupt:u.mem_write(m.BASE[target]+100,b'BAD!')
        send(0xfffffffe,b'')
        call('tick',110,1,1)
        if corrupt:assert state()==3 and not call('prepareTrial')
    assert state()==2
    assert u.mem_read(0,len(boot))==boot
    assert u.mem_read(m.BASE[active],len(original))==original
    assert u.mem_read(m.BASE[target],len(package)-160)==package[160:]
    assert call('prepareTrial')==1
    s=bytes(u.mem_read(ram+32640,48))
    assert m.checked(s[:44])==s and s[3:6]==bytes([m.TRIAL,active,target])
    assert int.from_bytes(s[32:36],'little')==version
    assert not call('prepareTrial'), 'trial loop after power loss'
    print(name,'RV32: signed BLE update, wrong slot/signature, disconnect, bad flash, digest, single trial OK')


if __name__=='__main__':
    for slot in (0,1):test(slot)
