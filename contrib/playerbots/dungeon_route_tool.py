#!/usr/bin/env python3
"""Dungeon Clear route tool (staging only).

Turns a route spec (anchors, boss spots) into a draft route for the legends_dungeon_* world
tables, using a staging GM character in a disposable instance and the staging world database:

  draft  walks every leg with `.legends dungeon path` (the same navmesh rules the bots use),
         lists the creature spawns within each path segment's corridor (the draft allowlist,
         to prune by hand) and writes the route as SQL rows.
  check  runs `.legends dungeon check` (every leg of the loaded route walks) after visiting
         the route's anchors so the navmesh tiles are loaded.
  sql    writes the SQL rows straight from the spec's own pull and avoid lists (no GM; for
         accepted routes with `fixed` lists, and for staging-only variants).
  lint   offline self-check against the staging world database and the instance script source:
         every boss, object and door is spawned on the map, no pulled unit is a boss, and every
         `encounter_data` is a case of the instance script's GetData.
  bosses lists the map's encounters from the client's DungeonEncounter.dbc with the matching
         creature entries and the instance script's GetData cases, to fill in boss segments.

The GM character (draft, check) must be on a staging account with a temporary GM grant; remove
the grant afterwards. The tool refuses the live world port and database socket.

Spec (JSON):
  {"route": 1, "map": 574, "difficulty": 1, "name": "...", "min_level": 68, "wing": "",
   "partial": false (true: stops before the dungeon's last boss; it ends "finished", not "dungeon complete"),
   "segments": [
     {"name": "...", "kind": "path", "corridor": 26, "anchors": [[x, y, z], ...],
      "avoid": [entry...], "exclude": [entry...], "pull": [entry...], "fixed": false, "min_pull": 0,
      "clear": false (true: every pulled unit must die before the route goes on; nothing is left alone),
      "hold": false (true: the tank holds its ground in this section, as on LegendsBots.DungeonClear.HoldPullSpot routes)},
     (fixed: true keeps exactly the spec's pull and avoid lists, for segments already accepted)
     {"name": "...", "kind": "boss", "boss": entry, "tank": [x, y, z], "party": [x, y, z],
      "pull_range": 29, "encounter_data": id},
     {"name": "...", "kind": "interact", "object": gameobject entry, "tank": [x, y, z], "party": [x, y, z],
      "door": 0, "encounter_data": 0, "wait_value": 3, "timeout": 0},
     {"name": "...", "kind": "wait", "door": gameobject entry, "encounter_data": id, "wait_value": 3,
      "boss": creature entry (must become attackable), "tank"/"party": optional, "timeout": 0},
     {"name": "...", "kind": "drop", "tank": [x, y, z] (top of the ledge), "party": [x, y, z] (the landing,
      1-12 yards lower and at most 15 yards away; for a step down the navmesh does not join)}]}
"""
import argparse
import glob
import json
import os
import math
import pathlib
import re
import struct
import subprocess
import sys
import time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / 'headless-client'))
import headless as mop  # noqa: E402

LIVE_WORLD_PORTS = {8085}
LIVE_SOCKETS = {'/run/loa-mysql/mysql.sock'}
POINT = re.compile(r'\((-?[\d.]+), (-?[\d.]+), (-?[\d.]+)\)')
# creature_template.unit_flags that make a spawn no pull target: NON_ATTACKABLE, IMMUNE_TO_PC, NOT_SELECTABLE
UNPULLABLE_FLAGS = 0x2 | 0x100 | 0x2000000
FRIENDLY_FACTIONS = {31, 35, 114, 188}
CORRIDOR_HEIGHT = 5.0  # the planner's corridorHeight
REPO = pathlib.Path(__file__).resolve().parents[2]


def sql(args, query):
    out = subprocess.check_output(['mariadb', '--no-defaults', '--protocol=socket', '--socket=' + args.socket,
                                   '-uroot', '-NB', args.world_db, '-e', query], text=True)
    return [line.split('\t') for line in out.splitlines() if line]


