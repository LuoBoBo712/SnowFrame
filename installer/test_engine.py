# SPDX-License-Identifier: GPL-3.0-only
"""Run against the real esptool writer and a memory-backed ESP stub. No physical I/O."""
import contextlib
import hashlib
import json
import os
from pathlib import Path
import shutil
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

    def test_other_world_manifest_rejected_before_writing(self):
        source = Path(__file__).resolve().parents[1]/"dist/payload"
        for name in e.FILES.values():
            shutil.copyfile(source/name, self.folder/name)
        manifest = json.loads((source/"sha256.json").read_text("utf8"))
        manifest["W31.BIN"] = hashlib.sha256(b"other landscape").hexdigest()
        (self.folder/"sha256.json").write_text(json.dumps(manifest), "utf8")
        with self.assertRaisesRegex(ValueError, "W31.BIN"):
            e.images(self.folder)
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


class TestSceneExport(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.folder = Path(tmp.name)
        self.destination = self.folder / "export"
        self.destination.mkdir()
        self.source = Path(__file__).resolve().parents[1]/"scenes"
        self.packs = {name:(self.source/name).read_bytes() for name in e.SCENES}
        self.manifest = self.folder/"sha256.json"
        self.manifest.write_text(json.dumps({k:hashlib.sha256(v).hexdigest()
                                             for k, v in self.packs.items()}), "utf8")

    def export(self, progress=None):
        with patch.object(e.serial, "Serial", side_effect=AssertionError("unexpected serial access")):
            return e.export_scenes(self.folder, self.source, self.destination, progress)

    def test_export_repeat(self):
        self.assertEqual(set(e.SCENES), {"GRCLOSE.BIN", "GRWIDE.BIN"} |
                         {f"W{i:02}.BIN" for i in range(4, 32)})
        progress = []
        self.assertEqual(self.export(progress.append), 30)
        self.assertEqual(len(progress), 30)
        self.assertEqual(progress, sorted(progress))
        self.assertEqual(progress[-1], 100)
        self.assertEqual({f.name:f.read_bytes() for f in self.destination.iterdir()}, self.packs)
        with patch.object(e.tempfile, "NamedTemporaryFile", side_effect=AssertionError("rewriting")):
            self.assertEqual(self.export(), 0)

    def test_single_missing_pack(self):
        for name, data in self.packs.items():
            if name != "W31.BIN":
                (self.destination/name).write_bytes(data)
        self.assertEqual(self.export(), 1)
        self.assertEqual({f.name:f.read_bytes() for f in self.destination.iterdir()}, self.packs)

    def test_conflict_prevents_writes(self):
        last = self.destination/"W31.BIN"
        last.write_bytes(b"keep")
        with self.assertRaisesRegex(ValueError, "W31.BIN"):
            self.export()
        self.assertEqual(list(self.destination.iterdir()), [last])
        self.assertEqual(last.read_bytes(), b"keep")

    def test_insufficient_space_prevents_writes(self):
        with patch.object(e.shutil, "disk_usage", return_value=e.SimpleNamespace(free=1000000)), \
             self.assertRaisesRegex(ValueError, "空间不足"):
            self.export()
        self.assertFalse(list(self.destination.iterdir()))

    def test_preexisting_legacy_files_untouched(self):
        original = self.destination/"GGWIDE.BIN"
        original.write_bytes(b"legacy")
        self.assertEqual(self.export(), 30)
        self.assertEqual(original.read_bytes(), b"legacy")

    def test_bad_manifest_prevents_writes(self):
        self.manifest.write_text(json.dumps({k:"0"*64 for k in self.packs}))
        with self.assertRaises(ValueError):
            self.export()
        self.assertFalse(list(self.destination.iterdir()))

    def test_failed_write_leaves_no_pack(self):
        with patch.object(e.os, "fsync", side_effect=OSError("full")), self.assertRaises(OSError):
            self.export()
        self.assertFalse(list(self.destination.iterdir()))

    def test_late_conflict_never_overwrites(self):
        name = "rename" if os.name == "nt" else "link"
        publish = getattr(e.os, name)
        def create_first(tmp, dest):
            Path(dest).write_bytes(b"keep")
            return publish(tmp, dest)
        with patch.object(e.os, name, side_effect=create_first), self.assertRaises(FileExistsError):
            self.export()
        self.assertEqual({f.name:f.read_bytes() for f in self.destination.iterdir()},
                         {"GRCLOSE.BIN": b"keep"})


class TestBoardStatus(unittest.TestCase):
    def receipt(self, wide, meili, close, everest=1, ready=31):
        status = (f"gallery status demo=0 far=0 card={wide} meili=1 meiliCard={meili} "
                  f"namcha=0 namchaCard=2 closeCard={close} everest=0 everestCard={everest} "
                  f"scene=2 ready={ready} checking=0\n").encode("ascii")
        device = ("MOCK", "test")
        with patch.object(e, "identity", return_value=device), patch.object(e.time, "sleep"), \
             patch.object(e.serial, "Serial") as serial:
            port = serial.return_value
            port.readline.side_effect = [
                b"unrelated\n",
                b"gallery status demo=0 far=0 card=1 meili=1 meiliCard=1 namcha=0 namchaCard=2 "
                b"closeCard=1 everest=0 everestCard=1 scene=2 ready=6 checking=25\n",
                status]
            result = e.confirm(device)
            self.assertTrue(port.write.call_count)
            for args, _ in port.write.call_args_list:
                self.assertEqual(args, (b"GGV\n",))
            return result

    def test_no_card(self):
        self.assertIn("导出 TF 场景", self.receipt(2, 1, 2, 2, 1))

    def test_missing_close(self):
        self.assertIn("29 个 TF 场景", self.receipt(1, 1, 2, 1, 30))

    def test_available(self):
        self.assertIn("检测到全部 30 个 TF 场景", self.receipt(1, 1, 1))

    def test_unknown_count(self):
        self.assertIn("核对固件", self.receipt(1, 1, 1, 1, 32))

    def test_bad_card(self):
        self.assertIn("状态异常", self.receipt(3, 1, 1))

    def test_bad_internal(self):
        self.assertIn("内置梅里场景异常", self.receipt(1, 3, 1))


if __name__ == "__main__":
    unittest.main()

