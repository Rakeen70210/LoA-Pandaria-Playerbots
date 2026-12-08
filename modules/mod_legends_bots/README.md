# Legends bot features for LoA

Depends on `mod_playerbots`. `.legends recruit` fills a normal five-person party toward one tank, one healer, and three DPS. Copy `conf/mod_legends_bots.conf.dist` alongside `worldserver.conf` as `mod_legends_bots.conf`, set `LegendsBots.Enable` and `LegendsBots.Recruit`, and use `.reload config`. With `LegendsBots.ChatAlias` also enabled, exact `$lfg` in say or party uses the same recruitment queue and responds privately. All three switches default off. Legacy `lfg` and addon chat are unchanged; legacy requests do not use this queue.

The pilot requires an outdoor solo player or normal party leader. It deliberately considers only nearby same-team, same-phase, guildless managed random bots with a known spec and no master, group, or queue. Missing roles are reported; it does not move a bot from another group or fill a missing role with DPS. For existing seats, an unambiguous assigned role takes precedence over active spec; offline members still occupy seats. An unassigned seat with no known spec (including a low-level solo player before choosing a spec) stops the request.

`src/Recruitment/PartyRecruitmentPolicy.h` just chooses from snapshots. The world-thread coordinator rechecks party identity and eligibility, then runs the existing invite/accept path one bot at a time. Acceptance or cleanup happens before the next candidate; no module invite spans updates. A bounded queue and per-player cooldown limit intake.

Standalone test, from the repository root:

```sh
c++ -std=c++17 -Wall -Wextra -Werror -pedantic \
  -Imodules/mod_legends_bots/src/Recruitment \
  contrib/playerbots/test_party_recruitment_policy.cpp \
  -o /tmp/test_party_recruitment_policy
/tmp/test_party_recruitment_policy
```

See [the port plan](../../doc/WoW-Legends-Bot-Port-Plan.md) for the coordinator and staging gates.
