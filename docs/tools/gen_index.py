#!/usr/bin/env python3
"""Generate docs/INDEX.md: a section map of the Markdown docs with line ranges.

Usage:
    python3 docs/tools/gen_index.py           # (re)write docs/INDEX.md
    python3 docs/tools/gen_index.py --check   # exit 1 if docs/INDEX.md is stale

All human-readable text lives in tools/index_header.md and
tools/index_summaries.tsv, so this script contains no user-facing prose.
The output is deterministic (no timestamps), which makes --check reliable.
"""
import argparse
import re
import sys
from pathlib import Path

DOCS = Path(__file__).resolve().parent.parent
TOOLS = DOCS / "tools"
OUT = DOCS / "INDEX.md"
HEADER = TOOLS / "index_header.md"
SUMMARIES = TOOLS / "index_summaries.tsv"

SKIP_DIRS = {"tools", "node_texts"}  # tooling, and what the pages of the nodes are made of
SKIP_FILES = {"CLAUDE.md"}
SECTION_MIN_CHARS = 6000        # smaller files get a single line, no sections
COMPACT_MIN_H3 = 60             # reference-style files: "name@line" lists
CHARS_PER_TOKEN = 3.5           # rough figure for English text mixed with code

HEADING = re.compile(r"^(#{1,6})\s+(.*\S)\s*$")
FENCE = re.compile(r"^\s*(```|~~~)")


def parse(path):
    """Return (lines, headings); headings are (level, 1-based line, text)."""
    lines = path.read_text(encoding="utf-8").split("\n")
    if lines and lines[-1] == "":
        lines.pop()
    heads = []
    fence = None
    for no, line in enumerate(lines, 1):
        m = FENCE.match(line)
        if m:
            if fence is None:
                fence = m.group(1)
            elif m.group(1) == fence:
                fence = None
            continue
        if fence is not None:
            continue
        h = HEADING.match(line)
        if h:
            heads.append((len(h.group(1)), no, h.group(2)))
    return lines, heads


def section_end(heads, idx, total):
    level = heads[idx][0]
    for lvl, no, _ in heads[idx + 1:]:
        if lvl <= level:
            return no - 1
    return total


def chars_in(lines, start, end):
    return sum(len(x) + 1 for x in lines[start - 1:end])


def kilo(n):
    return f"{n / 1000:.1f}k"


def load_summaries():
    result = {}
    if not SUMMARIES.exists():
        return result
    for raw in SUMMARIES.read_text(encoding="utf-8").splitlines():
        if not raw.strip() or raw.startswith("#"):
            continue
        key, _, value = raw.partition("\t")
        result[key.strip()] = value.strip()
    return result


def collect_files():
    files = []
    for p in DOCS.rglob("*.md"):
        rel = p.relative_to(DOCS)
        if p == OUT or rel.parts[0] in SKIP_DIRS or (rel.parent.name == "nodes" and rel.name != "README.md"):
            continue
        if p.name.startswith(".#") or not p.is_file():
            continue  # an editor's lock file (Emacs: .#name.md, a dangling link)
        if len(rel.parts) == 1 and rel.name in SKIP_FILES:
            continue
        files.append(rel)

    def key(rel):
        parts = rel.parts
        return (parts[0] != "internals", len(parts) > 2,
                rel.name != "README.md", rel.as_posix())

    return sorted(files, key=key)


def render_file(rel, summaries):
    lines, heads = parse(DOCS / rel)
    total_chars = chars_in(lines, 1, len(lines))
    tokens = total_chars / CHARS_PER_TOKEN / 1000
    title = next((t for lvl, _, t in heads if lvl == 1), rel.name)
    summary = summaries.get(rel.as_posix(), title)
    out = [f"### {rel.as_posix()} · {len(lines)} lines · {kilo(total_chars)} chars · ≈{tokens:.1f}k tok",
           summary]
    if total_chars < SECTION_MIN_CHARS:
        return out, total_chars
    h2 = [(i, h) for i, h in enumerate(heads) if h[0] == 2]
    h3_count = sum(1 for h in heads if h[0] == 3)
    if h3_count >= COMPACT_MIN_H3:
        # Reference style: one line per category, entries are name@start-line.
        out.append("(entry ends at the next entry's start − 1)")
        for i, (_, no, text) in h2:
            end = section_end(heads, i, len(lines))
            names = [f"{t.strip('`')}@{n}" for lvl, n, t in heads
                     if lvl == 3 and no < n <= end]
            out.append(f"{no}-{end} · {text}" + (": " + " ".join(names) if names else ""))
        return out, total_chars
    for i, (lvl, no, text) in enumerate(heads):
        if lvl not in (2, 3):
            continue
        end = section_end(heads, i, len(lines))
        indent = "  " if lvl == 3 else ""
        out.append(f"{indent}{no}-{end} · {kilo(chars_in(lines, no, end))} · {text[:90]}")
    return out, total_chars


def build():
    summaries = load_summaries()
    header = HEADER.read_text(encoding="utf-8").rstrip("\n")
    blocks = []
    grand = 0
    files = collect_files()
    for rel in files:
        block, chars = render_file(rel, summaries)
        blocks.append("\n".join(block))
        grand += chars
    total = (f"total: {len(files)} files · {kilo(grand)} chars · "
             f"≈{grand / CHARS_PER_TOKEN / 1000:.0f}k tok")
    return header + "\n\n" + "\n\n".join(blocks) + "\n\n" + total + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true",
                        help="exit 1 if INDEX.md is out of date")
    args = parser.parse_args()
    text = build()
    if args.check:
        current = OUT.read_text(encoding="utf-8") if OUT.exists() else ""
        if current != text:
            print("INDEX.md is stale: run python3 docs/tools/gen_index.py", file=sys.stderr)
            return 1
        print("INDEX.md is up to date")
        return 0
    OUT.write_text(text, encoding="utf-8")
    print(f"wrote {OUT} ({len(text)} chars)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
