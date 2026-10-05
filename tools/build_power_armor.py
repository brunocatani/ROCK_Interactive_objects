"""Validate authored power armor data and emit runtime constants."""
import json,math,sys
from pathlib import Path
def require(ok,message):
    if not ok:raise ValueError(message)
def vec(v,n):
    require(len(v)==n and all(isinstance(x,(int,float)) and math.isfinite(x) and abs(x)<10000 for x in v),'Invalid vector')
    return '{'+','.join(f'{x:.12g}' for x in v)+'}'
def frame(f):
    q=f['rotation'];require(abs(sum(x*x for x in q)-1)<.0001,'Invalid quaternion')
    require(.01<f['scale']<100,'Invalid scale')
    return '{'+vec(f['position'],3)+','+vec([q[3],*q[:3]],4)+','+str(f['scale'])+'}'
def generate(source,destination):
    d=json.loads(Path(source).read_text())
    require(d['format']=='rio-power-armor-wheel' and d['version']==1,'Unsupported profile')
    require(d['sourceStart']==1 and d['sourceStop']==2.8 and 1.55<d['wheelTravel']<1.59,'Unqualified timeline')
    require(d['rimRadius']==7 and d['rimDepth']==4,'Unqualified rim')
    for k in ['modelHash','clipHash','skeletonHash','humanGripHash']:require(len(d[k])==64 and all(c in '0123456789abcdef' for c in d[k]),'Missing source hash')
    require(1<=len(d['bones'])<=100 and len(d['fingers'])==15,'Unbounded profile')
    names=[b['name'] for b in d['bones']];require(len(set(names))==len(names) and {'Wheel','COM','Back_Armor','Tank_Armor'}<=set(names),'Missing or duplicated skeleton track')
    lines=['#pragma once','#include "mechanism/PowerArmorControl.h"','namespace rock_interactive_objects::power_armor::authored {']
    for i,b in enumerate(d['bones']):
        require(len(b['samples'])==55,'Incomplete source motion')
        lines.append(f'inline constexpr std::array<Frame,55> samples{i}{{{{'+','.join(frame(f) for f in b['samples'])+'}};')
    lines.append(f'inline constexpr std::array<Bone,{len(d["bones"])}> bones{{{{')
    for i,b in enumerate(d['bones']):lines.append('{'+json.dumps(b['name'])+','+json.dumps(b['parent'])+','+frame(b['closed'])+f',samples{i}'+'},')
    lines.append('}};')
    lines.append('inline constexpr std::array<Frame,15> fingers{{'+','.join(frame(f) for f in d['fingers'])+'}};')
    lines.append('inline constexpr Profile profile{'+json.dumps(d['model'])+','+json.dumps(d['clipHash'])+f',bones,fingers,{d["wheelTravel"]:.12g},1.8,7,4'+'};')
    lines.append('}')
    path=Path(destination);path.parent.mkdir(parents=True,exist_ok=True);path.write_text('\n'.join(lines)+'\n')
if __name__=='__main__':generate(*sys.argv[1:])
