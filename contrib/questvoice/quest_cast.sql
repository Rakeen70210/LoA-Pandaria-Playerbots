-- Use only unambiguous model genders; unknown/mixed models get the fallback reader.
SELECT m.CreatureID, CASE
    WHEN MIN(COALESCE(i.gender, 2)) = MAX(COALESCE(i.gender, 2))
      AND COALESCE(MAX(i.modelid_other_gender), 0) = 0 THEN COALESCE(MIN(i.gender), 2)
    ELSE 2 END
FROM creature_template_model m
LEFT JOIN creature_model_info i ON i.modelid = m.CreatureDisplayID
GROUP BY m.CreatureID;
