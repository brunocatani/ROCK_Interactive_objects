"""Author opposite surface contacts from native nif_mcp triangle dumps.

Consumes the prepared native evidence in local/door-expansion. Never reads NIF
bytes. Intersections use actual triangles, not an inflated bounding box. The
original contact supplies the handle region; nearby protrusions locate knobs.
"""
import json
import math
from pathlib import Path
import numpy as np
from author_world_profiles import frame, compose, inverse, mul, rotate

ROOT = Path(__file__).resolve().parents[1]

def point(f, v):
    return np.array(f['position']) + np.array(rotate(f['rotation'], v)) * f['scale']

def curved_surface(tris, origin, vertical):
    """Find the local wall, rather than opposite ends of a hollow enclosure."""
    target=np.array(origin,dtype=float)
    target[vertical]=(tris[:,:,vertical].min()+tris[:,:,vertical].max())*.5
    a,b,c=tris[:,0],tris[:,1],tris[:,2];u=b-a;v=c-a
    normals=np.cross(u,v);length=np.linalg.norm(normals,axis=1);valid=length>1e-8
    a,b,c,u,v,normals,length=[x[valid] for x in (a,b,c,u,v,normals,length)]
    normals/=length[:,None]
    projected=target-normals*np.sum((target-a)*normals,axis=1)[:,None]
    uu=np.sum(u*u,axis=1);vv=np.sum(v*v,axis=1);uv=np.sum(u*v,axis=1)
    d=projected-a;du=np.sum(d*u,axis=1);dv=np.sum(d*v,axis=1);det=uu*vv-uv*uv
    s=(du*vv-dv*uv)/det;t=(dv*uu-du*uv)/det
    distance=np.sum((projected-target)**2,axis=1);distance[(s<0)|(t<0)|(s+t>1)]=np.inf
    candidates=[(distance,projected)]
    for start,end in ((a,b),(b,c),(c,a)):
        edge=end-start;den=np.sum(edge*edge,axis=1)
        fraction=np.clip(np.sum((target-start)*edge,axis=1)/np.maximum(den,1e-12),0,1)
        q=start+edge*fraction[:,None];candidates.append((np.sum((q-target)**2,axis=1),q))
    distances,points=min(candidates,key=lambda pair:float(min(pair[0])))
    index=int(np.argmin(distances));surface=points[index];normal=normals[index]
    # Search along the local surface normal for its inner skin, not the far
    # wall across the chamber. A one-sided glass sheet has no inner skin: its
    # two approach sites straddle the same visible surface by 0.1 game units.
    denom=normals@normal
    hits=[]
    for i in range(len(a)):
        if abs(denom[i])<1e-8:continue
        ray=float(np.dot(a[i]-surface,normals[i])/denom[i])
        if abs(ray)>.01 and abs(ray)<12:
            q=surface+normal*ray-a[i]
            su=(np.dot(q,u[i])*vv[i]-np.dot(q,v[i])*uv[i])/det[i]
            tv=(np.dot(q,v[i])*uu[i]-np.dot(q,u[i])*uv[i])/det[i]
            if su>=-1e-7 and tv>=-1e-7 and su+tv<=1+1e-7:hits.append(ray)
    if hits:
        ray=min(hits,key=abs)
        if ray>0:normal=-normal
        return surface,surface+(-normal)*abs(ray),normal
    return surface+normal*.1,surface-normal*.1,normal

