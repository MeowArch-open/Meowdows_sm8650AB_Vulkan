#include "geometry.h"
#include "routes.h"

// Standard WSI path. All images, including those displayed in a window, are
// rendered by the pipeline from the offscreen test. No host-side image blit.
struct Window {
    Session &s;
    VkDevice device;
    HINSTANCE module=GetModuleHandleW(nullptr);
    static constexpr wchar_t name[]=L"ZornVulkanWindow";
    HWND hwnd{};
    ATOM registered{};
    HANDLE timer{};
    VkSurfaceKHR surface{};
    VkSwapchainKHR chain{};
    VkExtent2D extent{};
    std::optional<Test> targets[3];
    VkCommandPool pool{};
    VkCommandBuffer cmd{};
    VkSemaphore acquired{},ready[3]{};
    VkFence fence{};
    unsigned chains{},frames{},motion{},verified{};
    uint32_t imageCount{};

    explicit Window(Session &session):s(session),device(s.device){}
    void releaseImages(){
        for(auto &target:targets)target.reset();
        for(auto &sem:ready){
            if(sem)vkDestroySemaphore(device,sem,nullptr);
            sem=VK_NULL_HANDLE;
        }
    }
    ~Window(){
        vkDeviceWaitIdle(device);
        if(cmd)vkFreeCommandBuffers(device,pool,1,&cmd);
        if(pool)vkDestroyCommandPool(device,pool,nullptr);
        if(fence)vkDestroyFence(device,fence,nullptr);
        if(acquired)vkDestroySemaphore(device,acquired,nullptr);
        releaseImages();
        if(chain)vkDestroySwapchainKHR(device,chain,nullptr);
        if(surface)vkDestroySurfaceKHR(s.instance,surface,nullptr);
        if(hwnd)DestroyWindow(hwnd);
        if(registered)UnregisterClassW(name,module);
        if(timer)CloseHandle(timer);
    }
    static LRESULT CALLBACK procedure(HWND window,UINT msg,WPARAM key,LPARAM param){
        if(msg==WM_GETMINMAXINFO){
            // Maximizing on a landscape panel can exceed this ICD's Win32
            // surface limits. Constrain the outer frame including decorations.
            auto *bounds=reinterpret_cast<MINMAXINFO*>(param);
            RECT maxClient{0,0,1920,3200};
            if(AdjustWindowRect(&maxClient,WS_OVERLAPPEDWINDOW,FALSE)){
                const LONG w=maxClient.right-maxClient.left,h=maxClient.bottom-maxClient.top;
                if(bounds->ptMaxTrackSize.x>w)bounds->ptMaxTrackSize.x=w;
                if(bounds->ptMaxTrackSize.y>h)bounds->ptMaxTrackSize.y=h;
                if(bounds->ptMaxSize.x>w)bounds->ptMaxSize.x=w;
                if(bounds->ptMaxSize.y>h)bounds->ptMaxSize.y=h;
            }
            return 0;
        }
        // Keep the native window alive until its Vulkan surface is released.
        if(msg==WM_CLOSE || (msg==WM_KEYDOWN && key==VK_ESCAPE)){
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(window,msg,key,param);
    }
    static int pump(){
        MSG message{};
        while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){
            if(message.message==WM_QUIT)return failed(76,"window closed by user");
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        return 0;
    }
    static int winError(int code,const char *function){
        printf("vk.wsi.error win32=%lu\n",GetLastError());
        return failed(code,function);
    }
    int open(){
        WNDCLASSW wc{};
        wc.style=CS_OWNDC;
        wc.lpfnWndProc=procedure;
        wc.hInstance=module;
        wc.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));
        wc.lpszClassName=name;
        registered=RegisterClassW(&wc);
        if(!registered)return winError(77,"RegisterClassW");
        hwnd=CreateWindowExW(0,name,L"Zorn Vulkan 1.0",WS_OVERLAPPEDWINDOW,
                             CW_USEDEFAULT,CW_USEDEFAULT,640,420,nullptr,nullptr,module,nullptr);
        if(!hwnd)return winError(78,"CreateWindowExW");
        timer=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                     TIMER_MODIFY_STATE|SYNCHRONIZE);
        if(!timer)timer=CreateWaitableTimerW(nullptr,FALSE,nullptr);
        if(!timer)return winError(79,"CreateWaitableTimerW");
        auto ci=info<VkWin32SurfaceCreateInfoKHR>(VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR);
        ci.hinstance=module;
        ci.hwnd=hwnd;
        CHECK(80,vkCreateWin32SurfaceKHR(s.instance,&ci,nullptr,&surface));
        VkBool32 supported{};
        CHECK(81,vkGetPhysicalDeviceSurfaceSupportKHR(s.physical,s.family,surface,&supported));
        if(!supported || s.family!=0)return failed(82,"family 0 graphics and present");
        VkSurfaceFormatKHR formats[64]{};
        uint32_t n=64;
        CHECK(83,vkGetPhysicalDeviceSurfaceFormatsKHR(s.physical,surface,&n,formats));
        bool rgba=false,fifo=false;
        for(uint32_t i=0;i<n;++i)
            if(formats[i].format==format && formats[i].colorSpace==VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)rgba=true;
        VkPresentModeKHR modes[16]{};
        n=16;
        CHECK(84,vkGetPhysicalDeviceSurfacePresentModesKHR(s.physical,surface,&n,modes));
        for(uint32_t i=0;i<n;++i)if(modes[i]==VK_PRESENT_MODE_FIFO_KHR)fifo=true;
        if(!rgba || !fifo)return failed(85,"RGBA8 with SRGB_NONLINEAR and FIFO");
        auto pi=info<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
        pi.queueFamilyIndex=s.family;
        pi.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        CHECK(86,vkCreateCommandPool(device,&pi,nullptr,&pool));
        auto ai=info<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
        ai.commandPool=pool;
        ai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount=1;
        CHECK(87,vkAllocateCommandBuffers(device,&ai,&cmd));
        auto fi=info<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
        CHECK(88,vkCreateFence(device,&fi,nullptr,&fence));
        auto si=info<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
        CHECK(89,vkCreateSemaphore(device,&si,nullptr,&acquired));
        return 0;
    }
    int position(unsigned index){
        constexpr LONG sizes[][2]={{640,420},{480,528},{704,400},{512,480},{672,384},
                                   {480,528},{512,528},{704,512},{672,512}};
        RECT work{},borders{};
        if(!SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0) ||
           !AdjustWindowRect(&borders,WS_OVERLAPPEDWINDOW,FALSE))
            return winError(90,"work area");
        // Direct loader: same portrait window and shader on either side
        // of a landscape resize. The JSON path retains all G281U poses.
        constexpr LONG initial[][2]={{480,528},{640,420},{480,528}};
        const auto &size=s.driver?initial[index]:sizes[index];
        wchar_t title[]=L"A1  Zorn Vulkan - Direct loader";
        wchar_t desktop[]=L"B1  Zorn Vulkan - JSON loader";
        wchar_t checker[]=L"B8  Zorn Vulkan - Texture";
        wchar_t cards[]=L"B9  Zorn Vulkan - Indexed layers";
        auto caption=s.driver?title:index==8?cards:index==7?checker:desktop;
        caption[1]=wchar_t(L'1'+index);
        if(!SetWindowTextW(hwnd,caption))return winError(90,"window caption");
        LONG w=size[0]+borders.right-borders.left;
        LONG h=size[1]+borders.bottom-borders.top;
        LONG availableWidth=work.right-work.left,availableHeight=work.bottom-work.top;
        // Keep the caption and corners visible on portrait and landscape screens.
        if(w>availableWidth)w=availableWidth-(index%2?availableWidth/5:0);
        if(h>availableHeight)h=availableHeight-(index%2?availableHeight/5:0);
        if(IsIconic(hwnd) || IsZoomed(hwnd))ShowWindow(hwnd,SW_RESTORE);
        LONG x=work.left+(availableWidth-w)/2;
        // Repeat phase 1 at the same extent and shader, shifted left. Phase
        // 6 returns to center with 32 additional columns and the same height.
        if(index==5){
            const LONG left=112+borders.left;
            if(left<x)x=left;
            if(x<work.left)x=work.left;
        }
        if(!SetWindowPos(hwnd,HWND_TOP,x,work.top+(availableHeight-h)/2,w,h,SWP_SHOWWINDOW))
            return winError(91,"SetWindowPos");
        UpdateWindow(hwnd);
        return pump();
    }
    int minimize(){
        CHECK(92,vkDeviceWaitIdle(device));
        ShowWindow(hwnd,SW_MINIMIZE);
        if(!IsIconic(hwnd))return failed(93,"minimize");
        const ULONGLONG start=GetTickCount64();
        while(GetTickCount64()-start<800){
            if(int rc=pump())return rc;
            Sleep(10);
        }
        ShowWindow(hwnd,SW_RESTORE);
        if(IsIconic(hwnd))return failed(94,"restore");
        printf("vk.wsi.restore hwnd=%p ms=%llu\n",static_cast<void*>(hwnd),GetTickCount64()-start);
        return pump();
    }
    int rebuild(unsigned index){
        CHECK(95,vkDeviceWaitIdle(device));
        CHECK(96,vkResetCommandBuffer(cmd,0));
        releaseImages();
        RECT client{};
        POINT origin{};
        if(!GetClientRect(hwnd,&client) || !ClientToScreen(hwnd,&origin))return winError(97,"client rect");
        VkSurfaceCapabilitiesKHR caps{};
        CHECK(98,vkGetPhysicalDeviceSurfaceCapabilitiesKHR(s.physical,surface,&caps));
        extent={uint32_t(client.right),uint32_t(client.bottom)};
        if(caps.currentExtent.width!=UINT32_MAX)extent=caps.currentExtent;
        if(!extent.width || !extent.height ||
           extent.width<caps.minImageExtent.width || extent.width>caps.maxImageExtent.width ||
           extent.height<caps.minImageExtent.height || extent.height>caps.maxImageExtent.height ||
           !(caps.supportedCompositeAlpha&VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) ||
           !(caps.supportedTransforms&VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) ||
           !(caps.supportedUsageFlags&VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT))
            return failed(99,"window capabilities");
        auto ci=info<VkSwapchainCreateInfoKHR>(VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR);
        ci.surface=surface;
        ci.minImageCount=caps.minImageCount>2?caps.minImageCount:2;
        if(ci.minImageCount>3 || (caps.maxImageCount && ci.minImageCount>caps.maxImageCount))
            return failed(100,"swapchain image count");
        ci.imageFormat=format;
        ci.imageColorSpace=VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        ci.imageExtent=extent;
        ci.imageArrayLayers=1;
        ci.imageUsage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        ci.imageSharingMode=VK_SHARING_MODE_EXCLUSIVE;
        ci.preTransform=VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
        ci.compositeAlpha=VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        ci.presentMode=VK_PRESENT_MODE_FIFO_KHR;
        ci.clipped=VK_TRUE;
        ci.oldSwapchain=chain;
        VkSwapchainKHR replacement{};
        CHECK(101,vkCreateSwapchainKHR(device,&ci,nullptr,&replacement));
        const bool hadOld=chain!=VK_NULL_HANDLE;
        if(chain)vkDestroySwapchainKHR(device,chain,nullptr);
        chain=replacement;
        ++chains;
        VkImage images[3]{};
        imageCount=3;
        CHECK(102,vkGetSwapchainImagesKHR(device,chain,&imageCount,images));
        if(imageCount<ci.minImageCount || imageCount>3)return failed(103,"returned swapchain image count");
        printf("vk.wsi.chain index=%u hwnd=%p x=%ld y=%ld size=%ux%u images=%u old=%d\n",
               index,static_cast<void*>(hwnd),origin.x,origin.y,extent.width,extent.height,imageCount,int(hadOld));
        auto si=info<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
        for(uint32_t i=0;i<imageCount;++i){
            // The presentation engine may still be waiting on a submitted
            // semaphore after the submit fence signals. Reuse it only on
            // reacquisition of its own image.
            CHECK(104,vkCreateSemaphore(device,&si,nullptr,&ready[i]));
            targets[i].emplace(s,extent);
            if(int rc=targets[i]->graphics(index==8?Pass::scene:index==7?Pass::texture:index%2?Pass::gbr:Pass::rgb,images[i]))return rc;
        }
        return 0;
    }
    int present(float t,bool &rebuildNeeded,long long &returned){
        uint32_t index=0;
        const auto acquire=vkAcquireNextImageKHR(device,chain,5000000000ULL,acquired,VK_NULL_HANDLE,&index);
        if(acquire==VK_ERROR_OUT_OF_DATE_KHR){
            rebuildNeeded=true;
            return 0;
        }
        if(acquire!=VK_SUCCESS && acquire!=VK_SUBOPTIMAL_KHR)return failed(105,"vkAcquireNextImageKHR",acquire);
        if(index>=imageCount)return failed(106,"acquired image index");
        CHECK(107,vkResetCommandBuffer(cmd,0));
        auto begin=info<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
        begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        CHECK(108,vkBeginCommandBuffer(cmd,&begin));
        // FL10 requires pixel-aligned viewports. Round the available travel
        // once, then subtract it to keep the right edge in range even at t=1.
        const uint32_t travel=(18*extent.width+50)/100,margin=(6*extent.height+50)/100;
        const uint32_t x=uint32_t(t*float(travel)+.5f);
        const VkViewport viewport{float(x),float(margin),float(extent.width-travel),
                                  float(extent.height-2*margin),0.f,1.f};
        VkClearValue background{};
        background.color={{.04f+.16f*t,.08f,.26f-.16f*t,1.f}};
        targets[index]->render(cmd,viewport,background,t);
        CHECK(109,vkEndCommandBuffer(cmd));
        const VkPipelineStageFlags waitStage=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        auto submit=info<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
        submit.waitSemaphoreCount=submit.commandBufferCount=submit.signalSemaphoreCount=1;
        submit.pWaitSemaphores=&acquired;
        submit.pWaitDstStageMask=&waitStage;
        submit.pCommandBuffers=&cmd;
        submit.pSignalSemaphores=&ready[index];
        CHECK(110,vkResetFences(device,1,&fence));
        CHECK(111,vkQueueSubmit(s.queue,1,&submit,fence));
        auto pi=info<VkPresentInfoKHR>(VK_STRUCTURE_TYPE_PRESENT_INFO_KHR);
        pi.waitSemaphoreCount=pi.swapchainCount=1;
        pi.pWaitSemaphores=&ready[index];
        pi.pSwapchains=&chain;
        pi.pImageIndices=&index;
        const VkResult shown=vkQueuePresentKHR(s.queue,&pi);
        if(shown==VK_SUCCESS || shown==VK_SUBOPTIMAL_KHR)returned=zornNowUs();
        const auto completion=vkWaitForFences(device,1,&fence,VK_TRUE,5000000000ULL);
        if(completion!=VK_SUCCESS){
            failed(112,"window submit fence",completion);
            fflush(stdout);
            _Exit(112);
        }
        if(shown!=VK_SUCCESS && shown!=VK_SUBOPTIMAL_KHR && shown!=VK_ERROR_OUT_OF_DATE_KHR)
            return failed(113,"vkQueuePresentKHR",shown);
        rebuildNeeded=acquire==VK_SUBOPTIMAL_KHR || shown!=VK_SUCCESS;
        if(shown!=VK_ERROR_OUT_OF_DATE_KHR)++frames;
        return 0;
    }
    // Intervals between successful vkQueuePresentKHR returns. CPU timestamps
    // measure the application cadence, not physical display or scanout times.
    struct Pacing {
        unsigned count{};
        long long previous{};
        long long gaps[60*5]; // longest timed section: 5 seconds at 60 Hz
        bool record(long long returned){
            if(count>sizeof(gaps)/sizeof(gaps[0]))return false;
            if(count)gaps[count-1]=returned-previous;
            previous=returned;
            ++count;
            return true;
        }
        int report(unsigned index,long long elapsed){
            if(count<2)return failed(121,"too few frames for window pacing");
            const unsigned n=count-1;
            qsort(gaps,n,sizeof(gaps[0]),[](const void *left,const void *right){
                const auto a=*static_cast<const long long*>(left),b=*static_cast<const long long*>(right);
                return (a>b)-(a<b);
            });
            // Nearest rank. Never include an interval spanning desktop sampling.
            const auto ms=[&](unsigned percentile){return gaps[(n*percentile-1)/100]/1000.;};
            const unsigned slots=unsigned(elapsed*60/1000000);
            printf("vk.pacing index=%u frames=%u ms=%lld missed=%u p50_ms=%.3f p95_ms=%.3f max_ms=%.3f\n",
                   index,count,elapsed/1000,slots>count?slots-count:0,ms(50),ms(95),ms(100));
            return 0;
        }
    };
    // Only called immediately after the three original witness points. Never
    // read a covered window or count a move during sampling as damaged pixels.
    enum class Observation { match, mismatch, skipped };
    Observation inspect(unsigned index,unsigned probe){
        const auto start=zornNowUs();
        const auto w=extent.width,h=extent.height;
        auto locate=[&](POINT &origin){
            RECT r{};
            return w>=64 && h>=64 && IsWindowVisible(hwnd) && !IsIconic(hwnd) &&
                   GetClientRect(hwnd,&r) && uint32_t(r.right)==w && uint32_t(r.bottom)==h &&
                   ClientToScreen(hwnd,&origin);
        };
        POINT origin{},end{};
        const char *skip=locate(origin)?nullptr:"hidden";
        HDC dc=skip?nullptr:GetDC(nullptr);
        if(!skip && !dc)skip="unavailable";
        unsigned checked=0,bad=0,counts[4]{},x=0,y=0,first=0;
        constexpr geometry::Point cards[8]={{45,85,geometry::left},{955,85,geometry::right},
            {45,915,geometry::left},{955,915,geometry::right},{500,500,geometry::inside},
            {495,495,geometry::inside},{505,505,geometry::inside},{500,520,geometry::inside}};
        for(const auto &point:index==8?cards:geometry::points[probe]){
            if(skip)break;
            const auto p=geometry::position(point,w,h);
            const POINT screen{origin.x+LONG(p.x),origin.y+LONG(p.y)};
            if(WindowFromPoint(screen)!=hwnd){skip="covered";break;}
            const auto value=GetPixel(dc,screen.x,screen.y);
            if(value==CLR_INVALID){skip="unavailable";break;}
            if(WindowFromPoint(screen)!=hwnd){skip="covered";break;}
            const pixels::Color c{GetRValue(value),GetGValue(value),GetBValue(value),255};
            ++checked;
            if(!geometry::matches(p,c,index,w,h)){
                if(!bad){
                    x=p.x;
                    y=p.y;
                    first=unsigned((c.r<<16)|(c.g<<8)|c.b);
                }
                ++bad;
                ++counts[p.zone];
            }
        }
        if(dc)ReleaseDC(nullptr,dc);
        if(!skip && (!locate(end) || origin.x!=end.x || origin.y!=end.y))skip="moved";
        printf("vk.geometry index=%u probe=%u size=%ux%u state=%s checked=%u bad=%u "
               "left=%u right=%u inside=%u outside=%u first=%u,%u,%06x us=%lld x=%ld y=%ld\n",
               index,probe,w,h,skip?skip:(bad?"mismatch":"match"),checked,bad,
               counts[geometry::left],counts[geometry::right],counts[geometry::inside],
               counts[geometry::outside],x,y,first,zornNowUs()-start,origin.x,origin.y);
        if(skip)return Observation::skipped;
        return bad?Observation::mismatch:Observation::match;
    }
    int phase(unsigned index,unsigned durationMs){
        const VkExtent2D previous=extent;
        if(int rc=position(index))return rc;
        if(int rc=rebuild(index))return rc;
        if((index==1 || index>=4) && extent.width==previous.width && extent.height==previous.height)
            return failed(114,"window size unchanged");
        routes(index,"before");
        const unsigned firstFrame=frames;
        const auto start=zornNowUs(),duration=durationMs*1000LL;
        auto section=start;
        Pacing pacing;
        long long next=0,worst=0;
        bool rebuildNeeded=false;
        unsigned sampled=0,firstColor=0,matched=0,mismatched=0;
        bool changed=false;
        constexpr long long probeUs[]={300000,930000,1750000};
        unsigned rebuilds=0;
        for(;;){
            if(int rc=pump())return rc;
            const long long tick=zornNowUs(),elapsed=tick-section;
            if(elapsed>=duration && sampled==3)break;
            if(elapsed>duration+10000000)return failed(115,"window did not present eight visible frames");
            RECT client{};
            if(!GetClientRect(hwnd,&client))return winError(116,"GetClientRect");
            if(IsIconic(hwnd) || !client.right || !client.bottom){
                Sleep(10);
                continue;
            }
            if(rebuildNeeded || extent.width!=uint32_t(client.right) || extent.height!=uint32_t(client.bottom)){
                if(++rebuilds>24)return failed(117,"window repeatedly out of date");
                printf("vk.wsi.rebuild index=%u changed=%d client=%ldx%ld\n",
                       index,int(rebuildNeeded),client.right,client.bottom);
                if(int rc=rebuild(index))return rc;
                rebuildNeeded=false;
                continue;
            }
            if(elapsed<next){
                LARGE_INTEGER delay{};
                delay.QuadPart=-(next-elapsed)*10;
                if(!SetWaitableTimer(timer,&delay,0,nullptr,nullptr,FALSE) ||
                   WaitForSingleObject(timer,1000)!=WAIT_OBJECT_0)return winError(118,"frame timer");
                continue;
            }
            // Absolute 60 Hz schedule, skipping late slots instead of submitting
            // bursts. The diagnostic counts missed CPU slots, not DWM drops.
            const auto slot=elapsed*60/1000000;
            next=((slot+1)*1000000+59)/60;
            float wave=float((tick-start)%2000000)/1000000.f;
            if(wave>1.f)wave=2.f-wave;
            long long returned=0;
            if(int rc=present(wave,rebuildNeeded,returned))return rc;
            const auto frameTime=zornNowUs()-tick;
            if(frameTime>worst)worst=frameTime;
            if(sampled==3 && returned && !pacing.record(returned))
                return failed(122,"too many frames for window pacing");
            if(sampled<3 && frames-firstFrame>=8 && elapsed>=probeUs[sampled] && !rebuildNeeded){
                unsigned color=zornWitness(hwnd,index);
                if(color){
                    if(!firstColor)firstColor=color;
                    if(abs(int(color>>16)-int(firstColor>>16))>=8)changed=true;
                }
                const auto observed=inspect(index,sampled);
                if(observed==Observation::match)++matched;
                if(observed==Observation::mismatch)++mismatched;
                if(++sampled==3){
                    // Start a fresh 60 Hz schedule only after the final
                    // DwmFlush/GetPixel and log writes have all returned.
                    section=zornNowUs();
                    next=0;
                }
            }
        }
        const auto end=zornNowUs(),elapsed=end-start;
        routes(index,"after");
        if(int rc=pacing.report(index,end-section))return rc;
        if(changed)++motion;
        if(matched>=2 && !mismatched)++verified;
        printf("vk.motion index=%u changed=%d\n",index,int(changed));
        const unsigned sent=frames-firstFrame;
        const auto slots=unsigned(elapsed*60/1000000);
        printf("vk.wsi.phase index=%u size=%ux%u frames=%u ms=%lld missed=%u max_ms=%.3f target_hz=60 rebuilds=%u\n",
               index,extent.width,extent.height,sent,elapsed/1000,slots>sent?slots-sent:0,
               double(worst)/1000.,rebuilds);
        return 0;
    }
};

