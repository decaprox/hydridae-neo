"""Example node library: small lab helpers. Types are named `lab.<name>`."""

import math

import hydridae


@hydridae.node(description="Exponential moving average. Argument / right inlet: alpha in (0, 1].",
               inlets=["x", "alpha:cold"])
class ema(hydridae.Node):
    def setup(self):
        self.y = None
        self.alpha = float(self.args[0]) if self.args else 0.1

    def fire(self, x, alpha=None):
        a = self.alpha if alpha is None else float(alpha)
        self.y = x if self.y is None else self.y + a * (x - self.y)
        return self.y


@hydridae.node(description="Mean (left) and standard deviation (right) of the last N values.",
               outlets=["mean", "std"])
class stats(hydridae.Node):
    def setup(self):
        self.n = int(self.args[0]) if self.args else 50
        self.buf = []

    def fire(self, x):
        self.buf.append(float(x))
        del self.buf[:-self.n]
        m = sum(self.buf) / len(self.buf)
        var = sum((v - m) ** 2 for v in self.buf) / len(self.buf)
        self.emit(1, math.sqrt(var))
        return m


@hydridae.node(description="On each bang outputs @amp * sin(2*pi*freq*t), t = logical time in seconds.",
               inlets=["bang", "freq:cold"])
class sine(hydridae.Node):
    def fire(self, _bang, freq=None):
        f = float(freq) if freq is not None else float(self.args[0] if self.args else 1.0)
        return float(self.attrs.get("amp", 1.0)) * math.sin(2 * math.pi * f * self.now())
