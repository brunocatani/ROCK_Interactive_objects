"""Compile the qualified Animation Maker grip into a bounded runtime fixture."""
import argparse
import hashlib
import json
import math
from pathlib import Path

p=argparse.ArgumentParser()
p.add_argument('source',type=Path)
p.add_argument('output',type=Path)
a=p.parse_args()
data=a.source.read_bytes()
j=json.loads(data)
assert j['format']=='animation-maker-part-grip' and j['version']==1
assert j['model']=='meshes/furniture/cryopod/cryopodlever01.nif'
assert j['sourceHash']=='1d33de63c8c6301ec6c4f23b8cbbabfc0927debd37a972d1f953b0eae90fd115'
assert j['nodePath']=='CryoPodLever01/Lever' and j['hand']=='right'
assert j['units']=='fallout4-game-units' and len(j['fingers'])==15
assert j['rigHash']=='1e7e042b78c80269a496c75191ed751e47bbd30d94ec35163e46adb1fd51401a'
assert j['mechanism']['type']=='hinge' and j['mechanism']['axis']==[1,0,0]
assert abs(j['mechanism']['minimumDegrees']+165)<.001 and j['mechanism']['maximumDegrees']==0

def vector(v):
    assert len(v)==3 and all(isinstance(x,(int,float)) and math.isfinite(x) and abs(x)<1e5 for x in v)
    return '{'+','.join(format(x,'.17g') for x in v)+'}'

def rotation(q):
    assert len(q)==4 and all(math.isfinite(x) for x in q) and abs(sum(x*x for x in q)-1)<.001
    return '{'+','.join(format(x,'.17g') for x in [q[3],q[0],q[1],q[2]])+'}'

def frame(v):
    assert v.get('scale',1)==1
    return '{'+vector(v['position'])+','+rotation(v['rotation'])+',1}'

fingers=[]
for i,f in enumerate(j['fingers']):
    assert f['bone']==f'RArm_Finger{i//3+1}{i%3+1}'
    assert f['parent']==('RArm_Hand' if i%3==0 else f'RArm_Finger{i//3+1}{i%3}')
    fingers.append(frame(f))
assert 0<j['radius']<=16
source_hash=hashlib.sha256(data).hexdigest()
header='''// Generated from the authored JSON; regenerate through CMake.
#pragma once
#include "mechanism/CryopodControl.h"
namespace rock_interactive_objects::cryo::authored {
'''
header+=f'inline constexpr char kSourceHash[]="{source_hash}";\n'
header+='inline constexpr Grip kRight{'+frame(j['handInPart'])+','+vector(j['contact'])+','+str(j['radius'])+',{{'+','.join(fingers)+'}}};\n}\n'
a.output.parent.mkdir(parents=True,exist_ok=True)
if not a.output.exists() or a.output.read_text(encoding='utf-8')!=header:
    a.output.write_text(header,encoding='utf-8')
