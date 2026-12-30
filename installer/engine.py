# SPDX-License-Identifier: GPL-3.0-only
"""One checked connection from identification through readback. Never erase all."""
import contextlib
import hashlib
import io
import json
import os
import re
import shutil
import tempfile
import time
from pathlib import Path
from types import SimpleNamespace

import serial
from serial.tools.list_ports import comports
from esptool import cmds

VERSION = "0.58"
MARKER = f"SnowFrame Meili {VERSION}-public".encode("ascii")
# Only package the public packs. Never enumerate additional files from a TF card.
SCENES = ("GRCLOSE.BIN", "GRWIDE.BIN", *(f"W{i:02}.BIN" for i in range(4, 32)))
SIZE = 0x1000000
TABLE = 0x8000
APP = 0x110000
NVS = 0x9f0000
TABLE_HASH = "1c8a30406df79212afa0389474010cef22db907f462ce7c6e0174a9537ade00d"
FILES = {0: "bootloader.bin", TABLE: "partitions.bin", APP: "firmware.bin"}


def require(ok, message):
    if not ok:
        raise ValueError(message)


def identity():
    ports = [p for p in comports() if (p.vid, p.pid) == (0x303a, 0x1001)]
    require(ports, "未发现设备。请用 USB 数据线连接主板，关闭占用串口的其他软件。")
    require(len(ports) == 1, "发现多块 ESP 开发板，请只连接目标板。")
    p = ports[0]
    uid = p.serial_number or p.location
    require(uid, "无法确认 USB 设备身份。")
    return p.device, uid


def images(folder):
    manifest = json.loads((folder / "sha256.json").read_text("utf8"))
    data = {a: (folder / f).read_bytes() for a, f in FILES.items()}
    for a, name in FILES.items():
        digest = hashlib.sha256(data[a]).hexdigest()
        require(manifest[name] == digest, "内置固件校验失败，请重新下载。")
        if a == TABLE:
            require(digest == TABLE_HASH, "分区表版本不符。")
            continue
        d = data[a]
        require(56 <= len(d) <= (TABLE if a == 0 else NVS-APP) and
                d[0] == 233 and d[2:4] == b"\x02\x4f" and d[12:14] == b"\x09\x00"
                and d[23] == 1 and hashlib.sha256(d[:-32]).digest() == d[-32:],
                "固件镜像型号、长度或校验码不符。")
    require(MARKER in data[APP], "固件版本不符，请使用 SnowFrame 公开版。")
    for name in SCENES:
        digest = bytes.fromhex(manifest[name])
        require(len(digest) == 32 and digest in data[APP], name + " 与固件版本不匹配。")
    return data


def scenes(folder, source):
    """Verify all public TF packs before creating anything in the export folder."""
    manifest = json.loads((folder / "sha256.json").read_text("utf8"))
    packs = {}
    for name in SCENES:
        data = (source / name).read_bytes()
        require(data and hashlib.sha256(data).hexdigest() == manifest[name],
                name + " 校验失败，请重新下载。")
        packs[name] = data
    return packs


def export_scenes(folder, source, destination, progress=None):
    """Explicit folder export only. Never write through the serial connection."""
    packs = scenes(folder, source)
    require(destination.is_dir(), "请选择已有的文件夹或读卡器中的 TF 卡根目录。")
    pending = []
    for name, data in packs.items():
        path = destination / name
        if os.path.lexists(path):
            require(not path.is_symlink() and path.is_file() and
                    path.stat().st_size == len(data) and path.read_bytes() == data,
                    name + " 已存在且内容不同，已保留原文件。请先备份并移走它，或另选空目录。")
        else:
            pending.append((path, data))
    if pending:
        needed = sum(len(data) for _, data in pending)
        require(shutil.disk_usage(destination).free >= needed,
                f"可用空间不足，待导出的场景需要至少 {(needed + 999999)//1000000} MB。")
    for index, (path, data) in enumerate(pending, 1):
        # Verify before publishing the file. Windows rename refuses an existing
        # destination, including one created after the conflict check above.
        with tempfile.NamedTemporaryFile(dir=destination, prefix="sf-", suffix=".tmp",
                                         delete=False) as staging:
            tmp = Path(staging.name)
            try:
                staging.write(data)
                staging.flush()
                os.fsync(staging.fileno())
                staging.close()
                require(tmp.read_bytes() == data, "导出校验失败，请检查剩余空间和读卡器。")
                if os.name == "nt":
                    tmp.rename(path)
                else:
                    os.link(tmp, path)
                require(path.read_bytes() == data, path.name + " 写入后校验失败。")
            finally:
                staging.close()
                tmp.unlink(missing_ok=True)
        if progress:
            progress(100 * index / len(pending))
    return len(pending)


