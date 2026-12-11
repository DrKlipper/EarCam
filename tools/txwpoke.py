#!/usr/bin/env python3
"""EarCam: explore the camera's pins through the debugger, without flashing anything.

The CPU is halted and the watchdog stopped, but there is NO peripheral reset: the power latch stays on,
so no button has to be held, and the sensor clock keeps running. On this otoscope the latch is PA3
(PWR_LED, the green LED), not WIFI_PWR_EN (PA2) of the reference schematic: the camera stayed powered
with PA2, PC4 and PC5 cleared and only switched off once PA3 was cleared too. The stock firmware always
switches PA2, PA3, PC4 and PC5 together.
The flash is never touched. Pin map from Taixin's reference schematic "Ear_Pick_Video_SW_KEY" V1.1
(2023-09-26); GPIO registers from sdk/driver/gpio/hggpio_v4_hw.h (OpenTXW81X).

  tools/poke gpio                       show GPIOA/B/C registers and the mode of every pin
  tools/poke blink                      blink blue LED (PA0) and LED ring regulator (PA11)
  tools/poke leds                       switch LED candidates by key: 1 PA0, 2 PA2, 3 PA11, 4 PC4, 5 PC5
  tools/poke buttons [SECONDS]          watch all inputs and report changes (press the buttons)
  tools/poke i2c [--bus cam|gs] [ADDR ...]   scan the I2C buses (camera sensor PC2/PC3, g-sensor PA4/PA5)
  tools/poke i2cread BUS ADDR REG [N]   read N registers; BUS is cam or gs, ADDR is the 7-bit address
  tools/poke off                        switch the camera off (clears PA0, PA2, PA3, PC4, PC5 like the stock firmware)

Afterwards the CPU stays halted and the camera stays on; 'tools/poke off' switches it off.
"""
import argparse, os, sys, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from txwprog import Prog, PORT_DEFAULT  # noqa: E402

GPIO = {"A": 0x40020A00, "B": 0x40020B00, "C": 0x40020C00}
MODE, OTYPE, PUPL, PUPH, PUDL, PUDH = 0x00, 0x04, 0x10, 0x14, 0x18, 0x1C
IDAT, ODAT, AFRL, AFRH, TGL, AIOEN, IEEN, IOFUNCOUT = 0x20, 0x24, 0x30, 0x34, 0x38, 0x50, 0x70, 0x74
PULL = {0: "", 1: "100k", 2: "4.7k"}   # 4 bits per pin in PUPL/PUPH (pull-up) and PUDL/PUDH (pull-down)
WDT_KEY = 0x40015004
SYS_KEY = (0x40020000, 0x3fac87e4)
NAMES = {
    ("A", 0): "blue LEDs on the board (WIFI_LED)", ("A", 1): "BAT_ADC", ("A", 2): "WIFI_PWR_EN in the schematic, no visible effect",
    ("A", 3): "PWR_LED: green LED AND power latch", ("A", 4): "SCL1 (g-sensor)", ("A", 5): "SDA1 (g-sensor)",
    ("A", 6): "PWR_KEY_DET in the schematic, unused by the stock firmware", ("A", 7): "CHAGE_EN (charging)",
    ("A", 8): "USB_DET",
    ("A", 9): "TMS (debug)", ("A", 10): "TCLK (debug)", ("A", 11): "LED_PWR_EN in the schematic, no visible effect",
    ("A", 13): "both buttons (power key, pressed = 1)", ("A", 14): "read by the stock firmware (charge status?)",
    ("C", 2): "DVP_SCLK (sensor I2C)", ("C", 3): "DVP_SDA (sensor I2C)", ("C", 4): "LED ring: on only if PC4 AND PC5 = 1",
    ("C", 5): "LED ring: on only if PC4 AND PC5 = 1",
    ("C", 6): "UART_TX / USB DP", ("C", 7): "UART_RX / USB DM", ("C", 8): "INT (g-sensor)",
}
BUSES = {"cam": ("C", 2, 3), "gs": ("A", 4, 5)}   # port, SCL pin, SDA pin
NEVER_TOUCH = {("A", 3), ("A", 9), ("A", 10)}   # power latch and debug lines (PA2/PC4/PC5: camera stays on)
LED_KEYS = [("1", "A", 0, "blue LEDs on the board"), ("2", "A", 2, "WIFI_PWR_EN in the schematic (no effect)"),
            ("3", "A", 11, "LED_PWR_EN in the schematic (no effect)"), ("4", "C", 4, "LED ring, with PC5"),
            ("5", "C", 5, "LED ring, with PC4")]


