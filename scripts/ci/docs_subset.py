#!/usr/bin/env python3
"""Checks that what `hyd docs` generates agrees with the committed reference.

Until the devices, cv and Python nodes are ported (M7, M9, M10) the C++ registry is a subset of
the Rust one, so `docs/nodes.md` and `examples/help/` (the reference, byte for byte) have more nodes
than `hyd docs` can produce. This check demands: every generated node section of the Markdown and
every generated help patch is byte-identical to the committed one, and the generated ones are all
present in the tree. Once the registries match, `make docs` must leave the tree unchanged (job
docs-in-sync) and this script is not needed.

Usage: docs_subset.py HYD [ROOT]
"""
import re
import subprocess
import sys
import tempfile
from pathlib import Path


def sections(text: str) -> dict[str, str]:
    out = {}
    for part in re.split(r"\n(?=### `)", text)[1:]:
        name = re.match(r"### `(.+?)`", part).group(1)
        out[name] = part.split("\n## ")[0].rstrip()
    return out


def main() -> int:
    hyd = Path(sys.argv[1]).resolve()
    root = Path(sys.argv[2] if len(sys.argv) > 2 else ".").resolve()
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        subprocess.run(
            [hyd, "docs", "--out", tmp / "nodes.md", "--patches", tmp / "help"],
            cwd=root, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        problems = []
        gen = sections((tmp / "nodes.md").read_text())
        ref = sections((root / "docs/nodes.md").read_text())
        for name, text in gen.items():
            if name not in ref:
                problems.append(f"nodes.md: `{name}` is generated but not in the reference")
            elif ref[name] != text:
                problems.append(f"nodes.md: section `{name}` differs")
        for f in sorted((tmp / "help").glob("*.hyp")):
            committed = root / "examples/help" / f.name
            if not committed.exists():
                problems.append(f"examples/help/{f.name}: generated but not in the tree")
            elif committed.read_bytes() != f.read_bytes():
                problems.append(f"examples/help/{f.name}: differs")
        for p in problems:
            print(p)
        if problems:
            return 1
        print(f"docs: {len(gen)} node sections and "
              f"{len(list((tmp / 'help').glob('*.hyp')))} help patches agree with the tree "
              f"({len(ref) - len(gen)} reference nodes are not ported yet)")
    return 0


sys.exit(main())
