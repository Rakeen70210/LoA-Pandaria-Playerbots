#!/usr/bin/env python3
"""Find items in item_template that no player can obtain on this LoA MoP 5.4.8 server.

Obtainability is a fixed-point closure over every source the core knows about:
loot tables (creature, gameobject, item, reference, pickpocket, skinning, fishing,
prospecting, milling, disenchant, spell, mail, world drop, bonus/personal loot),
vendors, quest rewards and quest package (class choice) rewards, achievement and
guild rewards, starting gear, crafting/trainer/recipe/archaeology spells, SmartAI
item grants, and spells cast by creatures, gameobjects, spellclicks and areas.

A source only counts when it is reachable: a creature/gameobject must be spawned
(or summoned by a reachable spell / SmartAI / summon group / C++ script literal), a
quest must have a starter (NPC, object, item, area trigger) or be referenced by the
C++ scripts, and a spell must be learnable or cast by something reachable.

Output: unobtainable_items.csv (all candidates with category, flags and why the
known sources are dead) and stats on stdout.
"""
import collections, csv, glob, json, os, re, struct, sys
import pymysql

DATA = '/mnt/e/Games/MOP-5.4.8.18414-enUS-Repack/dbc'
REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'unobtainable_items.csv')

# WORLD_DB=<scratch copy> scans another database (root over the local socket; the 'loa' user only sees world)
db = (pymysql.connect(unix_socket='/run/loa-mysql/mysql.sock', user='root', database=os.environ['WORLD_DB'])
      if os.environ.get('WORLD_DB') else pymysql.connect(read_default_file='/root/.loa-mysql-client.cnf', database='world'))
def q(sql):
    with db.cursor() as c:
        c.execute(sql)
        return c.fetchall()

# ---------------------------------------------------------------- client data
def read_dbc(path):
    with open(path, 'rb') as f:
        d = f.read()
    magic = d[:4]
    if magic == b'WDBC':
        n, nf, rs, ss = struct.unpack_from('<4I', d, 4); off = 20
    elif magic == b'WDB2':
        n, nf, rs, ss, _h, build, _ts, mn, mx, _loc, _copy = struct.unpack_from('<11I', d, 4)
        off = 48
        if mx:
            off += (mx - mn + 1) * 6
    else:
        raise ValueError(path)
    strings = d[off + n * rs: off + n * rs + ss]
    rows = [struct.unpack_from('<%dI' % nf, d, off + i * rs) for i in range(n)]
    def s(o):
        e = strings.find(b'\0', o)
        return strings[o:e].decode('utf8', 'replace')
    return rows, s

def dbc(name):
    for p in (os.path.join(DATA, name), os.path.join(DATA, 'enUS', name)):
        if os.path.exists(p):
            return read_dbc(p)
    raise FileNotFoundError(name)

spell_rows, spell_str = dbc('Spell.dbc')
spell_name = {r[0]: spell_str(r[1]) for r in spell_rows}
effects = collections.defaultdict(list)          # spell -> [(effect, itemType, misc, trigger)]
for r in dbc('SpellEffect.dbc')[0]:
    # 0 id,1 difficulty,2 effect,11 itemType,13 misc,23 trigger,27 spellId
    effects[r[27]].append((r[2], r[11], struct.unpack('<i', struct.pack('<I', r[13]))[0], r[23]))
skill_ability = [(r[1], r[2], r[7]) for r in dbc('SkillLineAbility.dbc')[0]]   # skill, spell, acquire
research_spells = {r[5] for r in dbc('ResearchProject.dbc')[0]}
qpi = collections.defaultdict(set)
for r in dbc('QuestPackageItem.db2')[0]:
    qpi[r[1]].add(r[2])
item_mount = {}
try:
    for r in dbc('ItemToMountSpell.db2')[0]:
        item_mount[r[0]] = r[1]
except Exception:
    pass
sp_rows, sp_str = dbc('BattlePetSpecies.db2')
species = {r[0]: (r[3], sp_str(r[7]) if r[7] else '') for r in sp_rows}   # species -> (spell, source text)

CREATE_ITEM = {24, 66, 157}
CREATE_LOOT = {59}
TRIGGERS = {32, 36, 64, 140, 141, 142, 148, 151}
SUMMON_NPC = {28, 56, 153}
SUMMON_GO = {50, 76, 104, 105, 106, 107, 171}

