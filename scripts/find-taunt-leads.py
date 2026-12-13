"""Archive leads for lingering taunt effects, from the FOIT expression inventory.

Usage:
  python scripts/investigate-foit-resources.py GAME build/foit-inventory bigband robofortune ...
  python scripts/find-taunt-leads.py build/foit-inventory [character ...]

Reads OUTPUT_DIRECTORY/<character>.json written by investigate-foit-resources.py and
prints, per character, every flag (operand kind 0x20) and ordinary variable that an
expression inside a taunt animation or taunt child table writes, together with the
other sites that read or write the same operand. A lingering effect should appear as an
operand written at the end of the taunt and read by the move it changes (Headrone
Salvo, a Level 1 Blockbuster, Lock n' Load, ...). Writes a JSON copy next to the input
(taunt-leads.json). Offline and read-only; it never touches the game or a process.

Co-occurrence is not semantics: every lead still needs the read-only runtime sampler
(read-character-resources.ps1) before it can become a palette trigger.
"""
import collections
import json
from pathlib import Path
import sys

TAUNT_CHARACTERS = ["bigband", "robofortune", "squigly", "cerebella", "peacock", "parasoul", "eliza",
                    "marie", "blackdahlia", "umbrella"]
MAX_SITES = 12


def operand_key(table, operand):
    """(table, class, kind, id) for a stored operand, or None for literals."""
    kind = operand["kind"]
    if kind in (0, 0x24) or kind & 0x24 == 0x24 or kind & 2:
        return None  # literal or global table: not fighter state
    if kind & 0x20:
        value = operand.get("asFloat")
        if value is None or value != value or value < 0 or value != int(value):
            return None
        return (table, "flag", kind, int(value))
    if kind & 1:
        return (table, "variable", kind, operand["raw"])
    return None


def table_of(path):
    parts = [f"child#{index}" for kind, index in path if kind == "child"]
    return "/".join(parts) if parts else "root"


def is_taunt(site):
    return "taunt" in site.lower()


def leads(report):
    written = collections.OrderedDict()  # key -> {"tauntWrites": Counter(site), "constants": Counter}
    reads = collections.defaultdict(collections.Counter)
    # Same flag or variable ID seen from any table or context: a child (missile, effect)
    # may read the fighter's flag through a context pointer, under another key.
    loose_reads = collections.defaultdict(collections.Counter)
    writes = collections.defaultdict(collections.Counter)
    for observation in report["observations"]:
        table, site = table_of(observation["path"]), observation["site"]
        if observation["comparison"]:
            sides = ("left", "destination")
        else:
            sides = ("left", "right")
            key = operand_key(table, observation["destination"])
            if key:
                writes[key][site] += 1
                if is_taunt(site):
                    entry = written.setdefault(key, {"tauntWrites": collections.Counter(), "constants": collections.Counter()})
                    entry["tauntWrites"][site] += 1
                    for side in ("left", "right"):
                        if observation[side]["kind"] in (0, 0x24) and "asFloat" in observation[side]:
                            entry["constants"][round(observation[side]["asFloat"], 6)] += 1
        for side in sides:
            key = operand_key(table, observation[side])
            if key:
                reads[key][site] += 1
                loose_reads[key[1], key[3]][(site, key[0], key[2])] += 1
    result = []
    for key, entry in written.items():
        table, kind_class, kind, identifier = key
        other_reads = [site for site, _ in reads[key].most_common() if not is_taunt(site)]
        other_writes = [site for site, _ in writes[key].most_common() if not is_taunt(site)]
        elsewhere = [f"{site} ({where}, kind 0x{seen_kind:02x})"
                     for (site, where, seen_kind), _ in loose_reads[kind_class, identifier].most_common()
                     if (where, seen_kind) != (table, kind) and not is_taunt(site)]
        result.append({
            "table": table, "class": kind_class, "kind": kind,
            "id": identifier if kind_class == "flag" else f"0x{identifier:02x}",
            "tauntWrites": [site for site, _ in entry["tauntWrites"].most_common(MAX_SITES)],
            "writtenConstants": {str(k): v for k, v in entry["constants"].most_common(8)},
            "readCountOutsideTaunt": sum(c for s, c in reads[key].items() if not is_taunt(s)),
            "writeCountOutsideTaunt": sum(c for s, c in writes[key].items() if not is_taunt(s)),
            "readSitesOutsideTaunt": other_reads[:MAX_SITES],
            "writeSitesOutsideTaunt": other_writes[:MAX_SITES],
            "sameIdReadsInOtherTables": len(elsewhere),
            "sameIdReadSitesInOtherTables": elsewhere[:MAX_SITES],
        })
    # Rarest first: a buff flag is read by a few moves, generic state by hundreds.
    result.sort(key=lambda lead: (lead["table"] != "root", lead["readCountOutsideTaunt"] == 0,
                                  lead["readCountOutsideTaunt"]))
    taunt_names = [name for name in report.get("rootAnimationNames", []) if is_taunt(name)]
    return {"character": report.get("character"), "actorName": report.get("actorName"),
            "foitSha256": report.get("foitSha256"), "tauntAnimations": taunt_names, "leads": result}


def render(summary):
    lines = [f"== {summary['actorName']} ({summary['character']})",
             "taunt animations: " + (", ".join(summary["tauntAnimations"]) or "none found")]
    if not summary["leads"]:
        lines.append("  no stored operand is written inside a taunt")
    for lead in summary["leads"]:
        lines.append(f"  {lead['class']} {lead['id']} kind=0x{lead['kind']:02x} table={lead['table']} "
                     f"values={lead['writtenConstants']} reads={lead['readCountOutsideTaunt']} "
                     f"writes={lead['writeCountOutsideTaunt']}")
        lines.append("    set in:  " + "; ".join(lead["tauntWrites"]))
        if lead["readSitesOutsideTaunt"]:
            lines.append("    read in: " + "; ".join(lead["readSitesOutsideTaunt"]))
        if lead["sameIdReadSitesInOtherTables"]:
            lines.append(f"    same id read from other tables or contexts ({lead['sameIdReadsInOtherTables']}): "
                         + "; ".join(lead["sameIdReadSitesInOtherTables"]))
        if lead["writeSitesOutsideTaunt"]:
            lines.append("    also written in: " + "; ".join(lead["writeSitesOutsideTaunt"]))
    return "\n".join(lines)


def main(argv):
    if len(argv) < 2:
        raise SystemExit(__doc__)
    folder = Path(argv[1])
    characters = argv[2:] or TAUNT_CHARACTERS
    summaries = []
    for character in characters:
        path = folder / (character + ".json")
        if not path.exists():
            print(f"== {character}: {path} missing; run investigate-foit-resources.py for it first")
            continue
        summary = leads(json.loads(path.read_text(encoding="utf-8")))
        summaries.append(summary)
        print(render(summary))
    (folder / "taunt-leads.json").write_text(json.dumps(summaries, indent=1), encoding="utf-8")


if __name__ == "__main__":
    main(sys.argv)
