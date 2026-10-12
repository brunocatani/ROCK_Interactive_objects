"""Sample the manually launched, hidden Animation Maker via its native replay API.

Run from this repository. Reads the prepared catalog; never parses or edits NIFs.
The resulting reviewed profile JSON is compiled into the game plugin.
"""
import json, math
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
MAKER=Path('F:/fo4dev/personal_devtools/animation_maker')

def call(method,**params):
    with open(r'\\.\pipe\AnimationMaker.validation','r+b',buffering=0) as pipe:
        pipe.write(json.dumps({'method':method,'params':params},allow_nan=False).encode()+b'\n')
        data=bytearray()
        while not data.endswith(b'\n'):
            chunk=pipe.read(65536)
            if not chunk:raise RuntimeError('Animation Maker disconnected')
            data.extend(chunk)
            if len(data)>32*1024*1024:raise RuntimeError('Oversized response')
    result=json.loads(data)
    if not result.get('ok'):raise RuntimeError(result.get('error','request failed'))
    return result

def quat(m):
    a,b,c,d,e,f,g,h,i=m;t=a+e+i
    if t>0:
        s=math.sqrt(t+1)*2;q=[(h-f)/s,(c-g)/s,(d-b)/s,s/4]
    elif a>e and a>i:
        s=math.sqrt(1+a-e-i)*2;q=[s/4,(b+d)/s,(c+g)/s,(h-f)/s]
    elif e>i:
        s=math.sqrt(1+e-a-i)*2;q=[(b+d)/s,s/4,(f+h)/s,(c-g)/s]
    else:
        s=math.sqrt(1+i-a-e)*2;q=[(c+g)/s,(f+h)/s,s/4,(d-b)/s]
    n=math.sqrt(sum(x*x for x in q));return [x/n for x in q]
def mul(a,b):
    x,y,z,w=a;X,Y,Z,W=b
    return [w*X+x*W+y*Z-z*Y,w*Y-x*Z+y*W+z*X,w*Z+x*Y-y*X+z*W,w*W-x*X-y*Y-z*Z]
def rotate(q,p):
    return mul(mul(q,[*p,0]),[-q[0],-q[1],-q[2],q[3]])[:3]
def frame(n):return {'position':n['translation'],'rotation':quat(n['rotation']),'scale':n['scale']}
def compose(a,b):
    t=rotate(a['rotation'],[x*a['scale'] for x in b['position']])
    return {'position':[x+y for x,y in zip(a['position'],t)],'rotation':mul(a['rotation'],b['rotation']),'scale':a['scale']*b['scale']}
def inverse(a):
    q=[-x for x in a['rotation'][:3]]+[a['rotation'][3]]
    return {'position':rotate(q,[-x/a['scale'] for x in a['position']]),'rotation':q,'scale':1/a['scale']}
def slerp(a,b,t):
    dot=sum(x*y for x,y in zip(a,b))
    if dot<0:b=[-x for x in b];dot=-dot
    if dot>.9995:q=[x+(y-x)*t for x,y in zip(a,b)]
    else:
        v=math.acos(min(dot,1));q=[(x*math.sin((1-t)*v)+y*math.sin(t*v))/math.sin(v) for x,y in zip(a,b)]
    n=math.sqrt(sum(x*x for x in q));return [x/n for x in q]

BASE='meshes/'
def profile(id,model,part,contact,kind='Grab',clip='Open',motion=None,mapping=None,rotation=None,curl=.2,radius=8,press_radius=4):
    return dict(id=id,model=BASE+model,part=part,contact=contact,kind=kind,clip=clip,motion=BASE+motion if motion else None,mapping=mapping,rotation=rotation or [1,0,0,0],curl=curl,radius=radius,pressRadius=press_radius)