class Meter(io.StringIO):
    def __init__(self, progress):
        super().__init__()
        self.progress = progress
        self.last = -1

    def write(self, s):
        match = re.search(r"Writing at .*?\((\d+)\s*%", s)
        if match and int(match[1]) > self.last:
            self.last = int(match[1])
            self.progress(40 + .48*self.last)
        return len(s)


def check_chip(rom):
    require(rom.CHIP_NAME == 'ESP32-S3', '型号不符，需要 ESP32-S3。')
    require(not rom.secure_download_mode and not rom.get_secure_boot_enabled() and
            not rom.get_flash_encryption_enabled(), "检测到安全启动或加密保护，已停止。")
    require(rom.get_psram_cap() == 1, "需要板载 8 MB PSRAM 的 S3R8。")


def backup(esp, folder, progress):
    folder.mkdir(parents=True, exist_ok=True)
    name = time.strftime("pre-snowframe-%Y%m%d-%H%M%S")
    tmp = folder / (name+".partial")
    final = tmp.with_suffix(".bin")
    require(not final.exists(), "备份已存在，请稍后重试。")
    with tmp.open("xb") as fp:
        for i in range(0, SIZE, 0x100000):
            data = esp.read_flash(i, 0x100000)
            require(len(data) == 0x100000, "备份读取不完整。")
            fp.write(data)
            progress(5 + 30*(i+len(data))/SIZE)
        fp.flush()
        os.fsync(fp.fileno())
    disk = tmp.read_bytes()
    require(len(disk) == SIZE and hashlib.md5(disk).hexdigest() == esp.flash_md5sum(0, SIZE),
            "原固件备份校验失败，已停止。")
    tmp.rename(final)
    final.with_suffix(".sha256").write_text(hashlib.sha256(disk).hexdigest()+"  "+final.name+"\n", "ascii")
    return final


def program(esp, data, folder, log, progress, check):
    require(cmds.detect_flash_size(esp) == "16MB", "需要 16 MB Flash。")
    esp.flash_set_parameters(SIZE)
    progress(5)
    table = esp.read_flash(TABLE, len(data[TABLE]))
    boot = esp.read_flash(0, 32)
    # Only retain a working SnowFrame layout. Validate bootloader bytes or rebuild the boot chain.
    layout = table == data[TABLE]
    known = layout and boot == data[0][:32] and esp.read_flash(0, len(data[0])) == data[0]
    if not known:
        log("正在备份原系统，完成校验后才会写入…")
        path = backup(esp, folder, progress)
        log("本地备份已校验  " + str(path))
    else:
        log("已识别雪山分区和引导程序，保留本机设置。")
    changed = esp.flash_md5sum(APP, len(data[APP])) != hashlib.md5(data[APP]).hexdigest()
    if not layout:
        check()
        esp.erase_region(NVS, 0x6000)
        require(esp.read_flash(NVS, 0x6000) == b"\xff"*0x6000, "新设置区初始化失败。")
    order = ([APP] if changed else []) + ([] if known else [0, TABLE])
    if order:
        check()
        log("正在写入，请勿断电或拔线。")
        streams = []
        for a in order:
            buf = io.BytesIO(data[a])
            buf.name = FILES[a]
            streams.append((a, buf))
        args = SimpleNamespace(addr_filename=streams, chip="esp32s3", flash_size="keep",
                               flash_freq="keep", flash_mode="keep", erase_all=False,
                               force=False, encrypt=False, encrypt_files=None, no_stub=False,
                               ignore_flash_encryption_efuse_setting=False, compress=True, no_compress=False)
        cmds.write_flash(esp, args)
    else:
        log("已是相同版本，跳过 Flash 写入。")
    progress(89)
    log("正在复核引导、分区表和应用…")
    for a, d in data.items():
        require(esp.flash_md5sum(a, len(d)) == hashlib.md5(d).hexdigest(),
                FILES[a] + " 写后校验失败，请保持连接并重试。")
    log("固件校验通过，正在重启。")