# ---------------------------------------------------------------- C++ literals
lit = set()
for path in glob.glob(os.path.join(REPO, 'src/server/scripts/**/*.[ch]*'), recursive=True) + \
        glob.glob(os.path.join(REPO, 'src/server/game/**/*.cpp'), recursive=True) + \
        glob.glob(os.path.join(REPO, 'modules/**/*.[ch]*'), recursive=True):
    try:
        txt = open(path, encoding='utf8', errors='ignore').read()
    except OSError:
        continue
    lit.update(int(x) for x in re.findall(r'(?<![\w.])(\d{4,6})(?![\w.])', txt))

# ---------------------------------------------------------------- world data
items = {}
for r in q('''SELECT i.entry,i.class,i.subclass,i.name,i.Quality,i.Flags,i.ItemLevel,i.RequiredLevel,i.displayid,
                     i.InventoryType,i.bonding,i.startquest,i.HolidayId,i.spellid_1,i.spelltrigger_1,i.spellid_2,
                     i.spelltrigger_2,i.spellid_3,i.spellid_4,i.spellid_5,IFNULL(a.FlagsCu,0)
              FROM item_template i LEFT JOIN item_template_addon a ON a.Id=i.entry'''):
    items[r[0]] = r

def loot(table, key='entry'):
    m = collections.defaultdict(list)
    for e, it, ref in q(f'SELECT {key},item,mincountOrRef FROM {table}'):
        m[e].append((it, ref))
    return m

creature_loot = loot('creature_loot_template'); go_loot = loot('gameobject_loot_template')
item_loot = loot('item_loot_template'); ref_loot = loot('reference_loot_template')
pick_loot = loot('pickpocketing_loot_template'); skin_loot = loot('skinning_loot_template')
spell_loot = loot('spell_loot_template'); mail_loot = loot('mail_loot_template')
prosp_loot = loot('prospecting_loot_template'); mill_loot = loot('milling_loot_template')
always_loot = [loot(t) for t in ('fishing_loot_template', 'disenchant_loot_template')]

ctempl = {r[0]: r[1:] for r in q('SELECT entry,lootid,pickpocketloot,skinloot,difficulty_entry_1,difficulty_entry_2,'
                                  'difficulty_entry_3,difficulty_entry_4,difficulty_entry_5,AIName,ScriptName,npcflag '
                                  'FROM creature_template')}
gtempl = {r[0]: r[1:] for r in q('SELECT entry,type,data0,data1,data4,AIName,ScriptName,data10 FROM gameobject_template')}
spawned_c = {r[0] for r in q('SELECT DISTINCT id FROM creature')}
spawned_g = {r[0] for r in q('SELECT DISTINCT id FROM gameobject')} | {r[0] for r in q('SELECT DISTINCT goEntry FROM research_digsite_finds')}
event_c = {r[0] for r in q('SELECT DISTINCT c.id FROM game_event_creature e JOIN creature c ON c.guid=ABS(e.guid)')}
summon_groups = {r[0] for r in q('SELECT DISTINCT entry FROM creature_summon_groups')}
vendors = collections.defaultdict(list)
for e, it in q('SELECT entry,item FROM npc_vendor'):
    vendors[e].append(it)
trainer = collections.defaultdict(set)
for e, s in q('SELECT entry,spell FROM npc_trainer'):
    trainer[e].add(s)
smart = q('SELECT entryorguid,source_type,action_type,action_param1,action_param2 FROM smart_scripts')
spellclick = q('SELECT npc_entry,spell_id FROM npc_spellclick_spells')
quests = {r[0]: r[1:] for r in q('''SELECT ID,QuestPackageID,RewardSpell,RewardDisplaySpell,StartItem,RewardItem1,RewardItem2,
    RewardItem3,RewardItem4,ItemDrop1,ItemDrop2,ItemDrop3,ItemDrop4,RewardChoiceItemID1,RewardChoiceItemID2,
    RewardChoiceItemID3,RewardChoiceItemID4,RewardChoiceItemID5,RewardChoiceItemID6 FROM quest_template''')}
