"""Validate and embed the offline-authored motion/hand data, with no runtime I/O."""
import json, math, sys
from pathlib import Path

source,output=map(Path,sys.argv[1:])
data=json.loads(source.read_text())
assert data['format']=='rock-world-profiles' and data['version']==1
def number(n):
    assert isinstance(n,(int,float)) and math.isfinite(n) and abs(n)<1e6
    return format(n,'.17g')
def vector(v):
    assert len(v)==3
    return '{'+','.join(map(number,v))+'}'
def rotation(q):
    assert len(q)==4 and abs(sum(v*v for v in q)-1)<.002
    return '{'+','.join(map(number,[q[3],*q[:3]]))+'}'
def frame(f):
    assert .001<f['scale']<100
    return '{'+vector(f['position'])+','+rotation(f['rotation'])+','+number(f['scale'])+'}'
lines=['// Generated from offline native Animation Maker samples.','#pragma once','#include "mechanism/WorldControl.h"','namespace rock_interactive_objects::world::authored {']
profiles=[];seen=set()
for i,p in enumerate(data['profiles']):
    # Archive-only motion sources remain authoring references; their retargeted
    # placed variants below are the live runtime registrations.
    if not p['bases'] or not p.get('enabled',True):continue
    assert p['id'] not in seen;seen.add(p['id'])
    assert p['kind'] in ('Grab','Press','Pump','CoveredButton') and 0<p['radius']<=16 and 0<p['pressRadius']<=16
    assert len(p['tracks'])<=64 and len(p['fingers'])==15
    assert 0<=p.get('startingEnd',0)<p.get('settlingStart',1)<=1
    assert p.get('sourceDuration',1)>0
    if p['kind']=='CoveredButton':
        assert set(p['tracks'])=={'Lid','Button'} and len(p['buttonFrames'])==81
        assert 0<p['coverClearance']<1 and .1<p['pressTravel']<8
    prefix=f'p{i}'
    def frames(name,values):
        assert len(values) in (0,15,81)
        lines.append(f'inline constexpr std::array<Frame,{len(values)}> {name}{{{{'+','.join(map(frame,values))+'}};')
    tracknames=[]
    for ti,(name,values) in enumerate(p['tracks'].items()):
        assert name and len(name)<128
        array=f'{prefix}t{ti}';frames(array,values);tracknames.append('{'+json.dumps(name)+','+array+'}')
    lines.append(f'inline constexpr std::array<Track,{len(tracknames)}> {prefix}tracks{{{{'+','.join(tracknames)+'}};')
    frames(prefix+'contact',p['contactFrames']);frames(prefix+'fingers',p['fingers'])
    frames(prefix+'push',p['pushFrames'])
    lines.append(f'inline constexpr std::array<std::uint32_t,{len(p["bases"])}> {prefix}bases{{'+','.join('0x'+b for b in p['bases'])+'};')
    sites=p.get('grabSites',[])
    assert len(sites)<=16
    leaves=p.get('leaves',[])
    assert len(leaves)!=1 and len(leaves)<=4
    trackleaves=[0]*len(p['tracks'])
    for li,leaf in enumerate(leaves):
        for name in leaf['tracks']:
            if name in p['tracks']:trackleaves[list(p['tracks']).index(name)]=li
    lines.append(f'inline constexpr std::array<std::uint8_t,{len(trackleaves) if leaves else 0}> {prefix}trackleaves{{'+(','.join(map(str,trackleaves)) if leaves else '')+'};')
    leafvalues=[]
    for leaf in leaves:
        assert 0<=leaf['start']<1 and leaf.get('referenceSite',-1)<len(sites)
        leafvalues.append('{'+number(leaf['start'])+','+('true' if leaf['latched'] else 'false')+','+str(leaf.get('referenceSite',-1))+'}')
    lines.append(f'inline constexpr std::array<Leaf,{len(leafvalues)}> {prefix}leaves{{{{'+','.join(leafvalues)+'}};')
    sitevalues=[]
    for si,site in enumerate(sites):
        name=f'{prefix}site{si}';frames(name,site.get('frames',[]));frames(name+'fingers',site.get('fingers',[]))
        assert site.get('leaf',0)<max(1,len(leaves))
        sitevalues.append('{'+vector(site['contact'])+','+rotation(site['handRotation'])+','+vector(site['outward'])+','+name+','+number(site.get('startingEnd',0))+','+name+'fingers,'+str(site.get('leaf',0))+'}')
    lines.append(f'inline constexpr std::array<GrabSite,{len(sites)}> {prefix}sites{{{{'+','.join(sitevalues)+'}};')
    parts=[]
    for pi,part in enumerate(p.get('pushParts',[])):
        assert part['node'] in p['tracks']
        name=f'{prefix}push{pi}';frames(name,part['frames']);parts.append('{'+json.dumps(part['node'])+','+name+'}')
    lines.append(f'inline constexpr std::array<PushPart,{len(parts)}> {prefix}parts{{{{'+','.join(parts)+'}};')
    frames(prefix+'button',p.get('buttonFrames',[]))
    profiles.append('{'+','.join([json.dumps(p['id']),json.dumps(p['model']),json.dumps(p.get('sourceHash','')),'Kind::'+p['kind'],prefix+'bases',prefix+'tracks',prefix+'contact',vector(p['contact']),rotation(p['handRotation']),number(p['radius']),number(p['pressRadius']),vector(p['pressAxis']),number(p['pressTravel']),prefix+'fingers',prefix+'push',json.dumps(p['pushNode']),number(p.get('sourceDuration',1)),number(p.get('settlingStart',1)),number(p.get('startingEnd',0)),number(max(500,max(math.sqrt(sum(v*v for v in f['position']))+math.sqrt(sum(v*v for v in p['contact']))*f['scale']+100 for f in p['contactFrames']))),prefix+'sites',prefix+'parts',prefix+'button',vector(p.get('buttonContact',[0,0,0])),number(p.get('coverClearance',1)),prefix+'trackleaves',prefix+'leaves'])+'}')
lines.append(f'inline constexpr std::array<Profile,{len(profiles)}> profiles{{{{'+','.join(profiles)+'}};\n}')
text='\n'.join(lines)+'\n';output.parent.mkdir(parents=True,exist_ok=True)
if not output.exists() or output.read_text()!=text:output.write_text(text,encoding='utf-8')
