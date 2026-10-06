"""Author only the verified vanilla quarter-turn and open segment.

Inputs are sample_power_armor output and Animation Maker's native `pose`
readback saved under local/pa-research. Source NIFs are never parsed here.
"""
import json, math
from pathlib import Path
from author_world_profiles import ROOT, mul

def main():
    source = ROOT/'local/pa-research'
    clip = json.loads((source/'frame-entry.json').read_text())
    human = json.loads((source/'human-entry.json').read_text())
    native = json.loads((source/'nif-rest.json').read_text())
    nodes = {n['name'].lower(): n for n in native['nodes']}
    paths = {n['path']: n for n in native['nodes']}
    names = [b['name'] for b in clip['bones']]
    wheel = names.index('Wheel')
    def frame(t):
        assert max(t['scale'])-min(t['scale']) < 1e-5
        q=t['rotation'];length=math.sqrt(sum(v*v for v in q))
        return dict(position=t['position'],rotation=[v/length for v in q],scale=t['scale'][0])
    bones=[]
    for i,b in enumerate(clip['bones']):
        n=nodes.get(b['name'].lower())
        if not n or b['name'] in ['Root','Camera','Camera Control','AnimObjectA','AnimObjectB']:continue
        samples=[frame(f['locals'][i]) for f in clip['frames'][30:85]]
        zero=frame(clip['frames'][0]['locals'][i])
        changed=any(math.dist(s['position'],zero['position'])>.01 or abs(sum(a*c for a,c in zip(s['rotation'],zero['rotation'])))<.999999 for s in samples)
        if not changed and i!=wheel:continue
        parent=paths[n['path'].rsplit('/',1)[0]]['name']
        bones.append(dict(name=n['name'],parent=parent,closed=zero,samples=samples))
    a=frame(clip['frames'][0]['locals'][wheel]);z=frame(clip['frames'][30]['locals'][wheel]);q=a['rotation']
    delta=mul([-q[0],-q[1],-q[2],q[3]],z['rotation'])
    travel=2*math.atan2(delta[0],delta[3])
    assert 1.55<travel<1.59 and abs(delta[1])+abs(delta[2])<.002
    # The normal-hand rig supplies physical bone lengths. The source human
    # grasp supplies rotations only; paired actor root placement is not reused.
    fingers=json.loads((ROOT/'data/world-profiles.json').read_text())['profiles'][0]['fingers']
    hnames=[b['name'] for b in human['bones']]
    for i,f in enumerate(fingers):
        f['rotation']=frame(human['frames'][25]['locals'][hnames.index(f'RArm_Finger{i//3+1}{i%3+1}')])['rotation']
    result=dict(format='rio-power-armor-wheel',version=1,
        model='meshes/furniture/powerarmor/characterassets/powerarmorfurniture.nif',
        modelHash='af07af632e6a32deec741efaef80751a4e71329a8b62b012ba873a7bdb399811',
        clip='meshes/furniture/powerarmor/animations/enterfromstand.hkx',clipHash=clip['clipHash'],skeletonHash=clip['skeletonHash'],
        humanGripHash=human['clipHash'],sourceStart=1.,sourceStop=2.8,
        wheelTravel=travel,rimRadius=7.,rimDepth=4.,fingers=fingers,bones=bones)
    closed_world=[]
    from author_world_profiles import compose
    for b,f in zip(clip['bones'],clip['frames'][0]['locals']):
        f=frame(f);closed_world.append(compose(closed_world[b['parent']],f) if b['parent']>=0 else f)
    names=[b['name'] for b in clip['bones']]
    collision_nodes=['LLeg_Foot','RLeg_Foot','LLeg_Calf_Armor2','RLeg_Calf_Armor2','RLeg_Thigh_Armor','LLeg_Thigh_Armor','LArm_Hand','RArm_Hand','LArm_ForeArm_Armor','L_Pauldron','LArm_UpperArm_Armor','RArm_ForeArm_Armor','RArm_UpperArm_Armor','R_Pauldron','Helmet_Armor','Tank_Armor','Chest']
    result['collisionBindings']=[dict(node=n,closedInRoot=closed_world[names.index(n)]) for n in collision_nodes]
    (ROOT/'data/power-armor-wheel.json').write_text(json.dumps(result,indent=2)+'\n')
    print(f'Authored {len(bones)} bones, 55 source frames; wheel {math.degrees(travel):.4f} degrees')

if __name__=='__main__':main()
