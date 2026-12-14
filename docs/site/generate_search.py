#!/usr/bin/env python3
import hashlib
import json
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def slug(h):
    # Matches pandoc's gfm auto identifiers.
    h = re.sub(r'(`[^`]*`)|<[^>]+>', lambda m: m.group(1) or '', h).strip().lower()
    h = re.sub(r'[^\w\- ]', '', h)
    return h.replace(' ', '-')


def plain(text):
    text = re.sub(r'!\[([^\]]*)\]\([^)]*\)', r'\1', text)
    text = re.sub(r'\[([^\]]+)\]\([^)]*\)', r'\1', text)
    text = re.sub(r'<[^>]+>', ' ', text)
    text = re.sub(r'[`*~|]', ' ', text)
    return re.sub(r'\s+', ' ', text).strip()


def build_index(out_dir, pages):
    search_index = []
    for src_rel, out_url in pages:
        src_path = os.path.join(ROOT, src_rel)
        if not os.path.exists(src_path):
            continue
        with open(src_path, encoding='utf-8') as f:
            lines = f.read().split('\n')

        page_title = os.path.basename(src_rel).replace('.md', '')
        for line in lines:
            m = re.match(r'^#\s+(.*)', line)
            if m:
                page_title = plain(m.group(1))
                break

        sections = [(page_title, "", [])]
        in_code = False
        seen = {}
        for line in lines:
            if line.startswith("```"):
                in_code = not in_code
            m = None if in_code else re.match(r'^(#{1,4})\s+(.*)', line)
            if m:
                base = slug(m.group(2))
                count = seen.get(base, 0)
                seen[base] = count + 1
                anchor = base if count == 0 else f"{base}-{count}"
                sections.append((plain(m.group(2)), anchor, []))
            else:
                sections[-1][2].append(line)

        for heading, anchor, body in sections[1:] if len(sections) > 1 and sections[0][2] == [] else sections:
            text = plain("\n".join(body))
            if not text and not anchor:
                continue
            search_index.append({
                'title': page_title,
                'heading': heading if anchor else "",
                'url': out_url + ('#' + anchor if anchor else ''),
                'content': text,
            })

    data = json.dumps(search_index, separators=(',', ':')).encode('utf-8')
    name = 'search.%s.json' % hashlib.sha256(data).hexdigest()[:10]
    with open(os.path.join(out_dir, name), 'wb') as f:
        f.write(data)
    print(f'Generated {name} with {len(search_index)} entries')
    return name
