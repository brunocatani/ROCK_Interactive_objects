"""Split vanilla bobblehead meshes into a body and a spring-mounted head.

Pipeline (NIF steps go through nif_mcp; this script only handles glTF):
  1. nif_export_gltf each Meshes/SetDressing/Bobbleheads/<Name>.nif to
     <work>/source/<Name>.glb.
  2. python tools/build_bobbleheads.py <work>/source <work>/split
     writes <work>/split/<Name>.glb, <work>/split/<Name>.body.txt (the body
     triangles in game units) and <work>/split/report.json.
  3. Template: the vanilla NIF with every render shape and the vanilla
     collision object removed (nif_cast_spell "Block/Remove Branch", highest
     block first), keeping the root and BSX.
  4. nif_import_gltf(template, <work>/split/<Name>.glb) -> <work>/<Name>.nif.
  5. collision_hulls <Name>.body.txt <Name>.hulls.json 4 3839073443 1.0
     (tools/collision_hulls.cpp: Reload Maker's concavity decomposition),
     then nif_add_collision_hulls and nif_elric_process write
     assets/Meshes/SetDressing/Bobbleheads/<Name>.nif.

Collision covers the body and base only. The vanilla box enclosed the whole
figure (and, for Strength, reached 10 units above the head), so a finger
reaching for the head hit it and shoved the figure instead of the head. The
layer (4, clutter) and material hash are the vanilla body's.

The head is found by texture region, which does not depend on the pose: every
bobblehead shares one VaultBoy mesh whose face and hair are its two large
pieces in fixed atlas regions. A neck stub touching that core joins it.
Accessories (hats, glasses, tools) join whichever part they are closest to,
nearest first; anything touching the body stays with the body. MANUAL lists
the judgement calls geometry cannot make.

The head goes under a NiNode named RIO_BobbleHead whose origin is the neck
pivot: the centre of the head vertices that face the torso across the neck.
ROCK Interactive Objects finds that node at runtime and drives it with a
spring; its local transform is otherwise identity-rotation, so the authored
pose is unchanged until something moves it.
"""
import json
import pathlib
import struct
import sys

import numpy as np

HEAD_NODE = "RIO_BobbleHead"
METRES_PER_UNIT = 0.9144 / 64.0
GROUP_GAP = 0.6
BODY_CONTACT = 0.3
NECK_BAND = 0.35
# (model, shape, approximate object centre in game units) -> part. Used only
# where contact evidence contradicts how the object is held.
MANUAL = [
    # The microphone stands on the podium; it floats a little short of both
    # the podium top and the face, so geometry alone would mount it on the
    # head.
    ("Speech", "Speech:2", (-0.92, 2.19, 9.83), "body"),
]

COMPONENT = {5120: np.int8, 5121: np.uint8, 5122: np.int16, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}
WIDTH = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}


def read_glb(path):
    data = path.read_bytes()
    magic, _, length = struct.unpack_from("<4sII", data, 0)
    if magic != b"glTF":
        raise ValueError(f"{path}: not a GLB")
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


def accessor(doc, binary, index):
    acc = doc["accessors"][index]
    view = doc["bufferViews"][acc["bufferView"]]
    dtype = np.dtype(COMPONENT[acc["componentType"]])
    width = WIDTH[acc["type"]]
    start = view.get("byteOffset", 0) + acc.get("byteOffset", 0)
    stride = view.get("byteStride", dtype.itemsize * width)
    count = acc["count"]
    raw = np.frombuffer(binary, dtype=np.uint8, count=stride * (count - 1) + dtype.itemsize * width, offset=start)
    rows = np.lib.stride_tricks.as_strided(raw, shape=(count, dtype.itemsize * width), strides=(stride, 1))
    out = np.ascontiguousarray(rows).view(dtype).reshape(count, width)
    if acc.get("normalized"):
        raise ValueError("normalized accessors are not expected in NifSkope exports")
    return out


