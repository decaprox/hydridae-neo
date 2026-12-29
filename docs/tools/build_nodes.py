#!/usr/bin/env python3
"""Builds the node reference of the user guide: docs/guide/nodes/*.md.

Usage: build_nodes.py            write the pages
       build_nodes.py --check    only say what is missing or out of date (exit 1)

A page is put together from what is written by hand in docs/node_texts/<category>.md, the ports in
docs/nodes.md (generated from the code), the example in examples/nodes/ and its picture
(guide_shots.py nodes). The format of a text:

    # node
    > one line: what it is for
    how to use it, any Markdown
    arg: name | default | text       attr: name | default | text
    msg: message | text              tip: text
    see: node, node                  use: group    (the entries of `# @group` in the same file)
"""
import json
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TEXTS = ROOT / "docs/node_texts"
OUT = ROOT / "docs/guide/nodes"
EXAMPLES = ROOT / "examples/nodes"
KEYS = ("arg", "attr", "msg", "tip", "see", "use", "note")
ORDER = {"io": "Start, print and files", "ui": "Widgets", "flow": "Order and routing", "math": "Numbers",
         "time": "Time", "store": "Memory", "gen": "Signal generators", "list": "Lists", "dict": "Records (dicts)",
         "array": "Arrays and spectra", "wave": "Waveforms", "device": "Instruments and boards", "cv": "Camera and pictures",
         "net": "Network", "midi": "MIDI", "python": "Python", "structure": "Patches inside patches"}
# as node_file_name in src/engine/docs.cpp: a file name for an operator
OPS = {"+": "op_plus", "*": "op_times", "%": "op_mod", "&&": "op_and_and", "||": "op_or_or", "<": "op_lt",
       "<=": "op_lt_eq", "==": "op_eq_eq", ">": "op_gt", ">=": "op_gt_eq", "!=": "op_not_eq", "/": "__"}


def file_of(node):
    return OPS.get(node, node)


def read_nodes():
    """name -> {category, usage, aliases, doc, inlets, outlets} from docs/nodes.md."""
    nodes, category, cur, table = {}, "", None, None
    for line in (ROOT / "docs/nodes.md").read_text().splitlines():
        if line.startswith("## "):
            category, cur = line[3:], None
        elif m := re.fullmatch(r"### `(.+)`", line):
            cur = nodes[m[1]] = {"category": category, "usage": "", "aliases": "", "doc": [], "in": [], "out": []}
            table = None
        elif cur is None:
            continue
        elif line.startswith("**Inlets**"):
            table = "in"
        elif line.startswith("**Outlets**"):
            table = "out"
        elif re.match(r"\| \d", line):
            cur[table].append([c.strip() for c in re.split(r"(?<!\\)\|", line)[2:-1]])
        elif line.startswith("Also: "):
            cur["aliases"] = line[6:]
        elif line.strip() and not line.startswith("|"):
            if not cur["usage"]:
                cur["usage"] = line
            else:
                cur["doc"].append(line)
    return nodes


def read_texts():
    texts, problems = {}, []
    for path in sorted(TEXTS.glob("*.md")):
        parts = {}
        name, code = None, False
        for line in path.read_text().splitlines():
            code ^= line.startswith("```")
            if line.startswith("# ") and not code:
                name = line[2:].strip()
                if name in parts:
                    problems.append(f"{path.name}: `{name}` twice")
                parts[name] = {"digest": "", "body": []} | {k: [] for k in KEYS}
                continue
            if name is None:
                continue
            key, _, rest = line.partition(": ")
            t = parts[name]
            if line.startswith("> "):
                t["digest"] = line[2:]
            elif key in KEYS and not code:
                if key == "use":
                    if "@" + rest not in parts:
                        problems.append(f"{path.name}: `{name}`: no group `@{rest}`")
                        continue
                    for k in ("arg", "attr", "msg", "tip", "note"):
                        t[k] += parts["@" + rest][k]
                elif key == "see":
                    t["see"] = [s.strip() for s in rest.split(", ")]
                elif key in ("tip", "note"):
                    t[key].append(rest)
                else:
                    cells = [c.strip() for c in re.split(r"\s+\|(?=\s|$)", rest, maxsplit=1 if key == "msg" else 2)]
                    if len(cells) != (2 if key == "msg" else 3):
                        problems.append(f"{path.name}: `{name}`: cannot read `{line}`")
                        continue
                    t[key].append(cells)
            else:
                t["body"].append(line)
        texts |= {n: t | {"file": path.stem} for n, t in parts.items() if not n.startswith("@")}
    return texts, problems


