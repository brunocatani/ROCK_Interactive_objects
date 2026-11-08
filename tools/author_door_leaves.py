"""Split two-leaf doors into independently moving leaves.

A leaf is a hinged panel (vertical-axis rotation of at least 60 degrees about
a fixed origin) plus every moving part whose origin rides it (handles, knobs,
latches mounted on the panel). Doors split only when they have two or more
such panels whose hinge lines are at least 40 game units apart and that swing
in opposite directions; garage slats, elevator halves, storm/inner door pairs
on one hinge line and frame latches stay one unit. Grab sites belong to the
leaf of their node; a door whose grab site is on a non-main panel is not split.

Each leaf records the progress at which its panel starts to move. A leaf with
a grab site keeps the handle/latch phase below that point; a leaf without one
is a plain panel that can be pushed from closed.

Usage: python -I tools/author_door_leaves.py   (rewrites data/world-profiles.json)
"""
import json
import math
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from author_world_profiles import compose, inverse  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
HINGE_DEGREES = 60
HINGE_SEPARATION = 40
RIDE_TOLERANCE = 3


def rotation_angle(q):
    return 2 * math.degrees(math.acos(min(1.0, abs(q[3]))))


def rotation_axis(q):
    v = np.array(q[:3], dtype=float)
    n = np.linalg.norm(v)
    return v / n if n > 1e-9 else v


def hinge(part):
    frames = part['frames']
    rel = compose(inverse(frames[0]), frames[-1])
    axis = rotation_axis(rel['rotation'])
    still = math.dist(frames[0]['position'], frames[-1]['position']) < 2
    if rotation_angle(rel['rotation']) >= HINGE_DEGREES and abs(axis[2]) >= .9 and still:
        # Swing direction in root space: sign of the root-space axis z.
        world_axis = rotation_axis(compose(frames[-1], inverse(frames[0]))['rotation'])
        return 1 if world_axis[2] > 0 else -1
    return 0


def rides(part, leaf):
    """True when the part's origin stays fixed in the leaf's frame."""
    first = None
    for own, panel in zip(part['frames'], leaf['frames']):
        local = compose(inverse(panel), own)['position']
        if first is None:
            first = local
        elif math.dist(local, first) > RIDE_TOLERANCE:
            return False
    return True


def motion_start(frames, extent_fraction=.005):
    """First progress where a panel has moved by 0.5% of its total motion."""
    angles = [rotation_angle(compose(inverse(frames[0]), f)['rotation']) for f in frames]
    total = max(angles)
    if total <= 1e-6:
        return 0.0
    for i, a in enumerate(angles[:-1]):
        if a > total * extent_fraction:
            return max(0.0, (i - 1) / (len(frames) - 1))
    return 0.0


def split(profile):
    profile.pop('leaves', None)
    for site in profile.get('grabSites', []):
        site.pop('leaf', None)
    parts = profile.get('pushParts', [])
    panels = [p for p in parts if hinge(p)]
    if len(panels) < 2:
        return None
    main = next((p for p in panels if p['node'] == profile['pushNode']), panels[0])
    others = [p for p in panels if p is not main]
    origin = np.array(main['frames'][0]['position'])
    leaves = [main]
    for panel in others:
        if rides(panel, main):
            continue
        apart = np.linalg.norm(np.array(panel['frames'][0]['position']) - origin)
        if apart >= HINGE_SEPARATION and hinge(panel) == -hinge(main):
            leaves.append(panel)
    if len(leaves) < 2:
        return None
    members = {leaf['node']: i for i, leaf in enumerate(leaves)}
    for part in parts:
        if part['node'] in members:
            continue
        owner = next((i for i, leaf in enumerate(leaves) if rides(part, leaf)), 0)
        members[part['node']] = owner
    sites = profile.get('grabSites', [])
    site_leaves = [members.get(site.get('node', profile['pushNode']), 0) for site in sites]
    # Generated handle sites sit on the panel the vanilla animation opens with.
    # If one lands on another "panel", that part is a latch or bolt, not a leaf.
    if any(leaf != 0 and site.get('source') != 'animation-maker' for site, leaf in zip(sites, site_leaves)):
        return None
    for site, leaf in zip(sites, site_leaves):
        site['leaf'] = leaf
    result = []
    for i, leaf in enumerate(leaves):
        own = [k for k, l in enumerate(site_leaves) if l == i]
        record = {'panel': leaf['node'], 'tracks': sorted(n for n, l in members.items() if l == i),
                  'start': round(motion_start(leaf['frames']), 6), 'latched': bool(own)}
        # The leaf's first grab site is its inertia reference (the handle).
        if own:
            record['referenceSite'] = own[0]
        result.append(record)
    profile['leaves'] = result
    return result


def main():
    path = ROOT / 'data/world-profiles.json'
    data = json.loads(path.read_text())
    report = []
    for profile in data['profiles']:
        if profile['kind'] != 'Grab':
            continue
        leaves = split(profile)
        if leaves:
            report.append((profile['id'], [(l['panel'], l['start'], l['latched']) for l in leaves]))
    path.write_text(json.dumps(data, indent=2) + '\n')
    for row in report:
        print(*row)
    print(len(report), 'doors split into leaves')


if __name__ == '__main__':
    main()
