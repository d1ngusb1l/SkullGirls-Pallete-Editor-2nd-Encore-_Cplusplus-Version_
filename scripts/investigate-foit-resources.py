"""Read-only FOIT expression inventory for resource research.

Usage:
  python investigate-foit-resources.py GAME_DIRECTORY OUTPUT_DIRECTORY [character ...]
  python investigate-foit-resources.py GAME_DIRECTORY OUTPUT_DIRECTORY --all

Characters are FOIT asset names from the allowlist below (for example squigly,
blackdahlia, valentine). Each writes OUTPUT_DIRECTORY/<character>.json with every
decoded expression and a per-variable summary; OUTPUT_DIRECTORY/summary.json holds
the archive identities. Keep the output in ignored build/: it is extracted game data.

What this is and is not:
- It instruments the bounded version-9 preview reader in prepare-dll-preview.py.
  It decodes authored expressions; it never evaluates branches or touches a process.
- Script variable IDs are NOT actor offsets. A variable operand resolves to
  float32 at context + 4*id (native 0x48BF30); its kind bits choose the context
  entity (0x48BEC0, see kind_context). Only kind 1 on the fighter's own entity is
  validated live (Beowulf Hype). Context pointer roles and every opcode are
  reported raw, without an assumed meaning.
- Kind-1 IDs in a child table are the child entity's own storage, so variables
  are summarised per table (root or child path), never merged across tables.
- Co-occurrence of a variable with an animation name is not semantics. The output
  is a candidate list for read-only runtime correlation, nothing more.
"""
import collections
import hashlib
import importlib.util
import json
from pathlib import Path
import struct
import sys

# Asset name -> actor name as the game stores it at actor+0x310.
ALLOWLIST = {
    "filia": "Filia", "cerebella": "Cerebella", "peacock": "Peacock", "parasoul": "Parasoul",
    "msfortune": "MsFortune", "painwheel": "Painwheel", "valentine": "Valentine", "double": "Double",
    "squigly": "Squigly", "bigband": "BigBand", "eliza": "Eliza", "fukua": "Fukua",
    "beowulf": "Beowulf", "robofortune": "RoboFortune", "annie": "Annie", "umbrella": "Umbrella",
    "blackdahlia": "BlackDahlia", "marie": "Marie",
}
MAX_EXPRESSIONS = 400000
# Operand kind 1 is the only kind whose storage path is established.
ORDINARY_VARIABLE_KIND = 1


def kind_context(kind):
    """Context entity for a variable operand, from the native resolvers.

    0x48BF30: bit 0x02 reads a global float table (0xC5D9D0 + 4*id); bits 0x24
    together are a literal; bit 0x01 reads float32 at context + 4*id (ids 0x2F-0x33
    are special-cased). 0x48BEC0 picks the context from the remaining bits, with e
    the evaluating entity. The roles of these pointer fields are NOT established.
    """
    if kind & 2:
        return "global[0xC5D9D0]"
    if kind & 0x18 == 0x18:
        return "[[e+0x2D8]+0x2D8]"
    if kind & 0x90 == 0x90:
        return "[e+0x2E4]"
    if kind & 0x08:
        return "[[e+0x2D4]+0x2DC]" if kind & 0x40 else "[e+0x2D4]"
    if kind & 0x10:
        return "[e+0x2D8]"
    if kind & 0x40:
        return "[e+0x2DC]"
    if kind & 0x80:
        return "[e+0x2E0]"
    return "e"


def table_of(path):
    """The table whose entity evaluates an expression: root, or a child path."""
    parts = [f"child#{index}" for kind, index in path if kind == "child"]
    return "/".join(parts) if parts else "root"


def load_preview():
    script = Path(__file__).with_name("prepare-dll-preview.py")
    spec = importlib.util.spec_from_file_location("preview_resource_reader", script)
    preview = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(preview)
    return preview


def operand(kind_value):
    kind, bits = kind_value
    result = {"kind": kind, "raw": bits}
    if not kind & 1:
        # Four-byte operand. Show both readings; the parser treats kinds 0/0x24 as
        # float constants for one known case only, so neither reading is asserted.
        result["asFloat"] = struct.unpack("<f", bits.to_bytes(4, "little"))[0]
    return result


