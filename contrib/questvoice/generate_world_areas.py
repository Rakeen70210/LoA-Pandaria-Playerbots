#!/usr/bin/env python3
"""Generate map-grounded 18414 area introductions plus an auditable coverage report."""
import argparse
import csv
import json
import re
import struct
from collections import Counter, defaultdict
from pathlib import Path

from area_inventory import ancestry, inventory, read_dbc
from import_pack import unique_pairs

TECHNICAL = re.compile(r"\b(?:unused|do not use|test(?:ing)?|debug|dev(?:elopment)?|deprecated|delete me|prototype|temp)\b", re.I)
TAG = re.compile(r"<[^>]+>|\$[bB]|\|n")
MAP_KINDS = {1: "dungeon", 2: "raid", 3: "battleground", 4: "arena", 5: "scenario"}


def clean(text):
    return ' '.join(TAG.sub(' ', text).replace('\u2019', "'").split())


def dbc_strings(path, columns, indices):
    data = path.read_bytes()
    magic, count, fields, size, length = struct.unpack_from('<4s4I', data)
    end = 20 + count * size
    if (magic, fields, size, len(data)) != (b'WDBC', columns, columns * 4, end + length):
        raise ValueError(f'unexpected DBC layout: {path}')
    blob = data[end:]
    for row in struct.iter_unpack(f'<{columns}I', data[20:end]):
        yield row, [blob[row[i]:].split(b'\0', 1)[0].decode('utf8') for i in indices]


def terrain_edges(directory, areas):
    tiles = {}
    for path in sorted(directory.glob('*.map')):
        with path.open('rb') as stream:
            magic, version, _, offset, size = struct.unpack('<4s4I', stream.read(20))
            if (magic, version) != (b'MAPS', 10):
                raise ValueError(f'not a 5.4.8 extracted terrain file: {path}')
            if not offset:
                continue
            stream.seek(offset)
            block = stream.read(size)
        magic, flags, default = struct.unpack_from('<4sHH', block)
        if magic != b'AREA':
            raise ValueError(f'invalid area section: {path}')
        values = (default,) * 256 if flags & 1 else struct.unpack_from('<256H', block, 8)
        tiles[tuple(int(x) for x in path.stem.split('_'))] = values
    edges = defaultdict(Counter)
    seen = set()
    def add(a, b):
        if a != b and a in areas and b in areas:
            edges[a][b] += 1
            edges[b][a] += 1
    for (map_id, x, y), grid in tiles.items():
        seen.update(grid)
        east = tiles.get((map_id, x + 1, y))
        south = tiles.get((map_id, x, y + 1))
        for i, area in enumerate(grid):
            if i % 16 < 15:
                add(area, grid[i + 1])
            elif south:
                add(area, south[i - 15])
            if i < 240:
                add(area, grid[i + 16])
            elif east:
                add(area, east[i - 240])
    return edges, seen


def merge_scripts(paths):
    scripts = {}
    for path in paths:
        zones = json.loads(path.read_text(encoding='utf8'), object_pairs_hook=unique_pairs)
        for zone, children in zones.items():
            for child, script in children.items():
                key = f'{zone}|{child}'
                if key in scripts:
                    raise ValueError(f'duplicate authored key: {key}')
                scripts[key] = script
    return scripts


