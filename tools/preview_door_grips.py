"""Native close-up replay of the exact bilateral wrist and finger transforms."""
import json,sys
from author_world_profiles import call,compose,rotate,frame,inverse,ROOT
names=set(sys.argv[1:])
for p in json.loads((ROOT/'data/world-profiles.json').read_text())['profiles']:
    if p['id'] not in names or not p.get('grabSites'):continue
    call('select_object',model=p['model'])
    root=frame(next(n for n in call('pose')['nodes'] if n['block']==0)['world'])
    for si,site in enumerate(p['grabSites']):
      for left in (False,True):
       for label,index in [('closed',0),('latch',8),('open',80)]:
        part=compose(root,site.get('frames',p['contactFrames'])[index])
        c=compose(part,{'position':site['contact'],'rotation':[0,0,0,1],'scale':1})['position']
        rotation=compose(part,{'position':[0,0,0],'rotation':site['handRotation'],'scale':1})['rotation']
        palm=[sum(f['position'][k] for f in p['fingers'][::3])/6 for k in range(3)];palm[1]=-.25
        if left:palm[2]*=-1
        delta=rotate(rotation,palm);wrist={'position':[a-b for a,b in zip(c,delta)],'rotation':rotation,'scale':1}
        fingers=[([-q[0],-q[1],q[2],q[3]] if left else q) for q in [f['rotation'] for f in p['fingers']]]
        call('pose_preview',model=p['model'],hand='left' if left else 'right',wrist=compose(inverse(root),wrist),fingers=fingers,parts=[{'name':n,'local':v[index]} for n,v in p['tracks'].items()])
        call('view',view='iso',fit=True);camera=call('state')['camera'];camera.update(position=[-x for x in c],distance=45,zoom=1)
        out=rotate(part['rotation'],site['outward']);outside=[a+b*5 for a,b in zip(c,out)];best=None
        for yaw in (45,135,225,315):
            cam=dict(camera,rotation=[-65,0,yaw]);call('view',camera=cam)
            score=call('project_point',point=outside)['depth']-call('project_point',point=c)['depth']
            if best is None or score<best[0]:best=(score,cam)
        call('view',camera=best[1])
        path=f'evidence/door-grip-correction/{p["id"]}-{si}-{"left" if left else "right"}-{label}.png'
        call('render',path=path);print(path,flush=True)
