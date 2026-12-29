#!/usr/bin/env python3
"""Makes a web site of the user guide with a page for every node, with a search that needs no server.

Usage: build_site.py [OUT]      (default build/site; needs the package python3-markdown-it)

Links to files outside the site (patches, internals) go to the repository on GitHub.
"""
import html
import json
import re
import shutil
import sys
from pathlib import Path

try:
    from markdown_it import MarkdownIt
except ImportError:
    sys.exit("build_site.py needs markdown-it: apt install python3-markdown-it")

ROOT = Path(__file__).resolve().parents[2]
REPO = "https://github.com/decaprox/hydridae-neo/blob/main/"
GUIDE = ROOT / "docs/guide"

CSS = """
:root{--bg:#f7f7f5;--ink:#1c1c1c;--dim:#666;--rule:#1c1c1c;--soft:#e3e3df;--box:#fff;--link:#1f4fb5}
@media(prefers-color-scheme:dark){:root{--bg:#1b1c1e;--ink:#e6e6e3;--dim:#9a9a96;--rule:#c8c8c4;--soft:#33353a;--box:#25272a;--link:#8fb2ff}
main img{filter:invert(.88) hue-rotate(180deg)}}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--ink);font:17px/1.6 system-ui,sans-serif;display:grid;grid-template-columns:270px minmax(0,1fr)}
nav{padding:24px 20px;border-right:1px solid var(--soft);position:sticky;top:0;height:100vh;overflow:auto;font-size:15px}
nav b{display:block;font-size:19px;margin-bottom:12px}nav a{display:block;padding:4px 0;color:var(--ink);text-decoration:none}
nav a.here{font-weight:700;border-bottom:2px solid var(--link)}nav a:hover{color:var(--link)}
input{width:100%;padding:8px 10px;font:inherit;color:inherit;background:var(--box);border:1px solid var(--dim);margin-bottom:14px}
#found a{padding:7px 0;border-bottom:1px solid var(--soft)}#found small{display:block;color:var(--dim);line-height:1.35}
details{border-top:1px solid var(--soft);padding:5px 0}summary{cursor:pointer}details a{font-family:ui-monospace,"DejaVu Sans Mono",monospace;font-size:13.5px;padding:2px 0 2px 14px}
.node h1{font-family:ui-monospace,"DejaVu Sans Mono",monospace;display:inline-block;border:3px solid var(--rule);padding:4px 18px;margin:.4em 0}.node h1 code{background:none;padding:0;font-size:1em}
.node h1+p{font-size:21px;line-height:1.4}.node h2{font-size:20px;border-top-width:1px}
main{max-width:800px;padding:32px 36px 90px}a{color:var(--link)}h1{font-size:34px;line-height:1.2}h2{margin-top:2em;border-top:2px solid var(--rule);padding-top:.5em}
h3{margin-top:1.8em}code,pre{font-family:ui-monospace,"DejaVu Sans Mono",monospace;font-size:.88em}code{background:var(--soft);padding:1px 4px}
pre{background:var(--box);border:1px solid var(--soft);padding:12px 14px;overflow:auto;line-height:1.5}pre code{background:none;padding:0}
pre .box{display:inline-block;border:2px solid var(--rule);padding:1px 8px;margin:3px 0}
img{max-width:100%;max-height:760px;border:1px solid var(--soft)}table{border-collapse:collapse;display:block;overflow:auto}
th,td{text-align:left;vertical-align:top;padding:6px 14px 6px 0;border-bottom:1px solid var(--soft)}
blockquote{margin:1.2em 0;padding:2px 18px;border-left:4px solid var(--link)}
@media(max-width:800px){body{display:block}nav{position:static;height:auto;border:0;border-bottom:1px solid var(--soft)}main{padding:20px}}
"""

JS = """
const q=document.querySelector('input'),out=document.querySelector('#found'),toc=document.querySelector('#toc');
q.addEventListener('input',()=>{const w=q.value.toLowerCase().split(/\\s+/).filter(Boolean);out.replaceChildren();
toc.hidden=w.length>0;if(!w.length)return;
const hits=INDEX.map(e=>{const t=e.t.toLowerCase(),b=e.b.toLowerCase();let s=0;for(const x of w){
if(t===x)s+=9;else if(t.startsWith(x))s+=6;else if(t.includes(x))s+=4;else if(b.includes(x))s+=1;else return null}return{e,s}})
.filter(Boolean).sort((a,b)=>b.s-a.s).slice(0,30);
for(const{e}of hits){const a=document.createElement('a'),m=document.createElement('small');a.href=e.u;a.textContent=e.t;m.textContent=e.b.slice(0,110);a.append(m);out.append(a)}
if(!hits.length)out.textContent='Nothing found.'});
"""


def slug(heading):
    return re.sub(r"[^\w\- ]", "", heading.lower()).strip().replace(" ", "-")


def page_name(md: Path):
    if md.parent == GUIDE / "nodes":
        return "nodes.html" if md.name == "README.md" else "node-" + re.sub(r"[^\w.]", "_", md.stem) + ".html"
    return "index.html" if md.name == "README.md" else md.stem + ".html"