int windowsExercise(Session &s){
    const bool direct=s.driver!=nullptr;
    const unsigned windows=direct?1:2;
    const unsigned phases=direct?3:9;
    unsigned frames=0,chains=0,moving=0,verified=0;
    for(unsigned i=0;i<windows;++i){
        Window window(s);
        if(int rc=window.open())return rc;
        const unsigned end=direct || i?phases:3;
        for(unsigned phase=i?3:0;phase<end;++phase){
            if(!direct && phase==2)if(int rc=window.minimize())return rc;
            if(int rc=window.phase(phase,(direct || phase>=5)?2500:5000))return rc;
        }
        CHECK(119,vkDeviceWaitIdle(s.device));
        frames+=window.frames;
        chains+=window.chains;
        moving+=window.motion;
        verified+=window.verified;
        printf("vk.wsi.close hwnd=%p index=%u frames=%u\n",static_cast<void*>(window.hwnd),i,window.frames);
    }
    puts("vk.wsi.cleanup complete");
    printf("vk.wsi.motion phases=%u expected=%u\n",moving,phases);
    printf("vk.wsi.geometry phases=%u expected=%u\n",verified,phases);
    if(moving!=phases)return failed(120,"desktop motion not confirmed");
    if(verified!=phases)return failed(123,"window geometry not confirmed");
    printf("PASS Vulkan Win32 WSI frames=%u swaps=%u resize=1 windows=%u restored=%d\n",
           frames,chains,windows,int(!direct));
    return 0;
}
