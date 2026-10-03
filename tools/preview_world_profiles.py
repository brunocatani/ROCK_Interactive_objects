"""Review authored contacts through Animation Maker's source-checked pose preview."""
import json,sys
from pathlib import Path
from author_world_profiles import call,compose,rotate,ROOT
data=json.loads((ROOT/'data/world-profiles.json').read_text())
names=set(sys.argv[1:])
for p in data['profiles']:
    if p['kind']=='Press' or (names and p['id'] not in names):continue
    call('select_object',model=p['model'])
    # Source parts and hands are both driven from the exact data compiled by
    # the runtime, including retargeted full-motion safe/refrigerator tracks.
    palm=[sum(f['position'][k] for f in p['fingers'][::3])/6 for k in range(3)];palm[1]=-.25
    for label,index in [('closed',0),('middle',40),('open',80)]:
        part=p['contactFrames'][index]
        c=compose(part,{'position':p['contact'],'rotation':[0,0,0,1],'scale':1})['position']
        rotation=compose(part,{'position':[0,0,0],'rotation':p['handRotation'],'scale':1})['rotation']
        delta=rotate(rotation,palm)
        wrist={'position':[a-b for a,b in zip(c,delta)],'rotation':rotation,'scale':1}
        call('pose_preview',model=p['model'],sourceHash=p['sourceHash'],hand='right',wrist=wrist,
             fingers=[f['rotation'] for f in p['fingers']],parts=[{'name':n,'local':v[index]} for n,v in p['tracks'].items()])
        camera=call('state')['camera'];camera['rotation']=[-75,0,-45];camera['view']=5
        call('view',camera=camera,fit=True)
        r=call('render',view='current',fit=True,path=f'evidence/expansion-poses/{p["id"]}-{label}.png')
        print(p['id'],label,r['path'],flush=True)
