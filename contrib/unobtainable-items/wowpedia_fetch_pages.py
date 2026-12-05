import json, re
from wowpedia_fetch_categories import get
pages = json.load(open('wp_pages.json'))
titles = list(pages)
info = {}
for i in range(0, len(titles), 50):
    d = get(action='query', prop='revisions', rvprop='content', rvslots='main', titles='|'.join(titles[i:i+50]))
    for p in d['query']['pages'].values():
        if 'revisions' not in p: continue
        txt = p['revisions'][0]['slots']['main']['*']
        ids = re.findall(r'\|\s*(?:id|itemid|item ?id)\s*=\s*(\d+)', txt, re.I)
        rem = re.findall(r'\{\{\s*(?:Removed|Removed with patch|Patch removed|Removedfeature|Removed from game)[^}]*?(\d+\.\d+(?:\.\d+)?)', txt, re.I)
        rem += re.findall(r'(?:removed|no longer (?:available|obtainable))[^.\n]{0,80}?patch\s*(\d+\.\d+(?:\.\d+)?)', txt, re.I)
        rem += re.findall(r'\{\{\s*Patch\s+(\d+\.\d+(?:\.\d+)?)\s*\|\s*note\s*=\s*Removed', txt, re.I)
        beta = bool(re.search(r'\{\{\s*Removedfrombeta|never made it (?:out of|into|past)|never (?:been )?(?:released|implemented|available)|not (?:available|obtainable) (?:in|to) (?:the )?(?:live|players)', txt, re.I))
        promo = bool(re.search(r'Trading Card Game|\bTCG\b|promotion|Blizzard Store|Pet Store|Collector.s Edition|BlizzCon|Recruit-A-Friend', txt, re.I))
        info[p['title']] = {'ids': ids[:3], 'removed': rem[:3], 'cats': pages.get(p['title'], []), 'never_released': beta, 'promo': promo}
json.dump(info, open('wp_info.json', 'w'), indent=0)
print(len(info), sum(1 for v in info.values() if v['ids']), sum(1 for v in info.values() if v['removed']))
