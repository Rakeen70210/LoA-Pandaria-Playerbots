#!/usr/bin/env python3
"""Parse Wowhead item pages cached by wowhead_fetch.mjs into the same shape as tauri_items.py output.

Usage: wowhead_items.py IDS.txt OUT.json [site=mop-classic]
OUT.json: {item_id: {"exists": bool|None, "name": str, "tabs": {tab_id: [{"id", "name", "percent", "count", "outof", ...}]},
                     "notes": [infobox / "not available" lines]}}     exists None = not fetched yet
"""
import json, os, re, sys

from tauri_items import NOT_SOURCE

HERE = os.path.dirname(os.path.abspath(__file__))
NOT_SOURCE = NOT_SOURCE | {'guides', 'videos-english', 'comments', 'screenshots', 'videos', 'outfits', 'transmog-with',
                            'battle-pet', 'transmog-sets', 'item-sets', 'shared-appearance', 'mentioned-in'}


def json_array(s, j):
    """Return the JSON array starting at s[j] == '['."""
    depth, k, q = 0, j, False
    while k < len(s):
        ch = s[k]
        if q:
            if ch == '\\':
                k += 1
            elif ch == '"':
                q = False
        elif ch == '"':
            q = True
        elif ch == '[':
            depth += 1
        elif ch == ']':
            depth -= 1
            if depth == 0:
                return s[j:k + 1]
        k += 1
    return '[]'


def parse(html):
    if html.strip() == '404':
        return {'exists': False, 'name': '', 'tabs': {}, 'notes': []}
    m = re.search(r'<h1[^>]*>([^<]+)</h1>', html)
    out = {'exists': bool(m), 'name': m.group(1).strip() if m else '', 'tabs': {}, 'notes': []}
    for lv in re.finditer(r"new Listview\(\{\s*template:\s*'([\w-]+)',\s*id:\s*'([\w-]+)'", html):
        tab = lv.group(2)
        if tab in NOT_SOURCE:
            continue
        end = html.find('});', lv.end())
        j = html.find('data:', lv.end(), end if end > 0 else None)
        if j < 0:
            continue
        j = html.find('[', j)
        try:
            data = json.loads(json_array(html, j))
        except ValueError:
            continue
        rows = []
        for d in data:
            if not isinstance(d, dict):
                continue
            r = {k: d[k] for k in ('id', 'name', 'count', 'outof', 'percent', 'level', 'location', 'react', 'cost',
                                   'stack', 'pctstack', 'classs', 'subclass', 'side') if k in d}
            if 'percent' not in r and d.get('outof'):
                r['percent'] = round(100.0 * d.get('count', 0) / d['outof'], 3)
            if isinstance(r.get('name'), str) and r['name'][:1].isdigit():
                r['name'] = r['name'][1:]           # Wowhead prefixes names with the quality digit
            rows.append(r)
        out['tabs'][tab] = rows
    ib = re.search(r'WH\.markup\.printHtml\("(.*?)", "infobox-contents', html)
    if ib:
        out['notes'] = [re.sub(r'\[[^\]]*\]', '', x).strip() for x in re.findall(r'\[li\](.*?)\[\\/li\]', ib.group(1))]
    for pat in (r'(This item is not available to players[^<."]*)', r'(no longer (?:available|obtainable)[^<."]*)'):
        out['notes'] += sorted(set(re.findall(pat, html, re.I)))[:2]
    return out


def main():
    ids = [int(l) for l in open(sys.argv[1]) if l.strip()]
    site = sys.argv[3] if len(sys.argv) > 3 else 'mop-classic'
    d = os.path.join(HERE, 'cache', f'wowhead-{site}', 'item')
    res = {}
    for i in ids:
        p = os.path.join(d, f'{i}.html')
        res[i] = parse(open(p, encoding='utf8', errors='replace').read()) if os.path.exists(p) else \
            {'exists': None, 'name': '', 'tabs': {}, 'notes': []}
    json.dump(res, open(sys.argv[2], 'w'), indent=0)
    got = [r for r in res.values() if r['exists'] is not None]
    print(f'{len(got)}/{len(res)} fetched, {sum(1 for r in got if r["tabs"])} with sources, '
          f'{sum(1 for r in got if r["exists"] is False)} not on Wowhead', file=sys.stderr)


if __name__ == '__main__':
    main()
