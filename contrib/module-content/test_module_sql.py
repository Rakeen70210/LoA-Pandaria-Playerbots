#!/usr/bin/env python3
"""Round-trip test of the toggleable module content on a scratch copy of the world database.

    python3 contrib/module-content/test_module_sql.py [--live world] [--ref world_vanilla] [--scratch world_test]
                                                      [--keep] [--no-copy]

1. copies --live into --scratch (skip with --no-copy to reuse an existing scratch copy)
2. applies every feature's uninstall.sql in registration order -> scratch must equal --ref (stock LoA)
3. applies every install.sql in registration order               -> scratch must equal --live
Tables are compared row by row (CHECKSUM TABLE also differs for identical rows, so it is not used).
Features are read from the ModuleContentRegistrar blocks in modules/*/src/*.cpp, in file order.
Exit code 1 if any table differs. --live must already have all features installed (the live server does).
"""
import argparse, glob, os, re, subprocess, sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
CLIENT = ['--socket=/run/loa-mysql/mysql.sock', '-uroot']
SKIP = {'updates', 'updates_include', 'version', 'module_content', 'instance_mogushan_system'}


def sql(db, query):
    return subprocess.run(['mariadb'] + CLIENT + ['-BN', '--raw', db, '-e', query],
                          capture_output=True, text=True, check=True).stdout


def features():
    out = []
    for cpp in sorted(glob.glob(os.path.join(ROOT, 'modules', '*', 'src', '*.cpp'))):
        text = open(cpp).read()
        # expand one-line helper macros such as  #define LOST_ELITE(name) { "mod_x", name, { ... } }
        for mname, param, body in re.findall(r'#define\s+(\w+)\((\w+)\)\s+(.*)', text):
            text = re.sub(mname + r'\("(\w+)"\)', lambda m: body.replace(f'"{param}"', '').replace(param, f'"{m.group(1)}"'), text)
        for block in re.findall(r'ModuleContentRegistrar\s+const\s+\w+\s*\(\{(.*?)\}\);', text, re.S):
            for module, feature, rest in re.findall(r'\{\s*"(\w+)",\s*"(\w+)",\s*\{[^}]*\}([^}]*)\}', block):
                db = 'characters' if 'Characters' in rest else 'world'
                out.append((module, feature, db))
    return out


def apply(scratch, kind, feats):
    for module, feature, db in feats:
        if db != 'world':
            print(f'  skip {module}/{feature} (characters database)')
            continue
        path = os.path.join(ROOT, 'modules', module, 'data', 'sql', 'world', feature, kind + '.sql')
        r = subprocess.run(['mariadb'] + CLIENT + ['--default-character-set=utf8mb4', scratch, '-e',
                           f'BEGIN; SOURCE {path}; COMMIT;'], capture_output=True, text=True)
        if r.returncode:
            sys.exit(f'FAILED {kind} {module}/{feature}: {r.stderr.strip()}')


def compare(a, b):
    tables = sql(a, 'SHOW TABLES').split()
    bad = []
    for t in tables:
        if t in SKIP:
            continue
        ra = set(sql(a, f'SELECT * FROM `{t}`').split('\n'))
        rb = set(sql(b, f'SELECT * FROM `{t}`').split('\n'))
        if ra != rb:
            bad.append(f'{t} (+{len(ra - rb)} -{len(rb - ra)})')
    return bad


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--live', default='world')
    ap.add_argument('--ref', default='world_vanilla')
    ap.add_argument('--scratch', default='world_test')
    ap.add_argument('--no-copy', action='store_true')
    ap.add_argument('--keep', action='store_true', help='keep the scratch database afterwards')
    a = ap.parse_args()
    if a.scratch in (a.live, 'world', 'characters', 'auth', 'playerbots'):
        sys.exit('refusing to use a live database as scratch')
    feats = features()
    print(f'{len(feats)} features:', ' '.join(f'{m}/{f}' for m, f, _ in feats))
    if not a.no_copy:
        print(f'copying {a.live} -> {a.scratch} ...')
        sql('mysql', f'DROP DATABASE IF EXISTS `{a.scratch}`; CREATE DATABASE `{a.scratch}`')
        dump = subprocess.Popen(['mysqldump'] + CLIENT + ['--single-transaction', '--no-tablespaces', a.live],
                                stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        subprocess.run(['mariadb'] + CLIENT + [a.scratch], stdin=dump.stdout, check=True)
        dump.wait()
    ok = True
    print('uninstall all ...')
    apply(a.scratch, 'uninstall', feats)
    bad = compare(a.scratch, a.ref)
    print('  vs', a.ref + ':', 'identical' if not bad else 'DIFF ' + ', '.join(bad))
    ok &= not bad
    print('install all ...')
    apply(a.scratch, 'install', feats)
    bad = compare(a.scratch, a.live)
    print('  vs', a.live + ':', 'identical' if not bad else 'DIFF ' + ', '.join(bad))
    ok &= not bad
    if not a.keep:
        sql('mysql', f'DROP DATABASE `{a.scratch}`')
    sys.exit(0 if ok else 1)


if __name__ == '__main__':
    main()
