"""Run the ARM64 backend with mocked OS/COM calls. No pixels are rendered in this test."""
from pathlib import Path
import struct
import sys

import pefile
import unicorn as uc
from unicorn.arm64_const import UC_ARM64_REG_X0, UC_ARM64_REG_SP, UC_ARM64_REG_PC, UC_ARM64_REG_LR

def replay(pe, mode, expected, wsi=False):
    cpu = uc.Uc(uc.UC_ARCH_ARM64, uc.UC_MODE_ARM)
    image = pe.OPTIONAL_HEADER
    cpu.mem_map(image.ImageBase, image.SizeOfImage)
    cpu.mem_write(image.ImageBase, pe.get_memory_mapped_image())
    cpu.mem_map(0x100000, 0x100000)
    cpu.reg_write(UC_ARM64_REG_SP, 0x1ff000)
    def write(p, fmt, *args):
        cpu.mem_write(p, struct.pack('<'+fmt, *args))
    def read(p, fmt):
        return struct.unpack('<'+fmt, cpu.mem_read(p, struct.calcsize('<'+fmt)))
    stubs = {}
    def stub(key):
        addr = 0x100000 + 4*len(stubs)
        assert addr < 0x110000
        stubs[addr] = key
        return addr
    for dll in pe.DIRECTORY_ENTRY_IMPORT:
        for fn in dll.imports:
            write(fn.address, 'Q', stub(fn.name.decode()))
    objects = {}
    live = set()
    vertex_bound = False
    pixel_slots = [None,None]
    allocations = set()
    def com(key, out):
        p = 0x110000 + 0x800*len(objects)
        if key in objects:
            assert key == 'stage' and key not in live
            p = objects[key]
        assert p < 0x140000
        objects[key] = p
        live.add(key)
        write(out, 'Q', p)
        write(p, 'Q', p+8)
        for slot in range(115):
            write(p+8+8*slot, 'Q', stub((key,slot)))

    calls, exits, actions = [], [], []
    now = 1000
    timer = False
    mesh_cb = []
    mesh_bound = set()
    variant = {'mesh':'Z','texture':'T','highFirst':'H', 'clearOnly':'C', 'drawOnly':'D', 'idleBefore':'I', 'repeatDraw':'M', 'repeatRead':'R'}.get(mode,'A')
    wait_stage = {'failedQuery':1, 'timeout':1, 'failedDraw':2, 'timeoutDraw':2,
                  'failedCopy':3, 'timeoutCopy':3}.get(mode)
    luid = 0x8012345644455555
    vendor, device = 0x304e525a, 0x00303832
    def finish(cpu,ret):
        cpu.reg_write(UC_ARM64_REG_X0,ret)
        cpu.reg_write(UC_ARM64_REG_PC,cpu.reg_read(UC_ARM64_REG_LR))
    def hook(cpu, addr, size, data):
        nonlocal now, timer, vertex_bound
        a,b,c,d,e,f,g,h = [cpu.reg_read(UC_ARM64_REG_X0+i) for i in range(8)]
        sp = cpu.reg_read(UC_ARM64_REG_SP)
        method = stubs[addr]
        calls.append(method)
        ret = 0
        if isinstance(method, tuple):
            assert method[0] in live and objects[method[0]] == a
        if method == 'ExitProcess':
            exits.append(a & 0xffffffff)
            cpu.emu_stop()
            return
        if method == 'GetProcessHeap':
            ret = 0x3000
        elif method == 'GetCommandLineA':
            ret = 0x172000
            cpu.mem_write(ret, variant.encode()+b'\0')
        elif method == 'HeapAlloc':
            assert a == 0x3000 and b == 0 and 0 < c <= 512
            if mode != 'noAlloc'+str(len(allocations)):
                ret = 0x140000 + 0x1000*len(allocations)
                assert ret not in allocations
                allocations.add(ret)
                cpu.mem_write(ret, b'\xbb'*c)
        elif method == 'HeapFree':
            assert a == 0x3000 and b == 0
            allocations.remove(c)
            ret = 1
        elif method == 'memcpy':
            cpu.mem_write(a, bytes(cpu.mem_read(b, c)))
            ret = a
        elif method == 'memset':
            cpu.mem_write(a, bytes([b&255])*c)
            ret = a
        elif method == 'CreateWaitableTimerExW':
            assert not timer and not a and not b and c == 2 and d == 0x100002
            timer = mode != 'noTimer'
            ret = 0x9321 if timer else 0
        elif method == 'SetWaitableTimer':
            assert timer and a == 0x9321 and read(b, 'q') == (-5000,) and not (c or d or e or f)
            ret = int(mode != 'timerFailed')
        elif method == 'WaitForSingleObject':
            assert timer and a == 0x9321 and b == 5
            now += 200 if mode.startswith('timeout') and actions.count('end') == wait_stage else 1
            ret = 258 if mode == 'timerLate' else 0
        elif method == 'CloseHandle':
            assert timer and a == 0x9321
            timer = False
            ret = 1
        elif method == 'Sleep':
            assert a == 1
            now += 200 if mode.startswith('timeout') and actions.count('end') == wait_stage else 1
        elif method == 'GetTickCount64':
            ret = now
        elif method == 'WideCharToMultiByte':
            assert a == 65001 and b == 128 and f == 256
            assert read(c,'H') == (90,)
            if mode != 'badName':
                cpu.mem_write(e, b'Zorn\0')
                ret = 5
        elif method == 'GetEnvironmentVariableA':
            assert bytes(cpu.mem_read(a,13)) == b'ZORN_VK_FLIP\0' and c==2
            if mode=='debugFlip':
                cpu.mem_write(b,b'1\0')
                ret = 1
            if mode=='longOption':
                cpu.mem_write(b,b'1x')
                ret = 3
            if mode=='badOption':
                cpu.mem_write(b,b'2\0')
                ret = 1
        elif method == 'IsWindow':
            assert a == 0x8888
            ret = int(mode!='deadHwnd' and not (mode=='lostHwnd' and 'present' in actions))
        elif method == 'GetWindowThreadProcessId':
            assert a == 0x8888
            write(b, 'I', 808 + int(mode=='otherProcess'))
            ret = 909 + int(mode=='otherThread')
        elif method == 'GetCurrentProcessId':
            ret = 808
        elif method == 'GetCurrentThreadId':
            ret = 909
        elif method == 'IsIconic':
            assert a == 0x8888
            ret = int(mode=='minimized')
        elif method == 'GetClientRect':
            assert a == 0x8888
            width, height = (672,384) if actions.count('present') >= 2 else (480,528)
            write(b, '4i', 0, 0, width + int(mode=='sizeChanged'), height)
            ret = int(mode!='badRect')
        elif method == ('actual',6):
            if mode=='noFactory2':
                ret = 0x80004002
            else:
                com('factory2', c)
        elif method == ('factory2',15):
            assert b == objects['device'] and c == 0x8888 and not e and not f
            tail=(1,3,3,0) if mode=='debugFlip' else (0,1,0,0)
            assert read(d, '12I') == (480,528,28,0,1,0,16,2,*tail)
            ret = {'swapOom':0x8007000e, 'swapUsed':0x887a0001, 'swapReset':0x887a0007}.get(mode,0)
            if not ret and mode!='nullChain':
                com('swap', g)
        elif method == ('swap',9):
            assert b == 0 and not any(k.startswith('back') for k in live)
            if mode=='bufferError':
                ret = 0x80004005
            elif mode!='nullBuffer':
                com('back'+str(actions.count('present')),d)
        elif isinstance(method,tuple) and method[0].startswith('back') and method[1]==10:
            width, height = (672,384) if 'resize' in actions else (480,528)
            write(b, '11I', width + int(mode=='wrongBufferSize'), height, 1, 1,
                  87 if mode=='wrongBufferFormat' else 28, 1, 0, 0,
                  {'implicitRT':40,'noSample':0}.get(mode,8), 0x20000 if mode=='cpuAccess' else 0, 0)
        elif method == ('swap',8):
            assert b == 1 and c == 0 and actions[-1] == 'windowCopy'
            assert not any(k.startswith('back') for k in live)
            actions.append('present')
            ret = {'presentMode':0x087a0007, 'presentError':0x80004005,
                   'presentHung':0x887a0006, 'occluded':0x087a0001}.get(mode,0)
        elif method == ('swap',13):
            assert (b,c,d,e,f) == (2,672,384,28,0)
            assert not any(k.startswith('back') for k in live)
            assert actions[-1]=='flush'
            actions.append('resize')
            ret = {'resizeInvalid':0x887a0001, 'resizeOom':0x8007000e,
                   'resizeReset':0x887a0007}.get(mode,0)
        elif method == 'CreateDXGIFactory1':
            if mode == 'factoryFailure':
                ret = 0x80004005
            else:
                com('factory', b)
        elif method == ('factory',12):
            if b == 0:
                com('software', c)
            elif b == 1:
                com('adreno', c)
            elif b == 2 and mode == 'duplicate':
                com('duplicate', c)
            else:
                ret = 0x80004005 if mode == 'partial' else 0x887a0002
        elif method in (('software',10),('adreno',10),('duplicate',10)):
            flags = 2 if method[0] == 'software' or mode == 'software' else int(mode=='remote')
            cpu.mem_write(b, 'Zorn GPU\0'.encode('utf-16le'))
            write(b+256, '4I4QI', vendor-int(mode=='wrongVendor'), device-int(mode=='wrongDevice'),
                  0, 0, 0, 0, 5<<30, luid if mode!='noLuid' else 0, flags)
            if mode == 'badDesc':
                ret = 0x80004005
        elif method == 'D3D11CreateDevice':
            assert a == objects['adreno'] and 'adreno' in live
            assert (b,c,d,f,g) == (0,0,32,2,7)
            assert read(e,'II') == (0xb000,0xa000)
            if mode == 'deviceFailure':
                ret = 0x80004005
            else:
                got, dc = read(sp,'QQ')
                write(got,'I',0x9100 if mode=='lowLevel' else 0xa000)
                com('device', h)
                com('dc', dc)
        elif method == ('device',0):
            if mode == 'noDXGI':
                ret = 0x80004002
            else:
                com('dxgi', c)
        elif method == ('dxgi',7):
            com('actual', b)
        elif method == ('actual',8):
            write(b+256, '4I4Q', vendor, device-int(mode=='wrongActual'),0,0,0,0,5<<30,
                  luid-int(mode=='staleLuid'))
        elif method == ('device',24):
            assert read(b,'II') == (0,0)
            if mode == 'noEvent':
                ret = 0x80004001
            else:
                com('event', c)
        elif method == ('device',22):
            assert read(b,'10I') == (3,1,0,0,0,0,1,1,0,0)
            if mode == 'noRaster':
                ret = 0x80004001
            else:
                com('raster', c)
        elif method == ('device',5):
            assert c == 0
            resized = 'resize' in actions
            if variant=='T' and 'image' in objects and 'texture' not in objects:
                assert read(b,'11I') == (16,16,1,1,28,1,0,0,40,0,0)
                com('texture',d)
                return finish(cpu,0)
            staging = not wsi and 'image' in objects
            desc = read(b,'11I')
            shape = (704,384) if resized else ((512,528) if wsi else (17,7))
            assert desc[:7] == (*shape,1,1,28,1,0)
            assert desc[7:] == ((3,0,0x20000,0) if staging else (0,32,0,0))
            if mode == ('oomStage' if staging else 'oomTarget'):
                ret = 0x8007000e
            else:
                com('stage' if staging else 'next' if resized else 'image', d)
        elif method == ('device',9):
            if variant=='T' and b==objects.get('texture'):
                assert not c
                com('texview',d)
                return finish(cpu,0)
            assert b == objects['next' if 'resize' in actions else 'image'] and c == 0
            if mode == 'badView':
                ret = 0x80070057
            else:
                com('nextView' if 'resize' in actions else 'view', d)
        elif method in [('device',12),('device',15)]:
            vertex = method[1] == 12
            assert read(b,'II') == (0x43425844,1 if vertex else 2)
            assert c == 8 and not d
            if mode == ('badVS' if vertex else 'badPS'):
                ret = 0x80070057
            else:
                com('vs' if vertex else 'ps', e)
        elif variant=='Z' and method==('device',11):
            assert c==2 and e==8 and read(d,'II')==(0x43425844,1)
            for j,fmt in enumerate((2,16)):
                ptr,*desc=read(b+32*j,'Q6I')
                assert bytes(cpu.mem_read(ptr,9))==b'TEXCOORD\0' and desc==[j,fmt,0,16*j,0,0]
            com('layout',f)
        elif variant=='Z' and method==('device',20):
            assert read(b,'10I')==(0,0,1,5,6,1,2,6,1,15)
            com('blend',c)
        elif variant=='Z' and method==('device',3):
            size,usage,flags,access,misc,stride=read(b,'6I')
            assert not misc and not stride
            if flags==4:
                assert (size,usage,access,c)==(16,2,0x10000,0) and len(mesh_cb)<3
                key='cb'+str(len(mesh_cb))
                com(key,d)
                mesh_cb.append(objects[key])
            else:
                assert flags in (1,2) and (size,usage,access)==(256,1,0)
                ptr,pitch,depth=read(c,'QII')
                assert not pitch and not depth and read(ptr,'I')==(0x282a,)
                com('vb' if flags==1 else 'ib',d)
        elif variant=='Z' and method==('dc',14) and b in mesh_cb:
            assert (c,d,e)==(0,4,0)
            cpu.mem_write(0x16a000,b'X'*16)
            write(f,'QII',0x16a000,0,0)
        elif variant=='Z' and method==('dc',15) and b in mesh_cb:
            assert c==0 and read(0x16a000,'4I')==((mesh_cb.index(b)+1)*100+actions.count('draw'),0,0,0)
        elif variant=='Z' and method in (('dc',7),('dc',16),('dc',35),('dc',19)):
            slot=method[1]
            if slot==19:
                if b:
                    assert (b,c,d)==((objects['ib'],42,160) if 'draw' in actions else (objects['ib'],57,144))
                else:
                    assert (c,d)==(0,0)
                enabled=bool(b)
            elif slot==35:
                assert b in (0,objects['blend']) and not c and d&0xffffffff==0xffffffff
                enabled=bool(b)
            else:
                wanted=tuple(mesh_cb[:2] if slot==7 else mesh_cb[2:])
                assert (b,c)==(0,len(wanted))
                bound=read(d,'Q'*c)
                assert bound in (wanted,(0,)*c)
                enabled=any(bound)
            if enabled:
                assert slot not in mesh_bound
                mesh_bound.add(slot)
            else:
                mesh_bound.remove(slot)
        elif variant=='Z' and method==('dc',12):
            assert vertex_bound and mesh_bound=={7,16,19,35}
            assert (b,c,d&0xffffffff)==(6,1,0xffffffff if 'draw' in actions else 0)
            actions.append('draw')
        elif method==('device',30):
            assert (b,c) in ((45,1),(28,4))
            write(d,'I',0)
        elif method == ('device',11):
            ptr,*desc = read(b,'Q6I')
            assert bytes(cpu.mem_read(ptr,9)) == b'TEXCOORD\0' and desc == [0,43,0,0,0,0]
            assert c==1 and e==8 and read(d,'II')==(0x43425844,1)
            if mode == 'badLayout':
                ret = 0x80070057
            else:
                com('layout',f)
        elif method == ('device',3):
            base,n = (0xfffffffd,3) if variant=='H' else (0,64)
            assert read(b,'6I') == (4*n,1,1,0,0,0)
            ptr,pitch,depth = read(c,'QII')
            assert not pitch and not depth and read(ptr,f'{n}I') == tuple(range(base,base+n))
            if mode=='oomIds':
                ret = 0x8007000e
            else:
                com('ids',d)
        elif method == ('device',39):
            if mode == 'removed' and 'draw' in actions or mode == 'copyLost' and 'windowCopy' in actions:
                ret = 0x887a0005
        elif method == ('device',7):
            assert b==objects['texture'] and not c
            com('srv',d)
        elif method == ('device',23):
            linear='point' in objects
            assert read(b,'4I') == (20 if linear else 0,3,3,3)
            assert read(b+44,'2f')==(0.,0.)
            com('linear' if linear else 'point',c)
        elif method == ('dc',48):
            top=8*actions.count('upload')
            assert b==objects['texture'] and not c and (f,g)==(80,0)
            assert read(d,'6I') == (0,top,0,16,top+8,1)
            assert read(e,'I')==(0x5a5a5a5a,)
            actions.append('upload')
        elif method in (('dc',8),('dc',10)):
            slot=int(method[1]==10)
            assert (b,c)==(0,1)
            value,=read(d,'Q')
            wanted='srv' if not slot else ('linear' if 'draw' in actions else 'point')
            if value:
                assert pixel_slots[slot] is None and value==objects[wanted]
                pixel_slots[slot]=wanted
            else:
                assert pixel_slots[slot] and actions[-1]=='unbind'
                pixel_slots[slot]=None
        elif method == ('dc',50):
            assert b == objects['view'] and read(c,'4f') == (1,.25,0,1)
            actions.append('clear')
        elif method == ('dc',17):
            assert b == (objects['layout'] if vertex_bound else 0)
        elif method == ('dc',18):
            assert (b,c)==(0,1)
            vb, = read(d,'Q')
            vertex_bound = bool(vb)
            stride, = read(e,'I')
            offset, = read(f,'I')
            if vb and variant=='Z':
                assert (vb,stride,offset)==(objects['vb'],24,32)
            elif vb:
                assert (vb,stride,offset)==(objects['ids'],4,0 if variant=='H' else 16)
            else:
                assert actions[-1]=='unbind' and not stride and not offset
        elif method == ('dc',24):
            assert b == 4
        elif method in [('dc',11),('dc',9)]:
            assert not c and not d
            unbinding = actions[-1:] == ['unbind'] and calls[-(2 if method[1]==11 else 3)] == ('dc',33)
            assert b == (0 if unbinding else objects['vs' if method[1]==11 else 'ps'])
        elif method == ('dc',43):
            assert b == objects['raster']
        elif method == ('dc',44):
            assert b == 1 and read(c,'6f') == ((0,0,480,528,0,1) if wsi else (0,0,17,7,0,1))
        elif method == ('dc',45):
            rect=(1,2,480,528) if wsi else (1,2,17,7)
            if variant=='T':
                rect=(8,0,17,7) if 'draw' in actions else (0,0,8,7)
            assert b==1 and read(c,'4i')==rect
        elif method == ('dc',33):
            if b:
                assert b == 1 and read(c,'Q') == (objects['view'],) and not d
                actions.append('bind')
            else:
                assert not c and not d
                actions.append('unbind')
        elif method == ('dc',13):
            if variant=='T':
                assert pixel_slots==['srv','linear' if 'draw' in actions else 'point']
            assert vertex_bound == (variant != 'D')
            assert b == 3 and c == (4 if variant=='D' else 0)
            actions.append('draw')
        elif method == ('dc',46) and wsi:
            name = 'back'+str(actions.count('present'))
            assert name in live and b == objects[name] and not (c or d or e or f or h)
            assert g == objects['next' if 'resize' in actions else 'image']
            visible = (672,384) if 'resize' in actions else (480,528)
            assert read(read(sp,'Q')[0],'6I') == (0,0,0,*visible,1)
            actions.append('windowCopy')
        elif method == ('dc',47):
            assert b == objects['stage'] and c == objects['image']
            actions.append('copy')
        elif method == ('dc',28):
            assert b == objects['event']
            actions.append('end')
        elif method == ('dc',111):
            actions.append('flush')
        elif method == ('dc',29):
            assert b == objects['event'] and d == 4 and e == 1
            assert actions[-1] == 'flush'
            failing = actions.count('end') == wait_stage
            if failing and mode.startswith('failed'):
                ret = 0x80004005
            elif failing or now < 1002:
                write(c,'I',1)  # stale bytes with S_FALSE cannot authorize a Map
                ret = 1
            elif now < 1004:
                write(c,'I',0)
            else:
                write(c,'I',1)
                actions.append('confirmed')
        elif method == ('dc',14):
            assert b == objects['stage'] and c == 0 and d == 1 and e == 0
            assert actions[-1] == 'confirmed'
            actions.append('map')
            if mode == 'badMap':
                ret = 0x887a0005
            else:
                write(f,'QII',0 if mode=='nullMap' else 0x180000,
                      67 if mode=='shortMap' else 128,7*128)
                for y in range(7):
                    cpu.mem_write(0x180000 + 128*y, bytes(range(1+3*y,69+3*y)) + b'\xef'*60)
        elif method == ('dc',15):
            assert b == objects['stage'] and not c
            actions.append('unmap')
        elif method == ('dc',110):
            pass
        elif isinstance(method,tuple) and method[1] == 2:
            live.remove(method[0])
        else:
            raise AssertionError((mode, method))
        finish(cpu,ret)
    cpu.hook_add(uc.UC_HOOK_CODE,hook,begin=0x100000,end=0x10ffff)
    cpu.emu_start(image.ImageBase + image.AddressOfEntryPoint, 0, count=2_000_000)
    assert exits == [expected & 0xffffffff], (mode, exits, calls[-10:])
    assert not timer and not live and not allocations, (mode, live, allocations)
    if wsi:
        assert 'map' not in actions and 'stage' not in objects
        if expected == 0:
            assert actions == ['clear','end','flush','confirmed','bind','draw','unbind',
                               'windowCopy','present','windowCopy','present','flush',
                               'resize','windowCopy','present','flush']
        if mode in ('bufferError','wrongBufferSize','wrongBufferFormat','nullBuffer','implicitRT','noSample','cpuAccess'):
            assert 'windowCopy' not in actions
        if mode=='copyLost':
            assert 'present' not in actions
        return
    if expected == 0:
        wait = ['end','flush','confirmed']
        draw = ['bind','draw','unbind']
        read = ['copy'] + wait + ['map','unmap']
        before = ['clear'] if variant=='C' else ([] if variant=='D' else ['clear']+wait)
        writes = before + ([] if variant=='C' else draw+wait)
        if variant=='T':
            assert pixel_slots==[None,None]
            writes=['clear','upload','upload']+wait+draw*2+wait
        if variant=='Z':
            assert not mesh_bound and len(mesh_cb)==3 and not vertex_bound
            assert calls.count(('dc',15))==7
            writes=['clear']+wait+draw*2+wait
        if variant=='M':
            writes = ['clear','clear'] + wait + draw*2 + wait
        assert actions == writes + read*(2 if variant=='R' else 1), (variant, actions)
        assert now == 1004
    if wait_stage:
        assert actions.count('end') == wait_stage
        assert actions.count('confirmed') == wait_stage - 1
        assert ('draw' in actions) == (wait_stage>1)
        assert ('copy' in actions) == (wait_stage>2)
        assert 'map' not in actions and now <= 4004
    if mode in ('wrongVendor','wrongDevice','software','remote','duplicate','partial','noLuid'):
        assert 'D3D11CreateDevice' not in calls
    if mode in ('badMap','shortMap','nullMap'):
        assert 'map' in actions and ('unmap' in actions) == (mode!='badMap')
    if mode == 'removed':
        assert 'map' not in actions and now <= 4000