class Cam:
    def __init__(self, port):
        self.pr = Prog(port)
        hid = self.pr.hid()
        print(f"HID=0x{hid:08x}")
        if hid in (0x00000000, 0xffffffff):
            self.release()
            sys.exit("No answer from the camera. Switch it on, wait 5 s and try again.")
        if not self.pr.debug():
            sys.exit("could not halt the CPU (debug mode)")
        self.wr(WDT_KEY, 0xaaaa)          # stop the watchdog right away, it keeps counting while halted
        self.wr(WDT_KEY, 0xdddd)
        self.wr(*SYS_KEY)                 # unlock SYSCTRL-protected registers (as sysctrl_unlock() does)

    def rd(self, addr):
        s = self.pr.cmd(f"!mrd 0x{addr:08x} 1", f"{addr:08x}")
        return int(s.split(":")[1].split()[0], 16)

    def wr(self, addr, val):
        self.pr.cmd(f"!mwr 0x{addr:08x} 0x{val & 0xffffffff:x}", "[j] [")

    def release(self):
        self.pr.cmd("!jrel", "[j]")


    def make_gpio(self, port, pin, output):
        """Plain GPIO: no analog function, no peripheral signal from the IO matrix, input buffer on."""
        assert (port, pin) not in NEVER_TOUCH
        b = GPIO[port]
        a = b + IOFUNCOUT + 4 * (pin >> 2)
        sh = 8 * (pin & 3)
        v = self.rd(a)
        if (v >> sh) & 0xff:
            self.wr(a, v & ~(0xff << sh))
        self.wr(b + AIOEN, self.rd(b + AIOEN) & ~(1 << pin))
        self.wr(b + IEEN, self.rd(b + IEEN) | (1 << pin))
        mode = self.rd(b + MODE)
        want = (mode & ~(3 << 2 * pin)) | ((1 if output else 0) << 2 * pin)
        if want != mode:
            self.wr(b + MODE, want)

    def set_pull(self, port, pin, up_level=0, down_level=0):
        """Internal pull resistors as hggpio_v4_set_pull(): level 0 none, 1 = 100k, 2 = 4.7k."""
        b = GPIO[port]
        up, down = (PUPL, PUDL) if pin < 8 else (PUPH, PUDH)
        sh = (pin & 7) * 4
        for reg, lvl in ((up, up_level), (down, down_level)):
            v = self.rd(b + reg)
            want = (v & ~(0xf << sh)) | (lvl << sh)
            if want != v:
                self.wr(b + reg, want)


def power_off(cam):
    """Switch the camera off like the stock firmware does, then check that it really is off.

    The stock firmware (power-on routine at 0x1800499e) sets PA2, PC4, PC5 and PA3 to 1 once the button
    has been held long enough; its power-off path ("auto close pwr", 0x18005f78) clears PA0, PA2, PC4, PC5
    and PA3. PA3 is the one that matters on this board. USB power keeps the camera on regardless.

    The check comes only after the lines have been released for a while: while the programmer drives the
    debug lines high, they feed the halted chip through its protection diodes and it keeps answering.
    """
    for port, pin in (("A", 0), ("A", 2), ("C", 4), ("C", 5), ("A", 3)):
        b = GPIO[port]
        cam.wr(b + ODAT, cam.rd(b + ODAT) & ~(1 << pin))
    cam.release()
    print("PA0, PA2, PC4, PC5 and PA3 cleared, lines released. Do NOT press the button yet.", flush=True)
    t0 = time.time()
    for waited in (20, 40, 60, 90):
        print(f"  waiting until {waited} s ...", flush=True)
        time.sleep(max(0.0, t0 + waited - time.time()))
        cam.pr.cmd("!jinit", "[j] init")
        hid = cam.pr.hid()
        cam.release()
        if hid in (0x00000000, 0xffffffff):
            print("The camera is off. Switch it on by holding the button until the LEDs blink.")
            return
    print(f"The camera still answers after 90 s (HID=0x{hid:08x}): USB plugged in or a button held?\n"
          "Unplug the camera's USB cable and retry, or disconnect the battery briefly.")


