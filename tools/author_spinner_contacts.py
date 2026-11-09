"""Fit the contact capsules of hand-spun parts from a NifSkope glTF export.

A spinner is a part that turns about its own z axis when fingers push it (the
pre-war crib mobile). The game has no collision for these parts, and real
Havok collision would stop the hand before it could push, so the runtime
tests finger spheres against capsules authored here, each in the frame of the
node it rides on. The vanilla animation may move those nodes; the runtime
reads their live transforms every frame.

Capsules are fitted to the vertices of the shapes under each node:
- "fit": principal axis of the vertices; the segment spans the vertex
  projections, the radius is the 80th percentile of the distance to that
  axis (fins and tips poke out a little, which keeps the shape gentle).
- "segment": a fixed segment in the node frame (an arm from the hub to the
  next node's origin); the radius is the 80th percentile vertex distance to
  the segment.

    python -I tools/author_spinner_contacts.py <PlayerHouse_Crib01.glb> data/spinner-profiles.json
"""
import json
import struct
import sys
from pathlib import Path

import numpy as np

UNITS_PER_METRE = 64.0 / 0.9144
PERCENTILE = 80.0
MIN_RADIUS = 0.5

# The pre-war crib (MQ101_PlayerHouse_CribActivator and the matching static):
# Mobile hangs from the crib arm, Object011 is the three-armed frame, each arm
# carries a string node with a rocket node below it. "references" lists
# persistent placements: they sit in the worldspace's persistent cell, which
# the runtime's scan of the player's cell does not visit (Shaun's crib,
# REFR 000518D4, is one).
CRIB_MOBILE = {
    "id": "prewar-crib-mobile",
    "model": "SetDressing\\PlayerHouse\\PlayerHouse_Crib01.nif",
    "rotor": "Object011",
    "references": [{"plugin": "Fallout4.esm", "id": "0x000518D4"}],
    "contacts": [
        {"node": "Object011", "shape": "Object011:38", "kind": "arm", "to": "Object017"},
        {"node": "Object011", "shape": "Object011:38", "kind": "arm", "to": "Object014"},
        {"node": "Object011", "shape": "Object011:38", "kind": "arm", "to": "Object018"},
        {"node": "Object017", "shape": "Object017:38", "kind": "fit"},
        {"node": "Object014", "shape": "Object014:38", "kind": "fit"},
        {"node": "Object018", "shape": "Object018:38", "kind": "fit"},
        {"node": "Object016", "shape": "Object016:86", "kind": "fit"},
        {"node": "Object015", "shape": "Object015:86", "kind": "fit"},
        {"node": "Object019", "shape": "Object019:86", "kind": "fit"},
    ],
}


def read_glb(path):
    data = Path(path).read_bytes()
    magic, _, length = struct.unpack_from("<4sII", data, 0)
    if magic != b"glTF":
        raise SystemExit(f"{path}: not a GLB")
    offset, doc, binary = 12, None, b""
    while offset < length:
        size, kind = struct.unpack_from("<II", data, offset)
        chunk = data[offset + 8: offset + 8 + size]
        if kind == 0x4E4F534A:
            doc = json.loads(chunk)
        elif kind == 0x004E4942:
            binary = chunk
        offset += 8 + size
    return doc, binary


def positions(doc, binary, node):
    """Vertices of a mesh node in its parent's frame (identity mesh-node transforms only), in game units."""
    if any(abs(v) > 1e-6 for v in node.get("translation", [0, 0, 0])) or \
            any(abs(a - b) > 1e-6 for a, b in zip(node.get("rotation", [0, 0, 0, 1]), [0, 0, 0, 1])) or \
            any(abs(s - 1.0) > 1e-5 for s in node.get("scale", [1, 1, 1])):
        raise SystemExit(f"{node['name']}: mesh node is not at identity under its parent")
    rows = []
    for primitive in doc["meshes"][node["mesh"]]["primitives"]:
        acc = doc["accessors"][primitive["attributes"]["POSITION"]]
        view = doc["bufferViews"][acc["bufferView"]]
        if acc["componentType"] != 5126 or acc["type"] != "VEC3":
            raise SystemExit(f"{node['name']}: unexpected position format")
        start = view.get("byteOffset", 0) + acc.get("byteOffset", 0)
        stride = view.get("byteStride", 12)
        for i in range(acc["count"]):
            rows.append(struct.unpack_from("<3f", binary, start + i * stride))
    return np.array(rows, dtype=np.float64) * UNITS_PER_METRE


def segment_distance(points, a, b):
    ab = b - a
    t = np.clip(((points - a) @ ab) / max(ab @ ab, 1e-12), 0.0, 1.0)
    return np.linalg.norm(points - (a + t[:, None] * ab), axis=1)


def fit_capsule(points):
    centre = points.mean(axis=0)
    _, _, vt = np.linalg.svd(points - centre, full_matrices=False)
    axis = vt[0]
    along = (points - centre) @ axis
    radial = np.linalg.norm((points - centre) - np.outer(along, axis), axis=1)
    radius = max(float(np.percentile(radial, PERCENTILE)), MIN_RADIUS)
    lo, hi = float(along.min()), float(along.max())
    # Shrink the core so the rounded ends meet the extreme vertices.
    inset = min(radius, (hi - lo) / 2.0)
    return centre + axis * (lo + inset), centre + axis * (hi - inset), radius


def node_translation(node):
    return np.array(node.get("translation", [0, 0, 0]), dtype=np.float64) * UNITS_PER_METRE


def author(glb_path):
    doc, binary = read_glb(glb_path)
    by_name = {}
    for node in doc["nodes"]:
        if node.get("name") in by_name:
            raise SystemExit(f"duplicate node name {node['name']}")
        by_name[node.get("name")] = node
    profile = {k: CRIB_MOBILE[k] for k in ("id", "model", "rotor", "references")}
    profile["contacts"] = []
    for spec in CRIB_MOBILE["contacts"]:
        shape = by_name.get(spec["shape"])
        if not shape or "mesh" not in shape:
            raise SystemExit(f"missing shape {spec['shape']}")
        points = positions(doc, binary, shape)
        if spec["kind"] == "fit":
            a, b, radius = fit_capsule(points)
        else:
            a = np.zeros(3)
            b = node_translation(by_name[spec["to"]])
            # Only the vertices of this arm: those nearer this arm than the others.
            arms = [node_translation(by_name[s["to"]]) for s in CRIB_MOBILE["contacts"] if s["kind"] == "arm"]
            nearest = np.argmin(np.stack([segment_distance(points, a, tip) for tip in arms]), axis=0)
            mine = points[nearest == [i for i, tip in enumerate(arms) if np.allclose(tip, b)][0]]
            radius = max(float(np.percentile(segment_distance(mine, a, b), PERCENTILE)), MIN_RADIUS)
        profile["contacts"].append({"node": spec["node"], "a": [round(float(v), 3) for v in a],
                                    "b": [round(float(v), 3) for v in b], "radius": round(radius, 3)})
        print(f"{spec['shape']:>14} on {spec['node']}: length {np.linalg.norm(b - a):6.2f} radius {radius:5.2f}")
    return {"rule": __doc__.split("\n\n")[1].replace("\n", " "), "profiles": [profile]}


def main(argv):
    if len(argv) != 2:
        raise SystemExit("usage: author_spinner_contacts.py <crib.glb> <spinner-profiles.json>")
    result = author(argv[0])
    Path(argv[1]).write_text(json.dumps(result, indent=1) + "\n", encoding="utf-8")
    print(f"-> {argv[1]}")


if __name__ == "__main__":
    main(sys.argv[1:])
