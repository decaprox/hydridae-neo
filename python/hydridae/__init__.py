"""Hydridae Python SDK: nodes written in Python.

This module is embedded into the engine (see docs/adr/0005-python-nodes.md) and is importable
as ``hydridae`` from node code and libraries.

Inline ``py`` node::

    def fire(x, y):          # inlets x (hot) and y (cold)
        return x * y         # -> outlet 0

Library node (a ``.py`` file in a library directory)::

    import hydridae

    @hydridae.node(description="Exponential moving average", inlets=["x", "alpha:cold"])
    class ema(hydridae.Node):
        def setup(self):
            self.y = None
        def fire(self, x, alpha=0.1):
            self.y = x if self.y is None else self.y + alpha * (x - self.y)
            return self.y
"""

import inspect
import traceback

__all__ = [
    "bang", "Quantity", "Waveform", "Array", "array", "Node", "node",
    "emit", "post", "error", "schedule", "now",
]


class _Bang:
    _instance = None

    def __new__(cls):
        if cls._instance is None:
            cls._instance = super().__new__(cls)
        return cls._instance

    def __repr__(self):
        return "bang"

    def __bool__(self):
        return True


bang = _Bang()
"""The bang value."""


class Quantity:
    """A number with a unit, e.g. a multimeter reading."""

    __slots__ = ("value", "unit")

    def __init__(self, value, unit):
        self.value = float(value)
        self.unit = str(unit)

    def __float__(self):
        return self.value

    def __repr__(self):
        return f"Quantity({self.value!r}, {self.unit!r})"

    def __eq__(self, other):
        return isinstance(other, Quantity) and (self.value, self.unit) == (other.value, other.unit)


class Waveform:
    """Uniformly sampled signal: start time ``t0`` (ns since epoch), period ``dt`` (s)."""

    __slots__ = ("t0", "dt", "unit", "samples")

    def __init__(self, samples, dt, t0=0, unit=None):
        self.samples = samples
        self.dt = float(dt)
        self.t0 = int(t0)
        self.unit = unit

    def __len__(self):
        return len(self.samples)

    def __repr__(self):
        return f"Waveform({len(self.samples)} samples, dt={self.dt})"


class Array(list):
    """An array of the patch: a list of numbers that goes out as an array, not as a list.

    ``kind`` is the type of its elements: ``"f64"`` (the default), ``"f32"``, ``"i64"``, ``"u8"``
    or ``"bool"``. Arrays come in as NumPy arrays when NumPy is there, else as ``Array``; a NumPy
    array returned goes out as an array too.
    """

    __slots__ = ("kind",)

    def __init__(self, values=(), kind="f64"):
        super().__init__(values)
        if kind not in ("f64", "f32", "i64", "u8", "bool"):
            raise ValueError(f"Array kind must be f64, f32, i64, u8 or bool, not {kind!r}")
        self.kind = kind

    def __repr__(self):
        return f"Array({list.__repr__(self)}, kind={self.kind!r})"


def array(values=(), kind="f64"):
    """An array of the patch from numbers (a list, a range, a generator): ``return array(xs)``."""
    return Array(values, kind)


# ---------------------------------------------------------------- call context


class _Context:
    """Collects the effects of one call; applied by the engine after the call returns."""

    __slots__ = ("inlet", "time", "actions")

    def __init__(self, inlet, time):
        self.inlet = inlet
        self.time = time
        self.actions = []


_current = None


def _ctx():
    if _current is None:
        raise RuntimeError("hydridae: emit/post/schedule can only be used inside a node call")
    return _current


def emit(outlet, value):
    """Send ``value`` from ``outlet`` (delivered after the call, in order)."""
    _ctx().actions.append(("emit", int(outlet), value))


def post(*parts):
    """Write a line to the engine console."""
    _ctx().actions.append(("post", " ".join(str(p) for p in parts)))


def error(message):
    """Mark the node as being in error (shown in the editor)."""
    _ctx().actions.append(("error", str(message)))


def schedule(ms, token=0):
    """Call ``on_timer(token)`` after ``ms`` milliseconds of logical time."""
    _ctx().actions.append(("schedule", float(ms), int(token)))


def now():
    """Logical time of the current cascade, seconds since engine start."""
    return _ctx().time


def inlet():
    """Index of the inlet that triggered the current call."""
    return _ctx().inlet


# ---------------------------------------------------------------- library nodes


class Node:
    """Base class for library nodes. Override ``fire``, optionally ``setup`` and ``on_timer``."""

    def __init__(self, args, attrs):
        self.args = args
        self.attrs = attrs

    def emit(self, outlet, value):
        emit(outlet, value)

    def post(self, *parts):
        post(*parts)

    def error(self, message):
        error(message)

    def schedule(self, ms, token=0):
        schedule(ms, token)

    def now(self):
        return now()


_pending = []


