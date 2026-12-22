"""Run the compiled opt-in direct USB mailbox, including interrupted OUT."""
import sys
from unicorn import Uc, UC_ARCH_RISCV, UC_MODE_RISCV32
from test_boot import prepare, symbols, out, ram, run
import model as m


def check(name, base):
    sym=symbols(name)
    u=Uc(UC_ARCH_RISCV,UC_MODE_RISCV32)
    u.mem_map(0,0x80000)
    u.mem_map(ram,32768)
    u.mem_map(0x40008000,4096)
    u.mem_write(base,(out/(name+'.raw')).read_bytes())
    prepare(u,sym)
    irq=sym['USB_IRQHandler']
    end=irq+bytes(u.mem_read(irq,1536)).index(bytes.fromhex('73002030'))
    buf=sym['_ZN7monitorL3bufE']
    pending=sym['_ZN6updateL13pendingPacketE']
    u.mem_write(sym['_ZN7monitorL10configuredE'],b'\1')

    def event(status,data=b'',flags=2):
        u.mem_write(0x40008006,bytes([flags,status,len(data)]))
        u.mem_write(buf,data)
        run(u,irq,end)

    setup=bytes.fromhex('4057534c02003000')
    frame=m.frame(m.ENTER,42,payload=b'TESTONLY')
    for head,payload in [(setup,frame[:-1]),(setup[:4]+bytes(4),frame)]:
        event(128,head)
        event(64,payload)
        event(32)
        assert not u.mem_read(pending,1)[0]
    event(128,setup)
    event(64,frame)
    assert not u.mem_read(pending,1)[0]
    event(128,setup)
    event(32)
    assert not u.mem_read(pending,1)[0]
    event(128,setup)
    event(64,frame)
    event(32)
    if sys.argv[1:]==['--disabled']:
        assert not u.mem_read(pending,1)[0]
        print(name,'RV32 direct USB update disabled OK')
        return
    assert u.mem_read(pending,1)[0]
    assert bytes(u.mem_read(sym['_ZN6updateL5inboxE'],48))==frame
    print(name,'RV32 USB setup, short, interrupted and complete transfer OK')


if __name__=='__main__':
    check('boot',0)
    check('host-A',m.BASE[0])
    check('host-B',m.BASE[1])
