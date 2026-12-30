#!/usr/bin/env python3
"""Banked dock cartridges (DOCK.md) in ZEsarUX: PicoCart banks and TS-Pico dock
slots. Stock ROM, no other files needed, so CI can run it anywhere.

    python3 tspico/dock_test.py src/zesarux

Makes .dck files whose chunks say which bank and chunk they are, and drives a
headless TS2068 over its remote protocol (ZRCP) with the CPU stopped. For the
TS-Pico, a stand-in for pico_host answers every read of port 0Eh with REPLY.
"""
import os, re, socket, subprocess, sys, tempfile, threading, time

ZX = os.path.abspath(sys.argv[1])
PORT, BRIDGE_PORT = 10124, 20682
WORK = tempfile.mkdtemp(prefix="dock-")
REPLY = 1
fails = 0


def check(name, got, want):
    global fails
    ok = got == want
    fails += not ok
    print(("ok   " if ok else "FAIL ") + name + ("" if ok else f": got {got:02X}, want {want:02X}"))


def dck(name, banks, cut=0, before=b"", rom_only=False):
    """Bank b, chunk n is full of b*16+n; chunk 5 is absent and chunk 6 is RAM."""
    d = before
    for b in range(banks):
        types = [0 if n == 5 else 3 if n == 6 and not rom_only else 2 for n in range(8)]
        d += bytes([b] + types) + b"".join(bytes([b * 16 + n]) * 8192 for n in range(8) if types[n])
    path = os.path.join(WORK, name + ".dck")
    with open(path, "wb") as f:
        f.write(d[:len(d) - cut])
    return path


class Z:
    def __init__(self, *args, **env):
        self.p = subprocess.Popen([ZX, "--machine", "TS2068", "--noconfigfile", "--vo", "null", "--ao", "null",
                                   "--enable-remoteprotocol", "--remoteprotocol-port", str(PORT), *args],
                                  cwd=os.path.dirname(ZX), env=dict(os.environ, **env),
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        t0 = time.time()
        while True:
            try:
                self.s = socket.create_connection(("127.0.0.1", PORT), timeout=5)
                break
            except OSError:
                if time.time() - t0 > 30:
                    raise
                time.sleep(0.3)
        self.cmd("")
        time.sleep(3)
        self.cmd("enter-cpu-step")
        self.dock(255)

    def cmd(self, c):
        self.s.sendall((c + "\n").encode())
        buf, prompt = b"", re.compile(rb"command(@cpu-step)?> ?$")
        while not prompt.search(buf):
            buf += self.s.recv(65536)
        return prompt.sub(b"", buf).decode(errors="replace").strip()

    def port(self, p, v):
        self.cmd(f"write-port {p} {v}")

    def dock(self, chunks):             # page these chunks to the dock
        self.port(255, 0)
        self.port(244, chunks)

    def peek(self, a):
        return int(self.cmd(f"read-memory {a} 1").split()[-1], 16)

    def poke(self, a, v):
        self.cmd(f"write-memory {a} {v}")

    def tpi_dock(self, mem, page):      # SAVE "tpi:dock" CODE mem,page
        self.port(0x0F, 0)
        text = b"tpi:dock"
        frame = [0x42, 0, 0x24, mem, 0, page, 0, 0, 0, 0] + [0x44, len(text), 0, *text, 0]
        for v in frame:
            self.port(0x0E, v)
        self.dock(0)
        for i, v in enumerate([0xDB, 0x0E]):                  # IN A,(0Eh)
            self.poke(0xA000 + i, v)
        self.cmd("set-register PC=A000H")
        self.cmd("cpu-step")
        self.dock(255)

    def end(self):                      # a kill: a normal exit may save a snapshot
        self.p.kill()
        self.p.wait(10)
        self.s.close()


def pico_host(srv):
    conn, _ = srv.accept()
    buf = b""
    while True:
        try:
            got = conn.recv(64)
        except OSError:
            return
        if not got:
            return
        buf += got
        while len(buf) >= 2:
            conn.sendall(bytes([{4: 1, 1: REPLY}.get(buf[0], 0)]))
            buf = buf[2:]


# an EXROM block first: skipped
z = Z(dck("six", 6, before=bytes([254, 2] + [0] * 7) + b"\xEE" * 8192))
check("bank 0 at the start", z.peek(0), 0x00)
z.poke(0xFFFF, 0xB5)
check("B5h selects bank 5", z.peek(0), 0x50)
check("an absent chunk reads FFh", z.peek(0xA000), 0xFF)
z.poke(0xC001, 0x77)
check("a RAM chunk takes a write", z.peek(0xC001), 0x77)
z.poke(0x8000, 1)
check("a ROM chunk doesn't", z.peek(0x8000), 0x54)
z.poke(0x2000, 1)
check("nor does one below 4000h", z.peek(0x2000), 0x51)
z.poke(0xFFFF, 0xB6)
check("no bank 6 to select", z.peek(0), 0x50)
z.poke(0xFFFF, 0x03)
check("other values select nothing", z.peek(0), 0x50)
check("FFFFh isn't stored", z.peek(0xFFFF), 0x57)
z.poke(0xFFFF, 0xB0)
check("back in bank 0", z.peek(0xC001), 0x06)
z.poke(0xFFFF, 0xB5)
check("bank 5 kept its write", z.peek(0xC001), 0x77)
z.dock(0)
z.poke(0xFFFF, 0xB1)
check("with HOME there, FFFFh is RAM", z.peek(0xFFFF), 0xB1)
z.dock(255)
check("and the bank stays", z.peek(0), 0x50)
z.cmd("reset-cpu")
z.cmd("enter-cpu-step")
z.dock(255)
check("a reset leaves the bank", z.peek(0), 0x50)
z.end()

z = Z(dck("ram", 1))
z.poke(0xFFFF, 0xB1)
check("one bank: no register", z.peek(0x2000), 0x01)
z.poke(0xC000, 9)
check("one bank: RAM chunk", z.peek(0xC000), 9)
z.poke(0x8000, 9)
check("one bank: ROM chunk", z.peek(0x8000), 0x04)
z.end()

for name, path in ("seven banks", dck("seven", 7)), ("a short file", dck("short", 3, cut=1)):
    z = Z(path)
    check(name + ": refused", z.peek(0), 0xFF)
    z.end()

srv = socket.socket()
srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind(("127.0.0.1", BRIDGE_PORT))
srv.listen(1)
threading.Thread(target=pico_host, args=(srv,), daemon=True).start()
z = Z(dck("plain", 1, rom_only=True), TSPICO_BRIDGE="tcp:127.0.0.1:%d" % BRIDGE_PORT)
check("a plain cartridge", z.peek(0x2000), 0x01)
z.tpi_dock(1, 2)
check("tpi:dock CODE 1,2: empty SRAM", z.peek(0x2000), 0)
z.poke(0x2000, 0x22)
check("which is RAM", z.peek(0x2000), 0x22)
z.tpi_dock(1, 4)
check("CODE 1,4 is another slot", z.peek(0x2000), 0)
z.tpi_dock(1, 1)
check("CODE 1,1 starts 32 KB in", z.peek(0xA000), 0x22)
REPLY = 5
z.tpi_dock(1, 2)
check("no switch when the firmware says no", z.peek(0xA000), 0x22)
REPLY = 1
z.tpi_dock(2, 0)
check("CODE 2,0 gives the cartridge back", z.peek(0x2000), 0x01)
z.end()

print("PASS" if not fails else f"{fails} FAILED")
sys.exit(1 if fails else 0)
