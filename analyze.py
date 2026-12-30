#!/usr/bin/env python3
"""Check both routes independently. Never promote a host log to device evidence."""
import argparse
import re
from pathlib import Path
from grids import verify_grids

def require(ok, reason):
    if not ok:
        raise ValueError(reason)

def verify_windows(lines,route,version):
    def entries(prefix):
        return [dict(item.split('=',1) for item in s[len(prefix):].split() if '=' in item)
                for s in lines if s.startswith(prefix+' ')]
    direct=route=='direct'
    count=3 if direct else 9
    windows=1 if direct else 2
    phases=entries('vk.wsi.phase')
    pacing=entries('vk.pacing')
    require(len(pacing)==count,'pacing phase count')
    chains=entries('vk.wsi.chain')
    require(len(phases)==count and len(chains)>=count, 'phase or chain count')
    require(len(entries('vk.wsi.restore'))==int(not direct),'restore not seen')
    require(len(entries('vk.wsi.close'))==windows and 'vk.wsi.cleanup complete' in lines,'missing window teardown')
    require(len(entries('icd.window.create'))==windows and len(entries('icd.window.destroy'))==windows,
            'unbalanced DXGI windows')
    require(lines.count('icd.device.release reserved=0')==1, 'unreleased Vulkan allocation')
    require(len(entries('icd.window.resize'))==len(chains)-windows,'missing native resize')
    model='blt'
    require(all(b.get('model')==model for b in entries('icd.buffer')), 'wrong DXGI model')
    # Resize resets the local cadence. Treat unavailable media statistics
    # separately from COMPOSED. Never substitute global KMD counters.
    pending=[]
    phase=0
    chain_index=-1
    by_phase=[]
    for line in lines:
        if line.startswith('icd.buffer '):
            chain_index+=1
            require(chain_index<len(chains) and chains[chain_index]['index']==str(phase),
                    'unexpected media phase index')
            pending.append([])
        elif line.startswith('icd.media '):
            m=dict(item.split('=',1) for item in line.split()[1:])
            require(bool(pending) and phase<count and m['model']==model and
                    int(m['frame'])==30+60*len(pending[-1]) and
                    m['size']==chains[chain_index]['size'],
                    'orphaned or out of order DXGI sample')
            mode=int(m['mode'])
            require(mode in (-1,0,1,2,3) and
                    ((mode>=0)==(m['hr']=='00000000' and int(m['count'])>0)),
                    'invalid DXGI presentation sample')
            pending[-1].append(mode)
        elif line.startswith('vk.wsi.phase '):
            require(bool(pending) and phase<count,'missing window buffer')
            if len(pending)==1:
                require(len(pending[0])==(int(phases[phase]['frames'])+30)//60,
                        'missing DXGI mode samples')
            by_phase.append(pending)
            pending=[]
            phase+=1
    require(not pending and phase==count, 'missing media phase')
    for i,records in enumerate(by_phase):
        modes=[mode for batch in records for mode in batch]
        # Routes280 is system-wide and asynchronously published. Report
        # monotonic deltas as context only, never as a chain's media mode.
        snaps=[s for s in entries('vk.routes') if s['index']==str(i)]
        require([s['when'] for s in snaps]==['before','after'],'route snapshot '+str(i))
        delta='unknown'
        if all(s.get('status')=='0' and s.get('bytes')=='648' and
               s.get('native2','').isdigit() for s in snaps):
            first,last=(int(s['native2']) for s in snaps)
            if last>=first:
                delta=str(last-first)
        print(('A' if direct else 'B')+str(i+1),phases[i]['size'],model,
              'media samples composed/overlay/none/failure/unknown',
              '/'.join(str(modes.count(key)) for key in (0,1,2,3,-1)),
              'system native2 delta',delta)
    if direct:
        require([p['size'] for p in phases]==['480x528','640x420','480x528'], 'direct resize controls')
    verify_grids(entries('icd.grid'),chains,entries('icd.buffer'),direct)
    require(f'vk.wsi.geometry phases={count} expected={count}' in lines,'geometry summary')
    require(f'vk.wsi.motion phases={count} expected={count}' in lines,'motion summary')
    require(len(entries('vk.geometry'))==3*count,'geometry count')
    for index,p in enumerate(phases):
        idx=str(index)
        pace=pacing[index]
        require(pace['index']==idx and int(pace['ms'])>=(2500 if direct or index>=5 else 5000) and
                1<int(pace['frames'])<int(p['frames']) and
                0<=float(pace['p50_ms'])<=float(pace['p95_ms'])<=float(pace['max_ms']),
                'invalid clean pacing interval '+idx)
        require(p['index']==idx and int(p['frames'])>=8 and int(p['ms'])>=(2500 if direct or index>=5 else 5000),
                'short or missing phase '+idx)
        active=[s for s in chains if s['index']==idx]
        require(active and active[-1]['size']==p['size'] and active[0]['old']==str(int(index not in (0,3))),
                'chain handoff '+idx)
        if index in (1,4):
            require(p['size']!=phases[index-1]['size'], 'dimensions unchanged')
        if index==5:
            original=next(s for s in chains if s['index']=='1')
            require(p['size']==original['size']=='480x528' and int(active[-1]['x'])<int(original['x']),
                    'left control placement')
        if index==6: require(p['size']=='512x528','width control')
        if index==8: require(p['size']=='672x512','indexed material control')
        if index==7: require(p['size']=='704x512','texture control')
        geom=[s for s in entries('vk.geometry') if s['index']==idx]
        require([s['probe'] for s in geom]==['0','1','2'] and
                all(s['size']==p['size'] and s['state'] in ('match','hidden','covered','moved','unavailable')
                    for s in geom) and
                sum(s['state']=='match' and s['checked']=='8' and s['bad']=='0' for s in geom)>=2,
                'geometry evidence '+idx)
        samples=[s for s in entries('vk.desktop') if s['index']==idx]
        require(all(abs(int(s.get('shift','1000')))<=6 for s in samples if s['state']=='match'),
                'padded source stretched '+idx)
        red=[int(s['center'][:2],16) for s in samples if s['state']=='match']
        require(len(samples)==3 and len(red)>=2 and max(red)-min(red)>=8 and
                not any(s['state']=='mismatch' for s in samples), 'desktop evidence '+idx)
        require('vk.motion index='+idx+' changed=1' in lines, 'no visible motion')
    total=sum(int(s['frames']) for s in phases)
    require(sum(int(s['frames']) for s in entries('icd.window.destroy'))==total and
            sum(int(s['frames']) for s in entries('vk.wsi.close'))==total,
            'DXGI and Vulkan totals differ')
    require('PASS Vulkan Win32 WSI frames=%d swaps=%d resize=1 windows=%d restored=%d' %
            (total,len(chains),windows,int(not direct)) in lines,'WSI completion')
    print(route, 'frames',total,'phases',count,'unsampled frames',sum(int(s['frames']) for s in pacing),
          'unsampled missed CPU slots',sum(int(s['missed']) for s in pacing))