class Gm:
    def __init__(self, args):
        password = pathlib.Path(args.password_file).read_text().strip()
        host, auth_port = args.auth.split(':')
        world_host, world_port = args.world.split(':')
        if int(world_port) in LIVE_WORLD_PORTS:
            raise SystemExit('refusing the live world port')
        key = mop.auth_login(host, int(auth_port), args.account, password)
        self.w = mop.WorldClient(world_host, int(world_port), key, args.account)
        self.w.handshake(key, realm_id=1)
        meta = next(c for c in self.w.char_enum() if c['name'] == args.character)
        assert self.w.player_login(meta['guid'])
        self.w.language = mop.LANG_COMMON
        self.w.pump(2)

    def send(self, text, wait=1.5):
        start = time.time()
        self.w.send_chat('say', text)
        self.w.pump(wait)
        return [line for when, kind, line in self.w.chat_lines if when >= start and kind == 'SYSTEM']

    def go(self, point, map_id=None):
        self.send('.go xyz %.2f %.2f %.2f%s' % (*point, '' if map_id is None else ' %d' % map_id), 3)

    def path(self, goal):
        lines = self.send('.legends dungeon path %.2f %.2f %.2f' % tuple(goal), 2)
        if not lines or not lines[0].startswith('Ground path'):
            return None, (lines[0] if lines else 'no reply')
        return [tuple(map(float, m)) for line in lines[1:] for m in POINT.findall(line)], lines[0]

    def close(self):
        # GM mode stays on: switching it off inside the dungeon would put the character in combat.
        self.w.logout()
        self.w.s.close()


def enter(gm, spec, first):
    gm.send('.gm on')
    gm.go(first, spec['map'])
    gps = gm.send('.gps', 2)
    text = ' '.join(gps)
    if 'Map: %d ' % spec['map'] not in text or 'Difficulty: %d ' % spec['difficulty'] not in text:
        raise SystemExit('not in map %d difficulty %d: %s' % (spec['map'], spec['difficulty'], gps))
    print('-- instance:', ' '.join(gm.send('.instance listbinds')), flush=True)


def walk_segments(gm, spec):
    """Each path segment's walk, leg by leg, from the anchors; None where a leg fails."""
    walks = []
    previous = None
    for index, segment in enumerate(spec['segments']):
        if segment['kind'] != 'path':
            if 'party' in segment:
                previous = segment['party']
            walks.append(None)
            continue
        anchors = [tuple(a) for a in segment['anchors']]
        legs = list(zip(anchors, anchors[1:]))
        if previous and math.dist(previous, anchors[0]) > 1.0:
            legs.insert(0, (tuple(previous), anchors[0]))
        points = []
        for start, goal in legs:
            gm.go(start)
            leg, head = gm.path(goal)
            if leg is None:
                print('-- segment %d (%s): %s -> %s FAILED: %s' % (index, segment['name'], start, goal, head), flush=True)
                points = None
                break
            points += leg if not points else leg[1:]
        if points:
            length = sum(math.dist(a, b) for a, b in zip(points, points[1:]))
            print('-- segment %d (%s): %d legs, %d yards' % (index, segment['name'], len(legs), length), flush=True)
        walks.append(points)
        previous = anchors[-1]
    return walks


def spawns(args, spec):
    rows = sql(args, (
        "SELECT c.guid, c.id, t.name, c.position_x, c.position_y, c.position_z, t.unit_flags, t.faction, t.npcflag, "
        "t.flags_extra, IFNULL(ca.path_id, 0) FROM creature c JOIN creature_template t ON t.entry = c.id "
        "LEFT JOIN creature_addon ca ON ca.guid = c.guid WHERE c.map = %d AND c.spawnMask & %d" %
        (spec['map'], 1 << spec['difficulty'])))
    result = []
    for guid, entry, name, x, y, z, flags, faction, npcflag, extra, path in rows:
        at = [(float(x), float(y), float(z))]
        if int(path):
            at += [tuple(map(float, r)) for r in sql(args, 'SELECT position_x, position_y, position_z FROM waypoint_data '
                                                           'WHERE id = %d' % int(path))]
        result.append({'guid': int(guid), 'entry': int(entry), 'name': name, 'at': at,
                       'pullable': not (int(flags) & UNPULLABLE_FLAGS) and int(faction) not in FRIENDLY_FACTIONS and
                       not int(npcflag) and not (int(extra) & 0x80)})
    return result


