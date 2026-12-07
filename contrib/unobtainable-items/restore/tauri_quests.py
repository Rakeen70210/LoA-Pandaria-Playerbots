#!/usr/bin/env python3
"""Fetch MoP 5.4.8 quest start/end data from TauriShoot (mop-shoot.tauri.hu) for a list of quest IDs.

Usage: tauri_quests.py QUESTLIST.txt OUT.json
Pages are cached in cache/quest/<id>.html, so re-runs only fetch what is missing."""
import json, os, re, sys, time, urllib.request, concurrent.futures

BASE = 'http://mop-shoot.tauri.hu/?quest='
UA = 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 Chrome/131 Safari/537.36'
CACHE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'cache', 'quest')

def fetch(q):
    path = os.path.join(CACHE, f'{q}.html')
    if os.path.exists(path) and os.path.getsize(path) > 0:
        return open(path, encoding='utf8', errors='replace').read()
    for attempt in range(4):
        try:
            req = urllib.request.Request(BASE + str(q), headers={'User-Agent': UA})
            html = urllib.request.urlopen(req, timeout=40).read().decode('utf8', 'replace')
            open(path, 'w', encoding='utf8').write(html)
            time.sleep(0.3)
            return html
        except Exception:
            time.sleep(3 * (attempt + 1))
    return ''

def section(html, label):
    i = html.find(f'> {label}:')
    if i < 0:
        return None
    j = html.find('</li>', i)
    return html[i:j]

def parse(html):
    out = {'exists': 'quest_start.gif' in html or 'quest_end.gif' in html or '<h1>' in html}
    m = re.search(r'<h1[^>]*>([^<]+)</h1>', html)
    out['title'] = m.group(1).strip() if m else ''
    for label in ('Start', 'End'):
        sec = section(html, label) or ''
        out[label.lower()] = {
            'npc': [int(x) for x in re.findall(r'\?npc=(\d+)', sec)],
            'object': [int(x) for x in re.findall(r'\?object=(\d+)', sec)],
            'item': [int(x) for x in re.findall(r'\?item=(\d+)', sec)],
        }
    return out

def main():
    qs = [int(l) for l in open(sys.argv[1]) if l.strip()]
    os.makedirs(CACHE, exist_ok=True)
    res = {}
    with concurrent.futures.ThreadPoolExecutor(4) as ex:
        for q, html in zip(qs, ex.map(fetch, qs)):
            res[q] = parse(html) if html else None
    json.dump(res, open(sys.argv[2], 'w'), indent=1)
    have = sum(1 for v in res.values() if v and (v['start']['npc'] or v['start']['object'] or v['start']['item']))
    print(f'{len(qs)} quests, {have} with a start on TauriShoot')

if __name__ == '__main__':
    main()
