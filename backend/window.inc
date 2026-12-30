// Included by backend.cpp inside zrvk. The HWND thread owns the immediate
// context. A Vulkan swapchain target never aliases the DXGI back buffer.
struct Window {
    Backend *owner;
    HWND hwnd;
    Com<IDXGISwapChain1> chain;
    uint32_t width, height;
    unsigned presents, hidden, resizes;
    bool firstFrame, blt;
#ifndef ZORN_WSI_REPLAY
    Com<IDXGISwapChainMedia> media;
    HRESULT mediaStatus;
    unsigned sinceResize;
#endif
};

static VkResult windowState(Backend *b, HWND hwnd, uint32_t width, uint32_t height) {
    if (b->health() != VK_SUCCESS) return b->status;
    RECT rect{};
    DWORD process{};
    if (!hwnd || !IsWindow(hwnd) ||
        GetWindowThreadProcessId(hwnd, &process) != GetCurrentThreadId() ||
        process != GetCurrentProcessId() || !GetClientRect(hwnd, &rect))
        return VK_ERROR_SURFACE_LOST_KHR;
    // G280 wd::validHeader caps redirected RGBA8 primaries below the
    // offscreen texture limit. Reject before asking DXGI for an invalid primary.
    if (!width || !height || width > 1920 || height > 3200 || IsIconic(hwnd) ||
        rect.right - rect.left != LONG(width) || rect.bottom - rect.top != LONG(height))
        return VK_ERROR_OUT_OF_DATE_KHR;
    return VK_SUCCESS;
}

static VkResult windowLog(Window *w, const char *op, VkResult rc, HRESULT hr = S_OK,
                          uint32_t requestedWidth = 0, uint32_t requestedHeight = 0) {
#ifndef ZORN_WSI_REPLAY
    auto &budget = rc == VK_SUCCESS ? w->owner->windowLogs : w->owner->windowErrors;
    if (budget < 32) {
        ++budget;
        std::fprintf(stderr, "icd.window.%s extent=%ux%u request=%ux%u frames=%u hidden=%u resizes=%u "
                             "result=%d hr=%08x\n", op, w->width, w->height,
                     requestedWidth, requestedHeight, w->presents,
                     w->hidden, w->resizes, int(rc), unsigned(hr));
        std::fflush(stderr);
    }
#else
    (void)w;
    (void)op;
    (void)hr;
    (void)requestedWidth;
    (void)requestedHeight;
#endif
    return rc;
}

static VkResult windowFail(Window *w, const char *op, HRESULT hr,
                           VkResult fallback = VK_ERROR_SURFACE_LOST_KHR) {
    if (hr == DXGI_STATUS_MODE_CHANGED || hr == DXGI_STATUS_MODE_CHANGE_IN_PROGRESS ||
        hr == DXGI_ERROR_NOT_CURRENTLY_AVAILABLE)
        fallback = VK_ERROR_OUT_OF_DATE_KHR;
    return windowLog(w, op, w->owner->fail(hr, fallback), hr);
}

