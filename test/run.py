#!/usr/bin/env python3
"""End-to-end test: host tool -> firmware in simavr -> virtual EPROM.
usage: run.py <sim binary> [chip ...]"""
import atexit, contextlib, io, os, random, subprocess, sys, tempfile
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "../host"))
import yayaep

ELF = os.path.join(os.path.dirname(__file__), "../firmware/yayaep.elf")
CHIPS = "2716 2732 2764 27C64 27C128 27C256 27C512 27C010 27C020 27C040 27C080 28C16 28C64 28C256".split()
SIM = sys.argv[1]


def session(chip, img, d):
    flag = os.path.join(d, "vpp")
    p = subprocess.Popen([SIM, ELF, chip, img, flag], stdout=subprocess.PIPE, text=True)
    atexit.register(p.kill)
    port = next(ln.strip() for ln in p.stdout if ln.startswith("/dev/"))

    def ask(msg):
        import time
        if "verin" in msg: open(flag, "w").close()
        else: os.path.exists(flag) and os.remove(flag)
        time.sleep(0.4)
    yayaep.ask = ask
    return p, lambda *a: yayaep.main(["-p", port, *a])


def fails_with(text, y, *a):
    """The command must fail, and for the expected reason."""
    e = io.StringIO()
    with contextlib.redirect_stderr(e):
        rc = y(*a)
    return rc == 1 and text in e.getvalue()


fails = 0
def check(name, cond):
    global fails
    fails += not cond
    print(("ok   " if cond else "FAIL ") + name, flush=True)


with tempfile.TemporaryDirectory() as d:
    f = lambda n: os.path.join(d, n)
    p, y = session("none", f("x"), d)
    check("empty socket detected", fails_with("cip algilanamadi", y, "blank", "27C256") and p.poll() is None)
    p.kill()
    for chip in sys.argv[2:] or CHIPS:
        img = f(chip); p, y = session(chip, img, d)
        size = 1 << [11,12,13,13,14,15,16,17,18,19,20,11,13,15][CHIPS.index(chip)]
        r = random.Random(chip)
        # sparse bytes hitting every address line, plus a dense block
        want = bytearray(b"\xff" * size)
        for i in range(size.bit_length() - 1): want[1 << i] = r.randrange(255)
        want[-1] = 0x3C; want[0:64] = r.randbytes(64)
        open(f("w.bin"), "wb").write(want)
        yayaep.save(f("w.hex"), bytes(want))
        big = size > 0x20000        # full dumps are slow in simulation
        if big:
            pr = yayaep.Programmer(y.__closure__[0].cell_contents); pr.select(chip); pr.contact()
            pr.program({a: v for a, v in enumerate(want) if v != 255}); pr.s.close()
            import time; time.sleep(.3)
            check(chip + " write", open(img, "rb").read() == want)
        else:
            check(chip + " write+verify", y("write", chip, f("w.hex")) == 0)
            check(chip + " read", y("read", chip, f("r.bin")) == 0 and open(f("r.bin"), "rb").read() == want)
            if chip[1] == "7": check(chip + " refuses non-blank", fails_with("not blank at", y, "write", chip, f("w.bin")))
        check(chip + " no electrical violation", p.poll() is None)
        p.kill()
sys.exit(bool(fails))
