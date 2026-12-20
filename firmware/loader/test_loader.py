"""Offline end-to-end tests. Only the USB transport and physical memories are mocked."""
import ctypes as ct
import hashlib
import os
import sys
import unittest
from unittest.mock import patch
from build_loader import ROOT, OUT, run, crypto
import send

os.chdir(ROOT)
if not __debug__: raise RuntimeError('Requires asserts')
mono=crypto()
test=OUT/'tests'
test.mkdir(exist_ok=True)
cc=['clang','-std=c11','-O2','-fPIC','-Wall','-Wextra','-Werror','-Iloader/test','-Iloader',
    '-I'+str(mono),'-I'+str(mono/'optional'),'-I'+str(OUT)]
run(*cc,'-DSOLIS_DEV_SLOT=1','-Ddeveloper_storage_ready=storage_b','-Ddeveloper_request=request_b','-Ddeveloper_confirm=confirm_b',
    '-Dstate_save=save_b','-Dstate_load=load_b','-c','loader/state.c','-o',test/'b.o')
lib=test/'sim.so'
run(*cc,'-DSOLIS_DEV_SLOT=0','-DNOR_TEST','-shared','loader/state.c','loader/receiver.c','loader/test/nor.c',
    mono/'monocypher.c',mono/'optional/monocypher-ed25519.c',test/'b.o','-o',lib)
nor=ct.CDLL(str(lib.resolve()))
for name in ('reset_test','cut_test','disturb'):getattr(nor,name).restype=None
a,b=[(OUT/('slot-'+s+'.sdev')).read_bytes() for s in 'AB']
pub=(OUT/'signer.pub').read_bytes()


def frame(data,index):
    return data[1024*index:1024*index+1024].ljust(1024,b'\xff')


class Cable:
    def __init__(self):
        self.mode=send.APP
        self.active=self.count=0
        self.writes=0

    def find(self,serial,mode):
        assert serial=='000000000001'
        if self.mode==send.BOOT and nor.status_test()==2 and mode==send.APP:
            self.active=nor.reboot_test()
            assert nor.confirm_test()
            self.mode=send.APP
        return self if self.mode==mode else None

    def ctrl_transfer(self,t,cmd,value,index,data,timeout):
        if t==0x40:self.writes+=1
        if self.mode==send.APP:
            if cmd==0x51:
                assert t==0xc0 and value==0x534c
                return b'SOLIS3'+bytes([2+self.active,1,88,0,1,0])
            if cmd==0x55:
                assert t==0xc0 and data==32
                return (a,b)[self.active][:32]
            assert t==0x40 and cmd==0x54 and value==0x3244 and index==88
            assert nor.request_test()
            self.mode=send.BOOT
            self.count=0
            return 0
        assert value==0x3244
        if cmd==0x62:
            assert t==0xc0 and data==32
            return pub
        if cmd==0x60:
            assert t==0xc0 and data==12
            return b'SLB2\1'+bytes([1-self.active,nor.status_test(),0])+self.count.to_bytes(4,'little')
        assert t==0x40 and cmd==0x61 and len(data)==1024
        assert index==self.count
        nor.frame_test(index,data)
        self.count+=1
        return 1024