def cell(s):
    return re.sub(r"(?<!\\)\|", r"\\|", s)


def width_of(png):
    return struct.unpack(">I", png.read_bytes()[16:20])[0] // 2


def link(node, base=""):
    return f"[`{node}`]({base}{file_of(node)}.md)"


def used_in():
    """node -> the chapters of the guide whose patches have it."""
    out = {}
    for page in sorted((ROOT / "docs/guide").glob("[0-9]*.md")):
        text = page.read_text()
        title = text.splitlines()[0][2:]
        for patch in sorted(set(re.findall(r"examples/guide/[\w./-]+\.hyp", text))):
            def walk(doc):
                for n in doc.get("nodes", []):
                    chapters = out.setdefault(n["type"], [])
                    if (title, page.name) not in chapters:
                        chapters.append((title, page.name))
                    if isinstance(n.get("patch"), dict):
                        walk(n["patch"])
            walk(json.loads((ROOT / patch).read_text()))
    return out


def example_text(node):
    doc = json.loads((EXAMPLES / f"{file_of(node)}.hyp").read_text())
    note = next(n for n in doc["nodes"] if n["type"] == "note")["attrs"]["text"]
    note = "\n".join(note) if isinstance(note, list) else note
    body = note.split("\n", 1)[1] if note.startswith("#") else note
    return body.split("In the log:")[0].strip()


def page(node, d, t, sees, chapters):
    f = file_of(node)
    shot = OUT / "images" / f"{f}.png"
    out = [f"<!-- generated by docs/tools/build_nodes.py from docs/node_texts/{t['file']}.md: edit that -->",
           f"[Nodes](README.md) › [{ORDER[d['category']]}](README.md#{d['category']})", "",
           f"# {node}" if re.match(r"\w", node) else f"# `{node}`", "", f"**{t['digest']}**", "",
           d["usage"] + (f" · also {d['aliases']}" if d["aliases"] else ""), ""]
    if shot.exists():
        out += [f'<img src="images/{f}.png" width="{width_of(shot)}" alt="The example of {cell(node)}">', ""]
    out += [example_text(node), "",
            f"*Open it:* select the node in the editor and press `F1`, or open [{f}.hyp](../../../examples/nodes/{f}.hyp).", ""]
    body = "\n".join(t["body"]).strip()
    if body:
        out += ["## How to use it", "", body, ""]
    if t["arg"]:
        out += ["## Arguments", "", "| argument | default | |", "|---|---|---|"]
        out += [f"| **{cell(a)}** | {cell(b)} | {cell(c)} |" for a, b, c in t["arg"]] + [""]
    if t["attr"]:
        out += ["## Attributes", "", "| attribute | default | |", "|---|---|---|"]
        out += [f"| `@{a}` | {cell(b)} | {cell(c)} |" for a, b, c in t["attr"]] + [""]
    if t["msg"]:
        out += ["## Messages", "", "| send it | and it does |", "|---|---|"]
        out += [f"| **{cell(a)}** | {cell(b)} |" for a, b in t["msg"]] + [""]
    if d["in"]:
        out += ["## Inlets", "", "| | inlet | takes | | |", "|---|---|---|---|---|"]
        out += [f"| {i + 1} | {r[0]} | {r[1]} | {r[2]} | {r[3]} |" for i, r in enumerate(d["in"])] + [""]
    if d["out"]:
        out += ["## Outlets", "", "| | outlet | gives | |", "|---|---|---|---|"]
        out += [f"| {i + 1} | {r[0]} | {r[1]} | {r[2]} |" for i, r in enumerate(d["out"])] + [""]
    if not d["in"] and not d["out"] and any("Ports depend" in x for x in d["doc"]):
        out += ["The inlets and outlets depend on the arguments: hold the mouse over one in the editor to see what it is.", ""]
    if t["tip"]:
        out += ["## Good to know", ""] + [f"- {x}" for x in t["tip"]] + [""]
    out += [x + "\n" for x in t["note"]]
    if sees:
        out += ["## See also", "", " · ".join(link(s) for s in sees), ""]
    if chapters:
        out += ["## In the guide", ""] + [f"- [{title}](../{name})" for title, name in chapters[:4]] + [""]
    return "\n".join(out).rstrip() + "\n"


