#!/usr/bin/env python3
"""Boot the kernel with no display and try it from the outside.

    make check
    python3 scripts/check.py [kernel.elf]

QEMU runs without semihosting, so the kernel can't read or write files here. The
network card is wired to this script, which plays the other machine on the
network. It stops at the first thing that doesn't work and exits with 1.
"""
import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
KERNEL = os.path.join(HERE, "..", "build", "release", "kernel.elf")

OUR_MAC, OUR_IP = bytes.fromhex("020000000001"), bytes([10, 0, 2, 2])
ITS_IP = bytes([10, 0, 2, 15])


class Failed(Exception):
    pass


class Machine:
    """QEMU with its serial port on pipes and its network card on a UDP socket"""

    def __init__(self, kernel):
        self.net = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.net.bind(("127.0.0.1", 0))
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.bind(("127.0.0.1", 0))
            self.card = s.getsockname()
        self.output = b""
        self.started = time.time()
        self.qemu = subprocess.Popen(
            ["qemu-system-aarch64", "-M", "virt", "-cpu", "cortex-a57", "-m", "256M", "-smp", "4",
             "-display", "none", "-monitor", "none", "-serial", "stdio",
             "-netdev", "socket,id=net0,udp=127.0.0.1:%d,localaddr=127.0.0.1:%d"
             % (self.net.getsockname()[1], self.card[1]),
             "-device", "virtio-net-device,netdev=net0", "-kernel", kernel],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        threading.Thread(target=self._read, daemon=True).start()

    # QEMU stands still when nobody reads what the serial port sends.
    def _read(self):
        while data := os.read(self.qemu.stdout.fileno(), 4096):
            self.output += data

    def text(self, start=0):
        return re.sub(rb"\x1b\[[0-9;?]*[A-Za-z]|\r", b"", self.output[start:]).decode("utf-8", "replace")

    def wait_for_prompt(self, start=0, seconds=30):
        deadline = time.time() + seconds
        while not self.text(start).endswith("AEOS> "):
            if time.time() > deadline or self.qemu.poll() is not None:
                raise Failed("There was no prompt after %d seconds. The last thing it printed was:\n%s"
                             % (seconds, self.text()[-400:]))
            time.sleep(0.02)

    def run(self, line):
        """Type a line in the shell and return what it prints."""
        start = len(self.output)
        self.qemu.stdin.write(line.encode() + b"\r")
        self.qemu.stdin.flush()
        self.wait_for_prompt(start)
        return self.text(start)[len(line):-len("AEOS> ")].strip()


def booting(vm):
    vm.wait_for_prompt()
    return "The shell was up %.1f seconds after QEMU started." % (time.time() - vm.started)


def ticking(vm):
    def read():
        return int(re.search(r"Ticks: (\d+)", vm.run("uptime")).group(1)), time.time()

    first, began = read()
    time.sleep(5)
    second, ended = read()
    rate = (second - first) / (ended - began)
    said = "uptime said %d ticks, and %d after %.1f seconds. That's %.1f a second." % (
        first, second, ended - began, rate)
    if not 90 < rate < 110:
        raise Failed(said + " It should be 100.")
    return said


def sharing(vm):
    def ticks():
        rows = re.findall(r"^ *(\d+) +0 +\w+ +(\d+) +\d+ +spin$", vm.run("ps"), re.M)
        return {pid: int(count) for pid, count in rows}

    vm.run("spin")
    vm.run("spin")
    before = ticks()
    time.sleep(3)
    after = ticks()
    got = [after[pid] - before[pid] for pid in before if pid in after]
    for pid in after:
        vm.run("kill " + pid)
    if len(got) != 2 or min(got) < 20:
        raise Failed("Two threads that never yield should share 3 seconds. They got these ticks: %s" % got)
    return ("Two threads that never yield took turns for 3 seconds and got %d and %d ticks. "
            "The shell still answered." % tuple(got))


def checksum(data):
    total = sum(struct.unpack("!%dH" % (len(data) // 2), data))
    while total >> 16:
        total = (total & 0xFFFF) + (total >> 16)
    return ~total & 0xFFFF


def arp_request():
    return (b"\xff" * 6 + OUR_MAC + b"\x08\x06" + struct.pack("!HHBBH", 1, 0x0800, 6, 4, 1)
            + OUR_MAC + OUR_IP + bytes(6) + ITS_IP)


def ping_request(its_mac, number):
    def message(check):
        return struct.pack("!BBHHH", 8, 0, check, 0xAE05, number) + b"is anyone there?"

    def header(check):
        return struct.pack("!BBHHHBBH4s4s", 0x45, 0, 44, number, 0, 64, 1, check, OUR_IP, ITS_IP)

    return (its_mac + OUR_MAC + b"\x08\x00" + header(checksum(header(0)))
            + message(checksum(message(0))))


def answering(vm):
    def frames(seconds):
        deadline = time.time() + seconds
        while (left := deadline - time.time()) > 0:
            vm.net.settimeout(left)
            try:
                yield vm.net.recv(2048)
            except socket.timeout:
                return

    vm.net.sendto(arp_request(), vm.card)
    its_mac = next((f[22:28] for f in frames(5)
                    if f[12:14] == b"\x08\x06" and f[20:22] == b"\x00\x02" and f[28:32] == ITS_IP), None)
    if its_mac is None:
        raise Failed("Nobody answered when asked who has 10.0.2.15.")

    for number in range(10):
        vm.net.sendto(ping_request(its_mac, number), vm.card)
        time.sleep(0.1)
    answered = set()
    for f in frames(5):
        reply = f[34:]
        if f[12:14] == b"\x08\x00" and f[23] == 1 and reply[0] == 0 and checksum(reply) == 0 \
                and reply[8:] == b"is anyone there?":
            answered.add(reply[6:8])
        if len(answered) == 10:
            break
    said = "Pinged it 10 times from outside and got %d answers." % len(answered)
    if len(answered) != 10:
        raise Failed(said)
    return said


def surviving(vm):
    said = vm.run("exec /crash").split("\n")[-1]
    if "can't read address 0x0" not in said:
        raise Failed("/crash reads address 0 and should be stopped for it. The shell printed: " + said)
    if vm.run("echo still here") != "still here":
        raise Failed("The shell didn't answer after /crash.")
    return "Ran a program that reads address 0. The kernel said \"%s\", and the shell went on." % said


def turning_off(vm):
    vm.qemu.stdin.write(b"exit\r")
    vm.qemu.stdin.flush()
    try:
        status = vm.qemu.wait(10)
    except subprocess.TimeoutExpired:
        raise Failed("exit didn't turn the machine off.")
    if status != 0:
        raise Failed("QEMU ended with status %d after exit." % status)
    return "exit turned the machine off."


def read_png(path):
    """The rows of an 8-bit RGB picture, which is what QEMU writes."""
    with open(path, "rb") as f:
        data = f.read()
    width, height = struct.unpack("!II", data[16:24])
    packed, at = b"", 8
    while at < len(data):
        size, kind = struct.unpack("!I4s", data[at:at + 8])
        if kind == b"IDAT":
            packed += data[at + 8:at + 8 + size]
        at += size + 12

    raw = zlib.decompress(packed)
    rows, above = [], bytes(width * 3)
    for y in range(height):
        start = y * (width * 3 + 1)
        how, row = raw[start], bytearray(raw[start + 1:start + 1 + width * 3])
        for i in range(len(row)):
            left, corner = (row[i - 3], above[i - 3]) if i >= 3 else (0, 0)
            up = above[i]
            nearest = min((left, up, corner), key=lambda v: abs(left + up - corner - v))
            row[i] = (row[i] + (0, left, up, (left + up) // 2, nearest)[how]) & 0xFF
        rows.append(row)
        above = row
    return rows


def showing(kernel):
    with tempfile.TemporaryDirectory() as folder:
        result = subprocess.run([sys.executable, os.path.join(HERE, "screenshot.py"), "--kernel", kernel,
                                 "--out", folder, "--name", "desktop"], capture_output=True, text=True,
                                cwd=folder)
        if result.returncode != 0:
            raise Failed("The desktop didn't come up: " + result.stderr.strip())
        rows = read_png(os.path.join(folder, "desktop.png"))

    def pixel(x, y):
        return tuple(rows[y][x * 3:x * 3 + 3])

    background, terminal, files = pixel(400, 100), pixel(26, 40), pixel(105, 40)
    if not (max(background) < 64 and terminal[1] > max(terminal[0], terminal[2]) + 30
            and min(files[:2]) > files[2] + 30):
        raise Failed("The desktop's background should be dark, the Terminal icon green and the folder "
                     "yellow. They are %s, %s and %s." % (background, terminal, files))
    return ("The desktop has a dark background %s, a green Terminal icon %s and a yellow folder %s."
            % (background, terminal, files))


def main():
    kernel = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else KERNEL)
    if not os.path.exists(kernel):
        sys.exit("There is no %s. Run make first." % os.path.relpath(kernel))
    if shutil.which("qemu-system-aarch64") is None:
        sys.exit("This needs qemu-system-aarch64.")

    try:
        vm = Machine(kernel)
        try:
            for check in (booting, ticking, sharing, answering, surviving, turning_off):
                print(check(vm), flush=True)
        finally:
            vm.qemu.kill()
            vm.qemu.wait()
        print(showing(kernel))
    except Failed as why:
        sys.exit("FAILED: %s" % why)


if __name__ == "__main__":
    main()
