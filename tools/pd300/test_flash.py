import os
import struct
import tempfile
import unittest
from unittest.mock import patch
from types import SimpleNamespace
import subprocess as sp
import flash as f


class TestDisk(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.NamedTemporaryFile()
        self.addCleanup(tmp.close)
        self.path, self.fd = tmp.name, tmp.fileno()
        tmp.truncate(f.BLOCK * f.COUNT)
        sp.run(['/sbin/newfs_msdos', '-F', '12', '-S', '2048', '-P', '2048',
                '-c', '1', '-s', '2047', '-h', '1', '-u', '32', '-o', '0',
                '-v', 'LBDZ 300W', self.path], check=True)
        boot = os.pread(self.fd, 512, 0)
        self.root = struct.unpack_from('<H', boot, 14)[0] + boot[16]*struct.unpack_from('<H', boot, 22)[0]
        self.first = self.root + (struct.unpack_from('<H', boot, 17)[0]*32+2047)//2048
        self.pos = self.root*2048 + 32
        os.pwrite(self.fd, b'READY   TXT\x20' + bytes(20), self.pos)

    def test_image(self):
        data = (bytes(range(256)) * 3600)[:921068]
        before = os.pread(self.fd, 2048, 0)
        f.transfer(self.fd, f.plan(self.fd, data))
        self.assertEqual(before, os.pread(self.fd, 2048, 0))
        entry = os.pread(self.fd, 32, self.pos + 32)
        self.assertEqual(entry[:11], b'APP     BIN')
        c, size = struct.unpack_from('<HI', entry, 26)
        fat = os.pread(self.fd, 4096, 2048)
        result = bytearray()
        seen = set()
        while c < 0xff8:
            self.assertNotIn(c, seen)
            seen.add(c)
            result.extend(os.pread(self.fd, 2048, (self.first+c-2)*2048))
            bits = int.from_bytes(fat[3*(c//2):3*(c//2)+3], 'little')
            c = (bits >> (12*(c%2))) & 0xfff
        self.assertEqual(result[:size], data)
        with self.assertRaises(ValueError):
            f.plan(self.fd, data)

    def test_v7_blank_mirror(self):
        boot = bytearray(2048)
        struct.pack_into('<HBHBHHBH', boot, 11, 2048, 4, 6, 2, 512, 2047, 248, 1)
        boot[54:62] = b'FAT16   '
        boot[510:512] = bytes.fromhex('55aa')
        os.pwrite(self.fd, boot + bytes(15*2048), 0)
        os.pwrite(self.fd, bytes.fromhex('f8ffffff'), 6*2048)
        os.pwrite(self.fd, b'Ready   TXT ' + bytes(20) + b'LBDZ 300W  ' + bytes([8]), 8*2048)
        writes = f.plan(self.fd, b'abc')
        self.assertEqual([n for n, _ in writes], [8, 20, 6, 7, 8])
        self.assertEqual(writes[2][1], writes[3][1])
        os.pwrite(self.fd, b'X', 7*2048)
        with self.assertRaises(ValueError):
            f.plan(self.fd, b'abc')

    def test_failed(self):
        os.pwrite(self.fd, b'FAILED  TXT', self.pos)
        with self.assertRaises(ValueError):
            f.plan(self.fd, b'abc')

    def test_invalid_boot(self):
        os.pwrite(self.fd, bytes(2), 510)
        with self.assertRaises(ValueError):
            f.plan(self.fd, b'abc')

    def test_short_write(self):
        with patch('os.pwrite', return_value=0) as write:
            with self.assertRaises(ValueError):
                f.transfer(self.fd, f.plan(self.fd, b'abc'))
            self.assertEqual(write.call_count, 1)


class TestUSB(unittest.TestCase):
    def test_probe_identity(self):
        dev={'IOObjectClass':'IOUSBHostDevice','idVendor':0x2e3c,'idProduct':f.APP,
             'USB Product Name':'Solis BL2','USB Serial Number':'A'*12,'bcdDevice':0x0303}
        with patch('flash.plist',return_value=[dev]):
            self.assertEqual(f.detect('A'*12,probe=True),(f.APP,None))
            with self.assertRaises(ValueError): f.detect('A'*12)
            with self.assertRaises(ValueError): f.detect('A'*12,loader=True)
            dev['bcdDevice']=0x0302
            self.assertEqual(f.detect('A'*12,loader=True),(f.APP,None))
            with self.assertRaises(ValueError): f.detect('A'*12,probe=True)
            dev['USB Product Name']='Solis 3 USB'
            with self.assertRaises(ValueError): f.detect('A'*12,loader=True)
            dev['bcdDevice']=0x0301
            self.assertEqual(f.detect('A'*12,loader=True),(f.APP,None))
            with self.assertRaises(ValueError): f.detect('B'*12,loader=True)
            dev['bcdDevice']=0x0300
            with self.assertRaises(ValueError): f.detect('A'*12,loader=True)

    @patch('flash.time.sleep')
    @patch('flash.check',return_value=None)
    @patch('flash.detect',side_effect=[(f.BOOT,'disk7s1'),(f.APP,None)])
    @patch('flash.sp.run')
    def test_probe_does_not_request_reboot(self,run,*unused):
        run.return_value=SimpleNamespace(stdout='Solis BL2  '+ 'A'*12+'\nBL2 P01',stderr='',returncode=0)
        f.run_session(SimpleNamespace(serial='A'*12,bin='mock',sha256='test',check=False,
                                      initial_bl2=False,probe_bl2=True))
        cmds=[call.args[0] for call in run.call_args_list]
        self.assertEqual(cmds[1][-3:],['--probe-bl2','--write','disk7s1'])
        self.assertEqual([cmd[1] for cmd in cmds],['-v','/usr/bin/python3','--status'])

    def test_selection(self):
        device = {'IOObjectClass': 'IOUSBHostDevice', 'idVendor': 0x2e3c, 'idProduct': f.BOOT, 'USB Product Name': 'LBDZ Storage',
                  'USB Serial Number': 'A'*12, 'IORegistryEntryChildren': [{'BSD Name':'disk7s1'}]}
        hub = {'IORegistryEntryChildren': [device, dict(device, IOObjectClass='IOUSBHostInterface')]}
        with patch('flash.plist', return_value=[hub]) as info:
            self.assertEqual(f.detect('A'*12), (f.BOOT, 'disk7s1'))
            with self.assertRaises(ValueError):
                f.detect('B'*12)
            info.return_value = [device, device]
            with self.assertRaises(ValueError):
                f.detect('A'*12)

    @patch('flash.time.sleep')
    @patch('flash.firmware')
    @patch('flash.check', side_effect=['/Volumes/mock', None])
    @patch('flash.detect', side_effect=[(f.APP,None),(f.APP,None),(None,None),
                                       (f.BOOT,None),(f.BOOT,'disk7s1'),(f.APP,None)])
    @patch('flash.sp.run')
    def test_sequence(self, run, *unused):
        run.return_value = SimpleNamespace(stdout='Solis 3 USB  '+ 'A'*12 +'\nReady', stderr='')
        f.run_session(SimpleNamespace(serial='A'*12, bin='mock', sha256='test', check=False, initial_bl2=False))
        commands = [call.args[0] for call in run.call_args_list]
        self.assertEqual([cmd[1] for cmd in commands], ['-v','--enter','unmount','/usr/bin/python3','--status'])
        self.assertEqual(commands[3][-2:], ['--write','disk7s1'])


    @patch('flash.time.sleep')
    @patch('flash.check', return_value=None)
    @patch('flash.detect', side_effect=[(f.BOOT,'disk7s1'),(f.APP,None),(f.APP,None)])
    @patch('flash.sp.run')
    def test_initial_bl2_requires_developer_app(self, run, *unused):
        normal = SimpleNamespace(stdout='Solis 3 USB  '+ 'A'*12 +'\nReady', stderr='')
        dev = SimpleNamespace(stdout='Solis 3 USB  '+ 'A'*12 +'\nBL2 slot A\nReady', stderr='')
        run.side_effect = [None, None, normal, dev]
        f.run_session(SimpleNamespace(serial='A'*12, bin='mock', sha256='test', initial_bl2=True))
        commands = [call.args[0] for call in run.call_args_list]
        self.assertEqual(commands[1][-3:], ['--initial-bl2','--write','disk7s1'])
        self.assertEqual([cmd[1] for cmd in commands[2:]], ['--status','--status'])


if __name__ == '__main__':
    unittest.main()