def author():
    folder = ROOT / 'local/door-expansion'
    rows = {r['model']: r for r in json.loads((folder/'eligible.json').read_text())}
    surfaces = json.loads((folder/'native-surfaces.json').read_text())
    data = json.loads((ROOT/'data/world-profiles.json').read_text())
    report = []
    for p in data['profiles']:
        if p['kind'] != 'Grab' or not p.get('enabled', True) or p['model'] not in rows:
            continue
        evidence = json.loads((ROOT/rows[p['model']]['capture']).read_text())
        nodes = evidence['start']['nodes']; byblock = {n['block']: n for n in nodes}
        bypath = {n['path']: n for n in nodes}; byname = {n['name']: n for n in nodes}
        root = frame(nodes[0]['world'])
        def world(path, i):
            n = bypath[path]; local = p['tracks'].get(n['name'], [frame(n['local'])]*81)[i]
            return compose(world(path.rsplit('/',1)[0], i), local) if '/' in path else local
        # Every authored moving collision owner gets its own source trajectory.
        # This covers two-leaf/sectional doors without treating the frame as a leaf.
        p['pushParts'] = []
        for name in p['tracks']:
            if name not in byname: continue
            frames = [compose(inverse(world(nodes[0]['path'], i)), world(byname[name]['path'], i)) for i in range(81)]
            if any(math.dist(f['position'], frames[0]['position']) > .01 or abs(sum(a*b for a,b in zip(f['rotation'],frames[0]['rotation']))) < .99999 for f in frames[1:]):
                p['pushParts'].append({'node':name,'frames':frames})
        # Only placed DOOR records need a passage-side grab. Cabinet-only models
        # retain their authored front grip; their interior is not a passage.
        if not any(r['type']=='DOOR' for r in evidence['row']['records']): continue
        triangles = []; largest = None
        for surface in surfaces:
            if surface['model'] != p['model']: continue
            assert surface.get('vertices') and surface.get('triangles'), surface
            n = byblock[surface['block']]
            transform = compose(inverse(compose(root,p['contactFrames'][0])),frame(n['world']))
            vertices = np.array([point(transform,v) for v in surface['vertices']])
            tris = vertices[np.array(surface['triangles'],dtype=int)]
            triangles.append(tris)
            dimensions = np.ptp(vertices,axis=0); area = np.prod(sorted(dimensions)[-2:])
            if largest is None or area > largest[0]: largest = (area, dimensions)
        assert triangles, p['id']
        tris = np.concatenate(triangles); thin = int(np.argmin(largest[1])); plane = [i for i in range(3) if i!=thin]
        dimensions=sorted(largest[1])
        if dimensions[0]>.45*dimensions[1]:
            up=rotate(inverse(p['contactFrames'][0])['rotation'],[0,0,1]);vertical=int(np.argmax(np.abs(up)))
            front,back,normal=curved_surface(tris,p['contact'],vertical)
            axis=np.cross(normal,np.eye(3)[vertical])
            if np.linalg.norm(axis)<1e-6:axis=np.cross(normal,np.eye(3)[(vertical+1)%3])
            axis/=np.linalg.norm(axis)
            sites=[{'contact':front.tolist(),'handRotation':p['handRotation'],'outward':normal.tolist()},
                   {'contact':back.tolist(),'handRotation':mul([*axis,0],p['handRotation']),'outward':(-normal).tolist()}]
            p['grabSites']=sites;p['surfaceEvidence']='nif_mcp local curved wall; inner/outer skin or two approaches to one-sided sheet'
            report.append({'id':p['id'],'sites':sites,'thickness':float(np.linalg.norm(front-back))})
            continue
        a,b,c = tris[:,0],tris[:,1],tris[:,2]; u=b-a; v=c-a
        det = u[:,plane[0]]*v[:,plane[1]]-u[:,plane[1]]*v[:,plane[0]]
        good = np.abs(det)>1e-8
        a,u,v,det = a[good],u[good],v[good],det[good]
        origin = np.array(p['contact'],dtype=float); best = None
        candidates=[(dx,dy) for dx in range(-12,13,3) for dy in range(-12,13,3)]
        # Open grilles may have empty space at the former bounding-box point.
        # Include real triangle centroids so the grip lands on a solid rail.
        centers=np.mean(tris,axis=1)
        candidates += [tuple(center[plane]-origin[plane]) for center in centers if np.linalg.norm(center[plane]-origin[plane])<=64]
        for dx,dy in candidates:
            target=origin.copy();target[plane]+=[dx,dy];d=target-a
            s=(d[:,plane[0]]*v[:,plane[1]]-d[:,plane[1]]*v[:,plane[0]])/det
            t=(u[:,plane[0]]*d[:,plane[1]]-u[:,plane[1]]*d[:,plane[0]])/det
            inside=(s>=-1e-7)&(t>=-1e-7)&(s+t<=1+1e-7)
            hits=(a+s[:,None]*u+t[:,None]*v)[inside,thin]
            if len(hits)<2: continue
            lo,hi=float(min(hits)),float(max(hits))
            if hi-lo<.1:continue
            score=hi-lo-.3*math.hypot(dx,dy)
            if best is None or score>best[0]:best=(score,target,lo,hi)
        assert best is not None, ('No two-sided surface in handle region',p['id'])
        _,target,lo,hi=best
        # Face the wrist from the corresponding side. Preserve the original
        # authored orientation on its nearer side and turn it for the reverse.
        primary_low=abs(origin[thin]-lo)<=abs(origin[thin]-hi)
        sites=[]
        for low in (primary_low,not primary_low):
            contact=target.copy();contact[thin]=lo if low else hi
            outward=np.zeros(3);outward[thin]=-1 if low else 1
            rotation=p['handRotation']
            if low!=primary_low:
                axis=np.zeros(3);axis[plane[-1]]=1
                rotation=mul([*axis,0],rotation)
            sites.append({'contact':contact.tolist(),'handRotation':rotation,'outward':outward.tolist()})
        p['grabSites']=sites
        p['surfaceEvidence']='nif_mcp native triangles; opposite handle-region surface intersections'
        report.append({'id':p['id'],'sites':sites,'thickness':hi-lo})
    from fit_door_grips import fit
    data=fit(data)
    (ROOT/'data/world-profiles.json').write_text(json.dumps(data,indent=2)+'\n')
    (folder/'bilateral-report.json').write_text(json.dumps(report,indent=2)+'\n')
    print('Authored',len(report),'two-sided door profiles')

if __name__=='__main__':author()