def nearest(point, walk):
    best = None
    for q in walk:
        d = math.hypot(point[0] - q[0], point[1] - q[1])
        if best is None or d < best[0]:
            best = (d, abs(point[2] - q[2]))
    return best


def draft(args, spec):
    segments = spec['segments']
    first = next(tuple(s['anchors'][0]) for s in segments if s['kind'] == 'path')
    gm = Gm(args)
    try:
        enter(gm, spec, first)
        walks = walk_segments(gm, spec)
    finally:
        gm.close()
    if any(walk is None for walk, s in zip(walks, segments) if s['kind'] == 'path'):
        raise SystemExit('a leg failed; fix the anchors first')
    all_spawns = spawns(args, spec)
    bosses = {s['boss'] for s in segments if s['kind'] == 'boss'}
    units = {}
    for index, (segment, walk) in enumerate(zip(segments, walks)):
        if segment['kind'] != 'path':
            continue
        corridor = float(segment.get('corridor', 26))
        found = {}
        for spawn in all_spawns:
            hits = [nearest(p, walk) for p in spawn['at']]
            hit = min((h for h in hits if h[1] <= CORRIDOR_HEIGHT), default=None)
            if hit and hit[0] <= corridor:
                found.setdefault(spawn['entry'], []).append((spawn, hit))
        print('-- segment %d (%s), corridor %d:' % (index, segment['name'], corridor))
        pull, avoid = set(segment.get('pull', [])), set(segment.get('avoid', []))
        for entry, hits in sorted(found.items()):
            name = hits[0][0]['name']
            what = ('avoid (boss)' if entry in bosses else 'exclude (spec)' if entry in segment.get('exclude', []) else
                    'listed (spec)' if segment.get('fixed') else
                    'skip (not attackable/friendly)' if not hits[0][0]['pullable'] else 'pull')
            if what == 'pull':
                pull.add(entry)
            elif what.startswith('avoid'):
                avoid.add(entry)
            print('--   %6d %-28s x%-2d nearest %4.1f yd  %s' % (entry, name, len(hits), min(h[1][0] for h in hits), what))
        units[index] = (sorted(pull - avoid), sorted(avoid))
    write_sql(args, spec, units, 'draft route %d from %s; prune the allowlists by hand, then check on staging' %
              (spec['route'], args.spec))


def quote(text):
    return "'%s'" % text.replace('\\', '\\\\').replace("'", "\\'")


