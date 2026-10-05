"""Render the compiled wheel grip and opening through hidden Animation Maker.

Requires the samples from sample_power_armor and native pose readback. Uses
only the explicitly launched validation pipe; never sends desktop input.
"""
import json,math
from author_world_profiles import ROOT,call,compose,inverse,mul,rotate

def main():
    p=json.loads((ROOT/'data/power-armor-wheel.json').read_text())
    source=json.loads((ROOT/'local/pa-research/frame-entry.json').read_text())
    native=json.loads((ROOT/'local/pa-research/nif-rest.json').read_text())
    nodes={n['name'].lower():n for n in native['nodes']}
    call('select_object',model=p['model'])
    for left in [False,True]:
        for angle in [0.,p['wheelTravel']*.5]:
            locals=[dict(f,scale=f['scale'][0]) for f in source['frames'][0]['locals']]
            locals[109]['rotation']=mul(locals[109]['rotation'],[math.sin(angle/2),0,0,math.cos(angle/2)])
            world=[]
            for b,f in zip(source['bones'],locals):world.append(compose(world[b['parent']],f) if b['parent']>=0 else f)
            wheel=world[109];contact=[4,0,7 if not left else -7]
            around=math.atan2(contact[2],contact[1])-math.pi/2
            q=mul([math.sin(around/2),0,0,math.cos(around/2)],[-.5,-.5,.5,-.5])
            fingers=[dict(f) for f in p['fingers']]
            if left:
                for f in fingers:
                    f['position']=[*f['position'][:2],-f['position'][2]]
                    f['rotation']=[-f['rotation'][0],-f['rotation'][1],*f['rotation'][2:]]
            palm=[sum(f['position'][k] for f in fingers[::3])/6 for k in range(3)];palm[1]=-.25
            rotation=mul(wheel['rotation'],q)
            point=compose(wheel,dict(position=contact,rotation=[0,0,0,1],scale=1))['position']
            offset=rotate(rotation,palm)
            wrist=dict(position=[a-b for a,b in zip(point,offset)],rotation=rotation,scale=1)
            parts=[dict(name=nodes[b['name'].lower()]['name'],local=f) for b,f in zip(source['bones'],locals) if b['name'].lower() in nodes]
            call('pose_preview',model=p['model'],sourceHash=p['modelHash'],hand='left' if left else 'right',wrist=wrist,
                 fingers=[f['rotation'] for f in fingers],parts=parts)
            camera=call('state')['camera'];camera.update(position=[-v for v in wheel['position']],distance=30,rotation=[-85,0,-15],view=5)
            call('view',camera=camera,fit=False)
            print(call('render',view='current',fit=False,path=f'evidence/power-armor/runtime-{int(left)}-{round(math.degrees(angle))}.png')['path'])

if __name__=='__main__':main()