def show(cam):
    for p, base in GPIO.items():
        r = {n: cam.rd(base + o) for n, o in (("MODE", MODE), ("IDAT", IDAT), ("ODAT", ODAT), ("IEEN", IEEN),
                                               ("AFRL", AFRL), ("AFRH", AFRH), ("AIOEN", AIOEN), ("OTYPE", OTYPE),
                                               ("PUPL", PUPL), ("PUPH", PUPH), ("PUDL", PUDL), ("PUDH", PUDH))}
        iof = [cam.rd(base + IOFUNCOUT + 4 * i) for i in range(4)]
        print(f"GPIO{p} @0x{base:08x}: " + " ".join(f"{k}={v:08x}" for k, v in r.items())
              + " IOFUNCOUT=" + " ".join(f"{x:08x}" for x in iof))
        for pin in range(16):
            m = (r["MODE"] >> 2 * pin) & 3
            af = ((r["AFRL"] if pin < 8 else r["AFRH"]) >> 4 * (pin % 8)) & 0xf
            fo = (iof[pin >> 2] >> 8 * (pin & 3)) & 0xff
            extra = f" af={af}" if m == 2 else (f" iomap-out={fo}" if fo else "")
            sh = (pin & 7) * 4
            pu = PULL.get((r["PUPL" if pin < 8 else "PUPH"] >> sh) & 0xf, "?")
            pd = PULL.get((r["PUDL" if pin < 8 else "PUDH"] >> sh) & 0xf, "?")
            pull = (f" pu={pu}" if pu else "") + (f" pd={pd}" if pd else "") + (" od" if r["OTYPE"] >> pin & 1 else "")
            print(f"  P{p}{pin:<2} {['in', 'out', 'af', 'analog'][m]:<6} in={(r['IDAT'] >> pin) & 1} "
                  f"out={(r['ODAT'] >> pin) & 1} ie={(r['IEEN'] >> pin) & 1}{extra:<14}{pull:<14} {NAMES.get((p, pin), '')}")


def blink(cam, n=4):
    for p, pin, label in (("A", 0, "blue LED"), ("A", 11, "LED ring regulator enable")):
        b = GPIO[p]
        cam.make_gpio(p, pin, output=True)
        print(f"{label} (P{p}{pin}): toggling {n}x ...", flush=True)
        for _ in range(2 * n):              # an even number of toggles ends in the starting state
            cam.wr(b + TGL, 1 << pin)
            time.sleep(0.35)