def write_sql(args, spec, units, title):
    """The route as rows for the legends_dungeon_* tables; `units`: {segment index: (pull, avoid)}."""
    route = spec['route']
    out = ['-- ' + title,
           'DELETE FROM `legends_dungeon_unit` WHERE `route` = %d;' % route,
           'DELETE FROM `legends_dungeon_point` WHERE `route` = %d;' % route,
           'DELETE FROM `legends_dungeon_segment` WHERE `route` = %d;' % route,
           'DELETE FROM `legends_dungeon_route` WHERE `id` = %d;' % route]
    columns = ['id', 'map', 'difficulty', 'name', 'min_level', 'enabled'] + (['wing'] if spec.get('wing') else []) + \
        (['partial'] if spec.get('partial') else [])
    values = [str(route), str(spec['map']), str(spec['difficulty']), quote(spec['name']), str(spec['min_level']),
              str(spec.get('enabled', 1))] + ([quote(spec['wing'])] if spec.get('wing') else []) + \
        (['1'] if spec.get('partial') else [])
    out += ['INSERT INTO `legends_dungeon_route` (%s) VALUES' % ', '.join('`%s`' % c for c in columns),
            '(%s);' % ', '.join(values)]
    waits = any(s['kind'] in ('interact', 'wait') for s in spec['segments'])
    clears = any(s.get('clear') for s in spec['segments'])
    holds = any(s.get('hold') for s in spec['segments'])
    seg_columns = ['route', 'segment', 'name', 'kind', 'corridor', 'boss', 'tank_x', 'tank_y', 'tank_z', 'party_x',
                   'party_y', 'party_z', 'pull_range', 'encounter_data', 'min_pull'] + \
        (['object', 'door', 'wait_value', 'timeout'] if waits else []) + (['clear'] if clears else []) + (['hold'] if holds else [])
    seg_rows, point_rows, unit_rows = [], [], []
    for index, segment in enumerate(spec['segments']):
        kind = segment['kind']
        t, p = segment.get('tank', [0, 0, 0]), segment.get('party', [0, 0, 0])
        row = [route, index, quote(segment['name']), quote(kind),
               '%g' % (segment.get('corridor', 26) if kind == 'path' else 0), segment.get('boss', 0),
               *('%g' % v for v in t), *('%g' % v for v in p),
               '%g' % (segment.get('pull_range', 29) if kind == 'boss' else 0), segment.get('encounter_data', 0),
               '%g' % segment.get('min_pull', 0)]
        if waits:
            row += [segment.get('object', 0), segment.get('door', 0), segment.get('wait_value', 3), segment.get('timeout', 0)]
        if clears:
            row += [1 if segment.get('clear') else 0]
        if holds:
            row += [1 if segment.get('hold') else 0]
        seg_rows.append('(%s)' % ', '.join(str(v) for v in row))
        if kind != 'path':
            continue
        for k, a in enumerate(segment['anchors']):
            point_rows.append('(%d, %d, %d, %g, %g, %g)' % (route, index, k, *a))
        pull, avoid = units[index]
        unit_rows += ["(%d, %d, %d, 'pull')" % (route, index, e) for e in pull]
        unit_rows += ["(%d, %d, %d, 'avoid')" % (route, index, e) for e in avoid]
    out += ['INSERT INTO `legends_dungeon_segment` (%s) VALUES' % ', '.join('`%s`' % c for c in seg_columns),
            ',\n'.join(seg_rows) + ';']
    if point_rows:
        out += ['INSERT INTO `legends_dungeon_point` (`route`, `segment`, `point`, `x`, `y`, `z`) VALUES',
                ',\n'.join(point_rows) + ';']
    if unit_rows:
        out += ['INSERT INTO `legends_dungeon_unit` (`route`, `segment`, `entry`, `role`) VALUES', ',\n'.join(unit_rows) + ';']
    pathlib.Path(args.out).write_text('\n'.join(out) + '\n')
    print('-- wrote', args.out)


def spec_sql(args, spec):
    """SQL from the spec's own lists, no GM: every path segment must list what it pulls (`fixed`)."""
    units = {}
    for index, segment in enumerate(spec['segments']):
        if segment['kind'] != 'path':
            continue
        if not segment.get('fixed'):
            raise SystemExit('segment %d (%s) has no fixed pull list; draft it first' % (index, segment['name']))
        units[index] = (sorted(set(segment.get('pull', [])) - set(segment.get('avoid', []))), sorted(segment.get('avoid', [])))
    write_sql(args, spec, units, 'route %d from %s' % (spec['route'], args.spec))