def union_find(edges, count):
    parent = np.arange(count)

    def find(a):
        root = a
        while parent[root] != root:
            root = parent[root]
        while parent[a] != root:
            parent[a], a = root, parent[a]
        return root

    for a, b in edges:
        ra, rb = find(a), find(b)
        if ra != rb:
            parent[ra] = rb
    return np.array([find(i) for i in range(count)])


def gap(a, b):
    if len(a) == 0 or len(b) == 0:
        return np.inf
    best = np.inf
    for start in range(0, len(a), 256):
        d = np.linalg.norm(a[start:start + 256, None, :] - b[None, :, :], axis=2)
        best = min(best, float(d.min()))
    return best


class Shape:
    def __init__(self, doc, binary, node):
        prim = doc["meshes"][node["mesh"]]["primitives"]
        if len(prim) != 1:
            raise ValueError(f"{node['name']}: expected one primitive")
        prim = prim[0]
        if prim.get("mode", 4) != 4:
            raise ValueError(f"{node['name']}: triangles expected")
        self.node = node
        self.name = node["name"]
        self.material_index = prim["material"]
        self.material = doc["materials"][self.material_index]["name"].lower()
        self.attributes = {k: accessor(doc, binary, v).astype(np.float32) for k, v in prim["attributes"].items()}
        unexpected = set(self.attributes) - {"POSITION", "NORMAL", "TANGENT", "TEXCOORD_0", "COLOR_0"}
        if unexpected:
            raise ValueError(f"{self.name}: unsupported attributes {sorted(unexpected)}")
        self.indices = accessor(doc, binary, prim["indices"]).astype(np.int64).reshape(-1, 3)
        self.pos = self.attributes["POSITION"].astype(np.float64) / METRES_PER_UNIT
        # Weld by position so UV seams do not split one surface into pieces.
        _, weld = np.unique(np.round(self.pos, 4), axis=0, return_inverse=True)
        weld = weld.ravel()
        edges = np.concatenate([weld[self.indices[:, [0, 1]]], weld[self.indices[:, [1, 2]]]])
        self.comp = union_find(edges, int(weld.max()) + 1)[weld]


