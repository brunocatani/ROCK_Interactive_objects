"""Sample the native vault console's independent Lid and Button sequences."""
import json,math
from author_world_profiles import ROOT,capture

def author():
    path=ROOT/'data/world-profiles.json';data=json.loads(path.read_text())
    model='meshes/interiors/vault/vault111/setdressing/v111geardoorconsole01.nif'
    spec=dict(id='vault-door-console',model=model,part='Lid',contact=[0,-14,0],kind='Grab',clip='Stage2',motion=None,mapping=None,rotation=[.5,.5,.5,.5],curl=.2,radius=10,pressRadius=3,panel='Lid')
    p=capture(spec)
    button=capture(dict(spec,part='Button',contact=[0,0,1.4296875],kind='Press',clip='Stage3'))
    p['kind']='CoveredButton';p['bases']=['00145D93','00091A48'];p['pushFrames']=[];p['pushNode']='Lid'
    p['fingers']=next(x for x in data['profiles'] if x['id']=='redrocket-door')['fingers']
    p['tracks']={'Lid':p['tracks']['Lid'],'Button':[button['tracks']['Button'][0]]*81}
    p['buttonFrames']=button['tracks']['Button'];p['buttonContact']=button['contact'];p['pressAxis']=button['pressAxis'];p['pressTravel']=button['pressTravel']
    start=p['contactFrames'][0]['rotation']
    p['coverClearance']=next(i/80 for i,f in enumerate(p['contactFrames']) if 2*math.acos(min(1,abs(sum(a*b for a,b in zip(start,f['rotation'])))))>=math.radians(75))
    p['grabSites']=[{'contact':p['contact'],'handRotation':p['handRotation'],'outward':[0,-1,0]}]
    p['instructions']='Grab the front lip and flip the cover up. Release, then physically press the exposed button. The existing vault quest opens the door; no Pip-Boy plugging animation is started.'
    data['profiles']=[x for x in data['profiles'] if x['id']!=p['id']]+[p]
    path.write_text(json.dumps(data,indent=2)+'\n')
    print('Cover clearance',p['coverClearance'],'button travel',p['pressTravel'])
if __name__=='__main__':author()
