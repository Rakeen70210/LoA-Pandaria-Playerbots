import json, sys, time, urllib.request, urllib.parse
A = {'User-Agent': 'Mozilla/5.0 (LoA research script)'}
API = 'https://wowpedia.fandom.com/api.php'
def get(**p):
    p['format'] = 'json'
    for i in range(4):
        try:
            with urllib.request.urlopen(urllib.request.Request(API + '?' + urllib.parse.urlencode(p), headers=A), timeout=30) as r:
                return json.load(r)
        except Exception as e:
            time.sleep(2 + i * 3)
    raise SystemExit('fail ' + str(p))
def allcats(prefix):
    out, cont = [], {}
    while True:
        d = get(action='query', list='allcategories', acprefix=prefix, aclimit=500, **cont)
        out += [c['*'] for c in d['query']['allcategories']]
        if 'continue' not in d: return out
        cont = {'accontinue': d['continue']['accontinue']}
def members(cat, ns=0):
    out, cont = [], {}
    while True:
        d = get(action='query', list='categorymembers', cmtitle='Category:' + cat, cmlimit=500, cmtype='page|subcat', **cont)
        out += d['query']['categorymembers']
        if 'continue' not in d: return out
        cont = {'cmcontinue': d['continue']['cmcontinue']}
if __name__ == '__main__':
  cats = [c for c in allcats('Removed') if any(w in c.lower() for w in ('item', 'mount', 'pet', 'toy', 'weapon', 'armor', 'reward', 'black market', 'feat', 'promotional', 'companion', 'tabard', 'recipe', 'pattern', 'schematic', 'plans', 'formula', 'design', 'manual'))]
  cats += ['Unavailable mounts', 'Unobtainable']
  for extra in ('Promotional items', 'Trading Card Game items', 'Trading Card Game loot', 'Blizzard Store items', 'Unobtainable items', 'Unobtainable pets', 'Unobtainable mounts', 'Removed items', 'Unavailable items', 'Unavailable companions'):
      cats.append(extra)
  seen, pages = set(), {}
  queue = list(dict.fromkeys(cats))
  while queue:
      c = queue.pop(0)
      if c in seen: continue
      seen.add(c)
      for m in members(c):
          t = m['title']
          if t.startswith('Category:'):
              sub = t[9:]
              if sub not in seen and len(seen) < 3000: queue.append(sub)
          elif m['ns'] == 0:
              pages.setdefault(t, set()).add(c)
  json.dump({k: sorted(v) for k, v in pages.items()}, open('wp_pages.json', 'w'))
  print('categories', len(seen), 'pages', len(pages))