q_start_c = collections.defaultdict(set); q_start_g = collections.defaultdict(set)
for e, qu in q('SELECT id,quest FROM creature_queststarter'): q_start_c[qu].add(e)
for e, qu in q('SELECT id,quest FROM gameobject_queststarter'): q_start_g[qu].add(e)
q_area = {r[0] for r in q('SELECT quest FROM areatrigger_queststarter')}
for e, qu in q('SELECT id,quest FROM game_event_creature_quest'): q_start_c[qu].add(e)
for e, qu in q('SELECT id,quest FROM game_event_gameobject_quest'): q_start_g[qu].add(e)
q_area |= {r[0] for r in q('SELECT firstQuestId FROM lfg_dungeon_rewards')} | {r[0] for r in q('SELECT otherQuestId FROM lfg_dungeon_rewards')}
q_area |= {r[0] for r in q('SELECT quest FROM personal_loot_template WHERE quest>0')}
next_q = {r[0]: r[1] for r in q('SELECT ID,RewardNextQuest FROM quest_template WHERE RewardNextQuest>0')}
q_mail = {r[0]: r[1] for r in q('SELECT ID,RewardMailTemplateID FROM quest_template_addon WHERE RewardMailTemplateID>0')}
q_prev = {r[0]: abs(r[1]) for r in q('SELECT ID,PrevQuestID FROM quest_template_addon WHERE PrevQuestID<>0')}
q_req = collections.defaultdict(set)
for qu, obj in q('SELECT questId,objectId FROM quest_objective WHERE type=1 AND objectId>0'): q_req[qu].add(obj)
q_end_c = collections.defaultdict(set)
for e, qu in q('SELECT id,quest FROM creature_questender'): q_end_c[qu].add(e)
q_end_g = collections.defaultdict(set)
for e, qu in q('SELECT id,quest FROM gameobject_questender'): q_end_g[qu].add(e)
q_from_item = collections.defaultdict(set)
for e, r in items.items():
    if r[11]:
        q_from_item[r[11]].add(e)

seed_items = set()
reason_seed = {}
def seed(it, why):
    if it and it > 0:
        seed_items.add(it); reason_seed.setdefault(it, why)
for (it,) in q('SELECT item FROM achievement_reward WHERE item>0'): seed(it, 'achievement reward')
for (it,) in q('SELECT entry FROM guild_rewards'): seed(it, 'guild reward vendor')
for (it,) in q('SELECT itemid FROM playercreateinfo_item'): seed(it, 'starting item')
for (it,) in q('SELECT item FROM personal_loot_item'): seed(it, 'personal loot')
for (it,) in q('SELECT item FROM world_drop_loot_template'): seed(it, 'world drop')
for tbl in always_loot:
    for lst in tbl.values():
        for it, ref in lst:
            if ref >= 0: seed(it, 'fishing/disenchant/mail loot')
            else: pass
always_refs = {-ref for tbl in always_loot for lst in tbl.values() for it, ref in lst if ref < 0}
shop = {r[0] for r in q('SELECT itemId FROM battle_pay_product_items')} | {r[0] for r in q('SELECT itemId FROM battle_pay_boost_items')}
bmah = {r[0] for r in q('SELECT ItemEntry FROM blackmarket_template')}
# negative achievement_reward.spell = the spell is learned (mount / pet), positive = cast
seed_spells = {abs(r[0]) for r in q('SELECT spell FROM achievement_reward WHERE spell<>0')}
seed_spells |= {r[0] for r in q('SELECT spell FROM spell_area')}
seed_spells |= {r[0] for r in q('SELECT Spell FROM playercreateinfo_cast_spell')} if q("SHOW TABLES LIKE 'playercreateinfo_cast_spell'") else set()
seed_spells |= research_spells
for skill, sp, acq in skill_ability:
    if acq in (1, 2):
        seed_spells.add(sp)
discover_by = collections.defaultdict(set)
for sp, req in q('SELECT spellId,reqSpell FROM skill_discovery_template'):
    if req <= 0: seed_spells.add(sp)
    else: discover_by[req].add(sp)
linked = collections.defaultdict(set)
for trig, eff in q('SELECT spell_trigger,spell_effect FROM spell_linked_spell'):
    if eff > 0: linked[abs(trig)].add(eff)
# spells learned by C++ spell scripts (spell_item.cpp), which the DB can't show
for trig, effs in {143626: [143011], 143644: [142976], 143646: [143255],                   # "... and Its Uses"
                   143743: [139176, 139192, 139197, 139196, 143714]}.items():              # Jard's Journal
    linked[trig].update(effs)

