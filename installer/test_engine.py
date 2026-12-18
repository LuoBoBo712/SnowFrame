# SPDX-License-Identifier: GPL-3.0-only
"""Run against the real esptool writer and a memory-backed ESP stub. No physical I/O."""
import contextlib
import hashlib
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import zlib
import engine as e


class Stub:
    CHIP_NAME = "ESP32-S3"
    IMAGE_CHIP_ID = 9
    BOOTLOADER_FLASH_OFFSET = 0
    WRITE_FLASH_ATTEMPTS = 1
    FLASH_SECTOR_SIZE = 4096
    FLASH_WRITE_SIZE = 16384
    IS_STUB = True
    secure_download_mode = False

    def __init__(self):
        self.data = bytearray(b'\xaa'*e.SIZE)
        self.changes = []

    def flash_id(self): return 0x1840ef
    def get_flash_encryption_enabled(self): return False
    def get_secure_boot_enabled(self): return False
    def get_psram_cap(self): return 1
    def get_chip_revision(self): return 2
    def get_major_chip_version(self): return 0
    def get_encrypted_download_disabled(self): return False
    def flash_set_parameters(self, n): assert n == e.SIZE
    def flash_begin(self, n, start): assert n == 0
    def flash_defl_finish(self, reboot): assert not reboot
    def read_reg(self, addr, timeout): return 0
    def read_flash(self, offset, size): return bytes(self.data[offset:offset+size])
    def flash_md5sum(self, addr, size):
        return hashlib.md5(self.read_flash(addr, size)).hexdigest()

    def erase_region(self, offset, size):
        self.changes.append(offset)
        self.data[offset:offset+size] = b'\xff'*size

    def flash_defl_begin(self, n, compressed, addr):
        self.erase_region(addr, (n+4095)//4096*4096)
        self.dest = addr
        self.decoder = zlib.decompressobj()
        return (compressed+16383)//16384

    def flash_defl_block(self, block, seq, timeout):
        data = self.decoder.decompress(block)
        self.data[self.dest:self.dest+len(data)] = data
        self.dest += len(data)


class TestEngine(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.folder = Path(self.tmp.name)
        self.s = Stub()
        self.images = e.images(Path(__file__).resolve().parents[1]/"dist/payload")

    def apply(self):
        progress = []
        with contextlib.redirect_stdout(e.Meter(progress.append)):
            e.program(self.s, self.images, self.folder, lambda x:None, progress.append, lambda:None)
        self.assertEqual(progress, sorted(progress))

    def test_new_then_repeat_then_upgrade(self):
        before = bytes(self.s.data)
        self.apply()
        self.assertEqual(next(self.folder.glob("*.bin")).read_bytes(), before)
        self.assertEqual(self.s.changes, [e.NVS,e.APP,0,e.TABLE])
        self.assertEqual(self.s.data[0x9000:e.APP],before[0x9000:e.APP])
        self.assertEqual(self.s.data[e.NVS+0x6000:],before[e.NVS+0x6000:])
        self.s.data[e.NVS:e.NVS+8] = b'SETTINGS'
        self.s.changes.clear()
        self.apply()
        self.assertEqual(self.s.changes, [])
        self.s.data[e.APP+1234] ^= 1
        self.apply()
        self.assertEqual(self.s.changes, [e.APP])
        self.assertEqual(self.s.data[e.NVS:e.NVS+8], b'SETTINGS')

    def test_wrong_size(self):
        self.s.flash_id = lambda: 0x1740ef
        with self.assertRaises(ValueError): self.apply()
        self.assertFalse(self.s.changes)

    def test_corrupt_backup(self):
        self.s.flash_md5sum = lambda a,n: "broken"
        with self.assertRaises(ValueError): self.apply()
        self.assertFalse(self.s.changes)

    def test_chip_guards(self):
        e.check_chip(self.s)
        for field, value in dict(CHIP_NAME="ESP32",secure_download_mode=True,
                get_psram_cap=lambda:2,get_secure_boot_enabled=lambda:True,
                get_flash_encryption_enabled=lambda:True).items():
            with patch.object(self.s,field,value), self.assertRaises(ValueError):
                e.check_chip(self.s)

    def test_multiple_devices(self):
        obj = type('Device',(),dict(vid=0x303a,pid=0x1001))
        for result in ([], [obj,obj]):
            with patch.object(e,"comports",return_value=result), self.assertRaises(ValueError):
                e.identity()


if __name__ == "__main__":
    unittest.main()

