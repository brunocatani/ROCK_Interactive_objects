"""Import grab points the user placed in Animation Maker into the runtime profiles.

Animation Maker saves review/interactive_objects/grab-points.json in its own
repository. Each point there already carries its runtime record: the 81
model-root frames of the part it sits on, the contact in that part, the wrist
rotation and the right-hand finger pose. For every interaction with points,
those records replace the profile's generated grab sites; the generated sites
are kept under generatedGrabSites and come back when the user deletes all of
an interaction's points. Door leaves are then re-derived so each site belongs
to the leaf its part rides.

Usage: python -I tools/import_maker_grab_points.py <path to grab-points.json>
"""
import json
import math
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from author_door_leaves import split  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]


def finite(values, count):
    assert len(values) == count and all(isinstance(v, (int, float)) and math.isfinite(v) for v in values), values
    return [float(v) for v in values]


def frame(f):
    return {'position': finite(f['position'], 3), 'rotation': finite(f['rotation'], 4), 'scale': float(f['scale'])}


def site(point):
    r = point['runtime']
    assert len(r['frames']) == 81 and len(r['fingers']) == 15, point.get('name')
    return {'name': r.get('name', ''), 'node': r['node'], 'contact': finite(r['contact'], 3),
            'handRotation': finite(r['handRotation'], 4), 'outward': finite(r['outward'], 3),
            'frames': [frame(f) for f in r['frames']], 'startingEnd': float(r['startingEnd']),
            'fingers': [frame(f) for f in r['fingers']], 'source': 'animation-maker'}


def main(source):
    authored = json.loads(Path(source).read_text())
    assert authored['format'] == 'animation-maker-grab-points' and authored['version'] == 1
    interactions = authored['interactions']
    path = ROOT / 'data/world-profiles.json'
    data = json.loads(path.read_text())
    seen = set()
    for profile in data['profiles']:
        entry = interactions.get(profile['id'])
        maker = [s for s in profile.get('grabSites', []) if s.get('source') == 'animation-maker']
        if entry is None:
            if maker:
                profile['grabSites'] = profile.pop('generatedGrabSites', [])
                print('restored generated sites', profile['id'])
            continue
        seen.add(profile['id'])
        assert entry['model'].lower() == profile['model'].lower(), (profile['id'], entry['model'])
        if not maker:
            profile['generatedGrabSites'] = profile.get('grabSites', [])
        profile['grabSites'] = [site(p) for p in entry['points']]
        assert set(s['node'] for s in profile['grabSites']) <= set(profile['tracks']), profile['id']
        print('imported', len(profile['grabSites']), 'grab points', profile['id'])
    for missing in sorted(set(interactions) - seen):
        print('not a runtime profile, skipped:', missing)
    for profile in data['profiles']:
        if profile['kind'] == 'Grab':
            split(profile)
    path.write_text(json.dumps(data, indent=2) + '\n')


if __name__ == '__main__':
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    main(sys.argv[1])
