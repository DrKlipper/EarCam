#!/usr/bin/env python3
# EarCam: copy of txw81x-jtag2-esp32c3/tools/txwprog.py (github.com/DIGIALLL/txw81x-jtag2-esp32c3, MIT).
# Changed: RTS/DTR order when opening the port (see Prog.__init__), path to the flash algorithm,
# option --taixin-init (preparation like T-Head's DebugServer, see main()), and all messages
# translated from Russian to English. Called via tools/txw.
"""txwprog: dump/flash the SPI flash of a TXW81x through a DIY JTAG2 programmer on an ESP32-C3.

Programmer: firmware fw/txw-prog (HCK=GPIO7, HDA=GPIO5 with the current wiring).
Flash algorithm: Taixin_TXW81X_FLASH_ALGORITHM.elf (from openshwprojects/FlashTools),
loaded into camera RAM at 0x20000000; its functions are called and return to a bkpt.

Examples:
  python txwprog.py --port COM11 id
  python txwprog.py --port COM11 dump backup.bin --size 0x100000
"""
import argparse, os, struct, sys, time
import serial
from elftools.elf.elffile import ELFFile

# The flash algorithm is not part of the repository: download Taixin_TXW81X_FLASH_ALGORITHM.elf
# from github.com/openshwprojects/FlashTools and save it as extern/flashalgo/txw81x_algo.elf (setup.sh does this)
ALGO_DEFAULT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "extern", "flashalgo", "txw81x_algo.elf")
PORT_DEFAULT = os.environ.get("TXW_PORT", "COM11")
BKPT_ADDR = 0x20003000
SCRATCH = 0x20003010


