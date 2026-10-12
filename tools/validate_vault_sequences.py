"""Check authored curves through Animation Maker's hidden native playback."""
import json,math,os,sys
from pathlib import Path
os.environ['ANIMATION_MAKER_VALIDATION']='1'
sys.path.insert(0,'F:/fo4dev/personal_devtools/animation_maker/mcp')
from server import command
ROOT=Path(__file__).resolve().parents[1]
OUT=ROOT/'local/vault-closing/viewer/evidence'


def sample(clip,time):
    command('select_clip',{'index':clip});command('seek',{'seconds':time})
    return command('pose')


def compare(a,b):
    worst=0;name='';mismatches=[]
    for old,new in zip(a['nodes'],b['nodes']):
        assert old['block']==new['block']
        for space in ('local','world'):
            x=old[space];y=new[space]
            aa=x['translation']+x['rotation']+[x['scale']]
            bb=y['translation']+y['rotation']+[y['scale']]
            assert all(math.isfinite(v) for v in aa+bb)
            error=max(abs(u-v) for u,v in zip(aa,bb))
            if error>worst:worst=error;name=old['name']
        if old['visible']!=new['visible']:mismatches.append(old['name'])
    assert worst<.015,(name,worst)
    assert not mismatches,mismatches
    return worst


model=sys.argv[1] if len(sys.argv)>1 else 'vault.nif'
state=command('select_object',{'model':model})
clips={c['name']:i for i,c in enumerate(state['clips'])}
duration=state['clips'][clips['Stage2']]['stop'];results=[]
for fraction in (0,.01,.1,.25,.47,.63,.8,.9,.99,1):
    time=duration*fraction
    original=sample(clips['Stage2'],time)
    reversed_pose=sample(clips['RIOClosing'],duration-time)
    reopened=sample(clips['RIOOpening'],time)
    results.append(dict(fraction=fraction,reverseError=compare(original,reversed_pose),repeatOpenError=compare(original,reopened)))
for name,time in [('RIOClosedHold',0),('RIOOpenedHold',duration)]:
    compare(sample(clips['Stage2'],time),sample(clips[name],0))
for name,fraction in [('open',0),('closing',.5),('closed',1)]:
    sample(clips['RIOClosing'],duration*fraction)
    command('render',{'view':'iso','fit':True,'path':str(OUT/f'{Path(model).stem}-{name}.png'),'preserveCamera':True})
(OUT/f'{Path(model).stem}-native-playback-validation.json').write_text(json.dumps(results,indent=2)+'\n')
print(json.dumps(results))
