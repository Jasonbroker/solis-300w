"""Execute actual RV32 IAP packet handling, mocking only flash erase/program."""
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from cryptography.hazmat.primitives.serialization import Encoding, PublicFormat
from unicorn import Uc, UC_ARCH_RISCV, UC_MODE_RISCV32, UC_HOOK_CODE
from unicorn.riscv_const import (UC_RISCV_REG_RA, UC_RISCV_REG_PC, UC_RISCV_REG_A0,
                                 UC_RISCV_REG_A1, UC_RISCV_REG_A2)
import model as m
from test_boot import prepare, symbols, out, ram, run, stop


def test():
    sym = symbols('boot')
    engine = sym['_ZN6updateL6engineE']
    key = Ed25519PrivateKey.generate()
    # Temporary lab signer replaces only the public key in this in-memory CPU.
    raw = (out/'install.bin').read_bytes()
    uid = raw[sym['_ZL3uid']:sym['_ZL3uid']+8]
    a = m.package(key,uid,0,1,(out/'host-A.raw').read_bytes())
    b = m.package(key,uid,1,2,(out/'host-B.raw').read_bytes())
    rx = m.Receiver(key.public_key(),uid,a)
    u = Uc(UC_ARCH_RISCV, UC_MODE_RISCV32)
    u.mem_map(0,0x80000)
    u.mem_map(ram,32768)
    u.mem_write(0,raw[:m.BASE[0]]+bytes(rx.slots[0])+bytes(rx.slots[1])+b''.join(rx.records))
    u.mem_write(sym['_ZL6signer'],key.public_key().public_bytes(Encoding.Raw,PublicFormat.Raw))
    prepare(u,sym)
    protected = bytes(u.mem_read(0,m.BASE[1]))
    prior = bytes(u.mem_read(0x6e000,4096))
    def flash(cpu, pc, size, erase):
        addr, buf, n = [cpu.reg_read(r) for r in (UC_RISCV_REG_A0,UC_RISCV_REG_A1,UC_RISCV_REG_A2)]
        if erase:
            n=buf
            assert not ((addr|n)&4095)
        assert not ((addr|n)&3)
        assert (m.BASE[1]<=addr<addr+n<=0x6e000 or 0x6f000<=addr<addr+n<=0x70000)
        if not erase:
            assert cpu.mem_read(addr,n)==m.PAD*n
        cpu.mem_write(addr,m.PAD*n if erase else bytes(cpu.mem_read(buf,n)))
        cpu.reg_write(UC_RISCV_REG_A0,1)
        cpu.reg_write(UC_RISCV_REG_PC,cpu.reg_read(UC_RISCV_REG_RA))
    for name,erase in [('_ZN6update5eraseEmj',True),('_ZN6update7programEmPKvj',False)]:
        u.hook_add(UC_HOOK_CODE,flash,erase,begin=sym[name],end=sym[name])

    def call(fn,arg):
        u.reg_write(UC_RISCV_REG_A0,engine)
        u.reg_write(UC_RISCV_REG_A1,arg)
        run(u,sym[fn],stop)
        return u.reg_read(UC_RISCV_REG_A0)
    def state():
        return m.STATUS.unpack(bytes(u.mem_read(engine,44)))
    def boot(confirm=0xffffffff):
        call('_ZN6update6Engine4bootEi',confirm)
        return state()[3]
    def submit(msg):
        u.mem_write(ram+0x4000,msg)
        return call('_ZN6update6Engine7processERKNS_6PacketE',ram+0x4000)
    sid=25
    def start():
        assert boot()==0
        assert submit(m.frame(m.OPEN,sid,payload=uid))==0
        assert state()[6]==sid
    start()
    for p in list(m.packets(a,sid))[:5]:
        submit(p)
    assert state()[5]==8
    for stop_at in (16,None,None):
        start()
        for i,p in enumerate(m.packets(b,sid)):
            assert submit(p)==0 and state()[5]==0
            if i==stop_at:
                break
            if i%500==0:
                before=state()
                assert submit(p)==0 and state()==before
        if stop_at is None:
            assert submit(m.frame(m.TRY,sid))==1 and state()[2]==m.TRIAL
    assert boot(1)==1 and state()[8]==2
    assert boot()==1
    assert u.mem_read(0,m.BASE[1])==protected and u.mem_read(0x6e000,4096)==prior
    print('RV32: wrong slot rejected, partial transfer and unconfirmed trial -> A, confirmed B persists')


if __name__=='__main__':
    test()
