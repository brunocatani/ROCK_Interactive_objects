"""Compile data/prewar-props.json into a runtime header.

    python -I tools/build_prewar_props.py data/prewar-props.json <build>/include/PrewarPropData.h
"""
import json
import math
import re
import sys
from pathlib import Path

NAME = re.compile(r"^[A-Za-z0-9_]{1,96}$")


def local_id(text):
    value = int(text, 16)
    if not 0 < value <= 0xFFFFFF:
        raise SystemExit(f"bad local form id {text!r}")
    return value


def main(argv):
    if len(argv) != 2:
        raise SystemExit("usage: build_prewar_props.py <prewar-props.json> <PrewarPropData.h>")
    source = json.loads(Path(argv[0]).read_text(encoding="utf-8"))
    world = source["worldspace"]
    if world["plugin"] != "Fallout4.esm":
        raise SystemExit("the pre-war worldspace and props are Fallout4.esm forms")
    rows, seen, placements = [], set(), []
    for prop in source["props"]:
        if not NAME.match(prop["edid"]):
            raise SystemExit(f"bad editor id {prop['edid']!r}")
        base = local_id(prop["base"])
        if base in seen:
            raise SystemExit(f"duplicate prop {prop['base']}")
        seen.add(base)
        rows.append((base, prop["edid"]))
        for place in prop["placements"]:
            pos, rot = place["pos"], place["rot"]
            if len(pos) != 3 or len(rot) != 3 or not all(math.isfinite(v) for v in pos + rot):
                raise SystemExit(f"bad placement {place}")
            placements.append((local_id(place["ref"]), base, pos, rot, prop["edid"]))
    if not 1 <= len(rows) <= 256 or not 1 <= len(placements) <= 256:
        raise SystemExit("1-256 props and placements expected")
    if len({p[0] for p in placements}) != len(placements):
        raise SystemExit("a reference is listed twice")
    affordances = source.get("affordances", [])
    if not 1 <= len(affordances) <= 8 or not all(NAME.match(a["node"]) for a in affordances):
        raise SystemExit("1-8 affordances with plain node names expected")
    rows.sort()
    placements.sort()
    f = lambda v: f"{v:.4f}f"
    header = "\n".join([
        "// Generated from data/prewar-props.json by tools/build_prewar_props.py; regenerate through CMake.",
        "#pragma once",
        "#include <cstdint>",
        "#include <string_view>",
        "namespace rock_interactive_objects::prewar::authored {",
        "inline constexpr std::string_view kPlugin = \"Fallout4.esm\";",
        f"inline constexpr std::uint32_t kWorldspace = 0x{local_id(world['id']):06X}u;  // {world['edid']}",
        "// Activator base forms (local IDs in kPlugin), sorted.",
        "inline constexpr std::uint32_t kProps[] = {",
        *[f"    0x{base:06X}u,  // {edid}" for base, edid in rows],
        "};",
        "// Placed references: the authored position (game units) and rotation",
        "// (radians, the record's DATA angles) of each prop in the worldspace.",
        "struct Placement { std::uint32_t ref; std::uint32_t base; float pos[3]; float rot[3]; };",
        "inline constexpr Placement kPlacements[] = {",
        *[f"    {{ 0x{r:06X}u, 0x{b:06X}u, {{ {f(p[0])}, {f(p[1])}, {f(p[2])} }}, {{ {f(o[0])}, {f(o[1])}, {f(o[2])} }} }},  // {e}"
          for r, b, p, o, e in placements],
        "};",
        "// Doors that blink to show they open by hand (panel node named).",
        "// scriptedActivation: a quest may block its activation for a script; a",
        "// hand opening it still activates it, as the activate button would. The door",
        "// blinks for that while quest's current stage is in [fromStage, toStage).",
        "struct Affordance { std::uint32_t ref; std::uint32_t base; std::string_view node; bool scriptedActivation; std::uint32_t quest; std::uint16_t fromStage; std::uint16_t toStage; };",
        "inline constexpr Affordance kAffordances[] = {",
        *[f"    {{ 0x{local_id(a['ref']):06X}u, 0x{local_id(a['base']):06X}u, \"{a['node']}\", {str(bool(a.get('scriptedActivation'))).lower()}, 0x{local_id(a['scriptedWindow']['quest']) if a.get('scriptedWindow') else 0:06X}u, {a.get('scriptedWindow', {}).get('fromStage', 0)}, {a.get('scriptedWindow', {}).get('toStage', 0)} }},  // {a['edid']}"
          for a in affordances],
        "};",
        "inline constexpr bool scriptedActivation(std::uint32_t ref) noexcept",
        "{",
        "    for (const auto& a : kAffordances)",
        "        if (a.ref == ref && a.scriptedActivation)",
        "            return true;",
        "    return false;",
        "}",
        "}",
        "",
    ])
    out = Path(argv[1])
    out.parent.mkdir(parents=True, exist_ok=True)
    if not out.exists() or out.read_text(encoding="utf-8") != header:
        out.write_text(header, encoding="utf-8")


if __name__ == "__main__":
    main(sys.argv[1:])