def table_context(frame):
    """Walk the interpreter stack outward and describe the table position.

    Every nested read_move_table frame is either in its animation loop (local i)
    or in its child loop (local children, child ordinal in _). Returning a path
    avoids attributing child-header and child-table expressions to the last root
    animation, which the first Beowulf-only collector did.
    """
    path = []
    while frame:
        if frame.f_code.co_name == "read_move_table":
            local = frame.f_locals
            if "children" in local:
                # The child loop index is "_" in older preview readers, "child_index" in newer.
                path.append(("child", local.get("child_index", local.get("_"))))
            else:
                path.append(("animation", local.get("i")))
        frame = frame.f_back
    path.reverse()
    return path


def inventory(game, character):
    if character not in ALLOWLIST:
        raise ValueError("Character is not allowlisted: " + character)
    preview = load_preview()
    folder = Path(game) / "data01"
    foit = preview.first_asset(folder, ["characters-foits.gfs", "characters-foits-retail.gfs"], "characters/" + character + ".foit")
    art = preview.first_asset(folder, ["characters-art.gfs", "characters-art-retail.gfs"], "characters/" + character + ".art")
    sprites, move_offset = preview.frame_table(foit, len(art))
    del art

    observations = []
    tables = []  # (path to the table, animation names) for every child table
    reader = preview.read_expression
    table_reader = preview.read_move_table

    def observe(cursor):
        offset = cursor.pos
        path = table_context(sys._getframe(1))
        expressions = reader(cursor)
        if len(observations) + len(expressions) > MAX_EXPRESSIONS:
            raise ValueError("Expression inventory exceeds evidence bounds")
        for index, expression in enumerate(expressions):
            observations.append({"expressionBlockOffset": offset, "chainIndex": index, "path": path,
                                 "opcode": expression["opcode"], "comparison": expression["comparison"],
                                 "left": operand(expression["left"]), "right": operand(expression["right"]),
                                 "destination": operand(expression["destination"])})
        return expressions

    def observe_table(*args, **kwargs):
        # Recursive calls resolve read_move_table through module globals, so this
        # wrapper also sees child tables and can keep their authored names.
        path = table_context(sys._getframe(1))
        result = table_reader(*args, **kwargs)
        if path:
            tables.append({"path": path, "names": result[1]})
        return result

    preview.read_expression = observe
    preview.read_move_table = observe_table
    try:
        animations, names = preview.read_move_table(preview.Cursor(foit, move_offset), len(foit), len(sprites), True)
    finally:
        preview.read_expression = reader
        preview.read_move_table = table_reader

    # Child names are recorded with tuple paths; rebuild a lookup keyed the same way.
    child_lookup = {tuple(tuple(p) for p in t["path"]): t["names"] for t in tables}

    def site(path):
        parts = []
        names_here = names
        prefix = []
        for kind, index in path:
            prefix.append((kind, index))
            if kind == "animation":
                name = names_here[index] if index is not None and 0 <= index < len(names_here) else "?"
                parts.append(f"{name}[{index}]")
            else:
                parts.append(f"child#{index}")
                # Child tables are recorded at the path of the parent's child loop.
                names_here = child_lookup.get(tuple(prefix), [])
        if not path or path[-1][0] == "child":
            parts.append("(table header)")
        return " / ".join(parts)

    for observation in observations:
        observation["site"] = site(observation["path"])
        observation["root"] = len(observation["path"]) == 1 and observation["path"][0][0] == "animation"

    variables = collections.defaultdict(lambda: {"writes": collections.Counter(), "reads": collections.Counter(),
                                                 "writeOpcodes": collections.Counter(), "comparisonOpcodes": collections.Counter(),
                                                 "writtenConstants": collections.Counter(), "comparedConstants": collections.Counter(),
                                                 "rootSites": 0, "childSites": 0})
    for observation in observations:
        touched = []
        if not observation["comparison"] and observation["destination"]["kind"] & 3:
            entry = variables[(table_of(observation["path"]), observation["destination"]["kind"], observation["destination"]["raw"])]
            entry["writes"][observation["site"]] += 1
            entry["writeOpcodes"][observation["opcode"]] += 1
            for side in ("left", "right"):
                if observation[side]["kind"] in (0, 0x24):
                    entry["writtenConstants"][round(observation[side]["asFloat"], 6)] += 1
            touched.append(entry)
        # Comparisons compare left with the third operand; their right operand is a
        # literal zero in every decoded comparison. Assignments read left and right.
        pairs = ((("left", "destination"), ("destination", "left")) if observation["comparison"]
                 else (("left", "right"), ("right", "left")))
        for side, other in pairs:
            if observation[side]["kind"] & 3 and (observation[side]["kind"] & 0x24) != 0x24:
                entry = variables[(table_of(observation["path"]), observation[side]["kind"], observation[side]["raw"])]
                entry["reads"][observation["site"]] += 1
                if observation["comparison"]:
                    entry["comparisonOpcodes"][observation["opcode"]] += 1
                    if observation[other]["kind"] in (0, 0x24):
                        entry["comparedConstants"][round(observation[other]["asFloat"], 6)] += 1
                touched.append(entry)
        for entry in touched:
            entry["rootSites" if observation["root"] else "childSites"] += 1

    summary = []
    for (table, kind, identifier), entry in sorted(variables.items()):
        context = kind_context(kind)
        summary.append({
            "table": table, "kind": kind, "id": identifier, "idHex": f"0x{identifier:02x}", "context": context,
            # The resolver indexes globals by the operand's first value byte only.
            "storage": (f"global float at 0x{0xC5D9D0 + 4 * (identifier & 0xFF):X}" if kind & 2 else
                        f"special id (resolver switch)" if 0x2F <= identifier <= 0x33 else
                        f"float32 at {context}+0x{4 * identifier:x}"),
            "writeCount": sum(entry["writes"].values()), "readCount": sum(entry["reads"].values()),
            "rootSites": entry["rootSites"], "childSites": entry["childSites"],
            "writeOpcodes": dict(entry["writeOpcodes"]), "comparisonOpcodes": dict(entry["comparisonOpcodes"]),
            "writtenConstants": {str(k): v for k, v in entry["writtenConstants"].most_common(16)},
            "comparedConstants": {str(k): v for k, v in entry["comparedConstants"].most_common(16)},
            "writeSites": [site for site, _ in entry["writes"].most_common(40)],
            "readSites": [site for site, _ in entry["reads"].most_common(40)],
        })

    child_tables = sorted(tables, key=lambda t: t["path"])
    return {
        "character": character, "actorName": ALLOWLIST[character],
        "foitSha256": hashlib.sha256(foit).hexdigest(), "foitBytes": len(foit),
        "parser": "version-9 bounded preview reader; conditional branches not emulated",
        "moveTableOffset": move_offset, "rootAnimations": len(animations), "spriteRecords": len(sprites),
        "childTables": len(child_tables), "expressionCount": len(observations),
        "rootAnimationNames": names,
        "childTableNames": [{"path": t["path"], "names": t["names"]} for t in child_tables],
        "variables": summary, "observations": observations,
        "runtimeResourceSupport": "Unsupported: ownership, field type, units and semantics unverified",
    }


def main(argv):
    if len(argv) < 4:
        raise SystemExit(__doc__)
    game, output = argv[1], Path(argv[2])
    characters = list(ALLOWLIST) if argv[3:] == ["--all"] else argv[3:]
    output.mkdir(parents=True, exist_ok=True)
    identities = []
    for character in characters:
        report = inventory(game, character)
        (output / (character + ".json")).write_text(json.dumps(report, indent=1), encoding="utf-8")
        identity = {key: report[key] for key in ("character", "actorName", "foitSha256", "foitBytes", "moveTableOffset",
                                                 "rootAnimations", "spriteRecords", "childTables", "expressionCount")}
        identity["rootOrdinaryVariables"] = sum(1 for v in report["variables"]
                                               if v["kind"] == ORDINARY_VARIABLE_KIND and v["table"] == "root")
        identities.append(identity)
        print(json.dumps(identity))
    (output / "summary.json").write_text(json.dumps(identities, indent=1), encoding="utf-8")


if __name__ == "__main__":
    main(sys.argv)
