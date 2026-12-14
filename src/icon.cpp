// The station's icon on the wheel, the way c4k3ss's GTA-VI-Spotify-Radio (MIT) does it: our station's info row names
// the icon of a station that is not on the wheel ("The Vault"); once the wheel has streamed that icon in, its texture
// slot gets a texture of ours, made with the title's texture factory over a buffer of ours holding linear 256x256
// RGBA8 pixels (VODKA reads them when the texture's view is made). Each album cover gets its own texture, and the
// shown texture's view is pointed at the cover's descriptor record. Addresses are of the 1.0.2.1 build only.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <wincodec.h>
#include <intrin.h>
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
    const size_t Pixels = (size_t)Size * Size * 4;
    const uintptr_t FnTlsInit = 0x55DB994, GTlsIndex = 0x6E08B2C, FnCreate = 0x5204E60, GSlots = 0x9C3E108, FnLookup = 0x4F66960;
    const uint8_t Desc[16] = { 0x00, 0x01, 0x00, 0x01, 0x01, 0x00, 0x01, 0x1C, 0x00, 0x00, 0x01, 0x00, 0x40, 0x00, 0x00, 0x00 };
    const size_t Spare = 256;                  // every buffer handed to the title: room past what it is known to use

    uint8_t* g_base;
    std::atomic<bool> g_on{false};
    uint8_t* g_iconBuf;                        // the logo's pixels
    uintptr_t g_iconTex, g_iconRecord, g_shownTex, g_slotEntry, g_oldTex;
    std::vector<uintptr_t> g_ours;

    struct Cover { uint64_t hash; uint8_t* buf; uintptr_t tex; uint64_t used; };
    std::vector<Cover> g_covers;
    const size_t MaxCovers = 32;
    uint64_t g_uses;
    std::mutex g_lock;
    bool g_want; bool g_wantLogo; uint64_t g_wantHash; std::vector<uint8_t> g_wantPx;
    DWORD g_lastArt;

    uint64_t Q(uintptr_t a) { uint64_t v; memcpy(&v, (void*)a, 8); return v; }
    bool Ours(uintptr_t t) { for (auto x : g_ours) if (x == t) return true; return false; }

    void TlsReady()
    {
        static thread_local bool done;
        if (done) return;
        done = true;
        uintptr_t array = __readgsqword(0x58);
        uint32_t idx = *(uint32_t*)(g_base + GTlsIndex);
        uintptr_t block = Q(array + 8ull * idx);
        if (!block || *(uint8_t*)(block + 8) == 0) {
            auto init = (uintptr_t(__fastcall*)())(g_base + FnTlsInit);
            uintptr_t b = init();
            Log("icon: title TLS block made for our thread (%p)", (void*)b);
        }
    }

    uintptr_t VaultEntry()
    {
        auto lookup = (uintptr_t(__fastcall*)(uint64_t))(g_base + FnLookup);
        uintptr_t slot = lookup(icon::VaultKey);
        if (!slot) return 0;
        uint64_t idx = Q(slot) >> 48;
        uintptr_t slots = Q((uintptr_t)(g_base + GSlots));
        if (!idx || !slots) return 0;
        uintptr_t e = slots + 16 * idx;
        return Q(e) ? e : 0;
    }

    uintptr_t CreateOver(uint8_t* buf)
    {
        alignas(16) uint8_t desc[Spare] = {}, placement[Spare] = {}, clear[Spare] = {};
        memcpy(desc, Desc, sizeof Desc);
        uint64_t p = (uint64_t)buf, n = Pixels;
        memcpy(placement + 0x10, &p, 8); memcpy(placement + 0x18, &n, 8);
        using CreateFn = uint64_t(__fastcall*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
        uint64_t t = ((CreateFn)(g_base + FnCreate))(icon::VaultKey, (uint64_t)desc, 1, 2, (uint64_t)placement, 8, 0, (uint64_t)clear, 0, 0);
        if (t) g_ours.push_back((uintptr_t)t);
        return (uintptr_t)t;
    }

    uintptr_t ViewRecord(uintptr_t tex)
    {
        if (!tex) return 0;
        uintptr_t view = Q(tex + 0x28);
        return view ? Q(view + 0x18) : 0;
    }

    bool Retarget(uintptr_t view, uintptr_t record)
    {
        if (!view || !record || Q(view + 0x18) == record) return false;
        memcpy((void*)(view + 0x18), &record, 8);
        return true;
    }

    // a waiting cover (or the logo again) becomes the shown texture
    void Art()
    {
        std::lock_guard<std::mutex> lk(g_lock);
        if (!g_want || GetTickCount() - g_lastArt < 250) return;
        g_want = false;
        g_lastArt = GetTickCount();
        if (g_wantLogo) { g_shownTex = g_iconTex; Log("icon: the Spotify logo"); return; }
        uint64_t now = ++g_uses;
        for (auto& c : g_covers)
            if (c.tex && c.hash == g_wantHash) { c.used = now; g_shownTex = c.tex; Log("icon: cover (kept)"); return; }
        size_t slot;
        if (g_covers.size() < MaxCovers) {
            uint8_t* buf = (uint8_t*)VirtualAlloc(nullptr, 0x40000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
            if (!buf) return;
            g_covers.push_back({ 0, buf, 0, 0 });
            slot = g_covers.size() - 1;
        } else {
            slot = SIZE_MAX; uint64_t best = UINT64_MAX;
            for (size_t i = 0; i < g_covers.size(); i++)
                if (g_covers[i].tex != g_shownTex && g_covers[i].used < best) { best = g_covers[i].used; slot = i; }
            if (slot == SIZE_MAX) return;
        }
        Cover& c = g_covers[slot];
        c.hash = 0; c.tex = 0;
        memcpy(c.buf, g_wantPx.data(), Pixels);
        uintptr_t t = CreateOver(c.buf);
        if (!t || !ViewRecord(t)) { Log("icon: the cover's texture is not ready"); return; }
        c = { g_wantHash, c.buf, t, now };
        g_shownTex = t;
        Log("icon: cover -> texture %p", (void*)t);
    }
}

namespace icon
{
    const uint64_t VaultKey = 0x718DC4E912037335ull;

    bool Ready() { return g_on; }

    std::vector<uint8_t> Logo()
    {
        std::vector<uint8_t> px(Pixels);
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
                            float yk = ay - sqrtf(std::max(0.0f, R[k] * R[k] - W[k] * W[k]));
                            float ex2 = fx - (fx < ax ? ax - W[k] : ax + W[k]), ey2 = fy - yk;
                            if (ex > W[k] && ex2 * ex2 + ey2 * ey2 <= T[k] * T[k]) { bar += 1; break; }
                        }
                    }
                float a = disc / 16, g = a - bar / 16;
                uint8_t* p = &px[((size_t)y * Size + x) * 4];
                p[0] = (uint8_t)(30 * g + 0.5f); p[1] = (uint8_t)(215 * g + 0.5f); p[2] = (uint8_t)(96 * g + 0.5f);
                p[3] = (uint8_t)(255 * a + 0.5f);
            }
        return px;
    }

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
                out.resize(Pixels);
                ok = SUCCEEDED(cv->CopyPixels(nullptr, Size * 4, (UINT)out.size(), out.data()));
            }
        }
        if (cv) cv->Release(); if (sc) sc->Release(); if (clip) clip->Release(); if (fr) fr->Release();
        if (d) d->Release(); if (s) s->Release(); if (f) f->Release();
        return ok;
    }

    void Set(std::vector<uint8_t> rgba, bool logo)
    {
        if (!logo && rgba.size() != Pixels) return;
        uint64_t h = 1469598103934665603ull;                       // FNV-1a of the pixels
        for (size_t i = 0; i < rgba.size(); i += 61) { h ^= rgba[i]; h *= 1099511628211ull; }
        std::lock_guard<std::mutex> lk(g_lock);
        g_want = true; g_wantLogo = logo; g_wantHash = h; g_wantPx = std::move(rgba);
    }

    bool Start(uint8_t* base, uint32_t stamp)
    {
        if (stamp != 0x6AF783D4u) { Log("icon: another build (0x%08x), no icon", stamp); return false; }
        g_base = base;
        g_iconBuf = (uint8_t*)VirtualAlloc(nullptr, 0x40000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!g_iconBuf) return false;
        auto logo = Logo();
        memcpy(g_iconBuf, logo.data(), Pixels);
        g_on = true;
        Log("icon: waiting for the wheel to load the donor icon");
        return true;
    }

    // a few times a second, on our watch thread: keep our texture in the donor icon's slot
    void Keep()
    {
        if (!g_on) return;
        TlsReady();
        // A save load tears the world down: the donor's dictionary is released, and our textures, made under its
        // key, may go with it. Once the slot is gone we forget them all and make new ones. And a slot that just
        // appeared is left alone until it has held the same texture for a while: the title's mip streaming still
        // has work queued on the donor's texture right after it streams in, and that work crashed the title when
        // it found ours in the slot instead.
        static uintptr_t seenEntry, seenTex;
        static DWORD seenSince;
        uintptr_t e = VaultEntry();
        if (!e) {
            if (g_slotEntry || g_iconTex) {
                g_slotEntry = 0; g_iconTex = g_iconRecord = g_shownTex = g_oldTex = 0;
                g_ours.clear();
                std::lock_guard<std::mutex> lk(g_lock);
                for (auto& c : g_covers) { c.tex = 0; c.hash = 0; }
                g_want = !g_wantPx.empty() || g_wantLogo;
                Log("icon: the donor icon's slot was released; our textures are dropped");
            }
            seenEntry = 0;
            return;
        }
        uintptr_t cur = Q(e);
        if (!Ours(cur)) {
            if (e != seenEntry || cur != seenTex) { seenEntry = e; seenTex = cur; seenSince = GetTickCount(); return; }
            if (GetTickCount() - seenSince < 4000) return;
        }
        if (!g_iconTex) {
            uintptr_t t = CreateOver(g_iconBuf);
            uintptr_t rec = ViewRecord(t);
            if (!t || !rec) { Log("icon: texture %p / view not made; icon off", (void*)t); g_on = false; return; }
            g_iconTex = t; g_iconRecord = rec; g_shownTex = t;
            g_lastArt = GetTickCount();
            Log("icon: the wheel loaded the donor icon; texture %p made", (void*)t);
        }
        Art();
        uintptr_t content = g_shownTex;
        uintptr_t rec = content == g_iconTex ? g_iconRecord : ViewRecord(content);
        if (Retarget(Q(g_iconTex + 0x28), rec)) Log("icon: view -> %s", content == g_iconTex ? "logo" : "cover");
        cur = Q(e);
        if (e != g_slotEntry || cur != g_iconTex) {
            if (cur != g_iconTex && !Ours(cur)) g_oldTex = cur;
            g_slotEntry = e;
            memcpy((void*)e, &g_iconTex, 8);
            Log("icon: slot %p: texture %p -> ours", (void*)e, (void*)cur);
        }
    }
}