# ---------------------------------------------------------------- items handed out by C++ scripts (checked by hand)
SRC = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'src', 'server', 'scripts')
cpp_spell_items = collections.defaultdict(set)   # reachable spell -> items its script creates
cpp_item_items = collections.defaultdict(set)    # reachable item -> items a script gives for it
# Timeless Isle tokens / caches / Burden of Eternity: std::map<spell, std::vector<items>> tables
_ti = open(os.path.join(SRC, 'Pandaria', 'TimelessIsle', 'zone_timeless_isle.cpp')).read()
for name in ('timelessLoot', 'timelessCacheLoot', 'embracedTimelessLoot'):
    body = _ti[_ti.index(name + ' ='):]
    body = body[:body.index('};')]
    for sp, lst in re.findall(r'\{\s*(\d+),\s*\{([\d,\s]+)\}\s*\}', body):
        cpp_spell_items[int(sp)].update(int(i) for i in lst.split(','))
for it, got in {
    74749: [74748],                                  # Charging Decoder Ring -> Charged (fangs_of_father_scripts.cpp)
    94295: [94296],                                  # Primal Egg hatches into Cracked Primal Egg (item_scripts.cpp)
    # epic Wrathion cloak -> legendary cloak on "A Pandaren Legend" (zone_the_veiled_stair.cpp)
    98150: [102246], 98149: [102247], 98146: [102250], 98148: [102248], 98335: [102245], 98147: [102249],
}.items():
    cpp_item_items[it].update(got)

# ---------------------------------------------------------------- closure (worklist)
ok_items, ok_spells, ok_c, ok_g, ok_q = set(), set(), set(), set(), set()
item_via = {}
_ref_cache = {}
def expand_loot(lst, seen=None):
    out = []
    seen = seen if seen is not None else set()
    for it, ref in lst:
        if ref < 0:
            r = -ref
            if r in seen: continue
            seen.add(r)
            if r not in _ref_cache:
                _ref_cache[r] = expand_loot(ref_loot.get(r, []), seen)
            out += _ref_cache[r]
        else:
            out.append(it)
    return out

wq = collections.deque()
def add_item(it, why):
    if it and it > 0 and it not in ok_items:
        ok_items.add(it); item_via[it] = why; wq.append(('i', it))
        for qu in pending_q.pop(it, ()): add_q(qu)
def add_items(lst, why):
    for it in lst: add_item(it, why)
def add_spell(s):
    if s and s > 0 and s not in ok_spells:
        ok_spells.add(s); wq.append(('s', s))
def add_c(c):
    if c and c > 0 and c not in ok_c:
        ok_c.add(c); wq.append(('c', c))
def add_g(g):
    if g and g > 0 and g not in ok_g:
        ok_g.add(g); wq.append(('g', g))
pending_q = collections.defaultdict(set)    # missing required item -> quests waiting on it
q_started = set()
pending_prev = collections.defaultdict(set)   # prerequisite quest -> quests waiting on it
def add_q(qu):
    if qu in ok_q or qu not in quests: return
    pv = q_prev.get(qu)
    if pv and pv in quests and pv not in ok_q:
        pending_prev[pv].add(qu)
        return
    if qu not in q_started:                   # accepting hands out the provided items
        q_started.add(qu)
        r0 = quests[qu]
        add_items([r0[3]] + list(r0[8:12]), f'provided by quest {qu}')
        if qu in ok_q: return
    missing = q_req.get(qu, set()) - ok_items
    if missing:
        for it in missing: pending_q[it].add(qu)
        return
    ok_q.add(qu)
    for w in pending_prev.pop(qu, ()): add_q(w)
    if qu in q_mail: add_items(expand_loot(mail_loot.get(q_mail[qu], [])), f'quest mail {qu}')
    r = quests[qu]
    add_items([r[3]] + list(r[4:18]) + list(qpi.get(r[0], ())), f'quest {qu}')
    add_spell(r[1]); add_spell(r[2])
    if qu in next_q: add_q(next_q[qu])

# indexes
q_by_c = collections.defaultdict(set); q_by_g = collections.defaultdict(set)
for qu, cs in q_start_c.items():
    for c in cs: q_by_c[c].add(qu)
for qu, gs in q_start_g.items():
    for g in gs: q_by_g[g].add(qu)
