"""Fit anatomical wrist approaches and bind sites to native handle tracks."""
import json, math
from pathlib import Path
import numpy as np
from author_world_profiles import frame,compose,inverse,rotate,quat
ROOT=Path(__file__).resolve().parents[1]

def point(f,p):return np.array(compose(f,{'position':list(p),'rotation':[0,0,0,1],'scale':1})['position'])

def fit(data):
    rows={r['model']:r for r in json.loads((ROOT/'local/door-expansion/eligible.json').read_text())}
    for p in data['profiles']:
        if p['kind']!='Grab' or not p.get('grabSites'):continue
        e=json.loads((ROOT/rows[p['model']]['capture']).read_text());nodes=e['start']['nodes']
        bypath={n['path']:n for n in nodes};root=frame(nodes[0]['world'])
        def world(path,i):
            n=bypath[path];f=p['tracks'].get(n['name'],[frame(n['local'])]*81)[i]
            return compose(world(path.rsplit('/',1)[0],i),f) if '/' in path else f
        handles=[n for n in nodes if n['name'] in p['tracks'] and any(w in n['name'].lower() for w in ('handle','knob','latch'))]
        for site in p['grabSites']:
            # Positions are already on opposite native mesh surfaces. Express
            # each in its actual handle frame so latch rotation carries the hand.
            old=site.get('frames',p['contactFrames'])[0]
            contact=point(old,site['contact']);out=np.array(rotate(old['rotation'],site['outward']))
            handle=min(handles,key=lambda n:np.linalg.norm(point(inverse(root),frame(n['world'])['position'])-contact)) if handles else None
            if handle and np.linalg.norm(point(inverse(root),frame(handle['world'])['position'])-contact)<32:
                frames=[compose(inverse(world(nodes[0]['path'],i)),world(handle['path'],i)) for i in range(81)]
                site['frames']=frames;site['node']=handle['name']
            else:frames=p['contactFrames'];site.pop('frames',None);site['node']=p['pushNode']
            part=frames[0];local=inverse(part);site['contact']=point(local,contact).tolist()
            site['outward']=rotate(local['rotation'],out)
            # FRIK hand X runs from wrist to knuckles; -Y is the palm and Z
            # spans the fingers. Approach from outside, with a modest downward
            # reach and palm down, rather than laying the forearm in the door.
            out/=np.linalg.norm(out);up=np.array([0.,0.,1.]);up-=out*np.dot(up,out)
            if np.linalg.norm(up)<.1:up=np.array([0.,1.,0.])-out*out[1]
            up/=np.linalg.norm(up)
            x=-out*math.cos(math.radians(20))-up*math.sin(math.radians(20))
            y=up*math.cos(math.radians(20))-out*math.sin(math.radians(20))
            z=np.cross(x,y)
            basis=np.array([rotate(local['rotation'],axis) for axis in (x,y,z)]).T
            site['handRotation']=quat(basis.flatten().tolist())
            path=[point(f,site['contact']) for f in frames];extent=max(np.linalg.norm(v-path[0]) for v in path)
            site['startingEnd']=next((i/80 for i,v in enumerate(path[:-1]) if np.linalg.norm(v-path[0])>extent*.005),0)
            site['poseEvidence']='FRIK anatomical wrist basis; outside approach; native handle trajectory'
    return data

if __name__=='__main__':
    path=ROOT/'data/world-profiles.json';path.write_text(json.dumps(fit(json.loads(path.read_text())),indent=2)+'\n')