def link(href, md: Path, pages):
    if re.match(r"[a-z]+:|#", href):
        return href
    path, _, part = href.partition("#")
    target = (md.parent / path).resolve()
    if target in pages:
        return page_name(target) + ("#" + part if part else "")
    if target.parent == GUIDE / "images":
        return "images/" + target.name
    if target.parent == GUIDE / "nodes/images":
        return "nodes/" + target.name
    return REPO + str(target.relative_to(ROOT)) + ("#" + part if part else "")


def is_node(md: Path):
    return md.parent == GUIDE / "nodes" and md.name != "README.md"


def render(md: Path, pages, index):
    parser = MarkdownIt("commonmark", {"html": True}).enable("table")
    text = md.read_text()
    if is_node(md):
        text = text.replace(' src="images/', ' src="nodes/')
    tokens = parser.parse(text)
    used, title, entry = {}, md.stem, None
    for i, t in enumerate(tokens):
        if t.type == "heading_open":
            plain = "".join(c.content for c in tokens[i + 1].children)
            base = slug(plain) or "node-" + "-".join(f"{ord(c):x}" for c in plain)
            used[base] = used.get(base, -1) + 1
            anchor = base if not used[base] else f"{base}-{used[base]}"
            t.attrSet("id", anchor)
            if t.tag == "h1":
                title = plain
            if t.tag == "h1" or not is_node(md):  # a node is one thing to find
                entry = {"t": plain, "u": f"{page_name(md)}#{anchor}", "b": ""}
                index.append(entry)
        elif t.type == "inline":
            for c in t.children:
                if c.type == "link_open":
                    c.attrSet("href", link(c.attrGet("href"), md, pages))
                elif c.type == "image":
                    c.attrSet("src", link(c.attrGet("src"), md, pages))
            if entry and tokens[i - 1].type != "heading_open" and len(entry["b"]) < 600:
                words = "".join(c.content if c.type != "softbreak" else " " for c in t.children)
                entry["b"] = (entry["b"] + " " + words).strip()
    body = parser.renderer.render(tokens, parser.options, {})
    body = re.sub(r'(<code class="language-hyd">)(.*?)(</code>)', lambda m: m[1] + re.sub(
        r"\[([^\[\]]+)\]", r'<span class="box">\1</span>', m[2]) + m[3], body, flags=re.S)
    return title, body


def main():
    out = Path(sys.argv[1] if len(sys.argv) > 1 else ROOT / "build/site")
    out.mkdir(parents=True, exist_ok=True)
    contents = re.findall(r"\]\((\d\S+?\.md)\)", (GUIDE / "README.md").read_text())
    pages = [GUIDE / "README.md", *(GUIDE / c for c in contents), GUIDE / "nodes/README.md",
             *sorted(p for p in (GUIDE / "nodes").glob("*.md") if is_node(p))]
    groups = re.findall(r"^## (.+?)\n(.*?)(?=^<a id|\Z)", (GUIDE / "nodes/README.md").read_text(), re.M | re.S)
    index: list[dict] = []
    done = [(p, *render(p, pages, index)) for p in pages]
    for md, title, body in done:
        toc = "".join(f'<a href="{page_name(p)}"{" class=here" if p == md else ""}>{html.escape(t)}</a>'
                      for p, t, _ in done if not is_node(p))
        for group, rows in groups:
            names = re.findall(r"^\| \[`(.+?)`\]\((.+?)\)", rows, re.M)
            here = any(GUIDE / "nodes" / f == md for _, f in names)
            toc += f'<details{" open" if here else ""}><summary>{html.escape(group)}</summary>' + "".join(
                f'<a href="{page_name(GUIDE / "nodes" / f)}"{" class=here" if GUIDE / "nodes" / f == md else ""}>'
                f'{html.escape(n.replace(chr(92), ""))}</a>' for n, f in names) + "</details>"
        (out / page_name(md)).write_text(
            f'<!doctype html><html lang="en"><meta charset="utf-8"><meta name="viewport" '
            f'content="width=device-width"><title>{html.escape(title)} · Hydridae</title>'
            f'<link rel="stylesheet" href="site.css"><nav><b>Hydridae</b><input type="search" '
            f'placeholder="Search" aria-label="Search"><div id="found"></div><div id="toc">{toc}</div>'
            f'</nav><main{" class=node" if is_node(md) else ""}>{body}</main><script src="site.js"></script></html>')
    (out / "site.css").write_text(CSS)
    (out / "site.js").write_text("const INDEX=" + json.dumps(index, ensure_ascii=False) + ";" + JS)
    shutil.copytree(GUIDE / "images", out / "images", dirs_exist_ok=True)
    shutil.copytree(GUIDE / "nodes/images", out / "nodes", dirs_exist_ok=True)
    print(f"{out}: {len(done)} pages, {len(index)} search entries")


if __name__ == "__main__":
    main()
