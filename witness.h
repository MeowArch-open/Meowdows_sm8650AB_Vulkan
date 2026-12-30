#pragma once
#include <windows.h>
#include <dwmapi.h>
#include <cstdio>

inline long long zornNowUs(){
    static const long long frequency=[](){
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return f.QuadPart;
    }();
    LARGE_INTEGER t{};
    QueryPerformanceCounter(&t);
    return t.QuadPart/frequency*1000000+(t.QuadPart%frequency)*1000000/frequency;
}

// Three diagnostic samples per visible phase. Never read or upload a frame as
// part of presentation. Only inspect points belonging to our own HWND.
inline unsigned zornWitness(HWND hwnd,unsigned phase){
    const auto start=zornNowUs();
    HRESULT flush=DwmFlush();
    const auto flushUs=zornNowUs()-start;
    RECT r{};
    POINT pos{};
    DWM_TIMING_INFO timing{};
    timing.cbSize=sizeof(timing);
    const HRESULT hr=DwmGetCompositionTimingInfo(nullptr,&timing);
    if(!IsWindowVisible(hwnd) || IsIconic(hwnd) || !GetClientRect(hwnd,&r) ||
       !ClientToScreen(hwnd,&pos) || r.right<64 || r.bottom<64){
        std::printf("vk.desktop index=%u state=hidden\n",phase);
        return 0;
    }
    POINT pts[3]={{pos.x+r.right/2,pos.y+r.bottom/2},
                  {pos.x+r.right/16,pos.y+r.bottom/10},
                  {pos.x+r.right*15/16,pos.y+r.bottom*9/10}};
    HDC dc=GetDC(nullptr);
    COLORREF colors[3]{};
    const char *skip=nullptr;
    long long pixelsUs=0;
    for(unsigned j=0;j<3;++j){
        if(WindowFromPoint(pts[j])!=hwnd){skip="covered";break;}
        if(!dc){skip="unavailable";break;}
        const auto before=zornNowUs();
        colors[j]=GetPixel(dc,pts[j].x,pts[j].y);
        pixelsUs+=zornNowUs()-before;
        if(colors[j]==CLR_INVALID){skip="unavailable";break;}
    }
    if(dc)ReleaseDC(nullptr,dc);
    if(skip){std::printf("vk.desktop index=%u state=%s\n",phase,skip);return 0;}
    auto bg=[](COLORREF c){
        const auto sum=GetRValue(c)+GetBValue(c);
        return GetGValue(c)<45 && sum>=43 && sum<117;
    };
    auto rgb=[](COLORREF c){
        return unsigned((GetRValue(c)<<16)|(GetGValue(c)<<8)|GetBValue(c));
    };
    const int sum=GetRValue(colors[0])+GetGValue(colors[0])+GetBValue(colors[0]);
    const int axis=(phase&1)?GetGValue(colors[0]):GetBValue(colors[0]);
    // The clear color encodes the horizontal translation. Compare it with
    // the interpolated center, so a presentation scaling 512 texels to 480
    // cannot pass simply by preserving foreground and background membership.
    const int travel=(18*r.right+50)/100,margin=(6*r.bottom+50)/100;
    const double wave=(GetRValue(colors[1])-10.2)/40.8;
    const double blue=((r.bottom/2+.5-margin)/(r.bottom-2*margin)-.125)/.75;
    const double green=((r.right/2+.5-wave*travel)/(r.right-travel)-.125)/.75-blue*.5;
    const double red=phase==8?(104+40*wave)/255.:(phase&1)?green:1.-green-blue;
    const int shift=int(GetRValue(colors[0]))-int(255*red+.5);
    const bool ok=abs(shift)<=6 && bg(colors[1]) && bg(colors[2]) &&
                  abs(int(GetRValue(colors[1]))-GetRValue(colors[2]))<=3 &&
                  abs(int(GetBValue(colors[1]))-GetBValue(colors[2]))<=3 &&
                  (phase==8 ? GetBValue(colors[0])>=89 && GetBValue(colors[0])<=170 :
                   phase==7 ? abs(int(GetGValue(colors[0]))+GetBValue(colors[0])-252)<=4 :
                              sum>=204 && sum<=311 && axis>=100 && axis<=156);
    std::printf("vk.desktop index=%u state=%s center=%06x edge=%06x,%06x dwm=%08lx "
                "shift=%d timing=%08lx displayed=%llu refresh=%llu sample_ms=%lld flush_us=%lld pixels_us=%lld\n",
                phase,ok?"match":"mismatch",rgb(colors[0]),rgb(colors[1]),rgb(colors[2]),
                (unsigned long)flush,shift,(unsigned long)hr,
                (unsigned long long)timing.cFramesDisplayed,(unsigned long long)timing.cRefresh,
                (zornNowUs()-start+500)/1000,flushUs,pixelsUs);
    return ok?rgb(colors[0]):0;
}
