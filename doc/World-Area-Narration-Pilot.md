# Eversong storyteller audition (r1)

Open `E:\Games\LoA-Area-Narration-Pilot\Listen.html` in a Windows browser. No WoW restart required. Compare **Cori** (the current voice, reading the new text), **Alba** (Scottish English), and **Northern English** (male narrator). All three read the same script for each location; only the delivery changes. The tracks are local, do not autoplay and do not write any game settings.

**Narrator decision:** The user wants the exact narrator from [Spoken Audio: Places](https://www.curseforge.com/wow/addons/spoken-audio-places), not a similar UK voice. The candidates below are comparison samples only. Places documents a narrator replacement in v0.3.0 but does not identify the replacement; [upstream issue #1466](https://github.com/rusty-key/spoken-wow/issues/1466) asks about the voice and had no public maintainer answer when checked. The reference is now confirmed locally: `C:\Program Files (x86)\World of Warcraft\_forever_\Interface\AddOns\SpokenPlacesAudio`, version **2.1.3**. Its TOC credits **ElevenLabs**, but does not name the voice or provide a voice ID. The pack has 925 finished MP3s and a transcript/duration index, not a synthesis model. Confirm the voice ID or a way to commission new recordings, and the applicable terms, before re-rendering. Reusing existing Places recordings is a separate option: match individual recordings against original 5.4.8 lore and location keys, confirm permitted use, and track the remaining gaps rather than claiming full coverage.

## Listening sheet

1. Compare all three Eversong Woods takes at the same volume. Which voice sounds most like someone telling you a story? Where does it rush, flatten or stress the wrong word?
2. Listen to Sunstrider Isle and the Dead Scar in your favourite voice. Do they add to the Eversong account rather than repeat it? Does each make the visible location easier to understand?
3. Note any names that sound wrong, any details you wanted explained further, and whether the length is welcome on first entry. Eversong is roughly 49–57 seconds in this cut; say if you'd prefer more room for the history.
4. Reply with your preferred voice (or **none**), any timestamps, and whether the writing is deep enough. No voice or script is production-approved yet. If none work, the next step is another audition, not a world render.

## Original-client route to verify after voice approval

| Leg | Look for | Candidate key (not verified live) |
| --- | --- | --- |
| Start by Magistrix Erona at the Sunspire; walk west toward the floating green crystals. | Start-area context; see if the title changes near the academy or shrine. Leave the intro on while crossing the island to test stale requests. | `Eversong Woods\|Sunstrider Isle` (two candidate records, 3431 and 6455) |
| Leave the island by the bridge for the mainland, head toward Falconwing Square and the roads outside Silvermoon. | Zone-level title; do not let a Silent/unknown subzone inherit the wrong clip. Check both directions and record real zone, subzone and minimap text. | `Eversong Woods\|` (3430) |
| Reach the dark strip outside Silvermoon from the roadside, then exit and re-enter; follow the road toward Fairbreeze. | Dark soil, undead and nearby defenders. A later Ghostlands crossing must not replay this Eversong version. | `Eversong Woods\|The Dead Scar` (3482) |

On a fresh test character, record the observed title/keys and which clips actually play; check repeat visits. On an existing character, confirm old heard history survives. Open a quest pane mid-intro and verify no simultaneous narration. Check Library replay with autoplay off. The browser audition does not test any of this; do the route after staging a game pilot.

## Local production artifacts

- Sourced scripts and pronunciation notes: [`atlas_pilot.json`](../contrib/questvoice/atlas_pilot.json). Confirm roadside descriptions and the island's two candidate records on the route.
- Reproduced coverage and ledger: `/var/tmp/loa-area-atlas/ledger-v1/`. All 4,163 original rows are present; technical/shared-key labels are review queues, not exclusions or proven duplicates. The pilot JSON maps its four source records to three proposed editorial IDs; no reachability or live coverage is implied.
- Render metadata, MP3 hashes/durations, and model cards are next to the listening page. Tracks are for local audition, not redistribution.
- Rebuild with Piper 1.5, FFmpeg and FFprobe: `python contrib/questvoice/render_atlas_pilot.py contrib/questvoice/atlas_pilot.json --models /var/tmp/loa-area-atlas/models --output /var/tmp/loa-area-atlas/audition-next`. The script verifies pinned model/config hashes and refuses to overwrite a published audition.
