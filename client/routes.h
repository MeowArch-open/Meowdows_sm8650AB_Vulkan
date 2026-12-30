#pragma once
// These are cumulative system counters exported by G280, not per-window
// events. Sample outside the measured interval. Missing data is explicit.
inline void routes(unsigned phase, const char *when) {
    DWORD values[2][3][3][9]{};
    DWORD size=sizeof values;
    const LONG status=RegGetValueW(HKEY_LOCAL_MACHINE,
        L"SYSTEM\\CurrentControlSet\\Services\\ZornDwm280",L"Routes280",
        RRF_RT_REG_BINARY,nullptr,values,&size);
    printf("vk.routes index=%u when=%s status=%ld bytes=%lu", phase,when,status,size);
    if(status==ERROR_SUCCESS && size==sizeof values){
        for(unsigned stage=0;stage<3;++stage){
            unsigned long long total=0;
            for(unsigned m=0;m<3;++m)
                for(unsigned n=2;n<=8;++n)total+=values[0][stage][m][n];
            printf(" %s=%llu",stage==0?"check":stage==1?"set":"latch",total);
        }
        printf(" native2=%lu wide2=%lu",values[0][2][0][2],values[1][2][0][2]);
    }
    puts("");
}