def classify(model, shapes):
    vaultboy = [s for s in shapes if s.material.endswith("vaultboy")]
    if len(vaultboy) != 1:
        raise ValueError(f"expected one VaultBoy shape, found {len(vaultboy)}")
    vb = vaultboy[0]
    uv = vb.attributes["TEXCOORD_0"]
    labels = np.unique(vb.comp)
    count = {l: int((vb.comp == l).sum()) for l in labels}
    mean = {l: uv[vb.comp == l].mean(0) for l in labels}
    face = [l for l in labels if count[l] >= 100 and mean[l][0] < 0.5 and mean[l][1] < 0.42]
    hair = [l for l in labels if count[l] >= 100 and mean[l][0] < 0.45 and 0.45 < mean[l][1] < 0.92]
    if len(face) != 1 or len(hair) != 1:
        raise ValueError(f"head core not unique: face={len(face)} hair={len(hair)}")
    head = set(face + hair)
    core = vb.pos[np.isin(vb.comp, list(head))]
    others = [l for l in labels if l not in head]
    for l in others:
        piece = vb.pos[vb.comp == l]
        rest = vb.pos[np.isin(vb.comp, [o for o in others if o != l])]
        if gap(piece, core) <= 0.02 and gap(piece, core) < gap(piece, rest):
            head.add(l)
    # The torso is the largest body piece; hands are separate pieces, so a
    # hand raised to the face never defines the neck.
    torso = max((l for l in labels if l not in head), key=lambda l: count[l])
    masks = {vb.name: np.isin(vb.comp, list(head))}
    head_sets = [vb.pos[masks[vb.name]]]
    body_sets = [vb.pos[~masks[vb.name]]]
    decisions = []
    pending = []
    for s in shapes:
        if s is vb:
            continue
        masks[s.name] = np.zeros(len(s.pos), bool)
        labels = list(np.unique(s.comp))
        pts = {l: s.pos[s.comp == l] for l in labels}
        edges = [(i, j) for i in range(len(labels)) for j in range(i + 1, len(labels))
                 if gap(pts[labels[i]], pts[labels[j]]) <= GROUP_GAP]
        groups = union_find(edges, len(labels))
        for g in np.unique(groups):
            members = [labels[i] for i in np.flatnonzero(groups == g)]
            pending.append((s, np.isin(s.comp, members)))
    gaps = [[min(gap(s.pos[sel], h) for h in head_sets), min(gap(s.pos[sel], b) for b in body_sets)]
            for s, sel in pending]
    while pending:
        k = min(range(len(pending)), key=lambda i: min(gaps[i]))
        s, sel = pending.pop(k)
        gh, gb = gaps.pop(k)
        centre = s.pos[sel].mean(0)
        is_head = gb > BODY_CONTACT and gh < gb
        rule = "contact"
        for m_model, m_shape, m_centre, m_part in MANUAL:
            if m_model == model and m_shape == s.name and np.linalg.norm(centre - np.array(m_centre)) < 0.25:
                is_head, rule = m_part == "head", "manual"
        masks[s.name][sel] = is_head
        (head_sets if is_head else body_sets).append(s.pos[sel])
        for i, (s2, sel2) in enumerate(pending):
            slot = 0 if is_head else 1
            gaps[i][slot] = min(gaps[i][slot], gap(s2.pos[sel2], s.pos[sel]))
        decisions.append({"shape": s.name, "vertices": int(sel.sum()), "centre": [round(float(c), 3) for c in centre],
                          "headGap": round(float(gh), 3), "bodyGap": round(float(gb), 3),
                          "part": "head" if is_head else "body", "rule": rule})
    for m_model, m_shape, m_centre, _ in MANUAL:
        if m_model == model and not any(d["rule"] == "manual" and d["shape"] == m_shape for d in decisions):
            raise ValueError(f"manual rule for {m_shape} at {m_centre} matched nothing")
    head_pts = vb.pos[masks[vb.name]]
    torso_pts = vb.pos[vb.comp == torso]
    nearest = np.array([np.linalg.norm(torso_pts - p, axis=1).min() for p in head_pts])
    pivot = head_pts[nearest <= nearest.min() + NECK_BAND].mean(0)
    return masks, pivot, decisions, vb


class Writer:
    def __init__(self):
        self.binary = bytearray()
        self.views = []
        self.accessors = []

    def add(self, array, target, kind):
        array = np.ascontiguousarray(array)
        while len(self.binary) % 4:
            self.binary.append(0)
        offset = len(self.binary)
        self.binary.extend(array.tobytes())
        view = {"buffer": 0, "byteOffset": offset, "byteLength": array.nbytes, "target": target}
        self.views.append(view)
        component = {np.dtype(np.float32): 5126, np.dtype(np.uint32): 5125, np.dtype(np.uint16): 5123}[array.dtype]
        acc = {"bufferView": len(self.views) - 1, "componentType": component, "count": int(array.shape[0]), "type": kind}
        if kind == "VEC3" and array.dtype == np.float32:
            acc["min"] = array.min(0).tolist()
            acc["max"] = array.max(0).tolist()
        self.accessors.append(acc)
        return len(self.accessors) - 1


def subset(shape, triangle_mask, offset_units):
    tris = shape.indices[triangle_mask]
    used = np.unique(tris)
    remap = -np.ones(len(shape.pos), np.int64)
    remap[used] = np.arange(len(used))
    attributes = {k: v[used].copy() for k, v in shape.attributes.items()}
    attributes["POSITION"] = (attributes["POSITION"] - np.asarray(offset_units, np.float64) * METRES_PER_UNIT).astype(np.float32)
    return attributes, remap[tris].astype(np.uint32)


