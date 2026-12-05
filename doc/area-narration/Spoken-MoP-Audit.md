# Spoken Places 2.1.3 → original MoP: reuse audit

**Scope:** locally installed English Spoken Places and SpokenPlacesAudio 2.1.3 from the Forever client, compared with the original LoA 5.4.8 area/map inventory. This is a text and location audit, not permission to redistribute recordings or approval to install them.

**Read the results:** on Windows open `E:\Games\LoA-Spoken-MoP-Audit\Review-first.tsv` in Excel or LibreOffice (UTF-8, tab separated). It contains the 40 Eversong records and the 18 manually reviewed records. `World.tsv` has all 4,163 source records, with parent-qualified candidates, the actual audio transcript (separate from the browser's lore text), a source URL when available, duration, and review notes. `Summary.json` records the counts and input fingerprints. The spreadsheets include third-party text and are local working copies; retain the [source credits](https://www.curseforge.com/wow/addons/spoken-audio-places) and do not publish the spreadsheets or republish audio without checking the applicable terms.

| Status | Original client records | Meaning |
| --- | ---: | --- |
| Candidate, unread | 769 | Names match under the same parent. Not yet era-checked or live-verified. |
| Needs rewrite | 16 | Reviewed audio has an outdated or Forever-specific statement, or tells the story of a pre-Cataclysm combined zone. |
| Fits MoP, preliminary | 2 | Anvilmar and Moonglade: compatible on an initial text pass, not cleared for reuse. Confirm claims, live boundaries, and rights. |
| No strict match | 3,294 | No matching parent-qualified entry after two manually mapped historical exceptions (old Barrens and Auberdine). Does not prove absence from play; aliases, unnamed source parents, and changed boundaries can affect this count. |
| Technical candidate | 81 | Carried from the baseline as a review queue; not proof of unreachability. |
| No Spoken script | 1 | An index entry matched by name but has neither transcript nor lore text. |

Spoken provided **925 local audio tracks**. **777 distinct tracks** link to at least one original client row, including tracks that failed the era review. Repeated source rows and shared clip keys are not new places. The first sample targeted changed areas; don't extrapolate its rewrite rate to the whole pack.

## What the sample tells us

- **Eversong Woods:** all 40 raw records lack a strict match, and the source catalog has no Eversong Woods parent. Keep drafting from LoA instead of waiting for the Forever recording. The 34 existing manuscripts remain the starting point.
- **Durotar and Echo Isles:** Spoken still gives Zalazane control of the islands. Rewrite the ending around their reclamation. **Darkshore and Auberdine:** the old port can remain history, but not a functioning town. **Thousand Needles:** the dry flats are no longer the view the player encounters.
- **Ironforge and Thunder Bluff:** both have useful founding stories, but their present-day rulers are out of date. **Northern and Southern Barrens** both map back to one pre-split recording for research only; it should not play in either zone as-is.
- **Anvilmar and Moonglade** are the first unchanged-recording candidates, not installation recommendations. Review stable landmarks next: the files can save work there even while the exposed major zones need rewriting.

## Reproduce locally

```sh
python3 contrib/questvoice/audit_spoken_mop.py \
  /var/tmp/loa-area-atlas/ledger-v1/BaselineCoverage.tsv \
  '/mnt/c/Program Files (x86)/World of Warcraft/_forever_/Interface/AddOns' \
  --lua /tmp/loa-quest-voice/lua-5.1.5/src/lua \
  --output /var/tmp/loa-area-atlas/spoken-audit/next
```

The audit uses the installed manifest's transcript (the audio wording), checks that each indexed MP3 exists, normalises punctuation and articles on names, and does not assume Forever map IDs are MoP area IDs. The scripted match is deliberately conservative. Explicit historical crosswalks are review-only. Add manual findings to [`spoken_mop_reviews.json`](../../contrib/questvoice/spoken_mop_reviews.json) and rerun to a fresh directory. No game addon, game configuration or source recording is modified.
