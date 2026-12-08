#!/usr/bin/env python3
"""Fetch MoP 5.4.8 item sources from TauriShoot (mop-shoot.tauri.hu, a 5.4.8 database) for a list of item IDs.

Usage: tauri_items.py ITEMLIST.txt OUT.json        (one item ID per line; or "-" + IDs on argv after OUT.json)
Pages are cached in cache/item/<id>.html, so re-runs only fetch what is missing.

OUT.json: {item_id: {"exists": bool, "name": str, "tabs": {tab_id: [{"id": .., "name": .., "percent": .., ...}, ...]}}}
Source tabs: dropped-by, sold-by, reward-from-q, contained-in-item, contained-in-object, created-by,
pickpocketed-from, skinned-from, mined-from, gathered-from, fished-in, disenchanted-from, ...
"see-also", "comments", "same-model-as" etc. are not sources (see NOT_SOURCE)."""
import concurrent.futures, json, os, re, sys, time, urllib.request

BASE = 'http://mop-shoot.tauri.hu/?item='
UA = 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 Chrome/131 Safari/537.36'
CACHE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'cache', 'item')
NOT_SOURCE = {'see-also', 'comments', 'screenshots', 'videos', 'same-model-as', 'reagent-for', 'currency-for',
              'objective-of', 'provided-for', 'disenchanting', 'milling', 'prospecting', 'contains', 'teaches-recipe',
              'teaches-ability', 'teaches-spells', 'can-be-placed-in', 'petspecies', 'criteria-of', 'starts', 'unlocks', 'upgraded-by', 'upgrade-of'}


def fetch(i):
    path = os.path.join(CACHE, f'{i}.html')
    if os.path.exists(path) and os.path.getsize(path) > 0:
        return open(path, encoding='utf8', errors='replace').read()
    for attempt in range(4):
        try:
            req = urllib.request.Request(BASE + str(i), headers={'User-Agent': UA})
            html = urllib.request.urlopen(req, timeout=40).read().decode('utf8', 'replace')
            open(path, 'w', encoding='utf8').write(html)
            time.sleep(0.3)
            return html
        except Exception:
            time.sleep(3 * (attempt + 1))
    return ''


def js_objects(arr):
    """Split the top-level {...} objects of a JS array literal and pull scalar fields out of each."""
    out, depth, start, q = [], 0, None, None
    for k, ch in enumerate(arr):
        if q:
            if ch == q and arr[k - 1] != '\\':
                q = None
            continue
        if ch in '\'"':
            q = ch
        elif ch == '{':
            if depth == 0:
                start = k
            depth += 1
        elif ch == '}':
            depth -= 1
            if depth == 0:
                out.append(arr[start:k + 1])
    rows = []
    for o in out:
        r = {}
        for key, val in re.findall(r"[{,]\s*([A-Za-z_]\w*)\s*:\s*('(?:[^'\\]|\\.)*'|\"(?:[^\"\\]|\\.)*\"|-?[\d.]+|\[[^\]]*\])", o):
            if key in r:
                continue
            if val[0] in '\'"':
                r[key] = val[1:-1].replace("\\'", "'")
            elif val[0] == '[':
                r[key] = [int(x) for x in re.findall(r'-?\d+', val)]
            else:
                r[key] = float(val) if '.' in val else int(val)
        rows.append(r)
    return rows


def parse(html):
    m = re.search(r'<h1[^>]*>([^<]+)</h1>', html)
    out = {'exists': bool(m) and 'This item doesn' not in html, 'name': m.group(1).strip() if m else '', 'tabs': {}}
    for lv in re.finditer(r"new Listview\(\{template:\s*'(\w+)',\s*id:\s*'([\w-]+)'", html):
        tab = lv.group(2)
        if tab in NOT_SOURCE:
            continue
        j = html.find('data:', lv.end())
        if j < 0:
            continue
        j = html.find('[', j)
        depth, k = 0, j
        while k < len(html):
            if html[k] == '[':
                depth += 1
            elif html[k] == ']':
                depth -= 1
                if depth == 0:
                    break
            k += 1
        out['tabs'][tab] = js_objects(html[j + 1:k])
    return out


def main():
    src, dst = sys.argv[1], sys.argv[2]
    ids = [int(x) for x in sys.argv[3:]] if src == '-' else [int(l) for l in open(src) if l.strip()]
    os.makedirs(CACHE, exist_ok=True)
    res = {}
    with concurrent.futures.ThreadPoolExecutor(3) as ex:
        for i, html in zip(ids, ex.map(fetch, ids)):
            res[i] = parse(html) if html else {'exists': None, 'name': '', 'tabs': {}}
    json.dump(res, open(dst, 'w'), indent=0)
    print(f'{len(res)} items, {sum(1 for r in res.values() if r["tabs"])} with sources', file=sys.stderr)


if __name__ == '__main__':
    main()
