#!/usr/bin/env python3
"""Seed a review ledger without inferring playability or identity from a clip key."""
import argparse
from collections import Counter
import csv
import hashlib
import json
from pathlib import Path
import shutil


def sha256(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('coverage', type=Path)
    parser.add_argument('catalog', type=Path)
    parser.add_argument('installed_manifest', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    with args.coverage.open(encoding='utf8', newline='') as stream:
        rows = list(csv.DictReader(stream, delimiter='\t'))
    catalog = json.loads(args.catalog.read_text(encoding='utf8'))
    keys = Counter(r['candidate_key'] for r in rows)
    if not rows or set(keys) != set(catalog['scripts']):
        parser.error('coverage keys do not match catalog')
    if any(catalog['scripts'][r['candidate_key']] != r['script'] for r in rows):
        parser.error('coverage text does not match catalog')
    if any(key in keys or target not in keys for key, target in catalog['aliases'].items()):
        parser.error('invalid catalog aliases')
    record_ids = [f"{r['record']}:{r['id']}" for r in rows]
    if len(set(record_ids)) != len(record_ids):
        parser.error('duplicate raw record identity')
    args.output.mkdir(parents=True)
    for path, name in [(args.coverage, 'BaselineCoverage.tsv'), (args.catalog, 'BaselineCatalog.json'),
                       (args.installed_manifest, 'InstalledAreaManifest.lua')]:
        shutil.copyfile(path, args.output / name)
    counts = Counter()
    with (args.output / 'AtlasLedger.tsv').open('w', encoding='utf8', newline='') as stream:
        out = csv.writer(stream, delimiter='\t')
        out.writerow(('record_id', 'place_id', 'map_id', 'map_type', 'parent_id', 'hierarchy', 'prior_key',
                      'prior_source', 'terrain_or_wmo', 'disposition', 'reachability', 'research_packet',
                      'script_rev', 'audio', 'runtime', 'release', 'blocker'))
        for ident, row in zip(record_ids, rows):
            key = row['candidate_key']
            if key in catalog['excluded']:
                disposition = 'technical_candidate'
            elif keys[key] > 1:
                disposition = 'shared_key_review'
            else:
                disposition = 'place_candidate'
            counts[disposition] += 1
            out.writerow((ident, '', row['map_id'], row['map_type'], row['parent_id'], row['hierarchy'], key,
                          row['narration'], row['terrain_or_wmo'], disposition, 'unverified', '', '', '',
                          'unverified', 'not_released', 'needs classification and live evidence'))
    snapshot = {p.name: sha256(p) for p in args.output.iterdir() if p.name != 'AtlasLedger.tsv'}
    (args.output / 'Snapshot.json').write_text(json.dumps({'client': '5.4.8.18414 enUS', 'sha256': snapshot,
        'records': len(rows), 'prior_keys': len(keys), 'shared_keys': sum(n > 1 for n in keys.values()),
        'aliases': len(catalog['aliases']), 'dispositions': dict(counts)}, indent=2) + '\n', encoding='utf8')
    print(f'{len(rows)} raw records seeded; no places marked live-verified: {dict(counts)}')


if __name__ == '__main__':
    main()