def instance_script(args, map_id):
    """(GetData case names, {DATA_/BOSS_ name: value}, uses boss states) for the map's instance script, from the source."""
    rows = sql(args, 'SELECT script FROM instance_template WHERE map = %d' % map_id)
    if not rows or not rows[0][0]:
        return None
    name = rows[0][0]
    files = [f for f in glob.glob(str(REPO / 'src/server/scripts/**/*.cpp'), recursive=True)
             if '"%s"' % name in open(f, errors='replace').read()]
    if not files:
        return None
    folder = os.path.dirname(files[0])
    text = open(files[0], errors='replace').read()
    values = {}
    for f in glob.glob(folder + '/*.h') + glob.glob(folder + '/*.cpp'):
        source = open(f, errors='replace').read()
        for key, value in re.findall(r'\b((?:DATA|BOSS|TYPE)_[A-Z0-9_]+)\s*=\s*(\d+)', source):
            values.setdefault(key, int(value))
        # enumerators without an explicit value count on from the one before (Blackfathom Deeps: TYPE_GELIHAST, TYPE_KELRIS...)
        for body in re.findall(r'\benum\b[^{;]*\{([^}]*)\}', source):
            next_value = 0
            for item in re.sub(r'//[^\n]*|/\*.*?\*/', '', body, flags=re.S).split(','):
                m = re.match(r'\s*([A-Za-z_][A-Za-z0-9_]*)\s*(?:=\s*(\d+))?\s*$', item)
                if not m:
                    next_value = None
                    continue
                if m.group(2) is not None:
                    next_value = int(m.group(2))
                if next_value is None:
                    continue
                if re.match(r'(?:DATA|BOSS|TYPE)_', m.group(1)):
                    values.setdefault(m.group(1), next_value)
                next_value += 1
    def switch_cases(function):
        """The case names of the script's `function(uint32 ...)` body, or None without such a body."""
        body = re.search(function + r'\s*\(\s*uint32[^)]*\)\s*(?:const\s*)?(?:override\s*)?\{', text)
        if not body:
            return None
        depth, i = 1, body.end()
        while depth and i < len(text):
            depth += {'{': 1, '}': -1}.get(text[i], 0)
            i += 1
        code = text[body.end():i]
        return re.findall(r'case\s+([A-Z0-9_]+)\s*:', code), 'default:' in code
    cases = (switch_cases('GetData') or ([], False))[0]
    written = switch_cases('SetData')
    # GetData cases SetData never stores, so they never read DONE (Blackfathom Deeps: TYPE_KELRIS); a SetData with a
    # default branch may store anything, so nothing is flagged then.
    unwritten = [c for c in cases if written is not None and not written[1] and c not in written[0]]
    return {'file': os.path.relpath(files[0], REPO), 'cases': cases, 'values': values, 'unwritten': unwritten,
            'boss_states': 'SetBossState' in text or 'SetBossNumber' in text}


def bosses(args, spec):
    dbc = pathlib.Path(args.dbc).read_bytes()
    _, count, fields, size, _ = struct.unpack('<4s4I', dbc[:20])
    strings = dbc[20 + count * size:]
    encounters = []
    for i in range(count):
        record = struct.unpack('<%di' % fields, dbc[20 + i * size:20 + (i + 1) * size])
        if record[1] == spec['map'] and record[2] in (0, spec['difficulty']):
            name = strings[record[5]:strings.index(b'\0', record[5])].decode()
            encounters.append((record[4], name, record[6]))
    script = instance_script(args, spec['map'])
    print('-- %s, map %d difficulty %d: %d encounters' % (spec['name'], spec['map'], spec['difficulty'], len(encounters)))
    if script:
        print('-- instance script %s: GetData cases %s%s' % (script['file'], ', '.join(
            '%s=%s%s' % (c, script['values'].get(c, '?'), ' (never set by SetData)' if c in script['unwritten'] else '')
            for c in script['cases']) or 'none',
            '; uses boss states (GetBossState), so encounter_data 0: the boss\'s death counts' if script['boss_states'] else ''))
    for index, name, display in sorted(encounters):
        rows = sql(args, (
            "SELECT DISTINCT t.entry, t.name FROM creature c JOIN creature_template t ON t.entry = c.id "
            "LEFT JOIN creature_template_model m ON m.CreatureID = t.entry WHERE c.map = %d AND (t.name = %s%s)" %
            (spec['map'], quote(name), ' OR m.CreatureDisplayID = %d' % display if display else '')))
        words = [w.upper() for w in re.findall(r'[A-Za-z]{4,}', name)]
        if not rows:  # the client's name differs (a pair of bosses, a spelling): elites named by any word of it
            rows = sql(args, (
                "SELECT DISTINCT t.entry, t.name FROM creature c JOIN creature_template t ON t.entry = c.id WHERE c.map = %d "
                "AND t.rank >= 1 AND (%s)" % (spec['map'], ' OR '.join("t.name LIKE '%%%s%%'" % w.lower() for w in words) or '0')))
        data = [c for c in (script['cases'] if script else []) if any(w in c for w in words)]
        print('--   %d %-28s creatures %s  data %s' % (index, name, ', '.join('%s %s' % tuple(r) for r in rows) or 'none',
                                                         ', '.join('%s=%s' % (d, script['values'].get(d, '?')) for d in data)
                                                         or 'none'))


