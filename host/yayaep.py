#!/usr/bin/env python3
"""YAYAEP host tool: read / write / verify parallel EPROMs over serial."""
import argparse
import re
import sys

import serial

VOLTS = {"2716": "25 V", "2732": "25 V (2732A: 21 V)", "2764": "21 V (2764A: 12.5 V)",
         "27128": "21 V (27128A: 12.5 V)", "27256": "12.5 V", "27512": "12.5 V"}


class Error(Exception):
    pass


def ask(msg):
    input(f"\n>>> {msg}\n    ENTER'a basin... ")


def progress(done, total, what):
    if sys.stderr.isatty():
        end = "\n" if done >= total else ""
        print(f"\r{what}: {done * 100 // total:3d}% ({done}/{total})", end=end, file=sys.stderr)


def record(addr, rtype, data=b""):
    b = bytes([len(data), addr >> 8 & 255, addr & 255, rtype]) + data
    return ":" + (b + bytes([-sum(b) & 255])).hex().upper()


def parse_hex(lines):
    """Intel HEX -> {address: byte}"""
    mem, base = {}, 0
    for no, ln in enumerate(lines, 1):
        ln = ln.strip()
        if not ln:
            continue
        try:
            if ln[0] != ":":
                raise ValueError
            b = bytes.fromhex(ln[1:])
            if len(b) < 5 or len(b) != b[0] + 5 or sum(b) & 255:
                raise ValueError
        except ValueError:
            raise Error(f"bozuk HEX kaydi, satir {no}: {ln[:60]}")
        off, t, d = b[1] << 8 | b[2], b[3], b[4:-1]
        if t == 0:
            for i, v in enumerate(d):
                mem[base + off + i] = v
        elif t == 1:
            break
        elif t == 2:
            base = int.from_bytes(d, "big") << 4
        elif t == 4:
            base = int.from_bytes(d, "big") << 16
    return mem


def is_hex(path):
    return path.lower().endswith((".hex", ".ihx", ".ihex"))


def load(path, offset):
    if is_hex(path):
        with open(path, encoding="ascii", errors="replace") as f:
            mem = parse_hex(f)
    else:
        with open(path, "rb") as f:
            mem = dict(enumerate(f.read()))
    mem = {a + offset: v for a, v in mem.items()}
    if not mem:
        raise Error("dosya bos")
    if min(mem) < 0:
        raise Error("offset sonucu adres negatif")
    return mem


def save(path, data):
    if not is_hex(path):
        with open(path, "wb") as f:
            f.write(data)
        return
    with open(path, "w", encoding="ascii") as f:
        for a in range(0, len(data), 32):
            if a and not a & 0xFFFF:
                f.write(record(0, 4, (a >> 16).to_bytes(2, "big")) + "\n")
            f.write(record(a & 0xFFFF, 0, data[a:a + 32]) + "\n")
        f.write(record(0, 1) + "\n")


class Programmer:
    def __init__(self, port):
        self.s = serial.Serial(port, 115200, timeout=2)
        self.s.write(b"\r")
        self.s.timeout = 0.3
        while self.s.readline():        # drop banner / leftovers
            pass
        if not any("YAYAEP" in x for x in self.cmd("I", 3)):
            raise Error("cihaz YAYAEP degil")

    def cmd(self, text, timeout=5, on_line=None):
        self.s.timeout = timeout
        self.s.write(text.encode() + b"\r")
        out = []
        while True:
            raw = self.s.readline()
            if not raw.endswith(b"\n"):
                raise Error(f"cevap yok (komut: {text[:20]})")
            ln = raw.decode("ascii", "replace").strip()
            if ln == "OK":
                return out
            if ln.startswith("ERR"):
                raise Error(f"{ln[4:]} (komut: {text[:20]})")
            if ln:
                out.append(ln)
                if on_line:
                    on_line(ln)

    def select(self, chip):
        st = self.cmd("T " + chip)[-1]
        self.chip = st.split()[0]
        self.size = int(re.search(r"size=(\w+)", st)[1], 16)
        self.vpp = int(re.search(r"vpp=(\d+)", st)[1])
        self.eeprom = self.chip.startswith("28")
        return st

    def contact(self):
        try:
            self.cmd("K")
        except Error as e:
            raise Error(f"sokette cip algilanamadi: {e}")

    def read(self, what="Okuma"):
        n = 0

        def tick(ln):
            nonlocal n
            if ln[7:9] == "00":
                n += int(ln[1:3], 16)
                if not n & 0x3FF:
                    progress(n, self.size, what)
        mem = parse_hex(self.cmd("R", on_line=tick))
        if len(mem) != self.size:
            raise Error(f"eksik okuma: {len(mem)}/{self.size}")
        return bytes(mem[a] for a in range(self.size))

    def program(self, mem):
        chunks = {}
        for a, v in mem.items():
            chunks.setdefault(a & ~31, {})[a] = v
        self.cmd("P")
        try:
            if self.vpp:
                v = VOLTS.get(self.chip, "12.75 V (veri sayfasina bakin)")
                ask(f"VPP'yi ZIF pin {self.vpp}'e verin: {v}")
            bank = 0
            for i, base in enumerate(sorted(chunks), 1):
                c = chunks[base]
                if self.eeprom or any(v != 0xFF for v in c.values()):
                    if base >> 16 != bank:
                        bank = base >> 16
                        self.cmd(record(0, 4, bank.to_bytes(2, "big")))
                    # split at gaps so that untouched bytes stay untouched
                    run = []
                    for a in range(base, base + 33):
                        if a in c:
                            run.append(c[a])
                        elif run:
                            s = a - len(run)
                            self.cmd(record(s & 0xFFFF, 0, bytes(run)), 30)
                            run = []
                progress(i, len(chunks), "Yazma (blok)")
        finally:
            if self.vpp:
                ask(f"VPP'yi ZIF pin {self.vpp}'den AYIRIN, normal konuma alin")
            self.cmd("Q", 60)