def node(name=None, *, description="", inlets=None, outlets=None, category="python", policy=None,
         asynchronous=False):
    """Class decorator that turns a class into a node type ``<file>.<name>``.

    ``inlets``/``outlets``: lists of names; an inlet named ``"x:cold"`` is cold.
    Without ``inlets`` they come from the parameters of ``fire``; without ``outlets`` there is one.
    ``asynchronous=True`` runs calls on the Python worker thread (results arrive as new events).
    """

    def deco(cls):
        meta = {
            "name": name or cls.__name__.lower(),
            "description": description or (inspect.getdoc(cls) or "").split("\n")[0],
            "inlets": inlets,
            "outlets": outlets,
            "category": category,
            "policy": policy,
            "asynchronous": bool(asynchronous),
        }
        cls._hy_meta = meta
        _pending.append(cls)
        return cls

    if isinstance(name, type):  # used as @node without parentheses
        cls, name = name, None
        return deco(cls)
    return deco


# ---------------------------------------------------------------- runtime glue (used by the engine)


def _params(fn):
    """Names of positional parameters (without self); ``*args`` adds none."""
    if fn is None:
        return []
    out = []
    for p in inspect.signature(fn).parameters.values():
        if p.kind in (p.POSITIONAL_ONLY, p.POSITIONAL_OR_KEYWORD):
            out.append(p.name)
    return out


def _required(fn):
    """Number of positional parameters without default values."""
    if fn is None:
        return 0
    return sum(
        1
        for p in inspect.signature(fn).parameters.values()
        if p.kind in (p.POSITIONAL_ONLY, p.POSITIONAL_OR_KEYWORD) and p.default is p.empty
    )


class _Inline:
    """Wraps the namespace of an inline ``py`` node."""

    def __init__(self, code, args, attrs, name=""):
        self.ns = {
            "__name__": "__py_node__",
            "emit": emit, "post": post, "error": error, "schedule": schedule,
            "now": now, "inlet": inlet, "bang": bang,
            "Quantity": Quantity, "Waveform": Waveform, "Array": Array, "array": array,
            "name": name, "args": args, "attrs": attrs, "state": {},
        }
        exec(compile(code, f"<py {name}>" if name else "<py node>", "exec"), self.ns)

    def method(self, name):
        fn = self.ns.get(name)
        return fn if callable(fn) else None


def _create_inline(code, args, attrs, name=""):
    obj = _Inline(code, args, attrs, name)
    fire = obj.method("fire")
    return obj, [(n, i == 0) for i, n in enumerate(_params(fire))], _required(fire)


def _ports_for(cls):
    meta = cls._hy_meta
    fire = getattr(cls, "fire", None)
    if meta["inlets"] is not None:
        inlets = []
        for i, spec in enumerate(meta["inlets"]):
            n, _, kind = str(spec).partition(":")
            inlets.append((n, (kind != "cold") if kind else i == 0))
    else:
        inlets = [(n, i == 0) for i, n in enumerate(_params(fire)[1:])]
    outlets = list(meta["outlets"]) if meta["outlets"] is not None else ["out"]
    required = max(_required(fire) - 1, 0) if fire else 0
    return inlets, outlets, required


def _create_class(cls, args, attrs):
    obj = cls(args, attrs)
    inlets, outlets, required = _ports_for(cls)
    return obj, inlets, outlets, required


def _method(obj, name):
    if isinstance(obj, _Inline):
        return obj.method(name)
    fn = getattr(obj, name, None)
    return fn if callable(fn) else None


def _has(obj, name):
    return _method(obj, name) is not None


def _invoke(obj, name, args, inlet, time):
    """Calls ``obj.<name>(*args)``. Returns ``(result, actions)``; exceptions propagate."""
    global _current
    fn = _method(obj, name)
    if fn is None:
        return None, []
    ctx = _Context(inlet, time)
    prev, _current = _current, ctx
    try:
        result = fn(*args)
        if isinstance(__import__("sys").stdout, _Stdout):
            __import__("sys").stdout.flush()
    finally:
        _current = prev
    return result, ctx.actions


def _load_library(path, module_name):
    """Executes a library file; returns the node classes it declared."""
    import importlib.util
    import sys

    del _pending[:]
    spec = importlib.util.spec_from_file_location(module_name, path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[module_name] = module
    spec.loader.exec_module(module)
    classes = list(_pending)
    del _pending[:]
    return classes


def _format_exception(exc):
    return "".join(traceback.format_exception(exc)).rstrip()


class _Stdout:
    """``print`` inside a node call goes to the engine console; elsewhere to the real stdout."""

    def __init__(self, real):
        self.real = real
        self.buf = ""

    def write(self, s):
        if _current is None:
            return self.real.write(s) if self.real else len(s)
        self.buf += s
        while "\n" in self.buf:
            line, self.buf = self.buf.split("\n", 1)
            _current.actions.append(("post", line))
        return len(s)

    def flush(self):
        if _current is not None and self.buf:
            _current.actions.append(("post", self.buf))
            self.buf = ""
        elif self.real:
            self.real.flush()


def _install_stdout():
    import sys

    if not isinstance(sys.stdout, _Stdout):
        sys.stdout = _Stdout(sys.__stdout__)
