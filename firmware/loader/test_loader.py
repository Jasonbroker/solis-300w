"""Offline end-to-end tests. Only the USB transport and physical memories are mocked."""
import ctypes as ct
import hashlib
import os
import sys
import unittest
from pathlib import Path
from unittest.mock import patch
from build_loader import ROOT, OUT, run, crypto
import send
import enter

os.chdir(ROOT)
if not __debug__: raise RuntimeError('Requires asserts')
mono=crypto()
control = '--v022-control' in sys.argv
boot = OUT/'boot.bin'
if control:
    # Simulate both directions with the control pair and installed P02.
    # The first-A manifest below is an isolated test fixture only.
    import build_loader
    index=sys.argv.index('--v022-control')
    boot=Path(sys.argv[index+1])/'boot.bin'
    del sys.argv[index:index+2]
    OUT=Path('build/v022-control')
    pub=(OUT/'signer.pub').read_bytes()
    assert len(pub)==32 and pub in boot.read_bytes()
    build_loader.OUT=OUT
    build_loader.first_manifest((OUT/'slot-A.sdev').read_bytes())
    (OUT/'signer.h').write_text('static const unsigned char signer[32]={'+','.join(map(str,pub))+'};\n')
test=OUT/'tests'
test.mkdir(exist_ok=True)
cc=['clang','-std=c11','-O2','-fPIC','-Wall','-Wextra','-Werror','-Iloader/test','-Iloader',
    '-I'+str(mono),'-I'+str(mono/'optional'),'-I'+str(OUT)]
run(*cc,'-DSOLIS_DEV_SLOT=1','-Ddeveloper_storage_ready=storage_b','-Ddeveloper_request=request_b','-Ddeveloper_confirm=confirm_b',
    '-DNOR_TEST','-Dreset_scan=reset_scan_b','-Ddeveloper_switch=switch_b',
    '-Dstate_save=save_b','-Dstate_load=load_b','-c','loader/state.c','-o',test/'b.o')
lib=test/'sim.so'
run(*cc,'-DSOLIS_DEV_SLOT=0','-DNOR_TEST','-Dstate_save=save_a','-Dstate_load=load_a',
    '-c','loader/state.c','-o',test/'a.o')
