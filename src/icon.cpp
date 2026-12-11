// The station's icon on the wheel: a 256x256 RGBA texture of the title's own kind, filled through the title's lock /
// unlock (VODKA uploads a texture at its Unmap), registered in the title's texture dictionary store under our own
// dictionary, the way the title registers its QR code texture. The station info lookup then names it.
// Addresses are of the 1.0.2.1 build only (checked by its stamp): elsewhere the icon stays empty.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <wincodec.h>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>
#include "icon.h"
#include "log.h"

namespace
{
    const int Size = 256;
    uint8_t* g_base;
    void* g_tex;
    std::atomic<bool> g_ready{false};
    std::mutex g_lock;
    std::vector<uint8_t> g_pending;            // RGBA, Size*Size*4, waiting for a title thread
    std::atomic<bool> g_hasPending{false};

    template <class F> F At(uintptr_t rva) { return (F)(g_base + rva); }

    bool Upload(const uint8_t* rgba)
    {
        alignas(16) uint8_t lock[64] = {};
        *(void**)(lock + 0x30) = g_tex;
        *(uint32_t*)(lock + 0x38) = 0;
        lock[0x3C] = 2;                         // write
        auto texLock = At<bool(__fastcall*)(void*)>(0x5121690);
        auto texUnlock = At<void(__fastcall*)(void*)>(0x4E8ABE0);
        if (!texLock(lock)) return false;
        uint8_t* dst = *(uint8_t**)lock;
        uint32_t pitch = *(uint32_t*)(lock + 8);
        if (dst && pitch >= Size * 4)
            for (int y = 0; y < Size; y++) memcpy(dst + (size_t)y * pitch, rgba + (size_t)y * Size * 4, Size * 4);
        texUnlock(lock);
        return dst != nullptr;
    }
}

namespace icon
{
    const uint64_t Txd = 0x8FAEBC7D701390E4ull;  // h64("spotify_radio_txd")
    const uint32_t Tex = 0x643C5E8Au;            // joaat("spotify_logo")

    bool Ready() { return g_ready; }

    // the Spotify mark, drawn: a green disc with three curved black bars (4x4 supersampled edges)
    std::vector<uint8_t> Logo()
    {
        std::vector<uint8_t> px((size_t)Size * Size * 4);
        const float cx = 128, cy = 128, r = 122, ax = 128, ay = 330;
        const float R[3] = { 245, 203, 166 }, T[3] = { 14, 12, 10 }, W[3] = { 80, 68, 54 };
        for (int y = 0; y < Size; y++)
            for (int x = 0; x < Size; x++) {
                float disc = 0, bar = 0;
                for (int sy = 0; sy < 4; sy++)
                    for (int sx = 0; sx < 4; sx++) {
                        float fx = x + (sx + 0.5f) / 4, fy = y + (sy + 0.5f) / 4;
                        if ((fx - cx) * (fx - cx) + (fy - cy) * (fy - cy) > r * r) continue;
                        disc += 1;
                        float d = sqrtf((fx - ax) * (fx - ax) + (fy - ay) * (fy - ay));
                        for (int k = 0; k < 3; k++) {
                            float ex = fabsf(fx - ax);
                            if (fabsf(d - R[k]) <= T[k] && ex <= W[k]) { bar += 1; break; }
                            // round ends
                            float yk = ay - sqrtf(std::max(0.0f, R[k] * R[k] - W[k] * W[k]));
                            float ex2 = fx - (fx < ax ? ax - W[k] : ax + W[k]), ey2 = fy - yk;
                            if (ex > W[k] && ex2 * ex2 + ey2 * ey2 <= T[k] * T[k]) { bar += 1; break; }
                        }
                    }
                float a = disc / 16, b = bar / 16;
                float g = a - b;                       // green part
                uint8_t* p = &px[((size_t)y * Size + x) * 4];
                // premultiplied: black bars, green disc
                p[0] = (uint8_t)(30 * g + 0.5f); p[1] = (uint8_t)(215 * g + 0.5f); p[2] = (uint8_t)(96 * g + 0.5f);
                p[3] = (uint8_t)(255 * a + 0.5f);
            }
        return px;
    }

