"""Expand vanilla world profiles from native replay captures and nif_mcp bounds.

Inputs: local/door-expansion/{eligible,geometry}.json (native tool evidence).
Existing hand-authored profiles take precedence. No NIF parsing or hash gates.
"""
import json,math
from pathlib import Path
from author_world_profiles import capture,frame,compose,inverse,rotate,call
ROOT=Path(__file__).resolve().parents[1]
def point(f,p):return compose(f,{'position':p,'rotation':[0,0,0,1],'scale':1})['position']
def refine_contact(p,evidence,shapes,part):
 nodes=evidence['start']['nodes'];byblock={n['block']:n for n in nodes}
 if p['placement'] not in ('named handle pivot','animated button face'):return
 descendants=[s for s in shapes if s['index'] in byblock and (byblock[s['index']]['path']==part['path'] or byblock[s['index']]['path'].startswith(part['path']+'/'))]
 assert descendants,'contact node has no surface geometry'
 shape=max(descendants,key=lambda s:s['vertices']);local=compose(inverse(frame(part['world'])),frame(byblock[shape['index']]['world']));lo=shape['minimum'];hi=shape['maximum']
 if p['kind']=='Press':
  axis=rotate(inverse(p['contactFrames'][0])['rotation'],p['pressAxis']);a=max(range(3),key=lambda i:abs(axis[i]))
  corners=[point(local,[u,v,w]) for u in [lo[0],hi[0]] for v in [lo[1],hi[1]] for w in [lo[2],hi[2]]];low=[min(c[i] for c in corners) for i in range(3)];high=[max(c[i] for c in corners) for i in range(3)]
  contact=[(u+v)*.5 for u,v in zip(low,high)];contact[a]=low[a] if axis[a]>=0 else high[a];p['contact']=contact
 else:
  center=[(a+b)*.5 for a,b in zip(lo,hi)];options=[]
  for a in range(3):
   for v in [lo[a],hi[a]]:
    candidate=center.copy();candidate[a]=v;options.append(point(local,candidate))
  def travel(v):return sum(math.dist(point(a,v),point(b,v)) for a,b in zip(p['contactFrames'],p['contactFrames'][1:]))
  p['contact']=max(options,key=travel);p['placement']='named handle mesh face'

def finalize_motion(p,evidence,motion):
 if p['kind']!='Grab':return
 nodes=evidence['start']['nodes'];byname={n['name']:n for n in nodes};bypath={n['path']:n for n in nodes};panel=p['pushNode']
 giant=p['model']=='meshes/architecture/diamondcity/dext/dextmaingatedoor01.nif'
 if panel==nodes[0]['name'] or giant:
  panel='Gate' if giant else max(motion,key=lambda v:v[1]+v[2])[0]
  frames=[]
  for i in range(81):
   def world(path):
    n=bypath[path];local=p['tracks'].get(n['name'],[frame(n['local'])]*81)[i]
    return compose(world(path.rsplit('/',1)[0]),local) if '/' in path else local
   frames.append(compose(inverse(world(nodes[0]['path'])),world(byname[panel]['path'])))
  p['pushFrames']=frames;p['pushNode']=panel
 # Hold the panel at its handle surface. Its latch/bolt tracks continue playing,
 # while a spinning handle cannot alias multiple laps onto one hand position.
 contactWorld=point(p['contactFrames'][0],p['contact']);p['contact']=point(inverse(p['pushFrames'][0]),contactWorld);p['contactFrames']=p['pushFrames'];p['placement']+='; panel-driven'
 if giant:p['enabled']=False;p['disabledReason']='Owner excluded direct grabbing of the scripted entrance gate.'
 if giant:p['contact']=[44.75,32.94,-220];p['placement']='main gate lower face, native Gate:10 bounds'
 points=[point(f,p['contact']) for f in p['contactFrames']];extent=max(math.dist(points[0],v) for v in points)
 p['startingEnd']=next((i/80 for i in range(80) if math.dist(points[0],points[i])>extent*.005),0)
 # Preserve the terminal source recoil instead of demanding that the player
 # trace sub-unit reversals with their controller to reach the native endpoint.
 settle=80
 for i in range(41,80):
  before=[v-u for u,v in zip(points[i-1],points[i])];after=[v-u for u,v in zip(points[i],points[i+1])]
  if sum(u*v for u,v in zip(before,after))<0 and max(math.dist(points[i],v) for v in points[i:])<extent*.1:settle=i;break
 p['settlingStart']=settle/80