class TestLoader(unittest.TestCase):
    def setUp(self):
        nor.reset_test(a,len(a),8)

    def feed(self,blob=b):
        for i in range((len(blob)+1023)//1024):
            if not nor.frame_test(i,frame(blob,i)):
                return False
        return True

    def test_progress_and_link_states(self):
        run(*cc,'loader/monitor.c','loader/test/monitor.c','-o',test/'monitor')
        run(test/'monitor')

    def test_rendered_states(self):
        run(sys.executable,'loader/preview.py')

    def test_both_slots_with_host(self):
        for capacity in (8,16):
            nor.reset_test(a,len(a),capacity)
            cable=Cable()
            with patch.object(send,'find',cable.find):
                for target,blob in ((1,b),(0,a)):
                    slot=send.verify_image(blob,hashlib.sha256(blob).hexdigest(),pub)
                    self.assertEqual(slot,target)
                    before=cable.writes
                    send.update('000000000001',blob,target,True,pub)
                    self.assertEqual(cable.writes,before)
                    send.update('000000000001',blob,target,False,pub)
                    self.assertEqual(nor.phase_test(),0)
                    self.assertEqual(nor.reboot_test(),target)
                    with self.assertRaises(ValueError):
                        send.update('000000000001',blob,target,False,pub)

    def test_reject_wrong_signer_before_first_frame(self):
        cable=Cable()
        cable.mode=send.BOOT
        self.assertTrue(nor.request_test())
        with self.assertRaisesRegex(ValueError, 'key mismatch'):
            send.transfer(cable,b,1,bytes(32))
        self.assertEqual(cable.writes,0)

    def test_developer_vectors_and_entry(self):
        import json, struct, subprocess
        inputs=json.loads((OUT/'A/inputs.json').read_text())
        prefix=inputs['cc'][:-3]
        for target in ('A','B'):
            entry=subprocess.check_output([prefix+'objdump','-d',
                '--disassemble=firmware_upgrade_trigger',OUT/target/'app.elf'],text=True)
            self.assertIn('<developer_request>',entry)
            self.assertNotIn('flash_sector_erase',entry)
            self.assertNotIn('flash_unlock',entry)
            for name in ('bg_selector','usb_upgrade'):
                calls=subprocess.check_output([prefix+'objdump','-r',OUT/target/(name+'.c.o')],text=True)
                self.assertIn('firmware_upgrade_trigger',calls)
            self.assertNotIn(struct.pack('<I',0x0839e000),(OUT/target/'app.bin').read_bytes())
        v=struct.unpack_from('<131I',(OUT/'boot.bin').read_bytes())
        self.assertEqual({i for i,x in enumerate(v) if x and x!=v[2]}, {0,1,15,83})

    def test_factory_preflight_is_opt_in(self):
        sys.path.insert(0,str(ROOT.parent/'tools/pd300'))
        import flash
        from tempfile import TemporaryDirectory
        from pathlib import Path
        bl=(OUT/'boot.bin').read_bytes().ljust(0x20000,b'\xff')
        with TemporaryDirectory() as tmp:
            path=Path(tmp)/'offline.bl2'
            for binary in (a,b,bl+b,bl+a[:-4],bl+a):
                digest=hashlib.sha256(binary).hexdigest()
                path.write_bytes(binary)
                with self.assertRaises(ValueError):
                    flash.firmware(path,digest)
                if binary==bl+a:
                    self.assertEqual(flash.firmware(path,digest,True),binary)
                else:
                    with self.assertRaises(ValueError):
                        flash.firmware(path,digest,True)

    def test_no_legacy_fallback(self):
        for issue in range(1,7):
            self.setUp()
            nor.disturb(issue)
            self.assertFalse(nor.request_test())
            self.assertEqual(nor.mutations(),0)

    def test_wrong_slot_size_and_sequence(self):
        for offset,data in ((0,a),(1,b),(0,b[:76]+b'\xff'*4+b[80:]),(0,b'\0'*1024)):
            self.setUp()
            self.assertTrue(nor.request_test())
            self.assertFalse(nor.frame_test(offset,frame(data,0)))
            self.assertEqual(nor.reboot_test(),0)
        self.assertTrue(nor.request_test())
        self.assertTrue(nor.frame_test(0,frame(b,0)))
        self.assertFalse(nor.frame_test(0,frame(b,0)))
        self.assertEqual(nor.reboot_test(),0)

    def test_tampering(self):
        for i in (0,2048,len(b)-1):
            corrupted=b[:i]+bytes([b[i]^1])+b[i+1:]
            self.assertTrue(nor.request_test())
            self.assertFalse(self.feed(corrupted))
            self.assertEqual(nor.reboot_test(),0)
        self.assertTrue(nor.request_test())
        self.assertTrue(self.feed())
        nor.disturb(7)
        self.assertEqual(nor.reboot_test(),0)

    def test_abort_and_trial_reset(self):
        self.assertTrue(nor.request_test())
        for i in range(120):self.assertTrue(nor.frame_test(i,frame(b,i)))
        self.assertEqual(nor.reboot_test(),0)
        self.assertTrue(nor.request_test())
        self.assertTrue(self.feed())
        self.assertEqual(nor.phase_test(),2)
        self.assertEqual(nor.reboot_test(),1)
        self.assertEqual(nor.phase_test(),3)
        self.assertFalse(nor.request_test())
        self.assertEqual(nor.reboot_test(),0)
        self.assertEqual(nor.phase_test(),0)

    def test_torn_commit(self):
        for n in range(28):
            self.setUp()
            self.assertTrue(nor.request_test())
            nor.cut_test(n)
            self.assertFalse(self.feed())
            nor.cut_test(-1)
            self.assertEqual(nor.reboot_test(),0)
            self.assertEqual(nor.phase_test(),0)
            self.assertTrue(nor.request_test())

    def test_no_trial_without_durable_rollback(self):
        self.assertTrue(nor.request_test())
        self.assertTrue(self.feed())
        nor.cut_test(20)
        self.assertEqual(nor.reboot_test(),0)

    def test_failed_confirmation(self):
        self.assertTrue(nor.request_test())
        self.assertTrue(self.feed())
        self.assertEqual(nor.reboot_test(),1)
        nor.cut_test(26)
        self.assertFalse(nor.confirm_test())
        nor.cut_test(-1)
        self.assertEqual(nor.reboot_test(),0)


if __name__=='__main__':unittest.main(verbosity=2)