INTRO = """<!-- generated by docs/tools/build_nodes.py: edit that -->
# Nodes

Every node has a page: what it is for, a picture of a working example, its arguments, attributes and messages, and what is good to know. In the editor, select a node and press `F1` to open the same example and try it.

**Which one do I need?**

| I want to… | take |
|---|---|
"""
TASKS = [("do something every second", "metro counter delay"), ("set a value by hand", "slider number knob menu"),
         ("see a value", "display chart gauge led"), ("write to a file, read a file", "csv.write csv.read"),
         ("compute", "expr formula scale py"), ("calm a noisy signal", "median ema mean"),
         ("watch a limit", "> case change led"), ("send things in the right order", "trigger pack"),
         ("sort messages", "route select case"), ("talk to an instrument", "scpi serial modbus"),
         ("connect sensors and motors", "esp32 pico2 blackpill gpio.in"), ("hold a temperature", "pid clip line"),
         ("find a frequency", "collect array.fft array.peaks"), ("measure with a camera", "camera cv.threshold cv.contours"),
         ("share data on the network", "mqtt.pub http.server osc.send"), ("tidy up a big patch", "p send clone note")]


def index(nodes, texts):
    out = [INTRO.rstrip()] + [f"| {what} | {' '.join(link(n) for n in names.split())} |" for what, names in TASKS]
    out += ["", "**All of them:** " + " · ".join(f"[{title}](#{c})" for c, title in ORDER.items()), ""]
    for c, title in ORDER.items():
        out += [f'<a id="{c}"></a>', "", f"## {title}", "", "| node | |", "|---|---|"]
        for n, d in nodes.items():
            if d["category"] == c:
                out.append(f"| {link(cell(n))} | {cell(texts[n]['digest'])} |".replace(f"({file_of(cell(n))}.md)", f"({file_of(n)}.md)"))
        out.append("")
    return "\n".join(out).rstrip() + "\n"


def build():
    nodes = read_nodes()
    texts, problems = read_texts()
    problems += [f"{n}: no text in docs/node_texts" for n in nodes if n not in texts]
    problems += [f"{n}: a text, but no such node" for n in texts if n not in nodes]
    problems += [f"docs/nodes.md: the category {d['category']} is not in ORDER" for d in nodes.values() if d["category"] not in ORDER]
    pages, reverse, chapters = {}, {}, used_in()
    for n, t in texts.items():
        for s in t["see"]:
            if s not in nodes:
                problems.append(f"{n}: see also `{s}`: no such node")
            reverse.setdefault(s, []).append(n)
    for n, d in nodes.items():
        if n not in texts:
            continue
        t = texts[n]
        if not t["digest"]:
            problems.append(f"{n}: no digest (`> …`)")
        said = {a for a, _, _ in t["attr"]}
        named = set(re.findall(r"@([a-z_]+)", d["usage"] + " " + " ".join(d["doc"]))) - ({"as"} if n == "csv.write" else set())
        everywhere = {"label", "size", "color"} if d["category"] == "ui" else set()
        for a in sorted(named - said - everywhere):
            problems.append(f"{n}: the attribute @{a} is not described")
        for what, there in (("example", EXAMPLES / f"{file_of(n)}.hyp"), ("picture", OUT / "images" / f"{file_of(n)}.png")):
            if not there.exists():
                problems.append(f"{n}: no {what}: {there.relative_to(ROOT)}")
        if (EXAMPLES / f"{file_of(n)}.hyp").exists():
            sees = t["see"] + [r for r in reverse.get(n, []) if r not in t["see"]][:3]
            pages[f"{file_of(n)}.md"] = page(n, d, t, sees, chapters.get(n, []))
    if not problems:
        pages["README.md"] = index(nodes, texts)
    return pages, problems


def check():
    """What is missing, and the pages that are not what the texts say."""
    pages, problems = build()
    old = {p.name: p.read_text() for p in OUT.glob("*.md")}
    problems += [f"docs/guide/nodes/{n} is out of date: run `make guide-nodes`" for n in sorted(pages) if old.get(n) != pages[n]]
    problems += [f"docs/guide/nodes/{n}: no such node" for n in sorted(old) if n not in pages]
    return problems


def main():
    if "--check" in sys.argv:
        problems = check()
    else:
        pages, problems = build()
        if not problems:
            OUT.mkdir(parents=True, exist_ok=True)
            for n, text in pages.items():
                (OUT / n).write_text(text)
    print("\n".join(problems + [f"{len(problems)} problems"]))
    return bool(problems)


if __name__ == "__main__":
    sys.exit(main())