VkResult createWindow(Backend *b, void *handle, uint32_t width, uint32_t height, Window **out) {
    if (!out) return VK_ERROR_INITIALIZATION_FAILED;
    *out = nullptr;
    if (!b) return VK_ERROR_INITIALIZATION_FAILED;
    auto w = new (std::nothrow) Window{};
    if (!w) return VK_ERROR_OUT_OF_HOST_MEMORY;
    w->owner = b;
    w->hwnd = static_cast<HWND>(handle);
    w->width = width;
    w->height = height;
    w->firstFrame = true;
    VkResult rc = windowState(b, w->hwnd, width, height);
    if (rc != VK_SUCCESS) {
        windowLog(w, "create.state", rc);
        delete w;
        return rc;
    }

    // Get the factory of the exact adapter checked against the device LUID.
    Com<IDXGIFactory2> factory;
    HRESULT hr = b->windowAdapter->GetParent(__uuidof(IDXGIFactory2),
                                             reinterpret_cast<void **>(&factory.ptr));
    if (hr != S_OK || !factory) {
        rc = windowFail(w, "factory", hr, VK_ERROR_INITIALIZATION_FAILED);
        delete w;
        return rc;
    }
    DXGI_SWAP_CHAIN_DESC1 sc{};
    sc.Width = width;
    sc.Height = height;
    sc.Format = format;
    sc.SampleDesc.Count = 1;
    // The private image is the only render target. Request a sampled
    // back buffer so G280 uses a linear primary and R2D resolves UBWC on
    // the existing copy. Never infer the layout from the HWND dimensions.
    sc.BufferUsage = DXGI_USAGE_SHADER_INPUT;
    sc.BufferCount = 2;
    // G281V on G280: flip was promoted to an overlay and produced
    // visible corruption despite identical source/back buffer samples.
    // Default to the observed-good DWM path for every HWND, independent
    // of loader, geometry or shader. Flip is an explicit diagnostic only.
    char opt[2]{};
    const bool debugFlip = GetEnvironmentVariableA("ZORN_VK_FLIP", opt, sizeof opt) == 1 &&
                           opt[0] == '1';
    w->blt = !debugFlip;
    // BitBlt requires STRETCH. Both extents match the client area exactly.
    sc.Scaling = debugFlip ? DXGI_SCALING_NONE : DXGI_SCALING_STRETCH;
    sc.SwapEffect = debugFlip ? DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL : DXGI_SWAP_EFFECT_SEQUENTIAL;
    sc.AlphaMode = debugFlip ? DXGI_ALPHA_MODE_IGNORE : DXGI_ALPHA_MODE_UNSPECIFIED;
    hr = factory->CreateSwapChainForHwnd(b->device.ptr, w->hwnd, &sc, nullptr, nullptr,
                                         &w->chain.ptr);
    if (hr != S_OK || !w->chain) {
        rc = windowFail(w, "create", hr, hr == DXGI_ERROR_INVALID_CALL
                        ? VK_ERROR_NATIVE_WINDOW_IN_USE_KHR : VK_ERROR_INITIALIZATION_FAILED);
        delete w;
        return rc;
    }
#ifndef ZORN_WSI_REPLAY
    w->mediaStatus = w->chain->QueryInterface(__uuidof(IDXGISwapChainMedia),
                                             reinterpret_cast<void **>(&w->media.ptr));
#endif
    *out = w;
    return windowLog(w, "create", VK_SUCCESS);
}

VkResult resizeWindow(Backend *b, Window *w, uint32_t width, uint32_t height) {
    if (!b || !w || w->owner != b) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult rc = windowState(b, w->hwnd, width, height);
    if (rc != VK_SUCCESS) return windowLog(w, "resize.state", rc, S_OK, width, height);
    // No DXGI buffer is cached or bound to the context. Keep the existing
    // dimensions on failure so that the retiring chain is still destructible.
    if (width != w->width || height != w->height) {
        b->dc->Flush();
        HRESULT hr = w->chain->ResizeBuffers(2, width, height, format, 0);
        if (hr != S_OK)
            return windowLog(w, "resize", b->fail(hr, VK_ERROR_OUT_OF_DATE_KHR), hr, width, height);
    }
    w->width = width;
    w->height = height;
#ifndef ZORN_WSI_REPLAY
    w->sinceResize = 0;
#endif
    ++w->resizes;
    w->firstFrame = true;
    return windowLog(w, "resize", b->health(), S_OK, width, height);
}

