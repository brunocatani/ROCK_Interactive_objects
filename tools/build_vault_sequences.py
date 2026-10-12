"""Author reusable vault motion through NIF MCP's native sequence operation."""
import json
from pathlib import Path
import sys

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,'F:/fo4dev/devtools/nif_mcp')
import server as nif_mcp


def build(filename):
    relative=Path('Meshes/Interiors/Vault/Doors/VltGearDoor')/filename
    source=Path('F:/fo4dev/personal_devtools/animation_maker/local/assets')/relative
    output=ROOT/'assets'/relative
    work=ROOT/'local/vault-closing'/source.stem;work.mkdir(parents=True,exist_ok=True)
    blocks=nif_mcp.nif_blocks(str(source))
    if not blocks['ok']:raise RuntimeError(blocks)
    block=next(b['index'] for b in blocks['data'] if b.get('type')=='NiControllerSequence' and b.get('name')=='Stage2')
    opening=nif_mcp.nif_dump(str(source),block=block,max_array=0)
    if not opening['ok']:raise RuntimeError(opening)
    fields={x['n']:x for x in opening['data']['block']['c']}
    duration=fields['Stop Time']['v']
    events=nif_mcp.nif_dump(str(source),block=fields['Text Keys']['link'],max_array=0)
    if not events['ok']:raise RuntimeError(events)
    keys=next(x['c'] for x in events['data']['block']['c'] if x['n']=='Text Keys')
    sounds=[]
    for key in keys:
        f={x['n']:x for x in key['c']};value=f['Value'].get('v')
        if not isinstance(value,str):value=f['Value'].get('d','').rsplit(' [',1)[0]
        if value.startswith('SoundPlay'):sounds.append(dict(time=f['Time']['v'],value=value))
    closing=[dict(time=0,value='start')]
    if filename=='VltGearDoor01.nif':
        closing.extend([
            dict(time=0,value='SoundPlayAt.DLC06OBJVault88GearCatwalkRaise.SoundNodeWalkWayRamp'),
            dict(time=duration-42.166667,value='SoundPlayAt.DLC06OBJVault88GearCatwalkRetract.SoundNodeWalkway'),
            dict(time=duration-22.5,value='SoundPlayAt.DLC06OBJVault88GearDoorClose.SoundNode')])
    else:closing.append(dict(time=0,value='SoundPlayAt.DLC06OBJVault88GearDoorClose.SoundNode'))
    closing.extend([dict(time=duration,value='RIOClosed'),dict(time=duration,value='end')])
    specs=[
        dict(source='Stage2',name='RIOClosing',mode='reverse',events=closing),
        dict(source='Stage2',name='RIOOpening',mode='copy',events=[dict(time=0,value='start'),*sounds,dict(time=duration,value='RIOOpened'),dict(time=duration,value='end')]),
        dict(source='Stage2',name='RIOClosedHold',mode='hold-start',events=[]),
        dict(source='Stage2',name='RIOOpenedHold',mode='hold-end',events=[]),
    ]
    current=source;reports=[]
    for i,spec in enumerate(specs):
        manifest=work/f'sequence-{i}.json';manifest.write_text(json.dumps(spec,indent=2)+'\n')
        destination=output if i==len(specs)-1 else work/f'sequence-{i}.nif'
        result=nif_mcp.nif_reverse_sequence(str(current),str(manifest),str(destination))
        if not result['ok']:raise RuntimeError(result)
        reports.append(result['data']);current=destination
    for check in (nif_mcp.nif_validate,nif_mcp.nif_check):
        result=check(str(output))
        if not result['ok']:raise RuntimeError(result)
    (work/'authored-sequences.json').write_text(json.dumps(reports,indent=2)+'\n')
    print(json.dumps(reports))


if __name__=='__main__':
    for filename in ('VltGearDoor01.nif','VltGearDoor02.nif'):build(filename)