class Prog:
    def __init__(self, port, hck=7, hda=5, verbose=False):
        self.p = serial.Serial(port, 115200, timeout=0.05)
        # EarCam: release RTS first, then DTR. Linux raises both when opening the port; releasing DTR first
        # briefly gives RTS=1/DTR=0, which resets the C3 (USB-Serial-JTAG) into the ROM download mode,
        # and the programmer firmware no longer answers.
        self.p.rts = False
        self.p.dtr = False
        self.v = verbose
        time.sleep(0.5)
        self.p.read(1 << 20)
        self.cmd("!log 0", "[j] log")
        self.cmd(f"!jpins {hck} {hda} 3", "[j] HCK")
        self.cmd("!jinit", "[j] init")
        self.cmd("!jspeed 0", "[j] halfUs")
        self.cmd("!jnop 0", "[j] nop")

    def cmd(self, c, expect="[j]", timeout=30.0):
        self.p.write((c + "\n").encode())
        buf = b""
        t0 = time.time()
        while time.time() - t0 < timeout:
            buf += self.p.read(4096)
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                s = line.decode("utf-8", "replace").strip()
                if s.startswith(expect):
                    if self.v:
                        print("  <", s[:160])
                    return s
                if self.v or True:
                    self.last_other = s
        raise TimeoutError(f"{c[:30]} | tail: {buf[:60]!r}…{buf[-40:]!r} len={len(buf)} | other: {getattr(self, 'last_other', '')[:60]!r}")

    def hid(self):
        return int(self.cmd("!hid", "[j] HID").split("HID=")[1].split()[0], 16)

    def debug(self):
        s = self.cmd("!dbg", "[j] debug")
        return "debug=1" in s

    def wblk(self, addr, words):
        for i in range(0, len(words), 16):
            chunk = words[i:i + 16]
            h = "".join(f"{w:08x}" for w in chunk)
            for attempt in range(4):
                s = self.cmd(f"!wblk 0x{addr + 4 * i:08x} {h}", "[j] wblk")
                if "bad=0" in s:
                    break
            else:
                raise IOError(f"write mismatch @0x{addr + 4 * i:08x}: {s}")

    def wblkf(self, addr, words):
        """Fast write to camera RAM: 64 words per command, XOR mask + checksum, the programmer reads back itself."""
        for i in range(0, len(words), 64):
            chunk = words[i:i + 64]
            h = "".join(f"{(w ^ (0x9E3779B9 * (k + 1))) & 0xffffffff:08x}" for k, w in enumerate(chunk))
            sm = sum(chunk) & 0xffffffff
            for attempt in range(6):
                try:
                    s = self.cmd(f"!wblkf 0x{addr + 4 * i:08x} {h} s{sm:08x}", "[j] wblkf", timeout=6)
                except TimeoutError:
                    self.p.write(b"\n"); time.sleep(0.2); self.p.read(1 << 20)
                    continue
                if " bad=0" in s:
                    break
            else:
                raise IOError(f"wblkf mismatch @0x{addr + 4 * i:08x}")

    def rblk(self, addr, nwords):
        out = []
        for i in range(0, nwords, 256):
            n = min(256, nwords - i)
            s = self.cmd(f"!rblk 0x{addr + 4 * i:08x} {n}", "[j] rblk")
            h = s.split()[-1]
            out += [int(h[k:k + 8], 16) for k in range(0, len(h), 8)]
        return out

    def rblkf(self, addr, nwords):
        out = []
        for i in range(0, nwords, 64):
            n = min(64, nwords - i)
            for _ in range(6):
                try:
                    s = self.cmd(f"!rblkf 0x{addr + 4 * i:08x} {n}", "[j] rblkf", timeout=4)
                except TimeoutError:
                    self.timeouts = getattr(self, "timeouts", 0) + 1
                    self.p.write(b"\n"); time.sleep(0.2); self.p.read(1 << 20)
                    continue
                if " ERR " in s:
                    continue
                parts = s.split()
                h, sm = parts[-2], parts[-1]
                if len(h) != 8 * n or not sm.startswith("s"):
                    continue
                ws = [int(h[k:k + 8], 16) ^ ((0x9E3779B9 * (k // 8 + 1)) & 0xffffffff) for k in range(0, len(h), 8)]
                if (sum(ws) & 0xffffffff) != int(sm[1:], 16):
                    continue
                out += ws
                break
            else:
                raise IOError(f"rblkf 0x{addr + 4 * i:08x} unreadable")
        return out

    def rblk_checked(self, addr, nwords):
        a = self.rblkf(addr, nwords)
        for _ in range(4):
            b = self.rblkf(addr, nwords)
            if a == b:
                return a, True
            a = b
        return a, False

    def call(self, fn, a0=0, a1=0, a2=0, timeout=3000):
        s = self.cmd(f"!call 0x{fn:08x} 0x{a0:x} 0x{a1:x} 0x{a2:x} {timeout}", "[j] call", timeout=timeout / 1000 + 10)
        r0 = int(s.split("r0=")[1].split()[0], 16)
        if self.v:
            print(" ", s)
        return r0, s


def load_algo(pr, path):
    f = ELFFile(open(path, "rb"))
    syms = {s.name: s["st_value"] for s in f.get_section_by_name(".symtab").iter_symbols() if s.name}
    for seg in f.iter_segments():
        if seg["p_type"] != "PT_LOAD":
            continue
        data = seg.data() + b"\0" * (seg["p_memsz"] - seg["p_filesz"])
        data += b"\0" * (-len(data) % 4)
        words = list(struct.unpack(f"<{len(data) // 4}I", data))
        base = seg["p_vaddr"]
        # g_rwBuffer (4 KB) does not need to be zeroed, saves time
        rb, rbn = syms.get("g_rwBuffer"), 4096
        t0 = time.time()
        if rb and base <= rb < base + len(data):
            k0, k1 = (rb - base) // 4, (rb - base + rbn) // 4
            pr.wblk(base, words[:k0])
            pr.wblk(rb + rbn, words[k1:])
        else:
            pr.wblk(base, words)
        print(f"algorithm loaded: 0x{base:08x}..0x{base + len(data):08x} in {time.time() - t0:.1f} s")
    pr.wblk(BKPT_ADDR, [0x00000000])  # bkpt16 bkpt16
    for _ in range(2):                # clear a "remembered" debug request, if any
        pr.call(BKPT_ADDR, timeout=500)
    return syms


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default=PORT_DEFAULT, help="serial port of the programmer (or variable TXW_PORT)")
    ap.add_argument("--algo", default=ALGO_DEFAULT)
    ap.add_argument("--hck", type=int, default=7, help="C3 GPIO for HCK (blue board: 5)")
    ap.add_argument("--hda", type=int, default=5, help="C3 GPIO for HDA (blue board: 7)")
    ap.add_argument("--wdt-off", action="store_true", help="stop the watchdog of the stock firmware")
    ap.add_argument("--taixin-init", action="store_true",
                    help="EarCam: preparation like TXW81X_FLASH_ALGORITHM.init (interrupts off, peripheral reset); keep the power button pressed")
    ap.add_argument("--no-periph-reset", action="store_true",
                    help="EarCam experiment: with --taixin-init, skip the peripheral reset (keeps the power latch). "
                         "Tested on the otoscope: flashInit then crashes (returns to PC=0), so the reset is needed")
    ap.add_argument("-v", action="store_true")
    sub = ap.add_subparsers(dest="op", required=True)
    sub.add_parser("id")
    d = sub.add_parser("dump")
    d.add_argument("out")
    d.add_argument("--addr", type=lambda x: int(x, 0), default=0)
    d.add_argument("--size", type=lambda x: int(x, 0), default=0x100000)
    d.add_argument("--resume", action="store_true")
    w = sub.add_parser("write")
    w.add_argument("image")
    w.add_argument("--addr", type=lambda x: int(x, 0), default=0)
    w.add_argument("--no-chip-erase", action="store_true")
    w.add_argument("--skip-erase", action="store_true", help="do not erase (continuation); blank state is checked per block")
    w.add_argument("--max-blocks", type=int, default=0, help="write at most N non-empty blocks")
    w.add_argument("--start", type=lambda x: int(x, 0), default=0, help="offset in the image to start at")
    w.add_argument("--precheck", action="store_true", help="check that each block is blank before writing")
    w.add_argument("--yes", action="store_true", help="required, otherwise nothing is written")
    a = ap.parse_args()
    if a.op == "write" and not a.yes:
        sys.exit("writing erases the camera flash; add --yes")

    pr = Prog(a.port, hck=a.hck, hda=a.hda, verbose=a.v)
    print(f"HID=0x{pr.hid():08x}")
    if not pr.debug():
        sys.exit("could not halt the CPU (debug mode)")
    if a.wdt_off:
        # WDT TXW81x: CON=0x40015000, KEY=0x40015004; the SDK stops it with KEY 0xAAAA, then 0xDDDD
        print("WDT before:", pr.cmd("!mrd 0x40015000 2", "4001"))
        pr.cmd("!mwr 0x40015004 0xaaaa", "[j] [")
        pr.cmd("!mwr 0x40015004 0xdddd", "[j] [")
        print("WDT after: ", pr.cmd("!mrd 0x40015000 2", "4001"))
    if a.taixin_init:
        # EarCam: the same as the preparation script that T-Head's DebugServer runs before the algorithm
        # (OpenTXW81X, sdk/chip/txw81x/TXW81X_FLASH_ALGORITHM.init). Without this step flashInit crashes
        # on the TXW816 otoscope. The peripheral reset stops DMA, Wi-Fi and the camera interface, but it also
        # resets the GPIO that keeps the power on: keep the power button pressed.
        pr.cmd("!hw 18 0x80000000", "[j] HAD")                       # PSR: interrupts and exceptions off
        print("PSR:", pr.cmd("!hr 18", "[j] HAD"))
        steps = [(0x40020000, 0x3fac87e4)]                            # SYSCTRL->SYS_KEY: make writable
        if not a.no_periph_reset:
            steps += [(0x40020004, 0x00000200),                       # reset peripherals
                      (0x40020008, 0x00000000),
                      (0x40020008, 0x80000000)]
        else:
            print("Peripheral reset skipped (--no-periph-reset)")
        for addr, val in steps:
            pr.cmd(f"!mwr 0x{addr:08x} 0x{val:x}", "[j] [")
        hid_after = pr.hid()
        print("HID afterwards:" if a.no_periph_reset else "Peripherals reset, HID afterwards:", f"0x{hid_after:08x}")
        if hid_after in (0x00000000, 0xffffffff):
            sys.exit("The camera lost power at the peripheral reset. Keep the power button pressed the whole time,\n"
                     "switch the camera on again and retry. Nothing was written to the flash.")
        # EarCam: invalidate the CK803 cache (CACHE_BASE 0xE000F000: CER, CIR, CRCR[0..1]; see
        # csky/csi_core/include/core_803.h, csi_icache_invalid). Without this the first dump blocks
        # contained stale 16-byte lines that the stock firmware had fetched through its XIP mapping
        # (flash offset 0xC00 shows up at CPU address 0x18000000), i.e. data shifted by 0xC00.
        print("Cache CER CIR CRCR0 CRCR1:", pr.cmd("!mrd 0xe000f000 4", "e000"))
        pr.cmd("!mwr 0xe000f004 0x1", "[j] [")                        # CIR: invalidate all
    syms = load_algo(pr, a.algo)
    r, s = pr.call(syms["flashInit"], timeout=3000)
    print(f"flashInit -> 0x{r:08x}  ({s})")
    pr.wblk(SCRATCH, [0])
    r, s = pr.call(syms["flashID"], SCRATCH)
    fid = pr.rblk(SCRATCH, 1)[0]
    print(f"flashID -> r0=0x{r:08x}, ID=0x{fid:08x}")
    if a.op == "id":
        return

    buf = syms["g_rwBuffer"]
    CH = 4096
    if a.op == "write":
        img = open(a.image, "rb").read()
        img += b"\xff" * (-len(img) % CH)
        # Erase in 64 KB blocks (flashErase waits for ready; chipErase returned after 6 ms without erasing)
        erase_end = 0x100000 if not a.no_chip_erase else a.addr + len(img)

        def wait_busy():
            pr.call(syms["spiflash_wait_busy"], timeout=20000)

        def is_blank(off):
            pr.call(syms["flashRead"], buf, off, CH)
            ws, ok = pr.rblk_checked(buf, CH // 4)
            return ok and all(x == 0xffffffff for x in ws)

        # flashErase only ISSUES the command (returns after 2-3 ms): wait for ready and verify
        for eoff in (range(a.addr & ~0xffff, erase_end, 0x10000) if not a.skip_erase else []):
            for attempt in range(4):
                r, s = pr.call(syms["flashErase"], eoff, 0x10000, 0, timeout=20000)
                if r != 0:
                    sys.exit(f"\nerase returned an error @0x{eoff:06x}: {s}")
                wait_busy(); time.sleep(0.4); wait_busy()
                if is_blank(eoff) and is_blank(eoff + 0x10000 - CH):
                    break
                print(f"\n  ! block 0x{eoff:06x} not erased, retrying")
            else:
                sys.exit(f"block 0x{eoff:06x} cannot be erased, not starting to write")
            print(f"\rerase 0x{eoff:06x} ok", end="")
        print()

        def read_flash(off):
            for attempt in range(5):
                try:
                    pr.call(syms["flashRead"], buf, off, CH)
                    ws, ok = pr.rblk_checked(buf, CH // 4)
                    if ok:
                        return struct.pack(f"<{CH // 4}I", *ws)
                except (TimeoutError, IOError):
                    pr.p.write(b"\n"); time.sleep(0.5); pr.p.read(1 << 20)
                    pr.cmd("!jinit", "[j] init")
            raise IOError(f"unreadable 0x{off:06x}")

        # Step by step: blank? -> buffer -> verify buffer -> write -> wait -> read back -> compare
        t0 = time.time()
        nblk = len(img) // CH
        written = 0
        for bi, off in enumerate(range(0, len(img), CH)):
            chunk = img[off:off + CH]
            fa = a.addr + off
            if off < a.start or chunk == b"\xff" * CH:
                continue
            if a.max_blocks and written >= a.max_blocks:
                print(f"\nstopped by --max-blocks; continue with: --skip-erase --start 0x{off:x}")
                return
            written += 1
            if a.precheck:
                pre = read_flash(fa)
                if pre != b"\xff" * CH:
                    sys.exit(f"\nblock 0x{fa:06x}: NOT blank before writing ({CH - pre.count(0xff)} bytes not FF), stopping")
            words = list(struct.unpack(f"<{CH // 4}I", chunk))
            for attempt in range(4):
                pr.wblkf(buf, words)                 # the programmer verified the buffer itself
                if True:
                    break
                print(f"\n  ! 0x{fa:06x}: RAM buffer mismatch, retrying")
            else:
                sys.exit(f"\nblock 0x{fa:06x}: cannot fill the buffer, stopping")
            r, s = pr.call(syms["flashProgram"], fa, buf, CH, timeout=5000)
            if r != 0 or "PC=0x20003000" not in s:
                sys.exit(f"\nblock 0x{fa:06x}: flashProgram returned abnormally: {s}, stopping")
            wait_busy()
            pr.call(syms["flashRead"], buf, fa, CH)
            post = struct.pack(f"<{CH // 4}I", *pr.rblkf(buf, CH // 4))
            if post != chunk:
                post = read_flash(fa)                 # re-check by reading twice
            if post != chunk:
                nd = sum(x != y for x, y in zip(post, chunk))
                sys.exit(f"\nblock 0x{fa:06x}: {nd} bytes differ after writing, stopping")
            el = time.time() - t0
            print(f"\rblock {bi + 1}/{nblk} 0x{fa:06x} ok  {(off + CH) / el / 1024:4.2f} KB/s  remaining ~{(len(img) - off - CH) / ((off + CH) / el) / 60:4.1f} min", end="")
        skipped = f", {nblk - written} blank block(s) only erased" if written < nblk else ""
        print(f"\ndone: {written} block(s) written and verified one by one{skipped}")
        return
        print("\nverifying...")
        bad = 0
        for off in range(0, len(img), CH):
            for attempt in range(5):
                try:
                    r, s = pr.call(syms["flashRead"], buf, a.addr + off, CH)
                    words, ok = pr.rblk_checked(buf, CH // 4)
                    if ok:
                        break
                except (TimeoutError, IOError):
                    pr.p.write(b"\n"); time.sleep(0.5); pr.p.read(1 << 20)
                    pr.cmd("!jinit", "[j] init")
            got = struct.pack(f"<{CH // 4}I", *words)
            if got != img[off:off + CH]:
                bad += 1
                print(f"\n  ! mismatch in block 0x{off:06x}")
            print(f"\rverify 0x{off:06x}  {(off + CH) * 100 // len(img):3d}%", end="")
        print(f"\ndone: wrote {len(img)} bytes, blocks with mismatches: {bad}")
        return
    t0 = time.time()
    import os
    start = a.addr
    mode = "wb"
    if a.resume and os.path.exists(a.out):
        have = os.path.getsize(a.out) // CH * CH
        start = a.addr + have
        mode = "r+b"
        print(f"resuming at 0x{start:06x}")
    with open(a.out, mode) as fo:
        fo.seek(start - a.addr)
        fo.truncate()
        for off in range(start, a.addr + a.size, CH):
            n = min(CH, a.addr + a.size - off)
            for attempt in range(5):
                try:
                    r, s = pr.call(syms["flashRead"], buf, off, n)
                    words, ok = pr.rblk_checked(buf, (n + 3) // 4)
                    if ok:
                        break
                    print(f"\n  ! block 0x{off:06x}: reads differ, retrying")
                except (TimeoutError, IOError) as e:
                    print(f"\n  ! block 0x{off:06x}: {e!s:.40}, re-initialising")
                    pr.p.write(b"\n"); time.sleep(0.5); pr.p.read(1 << 20)
                    pr.cmd("!jinit", "[j] init")
            else:
                raise IOError(f"block 0x{off:06x} unreadable")
            fo.write(struct.pack(f"<{len(words)}I", *words)[:n])
            fo.flush()
            done = off + n - start
            el = time.time() - t0
            print(f"\r0x{off:06x}  {(off + n - a.addr) * 100 // a.size:3d}%  {done / el / 1024:5.1f} KB/s  remaining ~{(a.addr + a.size - off - n) / (done / el) / 60:4.1f} min", end="")
    print(f"\ndone: {a.out}")


if __name__ == "__main__":
    main()
