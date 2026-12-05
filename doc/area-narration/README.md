# MoP area narration manuscripts

Scope: every distinct playable place in LoA’s original 5.4.8 world, not just Pandaria. Drafts are written now; voice selection, rendering, installation and live testing are separate. [Production plan](../World-Area-Narration-Plan.md) · [pilot manuscript and evidence](../../contrib/questvoice/atlas_pilot.json).

| Batch | Draft scripts | Raw records linked | Remaining editorial work |
| --- | ---: | ---: | --- |
| [Eversong Woods](Eversong-Woods.md) | 37 (including 3 audition scripts) | 38/40 | Locate Magisters Gate and Derelict Manor; confirm lake and runestone bindings. |
| [Silvermoon City](Silvermoon-City.md) | 2 | 2/2 | Check named city districts and the gate transition in the original client. |
| [Ghostlands](Ghostlands.md) | 32 | 33/36 | Resolve Toryl Estate and the two mountain records; keep Zul’Aman separate. |
| [Isle of Quel’Danas](Quel-Danas.md) | 15 | 16/17 | Resolve the Sun Forge and verify the live ship, staging and instance thresholds. |
| [Quel’Thalas instances](Quel-Thalas-Instances.md) | 5 | 8/8 | Check Zul’Aman, Magisters’ Terrace and Sunwell Plateau instance and interior labels. |
| [Eastern Plaguelands](Eastern-Plaguelands.md) | 24 (+ 3 Stratholme approaches below) | 27/45 | Check Acherus/Scarlet Enclave phases and the remaining outdoor landmarks. |
| [Stratholme and the Culling](Stratholme.md) | 7 | 9 records (3 outdoor, 6 instance) | Verify that the client distinguishes the dungeon wings; keep specific takes Library-only if it does not. |
| Rest of the world | — | — | Expand by parent area using the inventory and production plan. |

The [Spoken-to-MoP reuse audit](Spoken-MoP-Audit.md) identifies inherited recordings worth reviewing and where a new manuscript is necessary. Candidate matches do not count as drafts or approved recordings.

Use `## Display name — area:1234` (or `map:1234`); use a comma-separated list of IDs only where one manuscript deliberately covers multiple records, and explain why in the evidence. Follow the heading with an italic `*Evidence: …*` paragraph and a blank line, then the prose to be read aloud. All other headings are editorial. Do not include citations, runtime keys or pronunciation hints in the spoken section. Where evidence is lacking, list the candidate under **Outstanding records**, not as a generic story or a technical exclusion.

Check the source IDs and duplicate assignments against the local snapshot from the repository root:

```sh
python3 contrib/questvoice/check_atlas_scripts.py \
  /var/tmp/loa-area-atlas/ledger-v1/BaselineCoverage.tsv \
  contrib/questvoice/atlas_pilot.json doc/area-narration
```

This checker reports linked **raw records**, not the number of playable places or live triggers. A draft does not establish that the area can be reached or that every line is ready to record.