def leds(cam):
    """Toggle the LED candidates by key press and show their state; restores them when leaving."""
    import termios, tty
    if not sys.stdin.isatty():
        sys.exit("'leds' needs an interactive terminal")
    saved = {}
    for _, p, pin, _ in LED_KEYS:
        b = GPIO[p]
        saved[(p, pin)] = ((cam.rd(b + MODE) >> 2 * pin) & 3, (cam.rd(b + ODAT) >> pin) & 1)
        if saved[(p, pin)][0] != 1:                 # not an output yet (PA11 after the stock firmware's boot)
            cam.make_gpio(p, pin, output=True)
    print("Press 1-5 to toggle a pin, q to quit (if nothing happens, press Enter after the key).\n"
          "PA3 (green LED = power latch) is left alone.")
    for k, p, pin, label in LED_KEYS:
        print(f"  {k}  P{p}{pin:<3}{label}")
    fd = sys.stdin.fileno()
    old = termios.tcgetattr(fd)
    try:
        tty.setcbreak(fd)
        quit_ = False
        while not quit_:
            odat = {p: cam.rd(GPIO[p] + ODAT) for p in ("A", "C")}
            print("\r  " + "   ".join(f"{k} P{p}{pin}={'ON ' if odat[p] >> pin & 1 else 'off'}"
                                     for k, p, pin, _ in LED_KEYS) + " ", end="", flush=True)
            # os.read instead of sys.stdin.read(1): no Python-side buffering, and it also works in
            # terminals that only pass the input on after Enter (several keys arrive at once then)
            for ch in os.read(fd, 64).decode(errors="ignore"):
                if ch in "qQ\x1b":
                    quit_ = True
                    break
                for k, p, pin, _ in LED_KEYS:
                    if ch == k:
                        b = GPIO[p]
                        cam.wr(b + ODAT, cam.rd(b + ODAT) ^ (1 << pin))
    finally:
        termios.tcsetattr(fd, termios.TCSADRAIN, old)
        print()
        for (p, pin), (mode, out) in saved.items():
            b = GPIO[p]
            cam.wr(b + ODAT, (cam.rd(b + ODAT) & ~(1 << pin)) | (out << pin))
            if mode != 1:
                cam.wr(b + MODE, (cam.rd(b + MODE) & ~(3 << 2 * pin)) | (mode << 2 * pin))
        print("Pins restored to their previous state.")


def buttons(cam, secs):
    def sample():
        return {p: cam.rd(b + IDAT) for p, b in GPIO.items()}
    print("Calibrating for 3 s, please do NOT press anything ...", flush=True)
    noisy = {p: 0 for p in GPIO}
    prev = sample()
    t0 = time.time()
    while time.time() - t0 < 3:
        cur = sample()
        for p in GPIO:
            noisy[p] |= cur[p] ^ prev[p]
        prev = cur
    for p in GPIO:
        if noisy[p]:
            print(f"  ignoring pins that change on their own on port {p}: "
                  + ", ".join(f"P{p}{i}" for i in range(16) if noisy[p] >> i & 1))
    print(f"Now press each button a few times (and plug/unplug USB) within {secs} s ...", flush=True)
    t0 = time.time()
    while time.time() - t0 < secs:
        cur = sample()
        for p in GPIO:
            ch = (cur[p] ^ prev[p]) & ~noisy[p]
            for pin in range(16):
                if ch >> pin & 1:
                    print(f"  {time.time() - t0:5.1f} s  P{p}{pin} -> {(cur[p] >> pin) & 1}   {NAMES.get((p, pin), '')}",
                          flush=True)
        prev = cur
    print("done")


class BitI2C:
    """I2C master by switching pins between 'driven low' (output, ODAT=0) and 'released' (input)."""

    def __init__(self, cam, bus):
        p, self.scl, self.sda = BUSES[bus]
        self.cam, self.b = cam, GPIO[p]
        for pin in (self.scl, self.sda):
            cam.make_gpio(p, pin, output=False)
            cam.set_pull(p, pin, up_level=2)   # the schematic has no external pull-ups: use the internal 4.7k
        cam.wr(self.b + ODAT, cam.rd(self.b + ODAT) & ~((1 << self.scl) | (1 << self.sda)))
        self.base_mode = cam.rd(self.b + MODE) & ~((3 << 2 * self.scl) | (3 << 2 * self.sda))
        self.cur = None
        self.set(False, False)

    def set(self, scl_low, sda_low):
        v = self.base_mode | ((1 << 2 * self.scl) if scl_low else 0) | ((1 << 2 * self.sda) if sda_low else 0)
        if v != self.cur:
            self.cam.wr(self.b + MODE, v)
            self.cur = v

    def levels(self):
        v = self.cam.rd(self.b + IDAT)
        return (v >> self.scl) & 1, (v >> self.sda) & 1

    def start(self):
        self.set(False, False); self.set(False, True); self.set(True, True)

    def stop(self):
        self.set(True, True); self.set(False, True); self.set(False, False)

    def wbyte(self, x):
        for i in range(7, -1, -1):
            low = not ((x >> i) & 1)
            self.set(True, low); self.set(False, low); self.set(True, low)
        self.set(True, False); self.set(False, False)
        ack = not ((self.cam.rd(self.b + IDAT) >> self.sda) & 1)
        self.set(True, False)
        return ack

    def rbyte(self, ack):
        x = 0
        for _ in range(8):
            self.set(True, False); self.set(False, False)
            x = (x << 1) | ((self.cam.rd(self.b + IDAT) >> self.sda) & 1)
            self.set(True, False)
        self.set(True, ack); self.set(False, ack); self.set(True, ack)
        self.set(True, False)
        return x