if __name__ == '__main__':
    if not __debug__:
        raise RuntimeError('Run with assertions enabled')
    pe = pefile.PE(sys.argv[1])
    assert pe.FILE_HEADER.Machine == 0xaa64
    modes = {0:'normal texture mesh highFirst clearOnly drawOnly idleBefore repeatDraw repeatRead', -1:'noAlloc0 noAlloc1 noAlloc2 noAlloc3', -2:'oomTarget oomStage oomIds',
             -3:'factoryFailure badDesc partial badName deviceFailure lowLevel noDXGI noEvent noRaster',
             -4:'removed failedQuery timeout failedDraw timeoutDraw failedCopy timeoutCopy badMap shortMap nullMap',
             -9:'wrongVendor wrongDevice software remote noLuid staleLuid wrongActual duplicate',
             -11:'badView', -1000012000:'badVS badPS badLayout'}
    wsi = sys.argv[2:] == ['wsi']
    if wsi:
        modes = {0:'normal debugFlip longOption badOption occluded noTimer timerFailed timerLate', -1:'noAlloc1 noAlloc2 noAlloc3 noAlloc4',
                 -2:'swapOom resizeOom', -3:'noFactory2 nullChain',
                 -4:'failedQuery timeout swapReset presentHung resizeReset copyLost',
                 -1000000000:'deadHwnd lostHwnd otherThread otherProcess badRect bufferError nullBuffer presentError',
                 -1000000001:'swapUsed',
                 -11:'implicitRT noSample cpuAccess',
                 -1000001004:'minimized sizeChanged wrongBufferSize wrongBufferFormat presentMode resizeInvalid'}
    n = 0
    for rc, group in modes.items():
        for case in group.split():
            replay(pe,case,rc,wsi)
            n += 1
    if wsi:
        print('PASS ARM64 WSI',n,'mock COM cases, HWND checks, default BLT and diagnostic flip, padded RT and clipped GPU copy, clear EVENT, bounded timer fallback, no host pixels, resize and loss')
        sys.exit(0)
    print('PASS ARM64 backend',n,'mock COM cases, LUID, indexed VB/IB reuse, signed base, constant discard, blend reset, split upload, point/linear rebind, clear/draw/copy/map EVENT ordering, idle reuse, pitch bounds, timeout and teardown')
