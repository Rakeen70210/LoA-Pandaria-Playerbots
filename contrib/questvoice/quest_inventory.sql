-- Read-only inventory. Run with mariadb --batch --raw --skip-column-names world.
-- Quest relationships are evidence of availability, not proof a quest is reachable.
SELECT JSON_OBJECT(
    'id', q.ID, 'title', q.LogTitle, 'sort', q.QuestSortID,
    'offer', q.QuestDescription, 'progress', p.CompletionText, 'turn_in', r.RewardText,
    'starters', cs.ids,
    'enders', ce.ids,
    'has_other_source', other_source.quest IS NOT NULL
)
FROM quest_template q
LEFT JOIN quest_request_items p ON p.ID = q.ID
LEFT JOIN quest_offer_reward r ON r.ID = q.ID
LEFT JOIN (SELECT quest, GROUP_CONCAT(DISTINCT id ORDER BY id) ids FROM creature_queststarter GROUP BY quest) cs ON cs.quest = q.ID
LEFT JOIN (SELECT quest, GROUP_CONCAT(DISTINCT id ORDER BY id) ids FROM creature_questender GROUP BY quest) ce ON ce.quest = q.ID
LEFT JOIN (
    SELECT quest FROM gameobject_queststarter
    UNION SELECT StartQuest FROM item_template WHERE StartQuest > 0
    UNION SELECT quest FROM areatrigger_queststarter
) other_source ON other_source.quest = q.ID
ORDER BY q.ID;
