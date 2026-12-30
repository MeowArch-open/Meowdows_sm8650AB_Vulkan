"""Offline comparison of the app's own pre-composition sparse RGB reads."""
def texture(g,b,linear):
    from math import floor
    def texel(i,j):
        i,j=(min(15,max(0,k)) for k in (i,j))
        return 36+184*((i+j)%2)
    u,v=g*16,b*16
    if linear:
        i,j=floor(u-.5),floor(v-.5)
        x,y=u-.5-i,v-.5-j
        a=(1-x)*texel(i,j)+x*texel(i+1,j)
        c=(1-x)*texel(i,j+1)+x*texel(i+1,j+1)
        col=(1-y)*a+y*c
    else:
        col=texel(floor(u),floor(v))
    return [255*g,col,252-col]

def layers(px,py,w,h,time,bg):
    # Invert viewport and perspective at the measured pixel center, then
    # blend the two independent draws. No CPU rendering in the client.
    import math
    X=(2*px+1)/w-1
    Y=(2*py+1)/h-1
    c,s=math.cos(.72*time),math.sin(.72*time)
    rgb=list(bg)
    flags=0
    for i,(a,b,dx,dy,tint,alpha) in enumerate((
        (.94*c,.94*s,-.115,0,(.35+.5*time,1,.5),1),
        (.70*c+.21*s,.21*c-.70*s,.1,.02,(.95,.65,1),.5))):
        x=(X-dx)/(.54-.12*X)
        y=(Y*(1+.12*x)-dy)/.47
        u=(a*x+b*y)/(a*a+b*b)
        v=(a*y-b*x)/(a*a+b*b)
        if abs(max(abs(u),abs(v))-1)<.025:return None,0
        if abs(u)>1 or abs(v)>1:continue
        flags|=1<<i
        src=(160,100+50*u,175-45*v)
        rgb=[base*(1-alpha)+val*mul*alpha for val,mul,base in zip(src,tint,rgb)]
    return rgb,flags

def verify_grids(rows, chains, buffers, direct):
    if len(buffers)!=len(chains) or len(rows)!=(0 if direct else len(chains)*2):
        raise ValueError('missing or unsolicited buffer/grid record')
    for i,(chain,buf) in enumerate(zip(chains,buffers)):
        w,h=map(int,chain['size'].split('x'))
        width=(w+63)&~63
        if (buf['size']!=chain['size'] or buf['source']!=f'{width}x{h}' or buf['backing']!=chain['size'] or
                buf['format']!='28' or int(buf['bind'],16)&0x28 != 8):
            raise ValueError('unexpected resource size or format')
        if direct:
            continue
        first,second=rows[2*i:2*i+2]
        for item,side in [(first,'source'),(second,'back')]:
            if (item['side']!=side or item['size']!=buf['size'] or
                    int(item['pitch']) < (width if side=='source' else w)*4 or len(item['rgb'])!=32*24*6):
                raise ValueError('invalid grid or pitch')
        if first['viewport']!=second['viewport'] or first['rgb']!=second['rgb']:
            raise ValueError('GPU copy disagrees with source at phase '+chain['index'])
        x,y,vw,vh=map(int,first['viewport'].split(','))
        travel=(18*w+50)//100
        margin=(6*h+50)//100
        if not (0<=x<=travel and y==margin and vw==w-travel and vh==h-2*margin):
            raise ValueError('viewport disagrees with client area')
        data=bytes.fromhex(first['rgb'])
        bg=data[:3]
        if not (16<=bg[1]<=24 and 72<=bg[0]+bg[2]<=81):
            raise ValueError('missing background')
        checked=0
        coverage=[0]*4
        # Compare against both filters. Matching source and back alone can
        # conceal a sampler that stayed bound across the second draw.
        filters=[[],[]]
        for n in range(32*24):
            px=(2*(n%32)+1)*w//64
            py=(2*(n//32)+1)*h//48
            if chain['index']=='8':
                expected,flags=layers(px-x,py-y,vw,vh,x/travel,bg)
                if expected is None:continue
                if any(abs(a-c)>3 for a,c in zip(data[3*n:3*n+3],expected)):
                    raise ValueError(f"indexed scene at {px},{py}: {list(data[3*n:3*n+3])} vs {expected}")
                checked+=1
                coverage[flags]+=1
                continue
            b=((py-y+0.5)/vh-.125)/.75
            g=((px-x+0.5)/vw-.125)/.75-b/2
            r=1-b-g
            # The rasterizer owns coverage within two pixels of an edge.
            if abs(min(r,g,b)) < 2/min(vw,vh):continue
            val=(g,b,r) if int(chain['index'])%2 else (r,g,b)
            expected=bg if min(r,g,b)<0 else [c*255 for c in val]
            if chain['index']=='7' and min(r,g,b)>0:
                # A nearest-filter sample on a cell edge can round either way.
                if px<w//2 and min(abs(q-round(q)) for q in (g*16,b*16))<0.001:continue
                linear=px>=w//2
                expected=texture(g,b,linear)
                opposite=texture(g,b,not linear)
                actual=data[3*n:3*n+3]
                def error(ref):
                    return max(abs(a-c) for a,c in zip(actual,ref))
                filters[linear].append((error(expected),error(opposite),actual[1]))
            if any(abs(a-c)>3 for a,c in zip(data[3*n:3*n+3],expected)):
                raise ValueError(f"source geometry phase {chain['index']} at {px},{py}")
            checked+=1
        if chain['index']=='8':
            if min(coverage)<5:raise ValueError('insufficient independent layer coverage')
            print('B9 grid background/back/front/overlap',*coverage)
        if checked<690:raise ValueError('insufficient grid coverage')
        if chain['index']=='7':
            for name,samples in zip(('left-nearest','right-linear'),filters):
                decisive=sum(wrong>3 for _,wrong,_ in samples)
                if not decisive:
                    raise ValueError(f'texture grid cannot distinguish {name}')
                levels=len({g for _,_,g in samples})
                worst=max(good for good,_,_ in samples)
                print(f"B8 {name} interior={len(samples)} max_rgb_error={worst:.3f} "
                      f"opposite_filter_mismatches={decisive} green_levels={levels}")