def build(path, out_dir):
    doc, binary = read_glb(path)
    model = path.stem
    roots = doc["scenes"][doc.get("scene", 0)]["nodes"]
    if len(roots) != 1:
        raise ValueError(f"{model}: expected one root node")
    root = doc["nodes"][roots[0]]
    shapes = [Shape(doc, binary, doc["nodes"][c]) for c in root.get("children", []) if "mesh" in doc["nodes"][c]]
    if len(shapes) != len(root.get("children", [])):
        raise ValueError(f"{model}: root has non-shape children")
    masks, pivot, decisions, vb = classify(model, shapes)
    writer = Writer()
    meshes, nodes = [], []
    head_children, body_children = [], []
    body_triangles = []
    for s in shapes:
        tri_head = masks[s.name][s.indices].all(1)
        tri_mixed = masks[s.name][s.indices].any(1) & ~tri_head
        if tri_mixed.any():
            raise ValueError(f"{model}/{s.name}: triangles straddle the split")
        body_triangles.append(s.pos[s.indices[~tri_head]].reshape(-1, 9))
        for is_head, tri_mask in ((False, ~tri_head), (True, tri_head)):
            if not tri_mask.any():
                continue
            attributes, indices = subset(s, tri_mask, pivot if is_head else (0.0, 0.0, 0.0))
            prim = {"attributes": {}, "material": s.material_index, "mode": 4}
            for key, value in attributes.items():
                kind = {1: "SCALAR", 2: "VEC2", 3: "VEC3", 4: "VEC4"}[value.shape[1]]
                prim["attributes"][key] = writer.add(value.astype(np.float32), 34962, kind)
            prim["indices"] = writer.add(indices.reshape(-1), 34963, "SCALAR")
            name = f"{s.name}_Head" if is_head else s.name
            meshes.append({"name": name, "primitives": [prim]})
            node = {"name": name, "mesh": len(meshes) - 1}
            if "extras" in s.node and "Material Path" in s.node["extras"]:
                node["extras"] = {"Material Path": s.node["extras"]["Material Path"]}
            nodes.append(node)
            (head_children if is_head else body_children).append(len(nodes) - 1)
    nodes.append({"name": HEAD_NODE, "translation": (pivot * METRES_PER_UNIT).tolist(), "children": head_children})
    head_index = len(nodes) - 1
    wrapper = {"name": root["name"], "children": body_children + [head_index]}
    for key in ("rotation", "scale", "translation", "matrix"):
        if key in root:
            wrapper[key] = root[key]
    nodes.append(wrapper)
    gltf = {
        "asset": {"version": "2.0", "generator": "ROCK Interactive Objects build_bobbleheads.py"},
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
    out = out_dir / f"{model}.glb"
    out.write_bytes(struct.pack("<4sII", b"glTF", 2, total) + struct.pack("<II", len(payload), 0x4E4F534A) + payload
                    + struct.pack("<II", len(blob), 0x004E4942) + blob)
    # Collision source: every body triangle, in NIF game units.
    np.savetxt(out_dir / f"{model}.body.txt", np.concatenate(body_triangles), fmt="%.6f")
    head_vb = vb.pos[masks[vb.name]]
    return {
        "model": model,
        "pivot": [round(float(v), 4) for v in pivot],
        "headVertices": int(sum(m.sum() for m in masks.values())),
        "headCentre": [round(float(v), 4) for v in head_vb.mean(0)],
        "headShapes": [nodes[i]["name"] for i in head_children],
        "bodyShapes": [nodes[i]["name"] for i in body_children],
        "accessories": decisions,
    }


def main(source, destination):
    source, destination = pathlib.Path(source), pathlib.Path(destination)
    destination.mkdir(parents=True, exist_ok=True)
    report = []
    for path in sorted(source.glob("*.glb")):
        entry = build(path, destination)
        report.append(entry)
        print(f"{entry['model']}: pivot={entry['pivot']} head={entry['headShapes']} body={entry['bodyShapes']}")
    (destination / "report.json").write_text(json.dumps(report, indent=1))


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit("usage: build_bobbleheads.py <exported glb folder> <output folder>")
    main(sys.argv[1], sys.argv[2])