def run():
 data=json.loads((ROOT/'data/world-profiles.json').read_text());original=[p for p in data['profiles'] if not p.get('expandedVanilla')];known={p['model'] for p in original}
 rows=json.loads((ROOT/'local/door-expansion/eligible.json').read_text());geometry={r['model']:r['result']['data']['shapes'] for r in json.loads((ROOT/'local/door-expansion/geometry.json').read_text())}
 result=list(original);report=[]
 for row in rows:
  if row['model'] in known:report.append({'model':row['model'],'result':'existing authored profile'});continue
  try:
   evidence=json.loads((ROOT/row['capture']).read_text());nodes=evidence['start']['nodes'];byname={n['name']:n for n in nodes};byblock={n['block']:n for n in nodes};tracks={t['node'] for t in evidence['clip']['targets'] if t['controller']=='NiTransformController'}
   assert tracks and len(tracks)<=64
   assert all(n in byname for n in tracks)
   shapes=geometry[row['model']]
   moving=[]
   for shape in shapes:
    n=byblock.get(shape['index'])
    if not n:continue
    ancestors=[x for x in nodes if x['name'] in tracks and (n['path']==x['path'] or n['path'].startswith(x['path']+'/'))]
    if not ancestors:continue
    owner=max(ancestors,key=lambda x:len(x['path']))
    dims=sorted(shape['dimensions']);area=dims[-1]*dims[-2]
    if area>0:moving.append((area,shape,n,owner))
   if not moving:
    # Skinned panels live beside the skeleton, not below the animated bone.
    # Their native render bounds still provide the closed contact envelope.
    skinned=[s for s in shapes if s['isSkinned'] and s['index'] in byblock]
    assert skinned,'no moving geometry'
    owner=byname[max(row['motion'],key=lambda v:max(v[1],v[2]))[0]]
    for shape in skinned:
     dims=sorted(shape['dimensions']);moving.append((dims[-1]*dims[-2],shape,byblock[shape['index']],owner))
   _,shape,mesh,panel=max(moving,key=lambda x:x[0]);part=panel
   kind='Grab' if evidence['clip']['name'].lower()=='open' else 'Press'
   # Prefer a real named handle, within the moving panel's hierarchy.
   handles=[n for n in nodes if any(k in n['name'].lower() for k in ['handle','knob','latch']) and (n['path'].startswith(panel['path']+'/') or n['path']==panel['path'])]
   if handles and kind=='Grab':
    part=min(handles,key=lambda n:len(n['path']));contact=[0,0,0];placement='named handle pivot'
   else:
    # Native mesh bounds in the animated panel frame; contact stays on a face,
    # away from the hinge, rather than assuming every door uses the same axis.
    lo=shape['minimum'];hi=shape['maximum'];corners=[point(compose(inverse(frame(panel['world'])),frame(mesh['world'])),[x,y,z]) for x in [lo[0],hi[0]] for y in [lo[1],hi[1]] for z in [lo[2],hi[2]]]
    low=[min(v[a] for v in corners) for a in range(3)];high=[max(v[a] for v in corners) for a in range(3)];dims=[b-a for a,b in zip(low,high)];thin=min(range(3),key=lambda a:dims[a]);contact=[(a+b)/2 for a,b in zip(low,high)]
    if kind=='Grab':
     horizontal=max([a for a in range(3) if a!=thin and a!=2] or [a for a in range(3) if a!=thin],key=lambda a:dims[a]);far=low[horizontal] if abs(low[horizontal])>abs(high[horizontal]) else high[horizontal];contact[horizontal]=far*.85
     contact[thin]=low[thin];placement='moving panel bounds, far hinge edge'
    else:
     # Press along the authored displacement; choose the outward-facing face.
     last=next(n for n in evidence['end']['nodes'] if n['name']==panel['name']);delta=[b-a for a,b in zip(panel['world']['translation'],last['world']['translation'])];localDelta=rotate(inverse(frame(panel['world']))['rotation'],delta)
     axis=max(range(3),key=lambda a:abs(localDelta[a]));contact[axis]=low[axis] if localDelta[axis]>=0 else high[axis];placement='animated button face'
   spec=dict(id='vanilla-'+Path(row['model']).stem.replace(' ','-'),model=row['model'],part=part['name'],contact=contact,kind=kind,clip=evidence['clip']['name'],motion=None,mapping=None,rotation=[1,0,0,0],curl=.2,radius=14,pressRadius=7,panel=panel['name'])
   p=capture(spec);p['fingers']=original[3]['fingers'];p['expandedVanilla']=True;p['placement']=placement;p['review']='native motion and geometry derived; runtime fit pending'
   refine_contact(p,evidence,shapes,part)
   finalize_motion(p,evidence,row['motion'])
   if kind=='Grab':p['bases']=[r['formId'] for r in evidence['row']['records'] if r['type']=='DOOR']
   else:p['bases']=[r['formId'] for r in evidence['row']['records'] if r['type']=='ACTI']
   assert p['bases'];result.append(p);report.append({'model':row['model'],'result':'generated','tracks':len(p['tracks']),'part':part['name'],'contact':contact,'placement':placement});print(len(result),p['id'],flush=True)
  except Exception as e:report.append({'model':row['model'],'result':'error','reason':str(e)});print('ERROR',row['model'],e,flush=True)
  (ROOT/'local/door-expansion/generated.json').write_text(json.dumps({'format':'rock-world-profiles','version':1,'profiles':result},indent=2))
  (ROOT/'local/door-expansion/report.json').write_text(json.dumps(report,indent=2))
 if any(x['result']=='error' for x in report):raise RuntimeError('Unresolved profiles: inspect report')
 (ROOT/'data/world-profiles.json').write_text(json.dumps({'format':'rock-world-profiles','version':1,'profiles':result},indent=2))
if __name__=='__main__':
 run()
 from author_door_surfaces import author
 author()