def generate(dbc, terrain, authored):
    areas = read_dbc(dbc / 'AreaTable.dbc', 30, 13)
    maps = read_dbc(dbc / 'Map.dbc', 19, 5)
    rows = inventory(dbc, {})
    edges, terrain_ids = terrain_edges(terrain, areas)
    interiors = {r[10] for r, _ in dbc_strings(dbc / 'WMOAreaTable.dbc', 15, [])}
    journal = {r[1]: (r[2], name, clean(text)) for r, (name, text) in
               dbc_strings(dbc / 'JournalInstance.dbc', 8, [6, 7])}
    map_texts = {r[0]: clean(a or b) for r, (a, b) in dbc_strings(dbc / 'Map.dbc', 19, [7, 8])}
    poi = defaultdict(set)
    for r, (n, d) in dbc_strings(dbc / 'AreaPOI.dbc', 23, [17, 18]):
        if n and clean(d) and clean(d) != n:
            poi[r[14], n].add(clean(d))
    children = defaultdict(list)
    for i, (r, n) in areas.items():
        if n and not TECHNICAL.search(n):
            children[r[2]].append(i)
    all_rows = defaultdict(list)
    for row in rows:
        all_rows[row['candidate_key']].append(row)
    scripts = dict(authored)
    sources = {k: 'authored' for k in authored}
    potential_aliases = defaultdict(set)

    def names(ids, omit):
        result = []
        for i in ids:
            n = clean(areas[i][1])
            if n and n not in omit and n not in result and not TECHNICAL.search(n):
                result.append(n)
                if len(result) == 2:
                    break
        return ' and '.join(result)

    for key, occurrences in sorted(all_rows.items()):
        # A real map record is preferred as the instance entrance. For same-name
        # areas use the richest location evidence, but report the shared key.
        item = max(occurrences, key=lambda a: (a['record'] == 'map', a['id'] in terrain_ids,
                                               a['id'] in interiors, sum(edges[a['id']].values())))
        zone, sub = key.split('|', 1)
        instance = zone.startswith('@instance:')
        name = clean(item['name']) or item['name']
        map_name = clean(item['map'])
        ident = item['id']
        mid = item['map_id']
        chain = ancestry(ident, areas) if item['record'] == 'area' else []
        root = areas[chain[-1]][1] if chain else ''
        parent = clean(areas[chain[1]][1]) if len(chain) > 1 else ''
        if instance and not sub:
            title = journal.get(mid, (0, '', ''))[1]
            if title and title != zone[10:]:
                potential_aliases[f'@instance:{title}|'].add(key)
        if sub:
            for entry in occurrences:
                ids = ancestry(entry['id'], areas)
                for area_id in ids[1:]:
                    alternate = areas[area_id][1]
                    if alternate:
                        potential_aliases[f'{alternate}|{sub}'].add(key)
                if instance:
                    title = journal.get(entry['map_id'], (0, '', ''))[1]
                    if title:
                        potential_aliases[f'@instance:{title}|{sub}'].add(key)
        if key in scripts:
            continue
        kind = MAP_KINDS.get(item['map_type'])
        technical = bool(TECHNICAL.search(item['name']) or TECHNICAL.search(item['map']))
        if item['record'] == 'map' and not technical:
            journal_text = journal.get(mid, (0, '', ''))[2]
            description = journal_text or map_texts.get(mid)
            if description and len(description) > 15:
                # Limit to complete opening sentences, not a mid-sentence cut.
                sentences = re.split(r'(?<=[.!?])\s+', description)
                excerpt = sentences[0]
                if len(sentences) > 1 and len(excerpt) + len(sentences[1]) <= 285:
                    excerpt += ' ' + sentences[1]
                scripts[key] = excerpt
                sources[key] = 'encounter_journal' if journal_text else 'map_description'
                continue
        if technical:
            text = f'The old maps record {name}'
            if map_name and map_name != name:
                text += f' under {map_name}'
            text += '. This entry has no confirmed account among the travelled places of this era.'
            sources[key] = 'technical_catalog'
        else:
            if not sub and instance and kind:
                text = f'{name} is marked as a {kind} on the maps of this era.'
            elif parent and parent != name:
                text = f'{name} lies within {parent}.'
            elif instance and map_name and map_name != name:
                text = f'{name} is a part of {map_name}.'
            elif map_name and name != map_name:
                text = f'{name} is charted on the maps of {map_name}.'
            else:
                text = f'The maps of this era mark this place as {name}.'
            own = set([name, parent, map_name, root])
            vicinity = names((i for i, _ in edges[ident].most_common() if areas[i][0][1] == mid), own) if chain else ''
            landmarks = names(children[ident], own) if chain else names(
                (i for i, (r, _) in areas.items() if r[1] == mid and not r[2]), own)
            markers = poi.get((mid, item['name']), set())
            if len(markers) == 1 and not instance:
                marker = next(iter(markers))
                text += f' The map marks it as {marker.rstrip(".!?")}.'
                sources[key] = 'map_point'
            elif landmarks:
                text += f' Its named places include {landmarks}.'
                sources[key] = 'named_landmarks'
            elif vicinity:
                text += f' It meets {vicinity} along its mapped boundaries.'
                sources[key] = 'terrain_boundaries'
            elif parent and root and parent != root and name != root:
                text += f' This is part of the wider country of {clean(root)}.'
                sources[key] = 'area_hierarchy'
            else:
                sources[key] = 'catalog_context'
        scripts[key] = text
    aliases = {alias: next(iter(targets)) for alias, targets in potential_aliases.items()
               if len(targets) == 1 and alias not in scripts}
    for row in rows:
        key = row['candidate_key']
        row.pop('draft')
        row['narration'] = sources[key]
        row['terrain_or_wmo'] = ('yes' if row['record'] == 'area' and
                                  row['id'] in (terrain_ids | interiors) else '')
        row['script'] = scripts[key]
    return scripts, aliases, rows


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('client', type=Path, help='client data extraction containing dbc/ and maps/')
    cli.add_argument('authored', type=Path, nargs='+')
    cli.add_argument('--output', type=Path, required=True)
    args = cli.parse_args()
    scripts, aliases, rows = generate(args.client / 'dbc', args.client / 'maps', merge_scripts(args.authored))
    args.output.mkdir(parents=True, exist_ok=True)
    excluded = sorted({row['candidate_key'] for row in rows if row['narration'] == 'technical_catalog'})
    (args.output / 'catalog.json').write_text(json.dumps({'scripts': scripts, 'aliases': aliases, 'excluded': excluded},
                                                          ensure_ascii=False, indent=2, sort_keys=True) + '\n', encoding='utf8')
    with (args.output / 'AreaCoverage.tsv').open('w', encoding='utf8', newline='') as stream:
        writer = csv.DictWriter(stream, fieldnames=list(rows[0]), delimiter='\t')
        writer.writeheader()
        writer.writerows(rows)
    print(f'{len(rows)} records; {len(scripts)} clips; {len(aliases)} alternative bindings')
    print(dict(sorted(Counter(row['narration'] for row in rows).items())))


if __name__ == '__main__':
    main()
