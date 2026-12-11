#!/usr/bin/env python3
"""Dungeon Clear route tool (staging only).

Turns a route spec (anchors, boss spots) into a draft route for the legends_dungeon_* world
tables, using a staging GM character in a disposable instance and the staging world database:

  draft  walks every leg with `.legends dungeon path` (the same navmesh rules the bots use),
         lists the creature spawns within each path segment's corridor (the draft allowlist,
         to prune by hand) and writes the route as SQL rows.
  check  runs `.legends dungeon check` (every leg of the loaded route walks) after visiting
         the route's anchors so the navmesh tiles are loaded.

The GM character must be on a staging account with a temporary GM grant; remove the grant
afterwards. The tool refuses the live world port and database socket.

Spec (JSON):
  {"route": 1, "map": 574, "difficulty": 1, "name": "...", "min_level": 68,
   "segments": [
     {"name": "...", "kind": "path", "corridor": 26, "anchors": [[x, y, z], ...],
      "avoid": [entry...], "exclude": [entry...], "pull": [entry...], "fixed": false, "min_pull": 0},
     (fixed: true keeps exactly the spec's pull and avoid lists, for segments already accepted)
     {"name": "...", "kind": "boss", "boss": entry, "tank": [x, y, z], "party": [x, y, z],
      "pull_range": 29, "encounter_data": id}]}
"""
import argparse
import json
import math
import pathlib
import re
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
    route = spec['route']
    out = ['-- draft route %d from %s; prune the allowlists by hand, then check on staging' % (route, args.spec),
           'DELETE FROM `legends_dungeon_unit` WHERE `route` = %d;' % route,
           'DELETE FROM `legends_dungeon_point` WHERE `route` = %d;' % route,
           'DELETE FROM `legends_dungeon_segment` WHERE `route` = %d;' % route,
           'DELETE FROM `legends_dungeon_route` WHERE `id` = %d;' % route,
           'INSERT INTO `legends_dungeon_route` (`id`, `map`, `difficulty`, `name`, `min_level`, `enabled`) VALUES',
           "(%d, %d, %d, '%s', %d, 1);" % (route, spec['map'], spec['difficulty'], spec['name'].replace("'", "\\'"),
                                          spec['min_level'])]
    seg_rows, point_rows, unit_rows = [], [], []
    for index, segment in enumerate(segments):
        name = segment['name'].replace("'", "\\'")
        if segment['kind'] == 'boss':
            t, p = segment['tank'], segment['party']
            seg_rows.append("(%d, %d, '%s', 'boss', 0, %d, %g, %g, %g, %g, %g, %g, %g, %d, 0)" % (
                route, index, name, segment['boss'], *t, *p, segment.get('pull_range', 29), segment['encounter_data']))
            continue
        seg_rows.append("(%d, %d, '%s', 'path', %g, 0, 0, 0, 0, 0, 0, 0, 0, 0, %g)" % (
            route, index, name, segment.get('corridor', 26), segment.get('min_pull', 0)))
        for k, a in enumerate(segment['anchors']):
            point_rows.append('(%d, %d, %d, %g, %g, %g)' % (route, index, k, *a))
        pull, avoid = units[index]
        unit_rows += ["(%d, %d, %d, 'pull')" % (route, index, e) for e in pull]
        unit_rows += ["(%d, %d, %d, 'avoid')" % (route, index, e) for e in avoid]
    out += ['INSERT INTO `legends_dungeon_segment` (`route`, `segment`, `name`, `kind`, `corridor`, `boss`, `tank_x`, '
            '`tank_y`, `tank_z`, `party_x`, `party_y`, `party_z`, `pull_range`, `encounter_data`, `min_pull`) VALUES',
            ',\n'.join(seg_rows) + ';',
            'INSERT INTO `legends_dungeon_point` (`route`, `segment`, `point`, `x`, `y`, `z`) VALUES',
            ',\n'.join(point_rows) + ';']
    if unit_rows:
        out += ['INSERT INTO `legends_dungeon_unit` (`route`, `segment`, `entry`, `role`) VALUES', ',\n'.join(unit_rows) + ';']
    pathlib.Path(args.out).write_text('\n'.join(out) + '\n')
    print('-- wrote', args.out)


def check(args, spec):
    segments = spec['segments']
    stops = [tuple(s['anchors'][0]) for s in segments if s['kind'] == 'path'] + \
            [tuple(s['tank']) for s in segments if s['kind'] == 'boss']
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
    parser.add_argument('mode', choices=['draft', 'check'])
    parser.add_argument('spec')
    parser.add_argument('--out', default='route-draft.sql')
    parser.add_argument('--auth', required=True, help='staging auth host:port')
    parser.add_argument('--world', required=True, help='staging world host:port')
    parser.add_argument('--account', required=True)
    parser.add_argument('--password-file', required=True)
    parser.add_argument('--character', required=True)
    parser.add_argument('--socket', required=True, help='staging MySQL socket')
    parser.add_argument('--world-db', default='world')
    args = parser.parse_args()
    if args.socket in LIVE_SOCKETS:
        raise SystemExit('refusing the live database socket')
    spec = json.loads(pathlib.Path(args.spec).read_text())
    if args.mode == 'draft':
        draft(args, spec)
        return 0
    return check(args, spec)


if __name__ == '__main__':
    sys.exit(main())