H=math.sqrt(.5)
SPECS=[
 profile('redrocket-button','interiors/redrocket/redr_buttonboxnopost.nif','b_Button',[0,-2,0],'Press','Stage2',press_radius=7),
 profile('redrocket-button-post','interiors/redrocket/redr_buttonbox.nif','b_Button',[0,-2,0],'Press','Stage2',press_radius=7),
 profile('elevator-button','interiors/utility/elevator/elevatorbutton01/elevatorbutton01.nif','Button01',[0,-.1,0],'Press','Activate',press_radius=4),
 profile('redrocket-door','interiors/redrocket/doors/redrpeddoor.nif','b_Handle',[7,7,0],rotation=[.5,.5,.5,-.5],radius=14),
 profile('water-pump','setdressing/waterpump/waterpump01.nif','PumpHandle01',[0,10.4,-50],'Pump','occupied'),
 profile('safe01','setdressing/safe/safe01.nif','Wheel',[0,-2.5,12],rotation=[H,0,H,0],curl=.12),
 profile('safe-door','setdressing/safe/safedoor01.nif','Wheel',[0,-2.5,12],rotation=[H,0,H,0],curl=.12),
 profile('safe-container','setdressing/safe/safe01container.nif','B_Wheel',[0,-2.5,12],motion='setdressing/safe/safe01.nif',mapping={'Door':'B_Hatch','Wheel':'B_Wheel','Lock':'B_Lock'},rotation=[H,0,H,0],curl=.12),
 profile('nuka-door','setdressing/nukacolamachine/nukacoladoor.nif','Door',[-38,-13.5,0]),
 profile('nuka-machine','setdressing/nukacolamachine/nukacolamachine01.nif','Door',[-38,-13.5,0]),
 profile('ruined-fridge','setdressing/playerhouse_ruin/playerhouse_ruin_kitchenrefrigerator01.nif','B_DOOR',[-58.5,-18,-20],motion='setdressing/playerhouse_ruin/playerhouse_ruin_kitchenrefrigeratordoor01.nif',mapping={'PlayerHouse_Ruin_KitchenRefrigeratorDoorMesh003':'B_DOOR'}),
 profile('ruined-fridge-door','setdressing/playerhouse_ruin/playerhouse_ruin_kitchenrefrigeratordoor01.nif','PlayerHouse_Ruin_KitchenRefrigeratorDoorMesh003',[-58.5,-18,-20]),
 profile('ruined-fridge-door03','setdressing/playerhouse_ruin/playerhouse_ruin_kitchenrefrigeratordoor03.nif','PlayerHouse_Ruin_KitchenRefrigeratorDoorMesh003',[-58.5,-18,-20]),
 profile('broken-fridge','setdressing/building/refrigeratorbroken01.nif','B_DOOR',[-64.5,-20,60],motion='setdressing/building/refrigeratorbrokendoor02.nif',mapping={'RefrigeratorBrokenDoorMesh02':'B_DOOR'}),
 profile('broken-fridge-door','setdressing/building/refrigeratorbrokendoor02.nif','RefrigeratorBrokenDoorMesh02',[-64.5,-20,60]),
]

