#!/usr/bin/env python3
"""Wowhead MoP Classic source summary for many items at once, from item list pages (up to 1000 items per page).

Usage: wowhead_lists.py IDS.txt OUT.json        (needs the debug browser of wowhead_fetch.mjs on port 9222)
Item IDs are grouped into ID ranges holding <= 800 items of the local item_template; each range is one list page
(https://www.wowhead.com/mop-classic/items?filter=151:151;2:4;LO:HI), cached in cache/wowhead-mop-classic/lists/.
OUT.json: {item_id: {"name", "source": [codes], "sourcemore": [{"t": type, "ti": id, "n": name, "z": zone}, ...]}}
  source codes: 1 crafted, 2 drop, 3 pvp, 4 quest, 5 vendor, 12 achievement, 16 fishing, 18 milling
  sourcemore t: 1 npc, 2 object, 3 item, 5 quest, 6 spell, 10 achievement
Items Wowhead's list leaves out (e.g. Archaic / Timeworn placeholders) are missing from OUT.json.
"""
import bisect, json, os, re, subprocess, sys, time

from wowhead_items import json_array

HERE = os.path.dirname(os.path.abspath(__file__))
CACHE = os.path.join(HERE, 'cache', 'wowhead-mop-classic', 'lists')
fix_keys = lambda s: re.sub(r'([{,])([A-Za-z_]\w*):', r'\1"\2":', s)      # a few keys are unquoted JS


def ranges(ids, all_ids, cap=800):
    out, i = [], 0
    while i < len(ids):
        lo, j = ids[i], i
        while j + 1 < len(ids) and bisect.bisect_right(all_ids, ids[j + 1]) - bisect.bisect_left(all_ids, lo) <= cap:
            j += 1
        out.append((lo, ids[j]))
        i = j + 1
    return out


def fetch(lo, hi):
    f = os.path.join(CACHE, f'{lo}-{hi}.html')
    for _ in range(6):
        if os.path.exists(f) and os.path.getsize(f) > 1000 and 'confirm you are human' not in open(f).read(5000):
            return open(f, encoding='utf8').read()
        subprocess.run(['node', os.path.join(HERE, 'wowhead_nav.mjs'),
                        f'https://www.wowhead.com/mop-classic/items?filter=151:151;2:4;{lo}:{hi}', f], check=False)
        if 'confirm you are human' in open(f).read(5000):
            print(f'rate-limited at {lo}-{hi}, waiting 5 min (or solve it in the browser)', file=sys.stderr)
            time.sleep(300)
        else:
            time.sleep(10)
    raise SystemExit(f'could not fetch {lo}-{hi}')


def main():
    ids = sorted({int(l) for l in open(sys.argv[1]) if l.strip()})
    all_ids = [int(x) for x in subprocess.run(
        ['mariadb', '--socket=/run/loa-mysql/mysql.sock', '-uroot', '-BN', os.environ.get('WORLD_DB', 'world'),
         '-e', 'SELECT entry FROM item_template ORDER BY entry'], capture_output=True, text=True, check=True).stdout.split()]
    os.makedirs(CACHE, exist_ok=True)
    items, want = {}, set(ids)
    todo = ranges(ids, all_ids)
    while todo:
        lo, hi = todo.pop(0)
        h = fetch(lo, hi)
        data = json.loads(fix_keys(json_array(h, h.find('[', h.find('var listviewitems = [')))))
        if len(data) >= 1000 and hi > lo:                          # page capped: split the range
            mid = (lo + hi) // 2
            todo[:0] = [(lo, mid), (mid + 1, hi)]
            continue
        for x in data:
            if x['id'] in want:
                items[x['id']] = {'name': x['name'], 'source': x.get('source', []), 'sourcemore': x.get('sourcemore', [])}
    json.dump(items, open(sys.argv[2], 'w'), separators=(',', ':'), sort_keys=True)
    print(f'{len(items)} of {len(ids)} items listed on Wowhead', file=sys.stderr)


if __name__ == '__main__':
    main()