    // an encoded picture (JPEG/PNG...) -> Size x Size RGBA, cropped to a square. COM must be initialised.
    bool Decode(const uint8_t* data, size_t n, std::vector<uint8_t>& out)
    {
        IWICImagingFactory* f = nullptr; IWICStream* s = nullptr; IWICBitmapDecoder* d = nullptr;
        IWICBitmapFrameDecode* fr = nullptr; IWICBitmapClipper* clip = nullptr; IWICBitmapScaler* sc = nullptr;
        IWICFormatConverter* cv = nullptr;
        bool ok = false;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) &&
            SUCCEEDED(f->CreateStream(&s)) && SUCCEEDED(s->InitializeFromMemory((BYTE*)data, (DWORD)n)) &&
            SUCCEEDED(f->CreateDecoderFromStream(s, nullptr, WICDecodeMetadataCacheOnDemand, &d)) &&
            SUCCEEDED(d->GetFrame(0, &fr))) {
            UINT w = 0, h = 0; fr->GetSize(&w, &h);
            UINT side = std::min(w, h);
            WICRect rc = { (INT)(w - side) / 2, (INT)(h - side) / 2, (INT)side, (INT)side };
            if (side > 0 && SUCCEEDED(f->CreateBitmapClipper(&clip)) && SUCCEEDED(clip->Initialize(fr, &rc)) &&
                SUCCEEDED(f->CreateBitmapScaler(&sc)) && SUCCEEDED(sc->Initialize(clip, Size, Size, WICBitmapInterpolationModeFant)) &&
                SUCCEEDED(f->CreateFormatConverter(&cv)) &&
                SUCCEEDED(cv->Initialize(sc, GUID_WICPixelFormat32bppPRGBA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
                out.resize((size_t)Size * Size * 4);
                ok = SUCCEEDED(cv->CopyPixels(nullptr, Size * 4, (UINT)out.size(), out.data()));
            }
        }
        if (cv) cv->Release(); if (sc) sc->Release(); if (clip) clip->Release(); if (fr) fr->Release();
        if (d) d->Release(); if (s) s->Release(); if (f) f->Release();
        return ok;
    }

    void Set(std::vector<uint8_t> rgba)
    {
        if (rgba.size() != (size_t)Size * Size * 4) return;
        std::lock_guard<std::mutex> lk(g_lock);
        g_pending = std::move(rgba);
        g_hasPending = true;
    }

    // on a title thread: a new picture waiting goes into the texture
    void Pump()
    {
        if (!g_ready || !g_hasPending) return;
        std::vector<uint8_t> px;
        { std::lock_guard<std::mutex> lk(g_lock); px.swap(g_pending); g_hasPending = false; }
        if (!Upload(px.data())) Log("icon: the picture could not be written (texture lock failed)");
    }

    // once, on the title's init thread (the station list loader)
    bool Create(uint8_t* base, uint32_t stamp)
    {
        if (stamp != 0x6AF783D4u) { Log("icon: another build (0x%08x), no icon", stamp); return false; }
        g_base = base;
        // already there (a second init)?
        uint8_t* store = base + 0xAB42E88;
        uint32_t buckets = *(uint32_t*)(base + 0xAB42F20);
        uint32_t* heads = *(uint32_t**)(base + 0xAB42F18);
        uint8_t* entries = *(uint8_t**)(base + 0xAB42F08);
        if (buckets && heads && entries)
            for (uint32_t i = heads[Txd % buckets]; i != 0xFFFFFFFFu; i = *(uint32_t*)(entries + (size_t)i * 16 + 0xC))
                if (*(uint64_t*)(entries + (size_t)i * 16) == Txd) { Log("icon: the dictionary is already registered"); return false; }

        // the texture: 256x256 RGBA8, linear, sampled, CPU-filled
        uint8_t desc[14] = {};
        *(uint16_t*)(desc + 0) = Size; *(uint16_t*)(desc + 2) = Size; *(uint16_t*)(desc + 4) = 1;
        desc[6] = 1; desc[7] = 0x1C; desc[8] = 0; desc[0xA] = 1;
        alignas(16) uint8_t clear[16] = {};
        // every argument 64-bit: the title reads the stack ones (5th on) as whole 8-byte slots, and an int there leaves
        // stale upper bytes (that crashed: a non-zero "placement" takes the caller-memory path)
        using CreateFn = void*(__fastcall*)(uint64_t, const uint8_t*, uint64_t, uint64_t, void*, uint64_t, uint64_t, const void*, const uint32_t*, void*);
        g_tex = At<CreateFn>(0x5204E60)(0, desc, 2, 2, nullptr, 8, 1, clear, nullptr, nullptr);
        if (!g_tex) { Log("icon: texture creation failed"); return false; }
        uint8_t* t = (uint8_t*)g_tex;
        uint16_t mem = *(uint16_t*)(t + 0x10); uint64_t gpu = *(uint64_t*)(t + 0x18);
        Log("icon: texture %p (%ux%u, mem 0x%04x, gpu 0x%016llx)", t, *(uint16_t*)(t + 0x38), *(uint16_t*)(t + 0x3A), mem,
            (unsigned long long)gpu);
        if ((mem & 0x1F80) != 0x980 || (gpu >> 62 & 1)) { Log("icon: not a plain texture, not used"); g_tex = nullptr; return false; }
        std::vector<uint8_t> logo = Logo();
        if (!Upload(logo.data())) { Log("icon: the first picture could not be written"); g_tex = nullptr; return false; }

        // its dictionary, registered like the title's QR code one
        auto alloc = At<void*(__fastcall*)(size_t)>(0x4F97130);
        uint8_t* dict = (uint8_t*)alloc(0x40);
        if (!dict) return false;
        memset(dict, 0, 0x40);
        At<void(__fastcall*)(void*)>(0x4DA6330)(dict);
        *(uint64_t*)dict = (uint64_t)(base + 0x6623780);
        *(uint64_t*)(dict + 0x10) = 0; *(uint32_t*)(dict + 0x18) = 1; *(uint64_t*)(dict + 0x20) = 0; *(uint32_t*)(dict + 0x28) = 0;
        *(uint64_t*)(dict + 0x30) = 0; *(uint32_t*)(dict + 0x38) = 0;
        *(void**)(dict + 0x20) = At<void*(__fastcall*)(size_t, size_t)>(0x4D9C140)(4, 4);
        *(uint16_t*)(dict + 0x2A) = 1;
        if (*(uint16_t*)(dict + 0x3A) == 0) At<void(__fastcall*)(void*, int, uint16_t)>(0x1F6F1C0)(dict + 0x30, 1, *(uint16_t*)(dict + 0x38));
        if (!At<bool(__fastcall*)(void*, uint32_t, void*)>(0x5C061F0)(dict, Tex, g_tex)) { Log("icon: adding the texture failed"); return false; }
        uint32_t slot = 0xFFFFFFFFu;
        using SlotFn = void(__fastcall*)(void*, uint32_t*, int, uint64_t);
        (*(SlotFn**)store)[0xE0 / 8](store, &slot, 0, Txd);
        if (slot == 0xFFFFFFFFu) { Log("icon: no dictionary slot"); return false; }
        void** entry = At<void**(__fastcall*)(void*, uint32_t)>(0x3B530)(store, slot);
        if (!entry) { Log("icon: no slot entry"); return false; }
        *entry = dict;
        uint32_t ref = 0;
        At<void(__fastcall*)(uint32_t, uint32_t*, uint32_t)>(0x4D9EDB0)(*(uint32_t*)(base + 0xAB42E90), &ref, slot);
        At<void(__fastcall*)(uint32_t)>(0x5A92000)(ref);
        g_ready = true;
        Log("icon: registered (slot 0x%08x)", slot);
        return true;
    }
}
