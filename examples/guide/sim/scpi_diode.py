#!/usr/bin/env python3
"""A pretend bench supply with a diode on its output, for the SCPI tutorial of the guide.

Usage: python3 scpi_diode.py [PORT]     (default 5025, this computer only)

It understands *IDN?, VOLT <v>, VOLT?, OUTP ON|OFF, OUTP?, MEAS:VOLT? and MEAS:CURR?.
"""
import math
import socketserver
import sys


class Supply:
    volts = 0.0
    on = False

    def current(self):
        if not self.on:
            return 0.0
        return min(1e-9 * (math.exp(self.volts / 0.045) - 1.0), 1.0)  # a diode, 1 A limit

    def handle(self, line):
        word, _, arg = line.strip().partition(" ")
        word = word.upper()
        if word == "*IDN?":
            return "Hydridae,Pretend supply,0,1.0"
        if word == "VOLT":
            self.volts = min(max(float(arg), 0.0), 5.0)
        elif word == "VOLT?":
            return f"{self.volts:.4f}"
        elif word == "OUTP":
            self.on = arg.strip().upper() in ("ON", "1")
        elif word == "OUTP?":
            return "1" if self.on else "0"
        elif word == "MEAS:VOLT?":
            return f"{self.volts if self.on else 0.0:.4f}"
        elif word == "MEAS:CURR?":
            return f"{self.current():.6f}"
        return None


class Handler(socketserver.StreamRequestHandler):
    def handle(self):
        for raw in self.rfile:
            answer = self.server.supply.handle(raw.decode("ascii", "replace"))
            if answer is not None:
                self.wfile.write((answer + "\n").encode())


class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True
    supply = Supply()


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 5025
    with Server(("127.0.0.1", port), Handler) as server:
        print(f"pretend supply on tcp:127.0.0.1:{server.server_address[1]}", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass
