"""Split the pre-war house globe into its stand and a ball that spins on its axis.

Pipeline (NIF steps go through nif_mcp; this script only handles glTF):
  1. nif_export_gltf Meshes/SetDressing/PlayerHouse/PlayerHouse_Globe_01.nif
     to <work>/Globe_01.glb.
  2. python tools/build_globe.py <work>/Globe_01.glb <work>/split
     writes <work>/split/Globe_01.glb and <work>/split/report.json.
  3. Template: the vanilla NIF with its one render shape removed
     (nif_cast_spell "Block/Remove Branch"); the vanilla collision object and
     BSX stay, so collision and havok data are untouched.
  4. nif_import_gltf(template, <work>/split/Globe_01.glb) writes
     assets/Meshes/SetDressing/PlayerHouse/PlayerHouse_Globe_01.nif.

The model is one shape of five pieces: the base, the ball, the meridian arc
and two hubs where the arc holds the ball's axis. The ball is the piece that
carries the whole upper half of the texture atlas (the map: u spans 0..1,
v below 0.53). The axis runs through the two hub pieces (the only pair of
equal-sized pieces); it is tilted about 25 degrees.

The ball goes under a NiNode named RIO_GlobeBall whose origin is the axis
midpoint and whose local z is the axis (x stays the model's x, which is
perpendicular to the axis). ROCK Interactive Objects spins that node about
its own z (data/spinner-profiles.json). Its rest pose shows the ball exactly
as authored.
"""
import json
import pathlib
import struct
import sys

import numpy as np

from build_bobbleheads import METRES_PER_UNIT, Shape, Writer, read_glb

BALL_NODE = "RIO_GlobeBall"


def quaternion(r):
    """xyzw of a proper rotation matrix (columns = local axes in the parent)."""
    t = np.trace(r)
    if t > 0:
        s = np.sqrt(t + 1.0) * 2
        return [(r[2, 1] - r[1, 2]) / s, (r[0, 2] - r[2, 0]) / s, (r[1, 0] - r[0, 1]) / s, 0.25 * s]
    i = int(np.argmax(np.diag(r)))
    j, k = (i + 1) % 3, (i + 2) % 3
    s = np.sqrt(1.0 + r[i, i] - r[j, j] - r[k, k]) * 2
    q = [0.0, 0.0, 0.0, (r[k, j] - r[j, k]) / s]
    q[i] = 0.25 * s
    q[j] = (r[j, i] + r[i, j]) / s
    q[k] = (r[k, i] + r[i, k]) / s
    return q


def classify(shape):
    pieces = []
    uv = shape.attributes["TEXCOORD_0"]
    for c in np.unique(shape.comp):
        mask = shape.comp == c
        pieces.append({"mask": mask, "count": int(mask.sum()), "u": (float(uv[mask, 0].min()), float(uv[mask, 0].max())),
                       "v": (float(uv[mask, 1].min()), float(uv[mask, 1].max())), "centre": shape.pos[mask].mean(0)})
    balls = [p for p in pieces if p["u"][0] < 0.01 and p["u"][1] > 0.99 and p["v"][0] < 0.01 and p["v"][1] < 0.53 and p["count"] >= 200]
    if len(balls) != 1:
        raise SystemExit(f"expected one ball piece, found {len(balls)}")
    counts = [p["count"] for p in pieces]
    hubs = [p for p in pieces if counts.count(p["count"]) == 2]
    if len(hubs) != 2:
        raise SystemExit(f"expected two equal hub pieces, found {len(hubs)}")
    return balls[0], sorted(hubs, key=lambda p: p["centre"][2])


def main(source, destination):
    source, destination = pathlib.Path(source), pathlib.Path(destination)
    destination.mkdir(parents=True, exist_ok=True)
    doc, binary = read_glb(source)
    root = doc["nodes"][doc["scenes"][doc.get("scene", 0)]["nodes"][0]]
    children = [doc["nodes"][c] for c in root.get("children", [])]
    if len(children) != 1 or "mesh" not in children[0]:
        raise SystemExit("expected one shape under the root")
    shape = Shape(doc, binary, children[0])
    ball, (low, high) = classify(shape)

    axis = high["centre"] - low["centre"]
    axis /= np.linalg.norm(axis)
    pivot = (high["centre"] + low["centre"]) / 2
    x = np.array([1.0, 0.0, 0.0])
    x -= axis * float(x @ axis)
    x /= np.linalg.norm(x)
    rotation = np.column_stack([x, np.cross(axis, x), axis])
    # The ball's surface must be centred on the axis for a clean spin.
    p = shape.pos[ball["mask"]] - pivot
    # Least-squares sphere: |p|^2 = 2 c.p + (r^2 - |c|^2).
    solve = np.linalg.lstsq(np.column_stack([2 * p, np.ones(len(p))]), (p * p).sum(1), rcond=None)[0]
    centre = solve[:3]
    radius = np.linalg.norm(p - centre, axis=1)
    centre_offset = float(np.linalg.norm(centre - axis * float(centre @ axis)))
    if centre_offset > 0.3:
        raise SystemExit(f"ball centre is {centre_offset:.3f} units off the hub axis")

    ball_tris = ball["mask"][shape.indices].all(1)
    if (ball["mask"][shape.indices].any(1) & ~ball_tris).any():
        raise SystemExit("triangles straddle the split")

    writer = Writer()
    meshes, nodes = [], []
    for is_ball, tri_mask in ((False, ~ball_tris), (True, ball_tris)):
        tris = shape.indices[tri_mask]
        used = np.unique(tris)
        remap = -np.ones(len(shape.pos), np.int64)
        remap[used] = np.arange(len(used))
        attributes = {k: v[used].astype(np.float64) for k, v in shape.attributes.items()}
        if is_ball:
            inverse = rotation.T
            attributes["POSITION"] = (attributes["POSITION"] - pivot * METRES_PER_UNIT) @ inverse.T
            attributes["NORMAL"] = attributes["NORMAL"] @ inverse.T
            if "TANGENT" in attributes:
                attributes["TANGENT"][:, :3] = attributes["TANGENT"][:, :3] @ inverse.T
        prim = {"attributes": {}, "material": shape.material_index, "mode": 4}
        for key, value in attributes.items():
            kind = {1: "SCALAR", 2: "VEC2", 3: "VEC3", 4: "VEC4"}[value.shape[1]]
            prim["attributes"][key] = writer.add(value.astype(np.float32), 34962, kind)
        prim["indices"] = writer.add(remap[tris].astype(np.uint32).reshape(-1), 34963, "SCALAR")
        name = f"{shape.name}_Ball" if is_ball else shape.name
        meshes.append({"name": name, "primitives": [prim]})
        node = {"name": name, "mesh": len(meshes) - 1}
        if "Material Path" in shape.node.get("extras", {}):
            node["extras"] = {"Material Path": shape.node["extras"]["Material Path"]}
        nodes.append(node)
    nodes.append({"name": BALL_NODE, "translation": (pivot * METRES_PER_UNIT).tolist(),
                  "rotation": [float(v) for v in quaternion(rotation)], "children": [1]})
    wrapper = {"name": root["name"], "children": [0, 2]}
    for key in ("rotation", "scale", "translation", "matrix"):
        if key in root:
            wrapper[key] = root[key]
    nodes.append(wrapper)
    gltf = {
        "asset": {"version": "2.0", "generator": "ROCK Interactive Objects build_globe.py"},
        "scene": 0,
        "scenes": [{"nodes": [len(nodes) - 1]}],
        "nodes": nodes,
        "meshes": meshes,
        "materials": doc["materials"],
        "accessors": writer.accessors,
        "bufferViews": writer.views,
        "buffers": [{"byteLength": len(writer.binary)}],
    }
    payload = json.dumps(gltf, separators=(",", ":")).encode()
    payload += b" " * (-len(payload) % 4)
    blob = bytes(writer.binary) + b"\0" * (-len(writer.binary) % 4)
    total = 12 + 8 + len(payload) + 8 + len(blob)
    (destination / source.name).write_bytes(struct.pack("<4sII", b"glTF", 2, total) + struct.pack("<II", len(payload), 0x4E4F534A)
                                            + payload + struct.pack("<II", len(blob), 0x004E4942) + blob)
    report = {"pivot": [round(float(v), 4) for v in pivot], "axis": [round(float(v), 5) for v in axis],
              "tiltDegrees": round(float(np.degrees(np.arccos(axis[2]))), 2), "ballVertices": int(len(np.unique(shape.indices[ball_tris]))),
              "ballRadius": [round(float(radius.min()), 3), round(float(radius.max()), 3)], "centreOffAxis": round(centre_offset, 4)}
    (destination / "report.json").write_text(json.dumps(report, indent=1))
    print(json.dumps(report))


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit("usage: build_globe.py <Globe_01.glb> <output folder>")
    main(sys.argv[1], sys.argv[2])
