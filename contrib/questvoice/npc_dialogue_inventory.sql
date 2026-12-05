-- Read-only LoA enUS export: mariadb --batch --raw --skip-column-names world.
-- Emits candidates, not playable-line claims. Unbound menus can be scripted;
-- both text variants must be retained until their runtime resolution is known.
SELECT JSON_OBJECT('kind', 'npc_root_menu', 'npc', c.entry, 'name', c.name, 'menu', c.gossip_menu_id)
FROM creature_template c WHERE c.gossip_menu_id <> 0 ORDER BY c.entry;

-- MySQL CTE scope is one statement; keep menu and text candidates in one join.
WITH slots AS (
    SELECT 0 AS slot UNION ALL SELECT 1 UNION ALL SELECT 2 UNION ALL SELECT 3
    UNION ALL SELECT 4 UNION ALL SELECT 5 UNION ALL SELECT 6 UNION ALL SELECT 7
), menu_slots AS (
    SELECT gm.MenuID, n.ID AS TextID, s.slot,
           ELT(s.slot + 1, n.text0_0, n.text1_0, n.text2_0, n.text3_0,
                           n.text4_0, n.text5_0, n.text6_0, n.text7_0) AS text0,
           ELT(s.slot + 1, n.text0_1, n.text1_1, n.text2_1, n.text3_1,
                           n.text4_1, n.text5_1, n.text6_1, n.text7_1) AS text1,
           CAST(ELT(s.slot + 1, n.BroadcastTextID0, n.BroadcastTextID1,
                    n.BroadcastTextID2, n.BroadcastTextID3, n.BroadcastTextID4,
                    n.BroadcastTextID5, n.BroadcastTextID6, n.BroadcastTextID7) AS SIGNED) AS broadcast_id
    FROM npc_text n LEFT JOIN gossip_menu gm ON n.ID = gm.TextID CROSS JOIN slots s
)
SELECT JSON_OBJECT('kind', IF(m.MenuID IS NULL, 'unlinked_npc_text', 'gossip_page'), 'menu', m.MenuID, 'text_id', m.TextID, 'slot', m.slot,
                   'text0', m.text0, 'text1', m.text1, 'broadcast_id', m.broadcast_id,
                   'broadcast_text0', b.`Text`, 'broadcast_text1', b.Text1, 'sound', b.SoundEntriesID)
FROM menu_slots m LEFT JOIN broadcast_text b ON b.ID = m.broadcast_id
WHERE m.broadcast_id <> 0 OR TRIM(COALESCE(m.text0, '')) <> '' OR TRIM(COALESCE(m.text1, '')) <> ''
ORDER BY m.MenuID, m.TextID, m.slot;

-- These edges bind candidate follow-up pages; options themselves are player choices.
SELECT JSON_OBJECT('kind', 'gossip_edge', 'menu', o.MenuID, 'option', o.OptionID, 'next_menu', o.ActionMenuID,
                   'box_text', o.BoxText, 'box_broadcast_id', o.BoxBroadcastTextID,
                   'box_broadcast_text0', b.`Text`, 'box_broadcast_text1', b.Text1)
FROM gossip_menu_option o LEFT JOIN broadcast_text b ON b.ID = o.BoxBroadcastTextID
WHERE o.ActionMenuID <> 0 OR o.BoxBroadcastTextID <> 0 OR TRIM(COALESCE(o.BoxText, '')) <> ''
ORDER BY o.MenuID, o.OptionID;

SELECT JSON_OBJECT('kind', 'creature_line', 'npc', t.CreatureID, 'name', c.name, 'group', t.GroupID,
                   'line', t.ID, 'chat_type', t.Type, 'language', t.Language, 'text', t.`Text`,
                   'broadcast_id', t.BroadcastTextId, 'broadcast_text0', b.`Text`,
                   'broadcast_text1', b.Text1, 'sound', t.Sound, 'broadcast_sound', b.SoundEntriesID)
FROM creature_text t LEFT JOIN creature_template c ON c.entry = t.CreatureID
LEFT JOIN broadcast_text b ON b.ID = t.BroadcastTextId
WHERE t.BroadcastTextId <> 0 OR TRIM(t.`Text`) <> ''
ORDER BY t.CreatureID, t.GroupID, t.ID;

-- Inventory the shared pool separately: many rows have no known speaker or trigger.
SELECT JSON_OBJECT('kind', 'broadcast_pool', 'broadcast_id', ID, 'language', LanguageID,
                   'text0', `Text`, 'text1', Text1, 'sound', SoundEntriesID)
FROM broadcast_text WHERE TRIM(`Text`) <> '' OR TRIM(Text1) <> '' ORDER BY ID;