run(*cc,'-DBL2_FIRST_A','-shared','loader/state.c','loader/receiver.c','loader/test/nor.c',
    mono/'monocypher.c',mono/'optional/monocypher-ed25519.c',test/'a.o',test/'b.o','-o',lib)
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
        self.first=False
        self.ready=True
        self.selected=None
        self.capable=True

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
                return b'SOLIS3'+bytes([2+self.active,int(self.ready),88,0,1,0])
            if cmd==0x55:
                assert t==0xc0 and data==32
                return (a,b)[self.active][:32]
            assert t==0x40 and cmd==0x54 and value==0x3244 and index==88
            assert nor.request_test()
            self.mode=send.BOOT
            self.selected=None
            self.count=0
            return 0
        assert value==0x3244
        if cmd==0x64:
            assert self.first and t==0xc0 and data==32
            return a[:32]
        if cmd==0x62:
            assert t==0xc0 and data==32
            return pub
        if cmd==0x60:
            assert t==0xc0 and data==12
            if self.first:
                return b'SLB2\1'+bytes([0,nor.status_test(),0])+self.count.to_bytes(2,'little')+bytes([1,1])
            target=self.selected if self.selected is not None else self.active^1
            flags=(128 | self.active<<5 | (64 if self.selected is not None else 0)) if self.capable else 0
            return b'SLB2\1'+bytes([target,nor.status_test(),0])+self.count.to_bytes(2,'little')+bytes([0,flags])
        if cmd==0x65:
            assert t==0x40 and index in (0x5300,0x5301) and data is None
            assert self.capable and self.selected is None and not self.count
            self.selected=index&1
            assert nor.select_test(self.selected)
            return 0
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

    def test_key(self):
        run(*cc,'loader/test/startup_key.c','-o',test/'key')
        run(test/'key')

    def test_enter_only(self):
        cable=Cable()
        with patch.object(send,'find',cable.find):
            enter.enter('000000000001',True)
            self.assertEqual(cable.writes,0)
            cable.ready=False
            with self.assertRaisesRegex(ValueError,'Busy'):
                enter.enter('000000000001',False)
            self.assertEqual(cable.writes,0)
            cable.ready=True
            enter.enter('000000000001',False)
            self.assertEqual((cable.mode,cable.writes,cable.count),(send.BOOT,1,0))
            self.assertEqual(nor.blocks_test(),0)
            with self.assertRaisesRegex(ValueError,'running Next BL'):
                enter.enter('000000000001',False)
            self.assertEqual(cable.writes,1)

    def test_first_a_host(self):
        cable=Cable()
        cable.first=True
        cable.mode=send.BOOT
        self.assertTrue(nor.first_test())
        with patch.object(send,'find',cable.find):
            with self.assertRaises(ValueError):send.update('000000000001',a,0,False,pub)
            with self.assertRaises(ValueError):send.update('000000000001',b,1,False,pub,True)
            with self.assertRaises(ValueError):send.update('000000000001',b,0,False,pub,True)
            send.update('000000000001',a,0,True,pub,True)
            self.assertEqual(cable.writes,0)
            send.update('000000000001',a,0,False,pub,True)
            self.assertEqual(nor.blocks_test(),(len(a)+1023)//1024)
            self.assertEqual(nor.reboot_test(),0)
            self.assertFalse(nor.first_test())
            self.assertTrue(nor.request_test())
            self.assertTrue(self.feed())
            self.assertEqual(nor.reboot_test(),1)

    def test_provision_guard(self):
        for n in (1,2,4,5,6):
            self.setUp()
            nor.disturb(n)
            self.assertFalse(nor.first_test())
        for n in (0,15,16,(len(a)-1)//1024):
            self.setUp()
            self.assertTrue(nor.first_test())
            bad=bytearray(a)
            bad[n*1024]^=1
            self.assertFalse(self.feed(bytes(bad)))
            self.assertEqual(nor.blocks_test(),n//16*16)
            self.assertEqual(nor.mutations(),0)
        self.setUp()
        self.assertTrue(nor.first_test())
        self.assertFalse(self.feed(b))
        self.assertEqual(nor.blocks_test(),0)

    def test_progress_and_link_states(self):
        run(*cc,'loader/monitor.c','loader/test/monitor.c','-o',test/'monitor')
        run(test/'monitor')

    def test_rendered_states(self):
        run(sys.executable,'loader/preview.py')

    def test_stable_slot_protected(self):
        cable=Cable()
        cable.active=1
        with patch.object(send,'find',cable.find):
            for check in (True,False):
                with self.assertRaisesRegex(ValueError,'reserved'):
                    send.update('000000000001',a,0,check,pub)
                with self.assertRaisesRegex(ValueError,'only accepts slot A'):
                    send.update('000000000001',b,1,check,pub,verified_stable=True)
                with self.assertRaisesRegex(ValueError,'active slot'):
                    send.update('000000000001',b,1,check,pub)
        self.assertEqual(cable.writes,0)

    def install_pair(self):
        self.assertTrue(nor.request_test())
        self.assertTrue(self.feed())
        self.assertEqual(nor.reboot_test(),1)
        self.assertTrue(nor.confirm_test())

    def test_switch_without_transfer(self):
        self.assertFalse(nor.developer_switch())
        self.install_pair()
        writes=nor.blocks_test()
        for dest in (0,1,0,1):
            switch=nor.developer_switch if dest else nor.switch_b
            wrong=nor.switch_b if dest else nor.developer_switch
            self.assertFalse(wrong())
            self.assertTrue(switch())
            self.assertFalse(switch())
            self.assertEqual(nor.phase_test(),2)
            self.assertEqual(nor.reboot_test(),dest)
            self.assertEqual(nor.phase_test(),3)
            self.assertFalse(wrong())
            self.assertTrue(nor.confirm_test())
            self.assertEqual(nor.reboot_test(),dest)
            self.assertEqual(nor.blocks_test(),writes)

    def test_switch_rejection_and_rollback(self):
        self.install_pair()
        self.assertTrue(nor.switch_b())
        self.assertEqual(nor.reboot_test(),0)
        self.assertEqual(nor.reboot_test(),1)  # no confirmation
        nor.disturb(7)
        self.assertTrue(nor.switch_b())
        self.assertEqual(nor.reboot_test(),1)  # signed payload changed
        for fault in (1,2,3,4,8,9):
            self.setUp()
            self.install_pair()
            before=nor.mutations()
            nor.disturb(fault)
            self.assertFalse(nor.switch_b())
            self.assertEqual(nor.mutations(),before)

    def test_switch_torn_request(self):
        for cut in range(28):
            self.setUp()
            self.install_pair()
            nor.cut_test(cut)
            self.assertFalse(nor.switch_b())
            nor.cut_test(-1)
            self.assertEqual(nor.reboot_test(),1)

    def test_direct_usb_target(self):
        self.install_pair()
        cable=Cable()
        cable.active=1
        with patch.object(send,'find',cable.find):
            for dest,blob in ((1,b),(0,a),(0,a),(1,b)):
                kw=dict(target='AB'[dest],verified_stable=not dest)
                before=cable.writes
                send.update('000000000001',blob,dest,True,pub,**kw)
                self.assertEqual(cable.writes,before)
                with patch.object(send.time,'sleep') as delay:
                    send.update('000000000001',blob,dest,False,pub,frame_gap_ms=2,**kw)
                    gaps = [call for call in delay.call_args_list if call.args == (0.002,)]
                    self.assertEqual(len(gaps), (len(blob)-1)//send.FRAME)
                self.assertEqual(cable.active,dest)
                self.assertEqual(nor.phase_test(),0)

    def test_direct_legacy_and_guards(self):
        cable=Cable()
        self.assertTrue(nor.request_test())
        cable.mode=send.BOOT
        with patch.object(send,'find',cable.find):
            for blob,slot,target in ((a,0,'A'),(b,1,'A')):
                with self.assertRaises(ValueError):
                    send.update('000000000001',blob,slot,False,pub,target=target)
            send.update('000000000001',b,1,True,pub,target='B')
            cable.capable=False
            with self.assertRaises(ValueError):
                send.update('000000000001',b,1,False,pub,target='B')
            self.assertEqual(cable.writes,0)

    def test_rewrite_before_erase(self):
        for fault in ('exit','bad-header','bad-fallback','torn-journal'):
            self.setUp()
            self.install_pair()
            self.assertTrue(nor.request_test())
            writes=nor.mutations()
            blocks=nor.blocks_test()
            self.assertTrue(nor.select_test(1))
            self.assertEqual(nor.mutations(),writes)
            if fault=='bad-fallback':nor.disturb(7)
            if fault=='torn-journal':nor.cut_test(7)
            if fault!='exit':
                self.assertFalse(nor.frame_test(0,frame(a if fault=='bad-header' else b,0)))
            self.assertEqual(nor.blocks_test(),blocks)
            nor.cut_test(-1)
            self.assertEqual(nor.reboot_test(),1)

    def test_rewrite_rollback(self):
        for fault in ('interrupted','bad-signature','unconfirmed'):
            self.setUp()
            self.install_pair()
            self.assertTrue(nor.request_test())
            self.assertTrue(nor.select_test(1))
            if fault=='interrupted':
                self.assertTrue(nor.frame_test(0,frame(b,0)))
                self.assertFalse(nor.select_test(0))
            elif fault=='bad-signature':
                self.assertFalse(self.feed(b[:-1]+bytes([b[-1]^1])))
            else:
                self.assertTrue(self.feed())
                self.assertEqual(nor.reboot_test(),1)
            self.assertEqual(nor.reboot_test(),0)
            self.assertTrue(nor.confirm_test())

    def test_both_slots_with_host(self):
        for capacity in (8,16):
            nor.reset_test(a,len(a),capacity)
            cable=Cable()
            with patch.object(send,'find',cable.find):
                for target,blob in ((1,b),(0,a)):
                    slot=send.verify_image(blob,hashlib.sha256(blob).hexdigest(),pub)
                    self.assertEqual(slot,target)
                    before=cable.writes
                    send.update('000000000001',blob,target,True,pub,verified_stable=target==0)
                    self.assertEqual(cable.writes,before)
                    send.update('000000000001',blob,target,False,pub,verified_stable=target==0)
                    self.assertEqual(nor.phase_test(),0)
                    self.assertEqual(nor.reboot_test(),target)
                    with self.assertRaises(ValueError):
                        send.update('000000000001',blob,target,False,pub,verified_stable=target==0)

    def test_busy_after_boot_still_requires_running_signature(self):
        cable=Cable()
        cable.mode=send.BOOT
        cable.ready=False
        self.assertTrue(nor.request_test())
        # Model an elapsed status timeout, without issuing a new update.
        with patch.object(send,'find',cable.find), patch.object(send.time,'monotonic',side_effect=range(0,999999,21)):
            send.update('000000000001',b,1,False,pub)
            self.assertEqual(cable.active,1)
            self.assertEqual(cable.writes,(len(b)+1023)//1024)
            with self.assertRaisesRegex(ValueError,'Busy'):
                send.update('000000000001',a,0,False,pub,verified_stable=True)

    def test_reject_wrong_signer_before_first_frame(self):
        cable=Cable()
        cable.mode=send.BOOT
        self.assertTrue(nor.request_test())
        with self.assertRaisesRegex(ValueError, 'key mismatch'):
            send.transfer(cable,b,1,bytes(32))
        self.assertEqual(cable.writes,0)

    def test_developer_vectors_and_entry(self):
        import json, struct, subprocess
        prefix='arm-none-eabi-' if control else json.loads((OUT/'A/inputs.json').read_text())['cc'][:-3]
        for target in ('A','B'):
            entry=subprocess.check_output([prefix+'objdump','-d',
                '--disassemble=firmware_upgrade_trigger',OUT/target/'app.elf'],text=True)
            self.assertIn('<developer_request>',entry)
            self.assertNotIn('flash_sector_erase',entry)
            self.assertNotIn('flash_unlock',entry)
            calls=subprocess.check_output([prefix+'objdump','-r',OUT/target/'usb_upgrade.c.o'],text=True)
            self.assertIn('firmware_upgrade_trigger',calls)
            if not control:
                manual=subprocess.check_output([prefix+'objdump','-d','--disassemble=restart_confirm',
                                                OUT/target/'app.elf'],text=True)
                self.assertIn('<developer_request>',manual)
                self.assertIn('<developer_switch>',manual)
                self.assertNotIn('<firmware_upgrade_trigger>',manual)
            self.assertNotIn('factory_bl_restart',entry)
            self.assertNotIn('factory_bl_restart',calls)  # usb_upgrade.c
            code=subprocess.check_output([prefix+'objdump','-d',OUT/target/'app.elf'],text=True)
            owner=None
            callers=[]
            for line in code.splitlines():
                if line.endswith('>:'):
                    owner=line.split('<')[1][:-2]
                if line.endswith('<factory_bl_restart>'):
                    callers.append(owner)
            if control:
                self.assertEqual(callers,[])
                self.assertNotIn(struct.pack('<I',0x0839e000),(OUT/target/'app.bin').read_bytes())
                for bus in (2,3):
                    for fn,wrapped in [(f'I2C{bus}_ReadBytes','i2c_wait_end'),
                                       (f'I2C{bus}_ERR_IRQHandler','i2c_err_irq_handler')]:
                        asm=subprocess.check_output([prefix+'objdump','-d','--disassemble='+fn,
                                                     OUT/target/'app.elf'],text=True)
                        self.assertIn('<__wrap_'+wrapped+'>',asm)
                continue
            self.assertEqual(callers,['restart_confirm'])
            factory=subprocess.check_output([prefix+'objdump','-d',
                '--disassemble=factory_bl_restart',OUT/target/'app.elf'],text=True)
            self.assertIn('0839e000',factory)
            self.assertIn('flash_sector_erase',factory)
            self.assertNotIn('developer_request',factory)
            self.assertEqual((OUT/target/'app.bin').read_bytes().count(struct.pack('<I',0x0839e000)),1)
        self.assertNotIn(struct.pack('<I',0x0839e000),boot.read_bytes())
        v=struct.unpack_from('<131I',boot.read_bytes())
        self.assertEqual({i for i,x in enumerate(v) if x and x!=v[2]}, {0,1,15,83})

    def test_factory_preflight_is_opt_in(self):
        sys.path.insert(0,str(ROOT.parent/'tools/pd300'))
        import flash
        from tempfile import TemporaryDirectory
        from pathlib import Path
        bl=boot.read_bytes().ljust(0x20000,b'\xff')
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

    def test_p02_package_type(self):
        sys.path.insert(0,str(ROOT.parent/'tools/pd300'))
        import flash
        from tempfile import TemporaryDirectory
        from pathlib import Path
        payload=boot.read_bytes()+b'SOLIS-BL2-P02-V7'
        data=payload+hashlib.sha256(payload).digest()
        sha=hashlib.sha256(data).hexdigest()
        with TemporaryDirectory() as tmp:
            p=Path(tmp)/'p02.bin'
            p.write_bytes(data)
            self.assertEqual(flash.firmware(p,sha,loader_bl2=True),data)
            with self.assertRaises(ValueError):flash.firmware(p,sha)
            with self.assertRaises(ValueError):flash.firmware(p,sha,probe_bl2=True)
            bad=data[:-1]+bytes([data[-1]^1])
            p.write_bytes(bad)
            with self.assertRaises(ValueError):flash.firmware(p,hashlib.sha256(bad).hexdigest(),loader_bl2=True)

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