def capture(spec):
    source=spec['motion'] or spec['model'];state=call('select_object',model=source)
    index=next(i for i,c in enumerate(state['clips']) if c['name'].lower()==spec['clip'].lower())
    state=call('select_clip',index=index);clip=state['clips'][index]
    targets=[t['node'] for t in clip['targets'] if t['controller']=='NiTransformController']
    if spec['kind']=='Pump':targets=['PumpHandle01','PumpRod']
    poses=[]
    for i in range(121):
        call('seek',seconds=clip['start']+(clip['stop']-clip['start'])*i/120)
        poses.append(call('pose'))
    source_names={n['name']:n for n in poses[0]['nodes']}
    mapping=spec['mapping'] or {t:t for t in targets}
    destination=call('select_object',model=spec['model']);call('select_clip',index=0);call('seek',seconds=destination['clips'][0]['start'])
    dest_pose=call('pose');by_path={n['path']:n for n in dest_pose['nodes']};dest_names={n['name']:n for n in dest_pose['nodes']}
    if spec['part'] not in dest_names:
        if len(mapping)==1:spec['part']=next(iter(mapping.values()))
        if spec['part'] not in dest_names:raise ValueError((spec['id'],'missing part',spec['part']))
    tracks={mapping[t]:[] for t in targets}
    contacts=[];panels=[]
    for pose in poses:
        byname={n['name']:n for n in pose['nodes']};overrides={}
        for source_name,dest_name in mapping.items():
            if dest_name not in dest_names:raise ValueError((spec['id'],'missing target',dest_name))
            local=frame(byname[source_name]['local'])
            if spec['motion']:
                local=compose(frame(dest_names[dest_name]['local']),compose(inverse(frame(source_names[source_name]['local'])),local))
            tracks[dest_name].append(local);overrides[dest_name]=local
        def world(path):
            n=by_path[path];local=overrides.get(n['name'],frame(n['local']))
            return compose(world(path.rsplit('/',1)[0]),local) if '/' in path else local
        root_path=dest_names[spec['part']]['path'].split('/')[0]
        contacts.append(compose(inverse(world(root_path)),world(dest_names[spec['part']]['path'])))
        panel=spec.get('panel') or next((name for name in ['b_Door','B_Hatch','Door','B_DOOR'] if name in dest_names),spec['part'])
        panels.append(compose(inverse(world(root_path)),world(dest_names[panel]['path'])))
    # Buttons and pumps use only the outward -> deepest stroke, then physical
    # reversal evaluates the same source motion backwards, not the return timer.
    end=120
    if spec['kind'] in ['Press','Pump']:
        p0=compose(contacts[0],{'position':spec['contact'],'rotation':[0,0,0,1],'scale':1})['position']
        points=[compose(c,{'position':spec['contact'],'rotation':[0,0,0,1],'scale':1})['position'] for c in contacts]
        end=max(range(121),key=lambda i:sum((a-b)**2 for a,b in zip(points[i],p0)))
        if end<1:raise ValueError('Stationary mechanism '+spec['id'])
    def resample(values):
        result=[]
        for i in range(81):
            x=i*end/80;j=int(x);a=values[j];b=values[min(j+1,end)];t=x-j
            result.append({'position':[u+(v-u)*t for u,v in zip(a['position'],b['position'])],'rotation':slerp(a['rotation'],b['rotation'],t),'scale':a['scale']+(b['scale']-a['scale'])*t})
        return result
    contacts=resample(contacts);panels=resample(panels);tracks={n:resample(v) for n,v in tracks.items()}
    p0=compose(contacts[0],{'position':spec['contact'],'rotation':[0,0,0,1],'scale':1})['position']
    p1=compose(contacts[-1],{'position':spec['contact'],'rotation':[0,0,0,1],'scale':1})['position']
    displacement=[b-a for a,b in zip(p0,p1)];length=math.sqrt(sum(v*v for v in displacement))
    return dict(id=spec['id'],model=spec['model'],sourceHash=destination['sha256'],motionSource=source,motionHash=state['sha256'],clip=clip['name'],
        kind=spec['kind'],bases=[r['formId'] for r in destination['records'] if r['type'] in ['DOOR','CONT','ACTI'] or (spec['kind']=='Pump' and r['type']=='FURN')],
        tracks=tracks,pushNode=panel if spec['kind']=='Grab' else '',pushFrames=panels if spec['kind']=='Grab' else [],contactFrames=contacts,contact=spec['contact'],handRotation=spec['rotation'],curl=spec['curl'],radius=spec['radius'],pressRadius=spec['pressRadius'],
        pressAxis=[v/length for v in displacement] if length>1e-6 else [0,1,0],pressTravel=length if spec['kind']=='Press' else 1,
        review='draft',sourceDuration=clip['stop']-clip['start'],sampleEndFraction=end/120)

if __name__=='__main__':
    profiles=[]
    rig=json.loads((MAKER/'data/normal-hand-rig.json').read_text())
    bones={b['name']:b for b in rig['bones']}
    for spec in SPECS:
        p=capture(spec)
        p['fingers']=[]
        for i in range(15):
            b=bones[f'RArm_Finger{i//3+1}{i%3+1}']
            closed=quat([b['closed'][c*4+r] for r in range(3) for c in range(3)])
            opened=quat([b['open'][c*4+r] for r in range(3) for c in range(3)])
            p['fingers'].append({'position':b['translate'],'rotation':slerp(closed,opened,p['curl']),'scale':1})
        profiles.append(p);print(p['id'],list(p['tracks']),p['pressTravel'],p['sampleEndFraction'],flush=True)
    output=ROOT/'data/world-profiles.json'
    if output.exists():
        profiles.extend(p for p in json.loads(output.read_text())['profiles'] if p.get('expandedVanilla') or p['kind']=='CoveredButton')
    output.write_text(json.dumps({'format':'rock-world-profiles','version':1,'profiles':profiles},indent=2),encoding='utf-8')

    from author_door_surfaces import author
    author()
