"""Compile data/spinner-profiles.json (tools/author_spinner_contacts.py) into a runtime header.

    python -I tools/build_spinner_profiles.py data/spinner-profiles.json <build>/include/SpinnerProfileData.h
"""
import json
import math
import re
import sys
from pathlib import Path

NAME = re.compile(r"^[A-Za-z0-9_:.\\ -]{1,96}$")


def text(value, what):
    if not isinstance(value, str) or not NAME.match(value):
        raise SystemExit(f"bad {what}: {value!r}")
    return '"' + value.replace("\\", "\\\\") + '"'


def vector(value, what):
    if len(value) != 3 or not all(isinstance(v, (int, float)) and math.isfinite(v) and abs(v) < 1000 for v in value):
        raise SystemExit(f"bad {what}: {value!r}")
    return "{" + ",".join(format(float(v), ".9g") for v in value) + "}"


def main(argv):
    if len(argv) != 2:
        raise SystemExit("usage: build_spinner_profiles.py <spinner-profiles.json> <SpinnerProfileData.h>")
    source = json.loads(Path(argv[0]).read_text(encoding="utf-8"))
    profiles = source["profiles"]
    if not profiles:
        raise SystemExit("no spinner profiles")
    tables, rows = [], []
    for index, profile in enumerate(profiles):
        contacts = profile["contacts"]
        if not 1 <= len(contacts) <= 32:
            raise SystemExit(f"{profile['id']}: 1-32 contacts expected")
        lines = []
        for c in contacts:
            radius = c["radius"]
            if not (isinstance(radius, (int, float)) and 0.1 <= radius <= 20):
                raise SystemExit(f"{profile['id']}: bad radius {radius!r}")
            lines.append("    {" + text(c["node"], "node") + ",{" + vector(c["a"], "a") + "," +
                         vector(c["b"], "b") + "," + format(float(radius), ".9g") + "}},")
        tables.append(f"inline constexpr ContactShape kContacts{index}[]={{\n" + "\n".join(lines) + "\n};")
        references = profile.get("references", [])
        if len(references) > 8:
            raise SystemExit(f"{profile['id']}: at most 8 references")
        refs = []
        for r in references:
            local = int(r["id"], 16)
            if not 0 < local <= 0xFFFFFF:
                raise SystemExit(f"{profile['id']}: bad reference id {r['id']!r}")
            refs.append("{" + text(r["plugin"], "plugin") + f",0x{local:06X}u}}")
        tables.append(f"inline constexpr PlacedReference kReferences{index}[]={{" +
                      ",".join(refs or ['{"",0u}']) + "};")
        activates = profile.get("activates")
        if activates is None:
            activation = "0u"
        elif activates == "self":
            activation = "kActivateSelf"
        else:
            local = int(activates, 16)
            if not 0 < local <= 0xFFFFFF:
                raise SystemExit(f"{profile['id']}: bad activates {activates!r}")
            activation = f"0x{local:06X}u"
        rows.append("    {" + ",".join([text(profile["id"], "id"), text(profile["model"], "model"),
                                        text(profile["rotor"], "rotor"), f"kContacts{index}",
                                        f"std::span(kReferences{index}).first({len(refs)})", activation]) + "},")
    header = "\n".join([
        "// Generated from data/spinner-profiles.json by tools/build_spinner_profiles.py; regenerate through CMake.",
        "#pragma once",
        '#include "mechanism/Spinner.h"',
        "#include <cstdint>",
        "#include <span>",
        "#include <string_view>",
        "namespace rock_interactive_objects::spin::authored {",
        "struct ContactShape { std::string_view node; Capsule capsule; };",
        "struct PlacedReference { std::string_view plugin; std::uint32_t localFormId; };",
        "// activates: a Fallout4.esm reference the first push of a bound spinner activates",
        "// as the activate button would (0 none, kActivateSelf the spinner's own reference).",
        "inline constexpr std::uint32_t kActivateSelf = 0xFFFFFFFFu;",
        "struct Profile { std::string_view id; std::string_view model; std::string_view rotor; std::span<const ContactShape> contacts; std::span<const PlacedReference> references; std::uint32_t activates; };",
        *tables,
        "inline constexpr Profile profiles[]={",
        *rows,
        "};",
        "}",
        "",
    ])
    out = Path(argv[1])
    out.parent.mkdir(parents=True, exist_ok=True)
    if not out.exists() or out.read_text(encoding="utf-8") != header:
        out.write_text(header, encoding="utf-8")


if __name__ == "__main__":
    main(sys.argv[1:])
