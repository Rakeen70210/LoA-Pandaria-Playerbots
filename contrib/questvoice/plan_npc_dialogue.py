#!/usr/bin/env python3
"""Bind static LoA NPC dialogue candidates and flag unresolved/stock lines."""
import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path
import re


def key(text):
    # Keep this in sync with Player.lua; no case-folding or fuzzy text matches.
    return re.sub(r"[ \t\r\n]+", " ", text or "").strip(" ")


def bindings(roots, edges):
    speakers = defaultdict(set)
    for npc, menu in roots:
        pending, visited = [menu], set()
        while pending:
            current = pending.pop()
            if current not in visited:
                visited.add(current)
                speakers[current].add(npc)
                pending.extend(edges[current] - visited)
    return speakers


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("inventory", type=Path)
    parser.add_argument("ledger", type=Path)
    args = parser.parse_args()
    with args.inventory.open(encoding="utf-8") as stream:
        rows = [json.loads(line) for line in stream]
    edges, roots = defaultdict(set), []
    for row in rows:
        if row["kind"] == "npc_root_menu":
            roots.append((row["npc"], row["menu"]))
        elif row["kind"] == "gossip_edge" and row["next_menu"] > 0:
            edges[row["menu"]].add(row["next_menu"])
    speakers = bindings(roots, edges)
    out = {}

    def add(channel, npcs, texts, sound, reference, reason=None):
        for text in set(map(key, texts)) - {""}:
            for npc in npcs or (None,):
                binding = (channel, npc, text)
                entry = out.setdefault(binding, {"channel": channel, "npc": npc, "text": text,
                                                "sources": [], "native_sound_ids": set(), "holds": set()})
                entry["sources"].append(reference)
                entry["native_sound_ids"].update(s for s in sound if s)
                if reason:
                    entry["holds"].add(reason)

    for row in rows:
        kind = row["kind"]
        if kind == "creature_line":
            npc = row["npc"]
            texts = [row["text"], row["broadcast_text0"], row["broadcast_text1"]]
            add("chat", [npc] if row["name"] else [], texts, [row["sound"], row["broadcast_sound"]],
                f'creature:{npc}:{row["group"]}:{row["line"]}',
                None if row["chat_type"] in (12, 14, 15, 42) else "unconfirmed_chat_type")
        elif kind in ("gossip_page", "unlinked_npc_text"):
            texts = [row[field] for field in ("text0", "text1", "broadcast_text0", "broadcast_text1")]
            add("gossip", speakers.get(row["menu"]), texts, [row["sound"]],
                f'gossip:{row["menu"]}:{row["text_id"]}:{row["slot"]}')
        elif kind == "gossip_edge":
            add("confirmation", speakers.get(row["menu"]),
                [row["box_text"], row["box_broadcast_text0"], row["box_broadcast_text1"]], [],
                f'option:{row["menu"]}:{row["option"]}', "no_confirmed_client_hook")
        elif kind == "broadcast_pool":
            # Shared lines are not automatically associated with a particular speaker.
            add("broadcast", [], [row["text0"], row["text1"]], [row["sound"]],
                f'broadcast:{row["broadcast_id"]}')

    counts = Counter()
    with args.ledger.open("x", encoding="utf-8") as stream:
        for channel, npc, text in sorted(out, key=lambda k: (k[0], k[1] or 0, k[2])):
            entry = out[channel, npc, text]
            holds = entry["holds"]
            if npc is None:
                holds.add("unbound_speaker")
            if entry["native_sound_ids"]:
                holds.add("possible_native_audio")
            if re.search(r"\$[A-Za-z]|%[sSdDiI]|<name>", text, flags=re.I):
                holds.add("dynamic_text")
            if not any(c.isalpha() for c in text):
                holds.add("no_spoken_text")
            # Native audio wins even when a different source uses identical text.
            entry["holds"] = sorted(holds)
            entry["native_sound_ids"] = sorted(entry["native_sound_ids"])
            entry["sources"].sort()
            counts[channel, "held" if holds else "static_candidate"] += 1
            stream.write(json.dumps(entry, ensure_ascii=False) + "\n")
    for (channel, result), count in sorted(counts.items()):
        print(f"{channel}\t{result}\t{count}")


if __name__ == "__main__":
    main()