VkResult presentWindow(Backend *b, Window *w, Target *t) {
    if (!b || !w || !t || w->owner != b || t->owner != b)
        return VK_ERROR_INITIALIZATION_FAILED;
    VkResult rc = windowState(b, w->hwnd, w->width, w->height);
    if (rc != VK_SUCCESS) return windowLog(w, "present.state", rc);
    if (!t->presentable || t->width != w->width || t->height != w->height)
        return windowLog(w, "present.extent", VK_ERROR_OUT_OF_DATE_KHR, S_OK, t->width, t->height);
    {
        Com<ID3D11Texture2D> buffer;
        HRESULT hr = w->chain->GetBuffer(0, __uuidof(ID3D11Texture2D),
                                          reinterpret_cast<void **>(&buffer.ptr));
        if (hr != S_OK || !buffer) return windowFail(w, "getbuffer", hr);
        // Verify the destination before issuing either void copy method.
        D3D11_TEXTURE2D_DESC desc{};
        buffer->GetDesc(&desc);
        if (desc.Width != t->width || desc.Height != t->height || desc.Format != format ||
            desc.MipLevels != 1 || desc.ArraySize != 1 || desc.SampleDesc.Count != 1 ||
            desc.SampleDesc.Quality != 0)
            return windowLog(w, "buffer.desc", VK_ERROR_OUT_OF_DATE_KHR);
#ifndef ZORN_WSI_REPLAY
        if (w->firstFrame) {
            std::fprintf(stderr, "icd.buffer size=%ux%u source=%ux%u backing=%ux%u bind=%x misc=%x format=%u timer=%u model=%s\n",
                         t->width, t->height, flipWidth(t->width), t->height, desc.Width, desc.Height, desc.BindFlags, desc.MiscFlags,
                         unsigned(desc.Format), unsigned(b->pollTimer != nullptr), w->blt ? "blt" : "flip");
            std::fflush(stderr);
        }
#endif
        // G280 opts an RTV primary into private UBWC storage. An implicit
        // RTV or CPU mapping would invalidate this presentation contract.
        if (!(desc.BindFlags & D3D11_BIND_SHADER_RESOURCE) ||
            (desc.BindFlags & D3D11_BIND_RENDER_TARGET) ||
            desc.Usage != D3D11_USAGE_DEFAULT || desc.CPUAccessFlags)
            return windowLog(w, "buffer.usage", VK_ERROR_FORMAT_NOT_SUPPORTED);
        if (flipWidth(t->width) == t->width) {
            b->dc->CopyResource(buffer.ptr, t->image.ptr);
        } else {
            // One R2D region operation. Padding never enters the compositor.
            const D3D11_BOX visible{0,0,0,t->width,t->height,1};
            b->dc->CopySubresourceRegion(buffer.ptr,0,0,0,0,t->image.ptr,0,&visible);
        }
        ++b->issued;
#ifndef ZORN_WSI_REPLAY
        if (w->firstFrame) {
            rc = sampleWindowPair(b, t, buffer.ptr);
            if (rc != VK_SUCCESS) return windowLog(w, "probe", rc);
        }
#endif
    }
    if (b->health() != VK_SUCCESS) return windowLog(w, "copy", VK_ERROR_DEVICE_LOST);
    HRESULT hr = w->chain->Present(1, 0);
    if (hr != S_OK && hr != DXGI_STATUS_OCCLUDED) return windowFail(w, "present", hr);
    if (hr == DXGI_STATUS_OCCLUDED) ++w->hidden;
    ++w->presents;
#ifndef ZORN_WSI_REPLAY
    // Read DXGI's last available presentation sample, never force an
    // extra flush, screen read or mode switch. Drivers may omit statistics.
    if (++w->sinceResize % 60 == 30) {
        DXGI_FRAME_STATISTICS_MEDIA stats{};
        const HRESULT sample = w->media ? w->media->GetFrameStatisticsMedia(&stats)
                                        : w->mediaStatus;
        const bool valid = w->media && sample == S_OK && stats.PresentCount != 0;
        std::fprintf(stderr, "icd.media model=%s size=%ux%u frame=%u hr=%08x count=%u mode=%d\n",
                     w->blt ? "blt" : "flip", w->width, w->height, w->sinceResize,
                     unsigned(sample), stats.PresentCount, valid ? int(stats.CompositionMode) : -1);
    }
#endif
    rc = b->health();
    if (w->firstFrame || rc != VK_SUCCESS) {
        w->firstFrame = false;
        return windowLog(w, "present", rc, hr);
    }
    return rc;
}

void destroyWindow(Backend *b, Window *w) {
    if (!b || !w || w->owner != b) return;
    windowLog(w, "destroy", b->status);
    delete w;
    // Flush deferred D3D destruction before another flip chain reuses this HWND.
    b->dc->Flush();
}
