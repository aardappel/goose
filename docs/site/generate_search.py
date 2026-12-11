#!/usr/bin/env python3
"""Build the section search index from the same Pandoc headings as the site."""
import hashlib
import html
import json
import os
import re
import subprocess
from urllib.parse import quote

SITE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(SITE))


def read_document(path, pandoc_exe):
    # Use the same reader and filter as build.py. In particular the reader,
    # not a second slug algorithm, assigns heading IDs, including duplicate
    # suffixes and IDs containing punctuation or non-ASCII characters.
    p = subprocess.run([pandoc_exe, "--from", "gfm", "--to", "json",
                        "--lua-filter", os.path.join(SITE, "links.lua"), path],
                       capture_output=True, text=True, encoding="utf-8")
    if p.returncode != 0:
        raise SystemExit(f"pandoc failed on {path}:\n{p.stderr}")
    return json.loads(p.stdout)


def text_of(node):
    """Text in Pandoc inlines/blocks, including code and link labels."""
    if isinstance(node, list):
        return "".join(text_of(n) for n in node)
    if not isinstance(node, dict):
        return ""
    t, c = node.get("t"), node.get("c")
    if t == "Str":
        return c
    if t in ("Space", "SoftBreak", "LineBreak"):
        return " "
    if t in ("Code", "Math"):
        return c[1]
    if t == "CodeBlock":
        return c[1] + " "
    if t in ("Link", "Image", "Span", "Quoted"):
        return text_of(c[1])
    if t == "Header":
        return text_of(c[2]) + " "
    if t in ("RawInline", "RawBlock"):
        return html.unescape(re.sub(r"<[^>]+>", " ", c[1])) + " " if c[0] == "html" else ""
    if t == "LineBlock":
        return " ".join(text_of(line) for line in c) + " "
    # Other nodes contain inlines or blocks; attribute strings and link
    # targets aren't text. Separate blocks rather than joining their words.
    text = text_of(c)
    if t in ("Plain", "Para", "BlockQuote", "Div", "Table",
             "OrderedList", "BulletList", "DefinitionList", "HorizontalRule"):
        text += " "
    return text


def plain(nodes):
    return re.sub(r"\s+", " ", text_of(nodes)).strip()


def index_document(doc, out_url, fallback):
    blocks = doc["blocks"]
    page_title = next((plain(b["c"][2]) for b in blocks
                       if b["t"] == "Header" and b["c"][0] == 1), fallback)
    # Keep the existing one-entry-per-section policy, including preamble
    # and code blocks. A fenced example is a CodeBlock, not a heading.
    sections = [(page_title, "", [])]
    for b in blocks:
        if b["t"] == "Header" and b["c"][0] <= 4:
            _, (anchor, _, _), inlines = b["c"]
            sections.append((plain(inlines), anchor, []))
        else:
            sections[-1][2].append(b)
    for heading, anchor, body in sections:
        text = plain(body)
        if not text and not anchor:
            continue
        yield {
            "title": page_title,
            "heading": heading if anchor else "",
            "url": out_url + ("#" + quote(anchor, safe="") if anchor else ""),
            "content": text,
        }


def build_index(out_dir, pages, pandoc_exe):
    search_index = []
    for src_rel, out_url in pages:
        src_path = os.path.join(ROOT, src_rel)
        if not os.path.exists(src_path):
            continue
        doc = read_document(src_path, pandoc_exe)
        search_index.extend(index_document(doc, out_url, os.path.basename(src_rel)[:-3]))

    data = json.dumps(search_index, separators=(",", ":")).encode("utf-8")
    # Content hash in the name lets the browser cache the file forever.
    name = "search.%s.json" % hashlib.sha256(data).hexdigest()[:10]
    with open(os.path.join(out_dir, name), "wb") as f:
        f.write(data)
    print(f"Generated {name} with {len(search_index)} entries")
    return name
