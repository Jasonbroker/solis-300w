"""Exercise both compiled slave interrupt handlers with synthetic CH58x registers."""
from unicorn import Uc, UC_ARCH_RISCV, UC_MODE_RISCV32, UC_HOOK_MEM_WRITE
from test_boot import prepare, symbols, out, run, ram, stop
import model as m


def check(name, base):
    sym = symbols(name)
    cpu = Uc(UC_ARCH_RISCV, UC_MODE_RISCV32)
    cpu.mem_map(0, 0x80000)
    cpu.mem_map(ram, 32768)
    cpu.mem_map(0x40004000, 4096)
    cpu.mem_write(base, (out/(name+'.raw')).read_bytes())
    prepare(cpu,sym)
    if name=='boot':
        ctrl=0x40004800
        writes=[]
        cpu.hook_add(UC_HOOK_MEM_WRITE,lambda u,a,p,n,v,d:writes.append(v),
                     begin=ctrl,end=ctrl+1)
        # Simulate lost ACK after stopping the peripheral for erase or write.
        for _ in range(2):
            cpu.mem_write(ctrl,bytes(2))
            writes.clear()
            run(cpu,sym['resumeSlave'],stop)
            assert writes==[1,0x401],writes
        print('boot RV32: PE then ACK restored after flash')
    handler = sym['I2C_IRQHandler']
    end = handler + bytes(cpu.mem_read(handler,768)).index(bytes.fromhex('73002030'))

    def irq(flags, value=0, reading=False):
        cpu.mem_write(0x40004810, bytes([value,0]))
        cpu.mem_write(0x40004814, flags.to_bytes(2,'little'))
        cpu.mem_write(0x40004818, bytes([4 if reading else 0,0]))
        run(cpu,handler,end)
        return cpu.mem_read(0x40004810,1)[0]

    def write(reg,data):
        irq(2)
        irq(64,reg)
        for byte in data:
            irq(64,byte)
        irq(16)

    def read(reg, size=49):
        irq(2)
        irq(64,reg)
        irq(2,reading=True)
        reply=bytes(irq(128,reading=True) for _ in range(size))
        irq(1024)
        return reply

    pending=sym['_ZN6updateL13pendingPacketE']
    packet=m.frame(m.ENTER,42,payload=b'TESTONLY')
    for data in [packet[:-1],packet+b'!']:
        write(0xa4,data)
        assert not cpu.mem_read(pending,1)[0]
    write(0xa4,packet)
    assert cpu.mem_read(pending,1)[0]
    write(0xa4,bytes(48))
    assert cpu.mem_read(sym['_ZN6updateL5inboxE'],48)==packet
    fixture=bytes(range(48))
    cpu.mem_write(sym['_ZN6updateL6outputE'],fixture)
    assert read(0xa5)==fixture+b'\xff'
    assert read(0xfe)==b'\xff'*49
    if name!='boot':
        def address(key):
            return sym['_ZN12_GLOBAL__N_1'+str(len(key))+key+'E']
        cmd=bytes([3])+bytes(range(1,42))
        cpu.mem_write(address('target'),cmd[:10])
        write(0xa7,cmd)
        assert not cpu.mem_read(address('configPending'),1)[0]
        cpu.mem_write(address('status'),b'\x03')
        # A delayed LiAn edit may not enter the mailbox while ANT is selected.
        cpu.mem_write(address('target'),bytes([2]))
        write(0xa7,cmd)
        assert not cpu.mem_read(address('configPending'),1)[0]
        cpu.mem_write(address('target'),cmd[:10])
        write(0xa7,bytes([2])+cmd[1:])
        assert not cpu.mem_read(address('configPending'),1)[0]
        for truncated in (cmd[:-1],cmd+b'!'):
            write(0xa7,truncated)
            assert not cpu.mem_read(address('configPending'),1)[0]
        write(0xa7,cmd)
        write(0xa7,bytes(42))
        assert cpu.mem_read(address('configPending'),1)[0]
        assert cpu.mem_read(address('configCommand'),42)==cmd
        assert cpu.mem_read(address('control'),42)==bytes(42)
        cpu.mem_write(address('configResult'),bytes(range(50)))
        assert read(0xa8,51)==bytes(range(50))+b'\xff'
    print(name, 'RV32 I2C write/stop, mailbox, length, repeated start and read OK')


if __name__=='__main__':
    check('boot',0)
    for i,name in enumerate(['host-A','host-B']):
        check(name,m.BASE[i])