q_by_item = collections.defaultdict(set)
for qu, its in q_from_item.items():
    for it in its: q_by_item[it].add(qu)
smart_by = collections.defaultdict(list)
for e, st, act, p1, p2 in smart:
    key = ('c', e) if st == 0 and e > 0 else ('g', e) if st == 1 and e > 0 else ('any', 0)
    smart_by[key].append((act, p1))
click_by = collections.defaultdict(list)
for npc, s in spellclick: click_by[npc].append(s)

def smart_actions(lst):
    for act, p1 in lst:
        if act == 56: add_item(p1, 'smartai add item')
        elif act == 7: add_q(p1)
        elif act in (11, 85, 86, 134): add_spell(p1)
        elif act in (12, 107): add_c(p1)
        elif act == 50: add_g(p1)

for r in always_refs:
    add_items(expand_loot(ref_loot.get(r, [])), 'fishing/disenchant/mail loot')
for it in seed_items: add_item(it, reason_seed[it])
for c in spawned_c | summon_groups | (set(ctempl) & lit): add_c(c)
for g in spawned_g | (set(gtempl) & lit): add_g(g)
for s in seed_spells: add_spell(s)
for qu in quests:
    if qu in q_area or (qu in lit and (q_end_c[qu] or q_end_g[qu])): add_q(qu)
smart_actions(smart_by[('any', 0)])
for (mt,) in q('SELECT mailTemplateId FROM mail_level_reward'): add_items(expand_loot(mail_loot.get(mt, [])), 'level-up mail')

rounds = 0
while wq:
    rounds += 1
    kind, x = wq.popleft()
    if kind == 'c':
        t = ctempl.get(x)
        if t:
            for d in t[3:8]: add_c(d)
            if t[0]: add_items(expand_loot(creature_loot.get(t[0], [])), f'creature loot {x}')
            if t[1]: add_items(expand_loot(pick_loot.get(t[1], [])), f'pickpocket {x}')
            if t[2]: add_items(expand_loot(skin_loot.get(t[2], [])), f'skinning {x}')
        add_items(vendors.get(x, ()), f'vendor {x}')
        for s in trainer.get(x, ()):
            if s > 0: add_spell(s)
            else:
                for s2 in trainer.get(-s, ()): add_spell(s2)
        for qu in q_by_c.get(x, ()): add_q(qu)
        smart_actions(smart_by.get(('c', x), ()))
        for s in click_by.get(x, ()): add_spell(s)
    elif kind == 'g':
        t = gtempl.get(x)
        if t:
            typ, d0, d1 = t[0], t[1], t[2]
            if typ in (3, 25): add_items(expand_loot(go_loot.get(d1, [])), f'gameobject loot {x}')
            if typ in (6, 22, 30): add_spell(d1 if typ == 6 else d0)
            if typ == 10: add_spell(t[6])            # goober: spell cast on the user when clicked
        for qu in q_by_g.get(x, ()): add_q(qu)
        smart_actions(smart_by.get(('g', x), ()))
    elif kind == 'i':
        r = items.get(x)
        if r:
            for s in (r[13], r[15], r[17], r[18], r[19]): add_spell(s)
        for tbl, why in ((item_loot, 'container'), (prosp_loot, 'prospecting'), (mill_loot, 'milling')):
            if x in tbl: add_items(expand_loot(tbl[x]), f'{why} {x}')
        for qu in q_by_item.get(x, ()): add_q(qu)
        add_items(cpp_item_items.get(x, ()), f'C++ script for item {x}')
    elif kind == 's':
        for eff, ity, misc, trig in effects.get(x, ()):
            if eff in CREATE_ITEM: add_item(ity, f'spell {x}')
            if eff in TRIGGERS: add_spell(trig)
            if eff in SUMMON_NPC: add_c(misc)
            if eff in SUMMON_GO: add_g(misc)
            if eff == 150: add_q(misc)
        if x in spell_loot: add_items(expand_loot(spell_loot[x]), f'spell loot {x}')
        for l in linked.get(x, ()): add_spell(l)
        for l in discover_by.get(x, ()): add_spell(l)
        add_items(cpp_spell_items.get(x, ()), f'C++ script for spell {x}')

# ---------------------------------------------------------------- explain dead sources
dead = collections.defaultdict(list)
def note(it, why):
    if it in items and it not in ok_items and len(dead[it]) < 4 and why not in dead[it]:
        dead[it].append(why)