def scan(cam, bus, addrs=None):
    i2c = BitI2C(cam, bus)
    scl, sda = i2c.levels()
    p, cl, da = BUSES[bus]
    print(f"bus {bus} (SCL P{p}{cl}, SDA P{p}{da}): idle levels SCL={scl} SDA={sda}", flush=True)
    if not (scl and sda):
        print("  a line is low while released: no pull-up or held by a device, scan skipped")
        return []
    found = []
    addrs = addrs or range(0x08, 0x78)
    t0 = time.time()
    for a in addrs:
        print(f"\r  probing 0x{a:02x} ({time.time() - t0:4.0f} s) ", end="", flush=True)
        i2c.start()
        ok = i2c.wbyte(a << 1)
        i2c.stop()
        if ok:
            found.append(a)
            print(f"\r  0x{a:02x} answers (8-bit 0x{a << 1:02x})       ", flush=True)
    print(f"\rbus {bus}: {len(found)} device(s)" + (": " + ", ".join(f"0x{a:02x}" for a in found) if found else "")
          + f"  ({time.time() - t0:.0f} s)")
    return found


def readregs(cam, bus, addr, reg, n):
    i2c = BitI2C(cam, bus)
    for k in range(n):
        r = (reg + k) & 0xff
        i2c.start(); a1 = i2c.wbyte(addr << 1); a2 = i2c.wbyte(r); i2c.stop()
        i2c.start(); a3 = i2c.wbyte((addr << 1) | 1); v = i2c.rbyte(ack=False); i2c.stop()
        print(f"  0x{addr:02x} reg 0x{r:02x} = 0x{v:02x}" + ("" if a1 and a2 and a3 else "   (no ACK)"), flush=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", default=PORT_DEFAULT)
    sub = ap.add_subparsers(dest="op", required=True)
    sub.add_parser("gpio"); sub.add_parser("blink"); sub.add_parser("leds"); sub.add_parser("off")
    s = sub.add_parser("i2c"); s.add_argument("--bus", choices=sorted(BUSES))
    s.add_argument("addrs", nargs="*", type=lambda x: int(x, 0), help="7-bit addresses to probe (default: all)")
    b = sub.add_parser("buttons"); b.add_argument("secs", nargs="?", type=float, default=20)
    r = sub.add_parser("i2cread"); r.add_argument("bus", choices=sorted(BUSES))
    r.add_argument("addr", type=lambda x: int(x, 0)); r.add_argument("reg", type=lambda x: int(x, 0))
    r.add_argument("n", nargs="?", type=int, default=1)
    a = ap.parse_args()

    cam = Cam(a.port)
    try:
        if a.op == "gpio":
            show(cam)
        elif a.op == "blink":
            blink(cam)
        elif a.op == "leds":
            leds(cam)
        elif a.op == "buttons":
            buttons(cam, a.secs)
        elif a.op == "i2c":
            for bus in ([a.bus] if a.bus else ["cam", "gs"]):
                scan(cam, bus, a.addrs)
        elif a.op == "i2cread":
            readregs(cam, a.bus, a.addr, a.reg, a.n)
        elif a.op == "off":
            power_off(cam)
    finally:
        cam.release()
    if a.op != "off":
        print("\nNote: the camera's CPU stays halted and its power button does nothing now. To restart it:\n"
              "run 'tools/poke off' (unplug the camera's own USB cable first, if one is connected), then switch it on again.")


if __name__ == "__main__":
    main()
