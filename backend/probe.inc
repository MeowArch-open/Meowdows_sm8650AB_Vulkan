// Explicit diagnostic for the private test process. Sample one frame after
// creation or resize, never during steady-state presentation. Only the two
// app-owned GPU images are accessible here. There is no desktop capture.
#ifndef ZORN_WSI_REPLAY
static VkResult sampleWindowPair(Backend *b, Target *t, ID3D11Texture2D *buffer) {
    char option[2]{};
    if (GetEnvironmentVariableA("ZORN_VK_WINDOW_PROBE", option, sizeof option) != 1 ||
        option[0] != '1') return VK_SUCCESS;
    constexpr unsigned cols = 32, rows = 24;
    auto d = imageDesc(*t);
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    Com<ID3D11Texture2D> stage[2];
    for (auto &s : stage) {
        if (&s == &stage[1]) d.Width = t->width;
        HRESULT hr = b->device->CreateTexture2D(&d, nullptr, &s.ptr);
        if (hr != S_OK || !s) return b->fail(hr, VK_ERROR_OUT_OF_DEVICE_MEMORY);
    }
    // Both reads refer to the same submitted frame. Do not interpose a
    // diagnostic barrier between the draw and the regular presentation copy.
    b->dc->CopyResource(stage[0].ptr, t->image.ptr);
    b->dc->CopyResource(stage[1].ptr, buffer);
    b->issued += 2;
    const VkResult rc = confirm(b, nullptr, nullptr);
    if (rc != VK_SUCCESS) return rc;
    for (unsigned side = 0; side < 2; ++side) {
        D3D11_MAPPED_SUBRESOURCE map{};
        HRESULT hr = b->dc->Map(stage[side].ptr, 0, D3D11_MAP_READ, 0, &map);
        if (hr != S_OK) return b->fail(hr, VK_ERROR_DEVICE_LOST);
        if (!map.pData || map.RowPitch < (side ? t->width : flipWidth(t->width)) * 4) {
            b->dc->Unmap(stage[side].ptr, 0);
            return b->status = VK_ERROR_DEVICE_LOST;
        }
        constexpr char digits[] = "0123456789abcdef";
        char rgb[cols * rows * 6 + 1];
        unsigned n = 0;
        for (unsigned j = 0; j < rows; ++j) {
            const unsigned y = (2*j+1) * t->height / (2*rows);
            auto row = static_cast<const unsigned char *>(map.pData) + size_t(map.RowPitch) * y;
            for (unsigned i = 0; i < cols; ++i) {
                const unsigned x = (2*i+1) * t->width / (2*cols);
                for (unsigned k = 0; k < 3; ++k) {
                    unsigned ch = row[4*x+k];
                    rgb[n++] = digits[ch >> 4];
                    rgb[n++] = digits[ch & 15];
                }
            }
        }
        rgb[n] = 0;
        b->dc->Unmap(stage[side].ptr, 0);
        std::fprintf(stderr, "icd.grid side=%s size=%ux%u pitch=%u viewport=%u,%u,%u,%u rgb=%s\n",
                     side ? "back" : "source", t->width, t->height, map.RowPitch,
                     unsigned(t->viewport.x), unsigned(t->viewport.y),
                     unsigned(t->viewport.width), unsigned(t->viewport.height), rgb);
        std::fflush(stderr);
    }
    return b->health();
}
#endif