for c, t in ctempl.items():
    if c in ok_c: continue
    for lid, tbl, kind in ((t[0], creature_loot, 'drop'), (t[1], pick_loot, 'pickpocket'), (t[2], skin_loot, 'skinning')):
        if lid:
            for it in expand_loot(tbl.get(lid, [])): note(it, f'{kind} from unspawned NPC {c}')
    for it in vendors.get(c, ()): note(it, f'sold by unspawned NPC {c}')
for g, t in gtempl.items():
    if g not in ok_g and t[0] in (3, 25):
        for it in expand_loot(go_loot.get(t[2], [])): note(it, f'in unspawned object {g}')
for qu, r in quests.items():
    if qu not in ok_q:
        for it in [r[3]] + list(r[4:18]) + list(qpi.get(r[0], ())): note(it, f'reward of unavailable quest {qu}')
for s, lst in spell_loot.items():
    if s not in ok_spells:
        for it in expand_loot(lst): note(it, f'from unlearnable spell {s}')
for s, effs in effects.items():
    if s not in ok_spells:
        for eff, ity, misc, trig in effs:
            if eff in CREATE_ITEM and ity: note(ity, f'created by unlearnable spell {s} ({spell_name.get(s, "")})')
for c, lst in item_loot.items():
    if c not in ok_items:
        for it in expand_loot(lst): note(it, f'inside unobtainable container {c}')
for it in items:
    if it in shop: note(it, 'in-game shop (battle_pay) only')
    if it in bmah: note(it, 'Black Market AH listing only')

# ---------------------------------------------------------------- classify
CLASS = {0: 'Consumable', 1: 'Container', 8: 'Generic', 10: 'Currency Token', 2: 'Weapon', 3: 'Gem', 4: 'Armor', 5: 'Reagent', 6: 'Projectile',
         7: 'Trade Goods', 9: 'Recipe', 11: 'Quiver', 12: 'Quest', 13: 'Key', 15: 'Miscellaneous', 16: 'Glyph', 17: 'Battle Pet'}
MISC = {0: 'Junk', 1: 'Reagent', 2: 'Companion Pet', 3: 'Holiday', 4: 'Other', 5: 'Mount'}
junk_re = re.compile(r'\b(test|testing|deprecated|depricated|monster|unused|dummy|debug|placeholder|qa|dnd|npc|template|'
                     r'unk|zz\w*|old|ph|tbd|internal|nyi|copy)\b|\[ph\]|^\s*$|^(?:z|zz)\s', re.I)
pet_spells = {sp: (sid, txt) for sid, (sp, txt) in species.items()}
def category(r):
    cls, sub = r[1], r[2]
    if cls == 15 and sub == 5 or r[0] in item_mount: return 'Mount'
    if cls == 15 and sub == 2 or cls == 17: return 'Companion Pet'
    if cls in (2, 4):
        return CLASS[cls]
    if cls == 15: return 'Misc: ' + MISC.get(sub, str(sub))
    return CLASS.get(cls, str(cls))

wp = json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'wp_info.json'))) \
    if os.path.exists(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'wp_info.json')) else {}
wp_by_id, wp_by_name = {}, {}
for title, v in wp.items():
    for i in v['ids']:
        wp_by_id.setdefault(int(i), (title, v))
    wp_by_name.setdefault(re.sub(r'\s*\(.*?\)$', '', title).lower(), (title, v))

SLOT = {0: '', 1: 'Head', 2: 'Neck', 3: 'Shoulder', 4: 'Shirt', 5: 'Chest', 6: 'Waist', 7: 'Legs', 8: 'Feet', 9: 'Wrist',
        10: 'Hands', 11: 'Finger', 12: 'Trinket', 13: 'One-Hand', 14: 'Shield', 15: 'Ranged', 16: 'Back', 17: 'Two-Hand',
        18: 'Bag', 19: 'Tabard', 20: 'Robe', 21: 'Main Hand', 22: 'Off Hand', 23: 'Held In Off-hand', 24: 'Ammo',
        25: 'Thrown', 26: 'Ranged', 28: 'Relic'}

def era(it, ilvl):
    if it >= 79000 or ilvl >= 400: return 'MoP'
    if it >= 56000 or ilvl >= 272: return 'Cataclysm'
    if it >= 35000: return 'WotLK'
    if it >= 23000: return 'TBC'
    return 'Classic'

