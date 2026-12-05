#!/usr/bin/env python3
"""Reconcile authored draft manuscripts against 5.4.8 records, not autoplay keys."""
import argparse
from collections import Counter
import csv
import json
from pathlib import Path
import re

HEADING = re.compile(r'^## (.+) — ((?:area|map):\d+(?:, (?:area|map):\d+)*)$', re.M)


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('baseline', type=Path)
    cli.add_argument('pilot', type=Path)
    cli.add_argument('manuscripts', type=Path)
    args = cli.parse_args()
    with args.baseline.open(encoding='utf8', newline='') as stream:
        rows = list(csv.DictReader(stream, delimiter='\t'))
    ids = {f"{r['record']}:{r['id']}": r for r in rows}
    if len(ids) != len(rows):
        cli.error('duplicate baseline records')
    assigned = {}
    by_parent = Counter()
    takes = 0

    def add(name, records):
        nonlocal takes
        if not records:
            cli.error(f'{name}: no record binding')
        for ident in records:
            if ident not in ids or ident in assigned:
                cli.error(f'{name}: unknown or already assigned {ident}')
            assigned[ident] = name
            by_parent[ids[ident]['hierarchy'].split(' / ')[0]] += 1
        takes += 1

    for p in json.loads(args.pilot.read_text(encoding='utf8'))['places']:
        if not p['sources'] or not p['paragraphs'] or not all(t.strip() for t in p['paragraphs']):
            cli.error(f"{p['name']}: missing evidence or manuscript")
        add(p['name'], p['records'])
    for path in sorted(args.manuscripts.glob('*.md')):
        text = path.read_text(encoding='utf8')
        for match in HEADING.finditer(text):
            name, keys = match.groups()
            body = text[match.end():].split('\n## ', 1)[0].strip()
            evidence, _, spoken = body.partition('\n\n')
            if not evidence.startswith('*Evidence: ') or not spoken.strip():
                cli.error(f'{path.name}: {name}: missing evidence line or manuscript')
            add(name, keys.split(', '))
    totals = Counter(r['hierarchy'].split(' / ')[0] for r in rows)
    print(f'{takes} draft scripts, {len(assigned)}/{len(ids)} raw records linked (not live coverage):')
    for parent, count in sorted(by_parent.items()):
        print(f'  {parent}: {count}/{totals[parent]} raw records linked')
    print(f'{len(ids) - len(assigned)} raw records without a linked draft; includes unresolved and technical candidates.')


if __name__ == '__main__':
    main()
