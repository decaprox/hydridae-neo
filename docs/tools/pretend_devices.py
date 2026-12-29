#!/usr/bin/env python3
"""Pretend devices for the pictures of the guide, all on 127.0.0.1 inside the sandbox of
guide_shots.py: a SCPI supply (5025), a Modbus thermometer (5020), an MQTT broker (1883), a
WebSocket server (8765) and a serial thermometer (/dev/ttyUSB0). Prints a line when they listen.
"""
import base64
import hashlib
import os
import runpy
import socket
import struct
import sys
import threading
import time
import tty
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def serve(port, talk):
    s = socket.create_server(("127.0.0.1", port))

    def accept():
        while True:
            c, _ = s.accept()
            threading.Thread(target=quiet, args=(talk, c), daemon=True).start()

    threading.Thread(target=accept, daemon=True).start()


def quiet(talk, c):
    try:
        talk(c)
    except (OSError, IndexError, struct.error):
        pass


def exact(c, n):
    data = b""
    while len(data) < n:
        part = c.recv(n - len(data))
        if not part:
            raise OSError("closed")
        data += part
    return data


def modbus(c):
    while True:
        tid, _, _, unit, fn, _, _ = struct.unpack(">HHHBBHH", exact(c, 12))
        data = struct.pack(">f", 23.4)
        c.sendall(struct.pack(">HHHBBB", tid, 0, 3 + len(data), unit, fn, len(data)) + data)


def mqtt(c):
    """Enough of MQTT 3.1.1: takes everything, and tells every subscriber one temperature."""
    while True:
        kind, size, shift = exact(c, 1)[0] >> 4, 0, 0
        while True:
            b = exact(c, 1)[0]
            size |= (b & 127) << shift
            shift += 7
            if not b & 128:
                break
        body = exact(c, size)
        if kind == 1:
            c.sendall(bytes([0x20, 2, 0, 0]))
        elif kind == 8:
            c.sendall(bytes([0x90, 3]) + body[:2] + b"\0")
            topic, value = b"lab/bench/temperature", b"21.4"
            c.sendall(bytes([0x30, 2 + len(topic) + len(value)]) + struct.pack(">H", len(topic)) + topic + value)
        elif kind == 12:
            c.sendall(bytes([0xD0, 0]))


def websocket(c):
    head = b""
    while not head.endswith(b"\r\n\r\n"):
        head += exact(c, 1)
    key = next(l.split(b":", 1)[1].strip() for l in head.split(b"\r\n") if l.lower().startswith(b"sec-websocket-key"))
    accept = base64.b64encode(hashlib.sha1(key + b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11").digest())
    c.sendall(b"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
              b"Sec-WebSocket-Accept: " + accept + b"\r\n\r\n")
    while True:
        for text in (b"welcome", b'{"temp": 21.4}'):
            c.sendall(bytes([0x81, len(text)]) + text)
            time.sleep(1.5)


def serial():
    a, b = os.openpty()
    tty.setraw(b)
    os.symlink(os.ttyname(b), "/dev/ttyUSB0")
    while True:
        time.sleep(0.8)
        os.write(a, b"temp 21.5\n")


def main():
    if not Path("/tmp/shot").is_dir():
        sys.exit("only inside the sandbox of guide_shots.py")
    serve(5020, modbus)
    serve(1883, mqtt)
    serve(8765, websocket)
    threading.Thread(target=serial, daemon=True).start()
    sys.argv = ["scpi_diode.py", "5025"]
    runpy.run_path(str(ROOT / "examples/guide/sim/scpi_diode.py"), run_name="__main__")


if __name__ == "__main__":
    main()
