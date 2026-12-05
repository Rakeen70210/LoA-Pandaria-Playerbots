#!/usr/bin/env python3
"""Report draft coverage against the original enUS 18414 client DBCs."""
import argparse
import csv
import json
import struct
from collections import Counter
from pathlib import Path

from import_pack import unique_pairs


def read_dbc(path, fields, name_field):
    data = path.read_bytes()
    magic, count, columns, size, string_size = struct.unpack_from("<4s4I", data)
    end = 20 + count * size
    if magic != b"WDBC" or columns != fields or size != fields * 4 or end + string_size != len(data):
        raise ValueError(f"not the expected original 5.4.8 DBC layout: {path}")
    strings = data[end:]
    rows = {}
    for row in struct.iter_unpack(f"<{fields}I", data[20:end]):
        start = row[name_field]
        stop = strings.find(b"\0", start)
        if stop < 0 or row[0] in rows:
            raise ValueError(f"bad string offset or duplicate ID in {path}: {row[0]}")
        rows[row[0]] = (row, strings[start:stop].decode("utf-8"))
    return rows


def ancestry(area_id, areas):
    chain = []
    while area_id in areas:
        if area_id in chain:
            raise ValueError(f"cycle in area hierarchy: {chain}")
        chain.append(area_id)
        area_id = areas[area_id][0][2]
    return chain


def inventory(dbc, scripts):
    areas = read_dbc(dbc / "AreaTable.dbc", 30, 13)
    maps = read_dbc(dbc / "Map.dbc", 19, 5)
    rows = []
    for area_id, (row, name) in sorted(areas.items()):
        map_id, parent = row[1:3]
        map_row, map_name = maps.get(map_id, (None, ""))
        map_type = map_row[2] if map_row else None
        chain = ancestry(area_id, areas)
        root = areas[chain[-1]][1]
        if map_type not in (None, 0):
            zone = "@instance:" + map_name
            # In an instance, the bare map name is the entrance intro.
            subzone = name if name != map_name else ""
        else:
            zone, subzone = root, name if len(chain) > 1 else ""
        rows.append({
            "record": "area", "id": area_id, "map_id": map_id, "map_type": map_type, "map": map_name,
            "parent_id": parent, "name": name, "hierarchy": " / ".join(areas[i][1] for i in reversed(chain)),
            "candidate_key": zone + "|" + subzone, "draft": "yes" if subzone in scripts.get(zone, {}) else "no",
        })
    for map_id, (row, name) in sorted(maps.items()):
        if row[2] == 0 or not name:
            continue
        zone = "@instance:" + name
        rows.append({
            "record": "map", "id": map_id, "map_id": map_id, "map_type": row[2], "map": name,
            "parent_id": "", "name": name, "hierarchy": "", "candidate_key": zone + "|",
            "draft": "yes" if "" in scripts.get(zone, {}) else "no",
        })
    bindings = Counter((row["record"], row["candidate_key"]) for row in rows)
    for row in rows:
        row["shared_key"] = "yes" if bindings[row["record"], row["candidate_key"]] > 1 else "no"
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dbc", type=Path)
    parser.add_argument("scripts", type=Path, nargs="+")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    scripts = {}
    for path in args.scripts:
        zones = json.loads(path.read_text(encoding="utf-8"), object_pairs_hook=unique_pairs)
        if zones.keys() & scripts.keys():
            parser.error(f"duplicate zone key in {path}")
        scripts.update(zones)
    rows = inventory(args.dbc, scripts)
    with args.output.open("w", encoding="utf-8", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=list(rows[0]), delimiter="\t")
        writer.writeheader()
        writer.writerows(rows)
    for record in ("area", "map"):
        selected = [row for row in rows if row["record"] == record]
        print(f"{record}: {len(selected)} records; {sum(row['draft'] == 'yes' for row in selected)} match a draft key")
    print("Includes unused and duplicate client data records. Candidate keys are not proof of in-game detection.")


if __name__ == "__main__":
    main()