def deploy(device, folder, backups, log, progress):
    data = images(folder)
    def check():
        require(identity() == device, "USB 设备已变化，停止安装。")
    check()
    progress(2)
    log("检查芯片、Flash 和安全配置…")
    with contextlib.redirect_stdout(Meter(progress)):
        rom = cmds.detect_chip(port=device[0], baud=115200, connect_attempts=4)
        try:
            check_chip(rom)
            check()
            stub = rom.run_stub()
            stub.WRITE_FLASH_ATTEMPTS = 1
            stub.change_baud(921600)
            program(stub, data, backups, log, progress, check)
            stub.hard_reset()
        finally:
            rom._port.close()
    progress(94)


STATUS = re.compile(rb"gallery status demo=\d far=\d card=([0-3]) meili=\d meiliCard=([0-3])"
                    rb"(?: [a-zA-Z]+=\d)* closeCard=([0-3]) everest=\d everestCard=([0-3])"
                    rb" scene=\d+ ready=(\d+) checking=(\d+)\b")


def confirm(device):
    """Read the boot receipt only. TF assets are checked again at scene load."""
    end = time.monotonic()+23
    state = None
    time.sleep(2)
    while time.monotonic() < end:
        try:
            try:
                match = identity()
            except ValueError:
                time.sleep(.4)
                continue
            require(match == device, "设备已变化，无法确认启动。")
            port = serial.Serial(None, baudrate=115200, timeout=.25, write_timeout=1)
            port.rts = port.dtr = False
            port.port = device[0]
            with port:
                next_poll = 0
                while time.monotonic() < end:
                    if time.monotonic() >= next_poll:
                        port.write(b"GGV\n")
                        next_poll = time.monotonic()+1
                    row = STATUS.search(port.readline())
                    if not row:
                        continue
                    state = tuple(map(int, row.groups()))
                    wide, meili, close, first, ready, checking = state
                    if checking or 0 in (wide, meili, close, first):
                        continue
                    if meili != 1:
                        return "画框已启动，内置梅里场景异常。请核对版本与画面。"
                    if 3 in (wide, close, first):
                        return "梅里雪山已启动。部分 TF 场景文件大小或读取状态异常，请先备份再检查。"
                    if not 1 <= ready <= len(SCENES) + 1:
                        return "梅里雪山已启动。请核对固件和 TF 场景版本。"
                    count = ready - 1  # Meili is on the board.
                    if count == len(SCENES):
                        return f"梅里雪山已启动，检测到全部 {count} 个 TF 场景。左滑可切换，加载时会校验文件。"
                    return (f"梅里雪山已启动，检测到 {count} 个 TF 场景。"
                            "如需补齐，可用读卡器和「导出 TF 场景」添加。")
        except serial.SerialException:
            time.sleep(.5)
    if state:
        return "画框已启动，TF 卡状态仍待确认。请查看左滑菜单。"
    return "固件校验通过，未收到启动回执。请检查画面或按复位键重启。"