def compare(data, mem):
    bad = [a for a in sorted(mem) if data[a] != mem[a]]
    for a in bad[:10]:
        print(f"  {a:05X}: beklenen {mem[a]:02X}, okunan {data[a]:02X}")
    if bad:
        raise Error(f"dogrulama hatasi: {len(bad)} bayt farkli")
    print(f"Dogrulandi: {len(mem)} bayt")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("-p", "--port", default="/dev/ttyUSB0")
    sub = ap.add_subparsers(dest="op", required=True)
    sub.add_parser("list", help="desteklenen cipler")
    t = sub.add_parser("test", help="kablo testi (SOKET BOS, VPP YOK)")
    t.add_argument("pin", type=int)
    t.add_argument("level", type=int, choices=(0, 1))
    sub.add_parser("off", help="tum hatlari birak")
    for name in ("read", "write", "verify", "blank", "crc", "unlock"):
        q = sub.add_parser(name)
        q.add_argument("chip")
        if name in ("read", "write", "verify"):
            q.add_argument("file", help=".hex/.ihx Intel HEX, digerleri binary")
        if name in ("write", "verify"):
            q.add_argument("--offset", type=lambda x: int(x, 0), default=0)
        if name == "write":
            q.add_argument("--pulse", help="darbe us,adet; orn. 100,25")
            q.add_argument("--no-blank", action="store_true", help="bosluk kontrolunu atla")
    o = ap.parse_args(argv)

    p = None
    try:
        mem = load(o.file, o.offset) if o.op in ("write", "verify") else None
        p = Programmer(o.port)
        if o.op == "list":
            for x in p.cmd("L"):
                n, s = x.split()
                print(f"{n:8} {int(s, 16) // 1024:5} KB")
            return 0
        if o.op == "test":
            p.cmd(f"X {o.pin} {o.level}")
            print(f"ZIF pin {o.pin} = {o.level}, diger sinyal pinleri = {1 - o.level}")
            return 0
        if o.op == "off":
            p.cmd("Z")
            return 0
        print(p.select(o.chip))
        if mem and max(mem) >= p.size:
            raise Error(f"dosya cipe sigmiyor (son adres {max(mem):X})")
        p.contact()
        if o.op == "read":
            save(o.file, p.read())
            print(f"{p.size} bayt -> {o.file}")
        elif o.op == "blank":
            p.cmd("B", 120)
            print("Cip bos")
        elif o.op == "crc":
            print(*p.cmd("C", 120))
        elif o.op == "unlock":
            p.cmd("U")
            print("Yazma korumasi kaldirma dizisi gonderildi")
        elif o.op == "verify":
            compare(p.read("Dogrulama"), mem)
        elif o.op == "write":
            if o.pulse:
                p.cmd("W " + o.pulse.replace(",", " "))
            if not p.eeprom and not o.no_blank:
                p.cmd("B", 120)
            p.program(mem)
            compare(p.read("Dogrulama"), mem)
    except (Error, OSError) as e:
        print(f"HATA: {e}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        print("\nIptal edildi", file=sys.stderr)
        return 130
    finally:
        # drop chip power and all lines, except while a wire test is on
        if p and o.op != "test":
            try:
                p.s.reset_input_buffer()
                p.cmd("Z")
            except (Error, OSError):
                pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
