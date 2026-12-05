#!/usr/bin/env python3
"""Build a local spreadsheet of candidate Spoken/5.4.8 matches; never installs audio."""
import argparse
from collections import Counter, defaultdict
import csv
import hashlib
import json
from pathlib import Path
import re
import subprocess
import unicodedata


def canonical(text):
    text = unicodedata.normalize('NFKC', text).casefold().replace('’', '').replace("'", '')
    return re.sub(r'\W+', ' ', text).strip().removeprefix('the ')


def safe(text):
    # A downloaded transcript or place name is plain text, not an Excel formula.
    return "'" + text if text.lstrip().startswith(('=', '+', '-', '@')) else text


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('baseline', type=Path)
    p.add_argument('addons', type=Path)
    p.add_argument('--lua', required=True, type=Path)
    p.add_argument('--output', required=True, type=Path)
    args = p.parse_args()
    if args.output.exists() or args.output.is_symlink():
        p.error('use a fresh output directory')
    data = Path(__file__).resolve().parent
    review = json.loads((data / 'spoken_mop_reviews.json').read_text(encoding='utf8'))
    pack = args.addons / 'SpokenPlacesAudio'
    toc = (pack / 'SpokenPlacesAudio.toc').read_text(encoding='utf-8-sig')
    if not re.search(r'^## Version: ' + re.escape(review['version']) + r'\s*$', toc, re.M):
        p.error('pack version differs from the reviewed version')
    with args.baseline.open(encoding='utf8', newline='') as f:
        areas = list(csv.DictReader(f, delimiter='\t'))
    exported = subprocess.check_output([args.lua, data / 'export_spoken_places.lua', args.addons],
                                       text=True, encoding='utf8')
    clips = list(csv.DictReader(exported.splitlines(), delimiter='\t', quoting=csv.QUOTE_NONE))
    index = defaultdict(list)
    lookup = {}
    for c in clips:
        key = (int(c['spoken_map']), c['sub_key'])
        if key in lookup:
            p.error(f'duplicate Spoken key {key}')
        lookup[key] = c
        if c['zone']:
            index[(canonical(c['zone']), c['sub_key'])].append(c)
        if c['audio'] and not (pack / 'Sounds' / c['audio']).is_file():
            p.error(f"missing installed audio: {c['audio']}")
    pending_reviews = dict(review['reviews'])
    records, selected, usage = [], [], Counter()
    for a in areas:
        ident = f"{a['record']}:{a['id']}"
        zone, sub = a['candidate_key'].split('|', 1)
        clip = None
        note = ''
        if ident in pending_reviews:
            mid, sub_key, status, note = pending_reviews.pop(ident)
            clip = lookup[(mid, sub_key)]
            if not clip['audio_text']:
                p.error(f'{ident}: reviewed candidate has no audio transcript')
            if canonical(clip['zone']) != canonical(zone) and not (mid == 1413 and zone in ('Northern Barrens', 'Southern Barrens') and not sub):
                p.error(f'{ident}: reviewed parent identity changed')
            if canonical(sub) != canonical(sub_key) and (ident, mid, sub_key, sub) != (
                    'area:442', 1439, 'auberdine', 'Ruins of Auberdine'):
                p.error(f'{ident}: reviewed subzone identity changed')
        elif a['narration'] == 'technical_catalog':
            status = 'technical_candidate'
        else:
            candidates = index.get((canonical(zone), canonical(sub)), [])
            if not candidates:
                status = 'no_strict_match'
                note = 'No parent-qualified name match. Check aliases, renamed places and map splits before calling this absent.'
            elif len(candidates) > 1:
                status = 'ambiguous_name'
                note = 'More than one Spoken candidate; do not pick by name alone.'
            else:
                clip = candidates[0]
                if clip['audio_text']:
                    status = 'candidate_unreviewed'
                    note = 'Parent-qualified name match only. Verify location and read the actual audio transcript.'
                elif clip['lore_text']:
                    status = 'text_only_unreviewed'
                else:
                    status = 'no_spoken_script'
        if clip:
            usage[clip['spoken_map'], clip['sub_key']] += 1
        row = [ident, a['map_id'], a['hierarchy'], a['candidate_key'], a['shared_key'], status, note]
        row += [clip[k] for k in ('spoken_map', 'sub_key', 'zone', 'place', 'source', 'audio', 'seconds',
                                 'audio_text', 'lore_text')] if clip else [''] * 9
        records.append(row)
        if ident in review['reviews'] or a['hierarchy'].split(' / ')[0] == 'Eversong Woods':
            selected.append(row)
    if pending_reviews:
        p.error(f'unknown reviewed records: {list(pending_reviews)}')
    if len({r[0] for r in records}) != len(records):
        p.error('duplicate MoP record identity')
    args.output.mkdir(parents=True)
    header = ['mop_record', 'mop_map', 'mop_hierarchy', 'mop_key', 'shared_mop_key', 'status', 'review_note',
              'spoken_map', 'spoken_sub_key', 'spoken_zone', 'spoken_name', 'source', 'spoken_mp3',
              'spoken_seconds', 'spoken_audio_transcript', 'spoken_lore_text', 'mop_rows_for_spoken_key']
    for path, rows in [('World.tsv', records), ('Review-first.tsv', selected)]:
        with (args.output / path).open('w', encoding='utf-8-sig', newline='') as f:
            writer = csv.writer(f, delimiter='\t')
            writer.writerow(header)
            for row in rows:
                n = usage[row[7], row[8]] if row[7] else ''
                writer.writerow([safe(str(v)) for v in [*row, n]])
    counts = Counter(row[5] for row in records)
    report = {'version': review['version'], 'source_entries': len(clips),
              'source_audio_tracks': sum(bool(c['audio']) for c in clips), 'mop_records': len(records),
              'review_first_rows': len(selected), 'mop_status': dict(counts),
              'unique_linked_audio_tracks': len({r[12] for r in records if r[12]}),
              'baseline_sha256': hashlib.sha256(args.baseline.read_bytes()).hexdigest(),
              'spoken_export_sha256': hashlib.sha256(exported.encode('utf8')).hexdigest()}
    output = json.dumps(report, indent=2) + '\n'
    (args.output / 'Summary.json').write_text(output, encoding='utf8')
    print(output, end='')


if __name__ == '__main__':
    main()