def lint(args, spec):
    problems = []
    script = instance_script(args, spec['map'])
    data_values = {script['values'].get(c) for c in script['cases']} if script else set()
    boss_entries = {s['boss'] for s in spec['segments'] if s['kind'] == 'boss'}
    spawned = {int(r[0]) for r in sql(args, 'SELECT DISTINCT id FROM creature WHERE map = %d' % spec['map'])}
    objects = {int(r[0]) for r in sql(args, 'SELECT DISTINCT id FROM gameobject WHERE map = %d' % spec['map'])}
    for index, segment in enumerate(spec['segments']):
        where = 'segment %d (%s)' % (index, segment['name'])
        for entry in segment.get('pull', []):
            if entry in boss_entries:
                problems.append('%s: pulls boss %d as trash' % (where, entry))
        if segment.get('boss') and segment['boss'] not in spawned:
            problems.append('%s: creature %d has no spawn on the map' % (where, segment['boss']))
        for key in ('object', 'door'):
            if segment.get(key) and segment[key] not in objects:
                problems.append('%s: game object %d has no spawn on the map' % (where, segment[key]))
        data = segment.get('encounter_data', 0)
        if data and script and data not in data_values:
            problems.append('%s: encounter_data %d is not a GetData case of %s' % (where, data, script['file']))
        elif data and script and data in {script['values'].get(c) for c in script['unwritten']}:
            problems.append('%s: encounter_data %d is never set by the SetData of %s, so it never reads %d; use 0 (the '
                            'boss\'s death counts)' % (where, data, script['file'], segment.get('wait_value', 3)))
    for problem in problems:
        print(problem)
    print('lint: %s' % ('%d problems' % len(problems) if problems else 'ok'))
    return 1 if problems else 0


def check(args, spec):
    segments = spec['segments']
    stops = [tuple(s['anchors'][0]) for s in segments if s['kind'] == 'path'] + \
            [tuple(s['tank']) for s in segments if s['kind'] != 'path' and 'tank' in s]
    gm = Gm(args)
    try:
        enter(gm, spec, stops[0])
        for stop in stops[1:]:  # load the navmesh tiles along the route
            gm.go(stop)
        gm.go(stops[0])
        lines = gm.send('.legends dungeon check', 4)
    finally:
        gm.close()
    for line in lines:
        print(line)
    return 0 if any(line == 'Route check: all legs walk.' for line in lines) else 1


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('mode', choices=['draft', 'check', 'sql', 'lint', 'bosses'])
    parser.add_argument('spec')
    parser.add_argument('--out', default='route-draft.sql')
    parser.add_argument('--auth', help='staging auth host:port (draft, check)')
    parser.add_argument('--world', help='staging world host:port (draft, check)')
    parser.add_argument('--account')
    parser.add_argument('--password-file')
    parser.add_argument('--character')
    parser.add_argument('--socket', help='staging MySQL socket (draft, lint, bosses)')
    parser.add_argument('--world-db', default='world')
    parser.add_argument('--dbc', default='/mnt/e/Games/MOP-5.4.8.18414-enUS-Repack/dbc/DungeonEncounter.dbc')
    args = parser.parse_args()
    if args.socket in LIVE_SOCKETS:
        raise SystemExit('refusing the live database socket')
    needs = {'draft': ['auth', 'world', 'account', 'password_file', 'character', 'socket'],
             'check': ['auth', 'world', 'account', 'password_file', 'character'],
             'lint': ['socket'], 'bosses': ['socket'], 'sql': []}[args.mode]
    missing = [n for n in needs if not getattr(args, n)]
    if missing:
        parser.error('%s needs --%s' % (args.mode, ', --'.join(m.replace('_', '-') for m in missing)))
    spec = json.loads(pathlib.Path(args.spec).read_text())
    if args.mode == 'draft':
        draft(args, spec)
        return 0
    if args.mode == 'sql':
        spec_sql(args, spec)
        return 0
    if args.mode == 'lint':
        return lint(args, spec)
    if args.mode == 'bosses':
        bosses(args, spec)
        return 0
    return check(args, spec)


if __name__ == '__main__':
    sys.exit(main())