def pver(x):
    return tuple(int(n) for n in x.split('.')) + (0,) * (3 - len(x.split('.')))

# TauriShoot (a MoP 5.4.8 database) sources of earlier "server data gap" items (restore/tauri_items.py); an item it
# has no source for either was most likely never obtainable in 5.4.8 (unused difficulty variant, cut content, ...)
TAURI = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'tauri_sources.json')
tauri = {int(k): v for k, v in json.load(open(TAURI)).items()} if os.path.exists(TAURI) else {}
# Wowhead MoP Classic list-page sources of the same items (restore/wowhead_lists.py). MoP Classic added some content
# (catch-up vendors with NPC IDs >= 200000) and "created by spell" alone does not show the recipe was learnable, so
# only other sources count as evidence.
WOWHEAD = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'wowhead_sources.json')
wowhead = {int(k): v for k, v in json.load(open(WOWHEAD)).items()} if os.path.exists(WOWHEAD) else {}
# How TauriShoot says the crafting spells of those items were learned (restore/tauri_items.py spell pages)
SPELLS = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'tauri_spells.json')
tauri_spells = json.load(open(SPELLS)) if os.path.exists(SPELLS) else {}
def dead_recipe_only(it):
    # every 5.4.8 source is a craft whose only teacher is a recipe item nobody could get (deprecated Lightsteel /
    # Spiritguard plans, Grand noodle cart recipes, ...)
    t = tauri.get(it)
    if not t or set(t) != {'created-by'}:
        return False
    for x in t['created-by']:
        sp = tauri_spells.get(str(x.get('id')))
        if not sp or sp['by_npc'] or not sp['by_item']:
            return False
        if any(tauri.get(r, {'?': 1}) for r in sp['by_item']):      # recipe item has a source (or was not checked)
            return False
    return True
def wowhead_evidence(it):
    w = wowhead.get(it)
    if not w or not w['source'] or set(w['source']) <= {1}:
        return False
    sm = w.get('sourcemore') or []
    return not sm or any(not (x.get('t') == 1 and (x.get('ti') or 0) >= 200000) for x in sm)

rows = []
for it, r in items.items():
    if it in ok_items: continue
    # the item's mount / battle pet is taught directly by a reachable spell (e.g. an achievement reward)
    if (r[13] == 55884 and r[15] in ok_spells) or item_mount.get(it) in ok_spells: continue
    name = r[3]
    flags = []
    dev = bool(junk_re.search(name)) or '(not in game)' in name.lower()
    if dev: flags.append('dev/test/NPC-name')
    if not r[8]: flags.append('no-model')
    if r[4] == 7 or (r[5] & 0x8000000): flags.append('heirloom/account')
    if r[12]: flags.append(f'holiday:{r[12]}')
    if it in lit: flags.append('referenced-in-C++')
    pet = ''
    for sp in (r[13], r[15]):
        if sp in pet_spells: pet = pet_spells[sp][1][:160].replace('\n', ' ').replace('\r', ' ')
    d = dead.get(it, [])
    sources = '; '.join(d) or 'no source anywhere'
    w = wp_by_id.get(it) or wp_by_name.get(name.lower())
    wp_note, removed_patch = '', ''
    if w:
        wp_note = w[0] + ' [' + ', '.join(w[1]['cats'][:2]) + ']'
        removed_patch = w[1]['removed'][0] if w[1]['removed'] else ''
    e = era(it, r[6])
    if it in shop:
        status = 'Shop only (in-game store on this server)'
    elif dev or not r[8]:
        status = 'Dev/test/NPC-only or never released'
    elif w and removed_patch and pver(removed_patch) > (5, 4, 8):
        status = f'Server data gap (retail removed later, in {removed_patch})'
    elif w and w[1].get('never_released'):
        status = 'Never released (cut before launch)'
    elif w and not removed_patch and any(re.search(r'promot|trading card|store|recruit', c, re.I) for c in w[1]['cats']):
        status = 'Removed from WoW (promotional/TCG/store)'
    elif w and not removed_patch and e == 'MoP':
        status = 'Removed from WoW (patch unknown, possibly after MoP)'
    elif w:
        status = 'Removed from WoW' + (f' (patch {removed_patch})' if removed_patch else '')
    elif it in bmah:
        status = 'Black Market AH only'
    elif any(x.startswith('reward of unavailable quest') for x in d) and e != 'MoP':
        status = 'Removed quest reward (likely)'
    elif e == 'MoP' and dead_recipe_only(it) and not wowhead_evidence(it):
        status = 'No 5.4.8 source (recipe never available)'
    elif e == 'MoP' and it in tauri and not tauri[it] and wowhead_evidence(it):
        status = 'Server data gap (Wowhead MoP Classic only, unconfirmed)'
    elif e == 'MoP' and it in tauri and not tauri[it]:
        status = 'No 5.4.8 source (none on TauriShoot or Wowhead)'
    elif e == 'MoP':
        status = 'Server data gap (MoP content with no source here)'
    else:
        status = 'No source (likely removed or never released)'
    rows.append([it, name, category(r), SLOT.get(r[9], str(r[9])), ['Poor', 'Common', 'Uncommon', 'Rare', 'Epic', 'Legendary', 'Artifact', 'Heirloom'][r[4]] if r[4] < 8 else r[4],
                 r[6], r[7], e, status, ' '.join(flags), sources, wp_note, pet])