def verify(text, wine=False, fl10=False):
    require(not fl10 or wine,'--fl10 requires --wine')
    high=wine and not fl10
    lines=text.replace('\r','').splitlines()
    header=re.match(r'^Zorn Vulkan (282) ',lines[0] if lines else '')
    require(header, 'missing G282 header')
    version=header.group(1)
    require(lines[-1:] == ['result=PASS'], 'missing final success marker')
    require(not any(line.startswith(('vk.failure','vk.guard.wait','icd.compile.failed')) for line in lines),
            'driver, client or watchdog error')
    require([s.split()[0] for s in lines if s.startswith(('direct.', 'manifest.'))] ==
            ['direct.begin','direct.exit=0','manifest.begin','manifest.exit=0'], 'missing, duplicate or failed route')
    luids=set()
    expected=[]
    waits=[]
    tests=[(test,size) for test in ('transfer-clear','triangle-rgb','triangle-gbr')
           for size in ('128x96','173x109')]
    tests+=[('texture','173x109'),('texture','257x131'),('scene','173x109'),('scene','257x131')]
    tests+=[('triangle-gbr','173x109'),('triangle-rgb','173x109'),
            ('triangle-gbr','257x131'),('triangle-gbr','173x109')]*3
    for test,size in tests:
        expected.extend([f'vk.begin pass={test} size={size}',f'vk.submit pass={test}',
                         f'vk.readback pass={test} size={size} samples=16 bad=0'])
        if test!='transfer-clear':
            waits.extend([('clear-draw',size),('draw-copy',size)])
        waits.append(('copy-map',size))
    for route,mode in [('direct','direct-exclusive'),('manifest','manifest')]:
        start=next(i for i,line in enumerate(lines) if line.startswith(route+'.begin'))
        end=next(i for i,line in enumerate(lines) if line.startswith(route+'.exit='))
        segment=lines[start:end]
        profile='vk.profile inputs=8 ubo=65536 push=128 sampled=4 blend=1 '
        ddi='icd.ddi fl=b000 d24s8=1 msaa4=1 compute=1' if high else 'icd.ddi fl=a000 d24s8=0 msaa4=0 compute=0'
        require([s for s in segment if s.startswith('icd.ddi ')]==[ddi]*2,'device capabilities changed')
        profile+=('d24s8=1 d32=0 samples=5 compute=1' if high else 'd24s8=0 d32=0 samples=1 compute=0')
        require([s for s in segment if s.startswith('vk.profile ')]==[profile],'unexpected profile '+route)
        advanced=['vk.advanced.begin']
        if high:
            advanced+=['vk.advanced d24s8=1 samples=1 edge=0 bad=0',
                       'vk.advanced d24s8=0 samples=4 edge=64 bad=0',
                       'vk.advanced d24s8=1 samples=4 edge=64 bad=0',
                       'vk.advanced dispatch=3 words=768 guards=128 bad=0',
                       'vk.advanced.end depth=PASS msaa=PASS compute=PASS']
        else:
            advanced+=['vk.advanced.end depth=SKIP msaa=SKIP compute=SKIP']
        require([s for s in segment if s.startswith('vk.advanced')]==advanced,'advanced mismatch '+route)
        if not wine:
            print(route,'G280 does not expose D24S8, MSAA or compute. All three skipped.')
        require([s for s in segment if s.startswith('icd.vertex ')] ==
                ['icd.vertex base=0 count=64 stride=4 format=R32_SINT'], 'vertex stream upload '+route)
        require([s for s in segment if s.startswith('vk.loader.mode=')]==['vk.loader.mode='+mode], 'loader selection')
        base=0 if route=='direct' else len(tests)
        require([s for s in segment if s.startswith('vk.case ')]==[f'vk.case tag={i+1+base}' for i in range(len(tests))],'case order')
        require(segment.count(f'vk.offscreen cases={len(tests)} failed=0 samples={16*len(tests)}')==1,'case summary')
        actual=[s for s in segment if s.startswith('icd.readback.wait ')]
        extra=[(name,'64x64') for name in ['clear-draw']+['draw-copy','copy-map']*3] if high else []
        require(len(actual)==len(waits)+len(extra),'readback barrier count')
        for line,(phase,size) in zip(actual,waits+extra):
            m=dict(item.split('=',1) for item in line.split()[1:])
            require((m['phase'],m['size'])==(phase,size) and m['result']=='0' and m['hr']=='00000000'
                    and int(m['polls'])>0 and int(m['us'])>=0,'readback confirmation')
        orig=[s for s in segment if s.startswith('icd.adapter=')]
        require(len(orig)==1, 'ICD selection')
        match=re.fullmatch(r'icd.adapter=.* vendor=([0-9a-f]+) device=([0-9a-f]+) luid=([0-9a-f]+)',orig[0],re.I)
        require(match is not None, 'missing DXGI identification')
        vendor,device,luid=[int(v,16) for v in match.groups()]
        require(luid and (vendor==0x10de if wine else (vendor,device)==(0x304e525a,0x303832)), 'wrong GPU')
        luids.add(luid)
        require(any('name=Zorn G282 Vulkan' in s and f'id={vendor:04x}:{device:04x} ' in s
                    for s in segment if s.startswith('vk.adapter ')), 'adapter mismatch')
        require([s for s in segment if s.startswith(('vk.begin ','vk.submit ','vk.readback '))]==expected,
                route+' sample or submit mismatch')
        offscreen=segment[:next((i for i,s in enumerate(segment) if s.startswith('PASS Vulkan 1.0 offscreen')),len(segment))]
        require([s.split()[0] for s in offscreen if s.startswith('icd.compile=')]==
                ['icd.compile=vs_4_0','icd.compile=ps_4_0']*(len(tests)-2), 'pipeline count')
        verify_windows(segment,route,version)
        require(sum(s.startswith('PASS Vulkan 1.0 offscreen') for s in segment)==1 and
                segment.count('vk.guard.exit=0x00000000')==1,'client or guard exit')
    require(len(luids)==1,'adapter changed')
    code={}
    stage=None
    for line in lines:
        if line.startswith('vk.begin '):
            stage=line.split()[1].split('=')[1]
        if not line.startswith('icd.dxbc='):
            continue
        kind,hexcode=line.split()
        if kind=='icd.dxbc=vs_4_0':
            name='mesh' if stage=='scene' else 'vertex'
        else:
            name={'triangle-rgb':'fragment','triangle-gbr':'alternate','texture':'texture','scene':'material'}[stage]
        data=bytes.fromhex(hexcode)
        require(data[:4]==b'DXBC' and 32<=len(data)<=8192 and int.from_bytes(data[24:28],'little')==len(data),
                'truncated DXBC')
        code.setdefault(name,[]).append(data)
    need={'vertex':12,'fragment':4,'alternate':4,'texture':4,'mesh':4,'material':4}
    require(set(code)==set(need),'unexpected shader')
    for name,count in need.items():
        require(len(code.get(name,[]))==count and len(set(code[name]))==1, name+' missing or inconsistent')
    require(len({items[0] for items in code.values()})==len(need), 'identical fragment shaders')
    return {name:items[0] for name,items in code.items()}

if __name__=='__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('log',type=Path)
    parser.add_argument('--wine',action='store_true')
    parser.add_argument('--fl10',action='store_true',help='Wine FL10 regression only')
    parser.add_argument('--save',type=Path,help='new directory for the compiled shaders')
    args=parser.parse_args()
    text=args.log.read_bytes().decode('utf8',errors='replace')
    for line in text.splitlines():
        if line.startswith(('vk.failure','direct.exit','manifest.exit','vk.guard','icd.adapter','icd.compile.failed')):
            print(line[:256])
    code=verify(text,args.wine,args.fl10)
    if args.save:
        args.save.mkdir()
        for name,data in code.items():
            (args.save/(name+'.dxbc')).write_bytes(data)
    print('PASS', 'Wine only' if args.wine else 'Zorn G280', text.splitlines()[0].split()[2], 'two verified routes, 704 offscreen samples, 12 moving phases, 6 distinct DXBC')