rows.sort(key=lambda x: (x[2], x[8], -int(x[5]), x[1]))
with open(OUT, 'w', newline='') as f:
    wr = csv.writer(f)
    wr.writerow(['item_id', 'name', 'category', 'slot', 'quality', 'item_level', 'required_level', 'era', 'status', 'flags',
                 'dead_sources_on_this_server', 'wowpedia', 'pet_journal_source'])
    wr.writerows(rows)

print(f'rounds={rounds} items={len(items)} obtainable={len(ok_items & set(items))} unobtainable={len(rows)}')
print(f'reachable creatures={len(ok_c)} gameobjects={len(ok_g)} quests={len(ok_q)}/{len(quests)} spells={len(ok_spells)}')
for k, v in sorted(collections.Counter(x[8] for x in rows).items(), key=lambda kv: -kv[1]): print(f'{v:6} {k}')

if os.environ.get('QDEBUG'):
    c = collections.Counter(); ex = collections.defaultdict(list)
    for qu in quests:
        if qu in ok_q: continue
        k = 'no starter at all' if not (q_start_c[qu] or q_start_g[qu] or q_from_item[qu]) else 'starter unreachable'
        if k == 'no starter at all' and (q_end_c[qu] or q_end_g[qu]): k += ' (has ender)'
        c[k] += 1
        if len(ex[k]) < 12: ex[k].append(qu)
    print(c); print(dict(ex))

if os.environ.get('WHY'):
    for x in os.environ['WHY'].split(','):
        x = int(x); chain = []
        while x in item_via and len(chain) < 8:
            chain.append(f'{x}:{items[x][3] if x in items else "?"} <- {item_via[x]}')
            m = re.search(r'(container|prospecting|milling) (\d+)', item_via[x])
            if not m: break
            x = int(m.group(2))
        print(' | '.join(chain) or f'{x} not reached')

if os.environ.get('QDEBUG2'):
    blocked = collections.Counter(); ex = collections.defaultdict(list)
    for qu in quests:
        if qu in ok_q or qu < 29500: continue
        has_start = bool((q_start_c[qu] & ok_c) or (q_start_g[qu] & ok_g) or (q_from_item[qu] & ok_items))
        if not has_start: k = 'no reachable starter'
        elif q_prev.get(qu) and q_prev[qu] not in ok_q: k = 'prev quest blocked'
        elif q_req.get(qu, set()) - ok_items: k = 'required item missing'
        else: k = 'other'
        blocked[k] += 1
        if len(ex[k]) < 15: ex[k].append(qu)
    print(blocked); print(dict(ex))
if os.environ.get('QWHY'):
    for qu in map(int, os.environ['QWHY'].split(',')):
        print('QWHY', qu, 'ok' if qu in ok_q else 'blocked', 'starters c', sorted(q_start_c[qu]), 'reach', sorted(q_start_c[qu] & ok_c),
              'g', sorted(q_start_g[qu]), 'item', sorted(q_from_item[qu]), 'prev', q_prev.get(qu), 'prev_ok', q_prev.get(qu) in ok_q,
              'req missing', sorted(q_req.get(qu, set()) - ok_items))
