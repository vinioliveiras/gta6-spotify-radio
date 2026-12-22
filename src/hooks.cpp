// The station in the title: a new radio station appended to its list (a copy of the first station's settings with our
// own name hash, unlocked), its sound replaced at the mixer by ours, and its now-playing text answered from Spotify.
// Title functions and globals are found by byte signatures (sigs.h, made from the 1.0.2.1 build
// with a disassembly script), so other builds are tried too; whatever is not found is left off, never guessed.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <objbase.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>
#include "hooks.h"
#include "radio.h"
#include "log.h"
#include "sigs.h"
#include "wzspot.h"
#include "icon.h"

namespace
{
    // station object / settings / radio entity / submix fields (1.0.2.1)
    const size_t StSettings = 0x360, StSlot = 0x61C, StSize = 0x660;
    const size_t RdArray = 0x40, RdCount = 0x840, RdCap = 0x100;
    const size_t SetFlags = 1, SetHash = 8, SetTracks = 0x3C, SetTrackBase = 0x40, SetTrack = 0xC;
    const size_t SmxArray = 0x18, SmxStride = 0x820, SmxBufs = 0x670, SmxChannels = 0x7D0, Block = 256;

    uint8_t* g_base;
    uint8_t* g_text; size_t g_textSize;
    void* g_station;                       // ours, once appended
    std::atomic<int> g_injected{0};
    uint32_t g_hash, g_srcHash, g_stamp;
    std::wstring g_dir;

    // found in the title
    uint8_t** g_radioPtr;                  // &audRadioAudioEntity*
    uint8_t** g_mixerPtr;                  // &mixer*
    uint16_t* g_radioS;                    // Radio_S_%d submix ids by slot
    using AllocFn = void*(__fastcall*)(size_t);
    using CtorFn = void*(__fastcall*)(void*, void*);
    using TrackOfFn = void*(__fastcall*)(void*);
    AllocFn g_alloc; CtorFn g_ctor; TrackOfFn g_trackOf;

    using AddListFn = void(__fastcall*)(void*, void*);
    using PullFn = void(__fastcall*)(void*);
    using TextFn = void(__fastcall*)(uint32_t*, void*);
    using FindFn = void*(__fastcall*)(uint64_t*, uint32_t, uint8_t, uint64_t*);
    using IconFn = void*(__fastcall*)(void*, uint32_t, uint64_t, uint32_t, float*);
    AddListFn g_origAddList; PullFn g_origPull; TextFn g_origSong, g_origArtist; FindFn g_origFind; IconFn g_origIcon;

    uint32_t Joaat(const char* s)
    {
        uint32_t h = 0;
        for (; *s; s++) {
            char c = *s; if (c >= 'A' && c <= 'Z') c += 32;
            h += (uint8_t)c; h += h << 10; h ^= h >> 6;
        }
        h += h << 3; h ^= h >> 11; h += h << 15;
        return h;
    }

    // ------------------------------------------------------------------------------------------- signatures
    struct Pattern { std::vector<uint8_t> b; std::vector<bool> m; };
    Pattern Parse(const char* s)
    {
        Pattern p;
        while (*s) {
            if (*s == ' ') { s++; continue; }
            if (s[0] == '?') { p.b.push_back(0); p.m.push_back(false); s += s[1] == '?' ? 2 : 1; continue; }
            p.b.push_back((uint8_t)strtoul(std::string(s, 2).c_str(), nullptr, 16)); p.m.push_back(true); s += 2;
        }
        return p;
    }
    std::vector<uint8_t*> Scan(const char* sig, size_t max = 4)
    {
        Pattern p = Parse(sig);
        std::vector<uint8_t*> hits;
        size_t n = p.b.size();
        if (!n || g_textSize < n) return hits;
        // the longest fixed run anchors the search
        size_t best = 0, bestLen = 0;
        for (size_t i = 0; i < n;) {
            if (!p.m[i]) { i++; continue; }
            size_t j = i; while (j < n && p.m[j]) j++;
            if (j - i > bestLen) { best = i; bestLen = j - i; }
            i = j;
        }
        const uint8_t* anchor = p.b.data() + best;
        for (uint8_t* q = g_text + best; q + (n - best) <= g_text + g_textSize;) {
            q = (uint8_t*)memchr(q, anchor[0], (g_text + g_textSize) - q);
            if (!q || q + (n - best) > g_text + g_textSize) break;
            if (!memcmp(q, anchor, bestLen)) {
                uint8_t* s = q - best;
                bool ok = true;
                for (size_t k = 0; k < n && ok; k++) if (p.m[k] && s[k] != p.b[k]) ok = false;
                if (ok) { hits.push_back(s); if (hits.size() > max) break; }
            }
            q++;
        }
        return hits;
    }
    uint8_t* Target(uint8_t* fn, const SigOp& op)     // a rip-relative operand's target / a call's destination
    {
        int32_t d; memcpy(&d, fn + op.insn + op.field, 4);
        return fn + op.insn + op.len + d;
    }
    int32_t Field(uint8_t* fn, const SigOp& op) { int32_t d; memcpy(&d, fn + op.insn + op.field, 4); return d; }
    uint8_t* One(const char* name, const char* sig)
    {
        auto h = Scan(sig);
        if (h.size() != 1) { Log("sig %s: %zu matches, left off", name, h.size()); return nullptr; }
        return h[0];
    }

    // ------------------------------------------------------------------------------------------- detours
    uint8_t* g_near; size_t g_nearUsed;
    uint8_t* NearAlloc(size_t n)
    {
        if (!g_near) {
            SYSTEM_INFO si; GetSystemInfo(&si);
            uintptr_t gran = si.dwAllocationGranularity;
            for (uintptr_t a = ((uintptr_t)g_base - gran) & ~(gran - 1); a > (uintptr_t)g_base - 0x70000000u; a -= gran) {
                g_near = (uint8_t*)VirtualAlloc((void*)a, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
                if (g_near) break;
            }
            if (!g_near) return nullptr;
        }
        if (g_nearUsed + n > 0x1000) return nullptr;
        uint8_t* p = g_near + g_nearUsed; g_nearUsed += (n + 15) & ~15;
        return p;
    }
    void AbsJmp(uint8_t* at, void* to)
    {
        at[0] = 0xFF; at[1] = 0x25; memset(at + 2, 0, 4);
        uint64_t t = (uint64_t)to; memcpy(at + 6, &t, 8);
    }
    // `entry`: whole instructions with no relative operands, moved to the trampoline as they are
    void* Detour(uint8_t* t, const uint8_t* entry, size_t n, void* fn, const char* name)
    {
        if (!t) return nullptr;
        if (memcmp(t, entry, n)) { Log("hook %s: its first instructions differ, not hooked", name); return nullptr; }
        uint8_t* relay = NearAlloc(14);
        uint8_t* tramp = NearAlloc(n + 14);
        if (!relay || !tramp) { Log("hook %s: no memory near the image", name); return nullptr; }
        AbsJmp(relay, fn);
        memcpy(tramp, t, n); AbsJmp(tramp + n, t + n);
        DWORD old;
        if (!VirtualProtect(t, n, PAGE_EXECUTE_READWRITE, &old)) { Log("hook %s: VirtualProtect %lu", name, GetLastError()); return nullptr; }
        int32_t rel = (int32_t)((intptr_t)relay - (intptr_t)(t + 5));
        uint8_t patch[16]; memset(patch, 0x90, sizeof patch);
        patch[0] = 0xE9; memcpy(patch + 1, &rel, 4);
        memcpy(t, patch, n);
        VirtualProtect(t, n, old, &old);
        FlushInstructionCache(GetCurrentProcess(), t, n);
        Log("hook %s at +0x%llx", name, (unsigned long long)(t - g_base));
        return tramp;
    }
    const uint8_t Push3a[] = { 0x41, 0x57, 0x41, 0x56, 0x41, 0x55 };                 // push r15; push r14; push r13
    const uint8_t EntryPull[] = { 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28 };  // push x4; sub rsp,0x28
    const uint8_t EntryText[] = { 0x56, 0x57, 0x48, 0x83, 0xEC, 0x38 };              // push rsi; push rdi; sub rsp,0x38
    const uint8_t EntryIcon[] = { 0x41, 0x56, 0x56, 0x57, 0x55, 0x53 };              // push r14, rsi, rdi, rbp, rbx

    // ------------------------------------------------------------------------------------------- the station
    void AddStation(uint8_t* radio)
    {
        int count = *(int*)(radio + RdCount);
        void** arr = (void**)(radio + RdArray);
        if (count <= 0 || count >= (int)RdCap) { Log("station: list has %d stations, nothing added", count); return; }
        uint8_t* src = (uint8_t*)arr[0];
        uint8_t* set = *(uint8_t**)(src + StSettings);
        uint32_t tracks; memcpy(&tracks, set + SetTracks, 4);
        if (tracks > 256) { Log("station: the source has %u track lists (unexpected), nothing added", tracks); return; }
        size_t size = SetTrackBase + SetTrack * tracks;
        uint8_t* copy = (uint8_t*)VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (!copy) return;
        memcpy(copy, set, size);
        uint32_t flags;
        memcpy(&g_srcHash, set + SetHash, 4);
        memcpy(copy + SetHash, &g_hash, 4);
        memcpy(&flags, copy + SetFlags, 4);
        flags &= ~0x3Cu;                    // unlocked, not hidden
        memcpy(copy + SetFlags, &flags, 4);
        void* st = g_alloc(StSize);
        if (!st) { Log("station: allocation failed"); return; }
        g_ctor(st, copy);
        arr[count] = st;
        *(int*)(radio + RdCount) = count + 1;
        g_station = st;
        Log("station: added 0x%08x (a copy of 0x%08x, %u track lists) as #%d", g_hash, g_srcHash, tracks, count);
    }

    void __fastcall HookAddList(void* radio, void* list)
    {
        g_origAddList(radio, list);
        static bool once;
        if (once) return;
        once = true;
        AddStation((uint8_t*)radio);
    }

    // ------------------------------------------------------------------------------------------- the sound
    // places (nightclubs, bars): the game's stations that get Spotify too ([places]), found by the Watch thread
    const int MaxClubs = 256;
    std::atomic<uint8_t*> g_club[MaxClubs];
    std::atomic<bool> g_spotifyPlaying{false};   // Spotify's own play state (media session): places follow it
    std::atomic<int> g_clubCount{0};

    int SlotOf(uint8_t* st) { return st ? *(volatile int*)(st + StSlot) : -1; }

    std::atomic<long long> g_hookUs{0}, g_hookMaxUs{0}, g_hookBlocks{0};   // our work on the title's audio thread

    void PullWork(void* submix);
    void __fastcall HookPull(void* submix)
    {
        g_origPull(submix);
        LARGE_INTEGER a, b; QueryPerformanceCounter(&a);
        PullWork(submix);
        QueryPerformanceCounter(&b);
        static LARGE_INTEGER f; if (!f.QuadPart) QueryPerformanceFrequency(&f);
        long long us = (b.QuadPart - a.QuadPart) * 1000000 / f.QuadPart;
        { g_hookUs += us; g_hookBlocks++; long long m = g_hookMaxUs; while (us > m && !g_hookMaxUs.compare_exchange_weak(m, us)); }
    }

    void PullWork(void* submix)
    {
        if (!g_radioS || !g_mixerPtr) return;
        uint8_t* mixer = *g_mixerPtr;
        if (!mixer) return;
        uint8_t* arr = *(uint8_t**)(mixer + SmxArray);
        intptr_t off = (uint8_t*)submix - arr;
        if (!arr || off < 0 || off % SmxStride) return;
        size_t id = (size_t)off / SmxStride;
        int slot = -1;
        for (int s = 0; s < 8; s++) if (g_radioS[s] == id) { slot = s; break; }
        if (slot < 0) return;
        // whose sound this Radio_S is: our station (the car's, with the rattle), or a place's station
        int ourSlot = SlotOf((uint8_t*)g_station);
        bool car = ourSlot == slot;
        // places: how much of Spotify is mixed over the game's music in this slot (0..1), moved a little each block so
        // the music crosses over instead of cutting
        static float fade[8];
        float mix = 1;
        if (!car) {
            bool club = false;
            if (radio::ClubsOn()) {
                int n = g_clubCount.load();
                for (int i = 0; i < n && !club; i++) club = SlotOf(g_club[i].load()) == slot;
            }
            if (!club) { fade[slot] = 0; return; }
            // places keep the game's music while Spotify is paused, and while our station plays (a car's radio on
            // Spotify passing a nightclub would play the same song twice, an echo)
            float want = (g_spotifyPlaying && ourSlot < 0) ? 1.f : 0.f;
            float secs = radio::PlacesFade();
            float step = secs > 0 ? (float)Block / (48000.f * secs) : 1.f;
            float& f = fade[slot];
            f = f < want ? (std::min)(want, f + step) : (std::max)(want, f - step);
            if (f <= 0) return;
            mix = f;
        }
        float** bufs = (float**)((uint8_t*)submix + SmxBufs);
        int ch = *(int*)((uint8_t*)submix + SmxChannels);
        if (ch < 2 || !bufs[0] || !bufs[1]) return;
        // one capture block per mixer block: a new one when a slot comes round again, or after a pause
        static uint8_t served;
        static LARGE_INTEGER last, freq;
        LARGE_INTEGER now; QueryPerformanceCounter(&now);
        if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
        if ((served & (1 << slot)) || (now.QuadPart - last.QuadPart) * 1000000 / freq.QuadPart > 2500) served = 0;
        if (!served) radio::NextBlock((int)Block);
        served |= (uint8_t)(1 << slot);
        last = now;
        const float* in = radio::Block(car);
        if (mix >= 1) for (size_t i = 0; i < Block; i++) { bufs[0][i] = in[i * 2]; bufs[1][i] = in[i * 2 + 1]; }
        else {
            // equal-power crossfade between the game's music (already in the buffers) and Spotify
            float a = sinf(mix * 1.5707963f), b = cosf(mix * 1.5707963f);
            for (size_t i = 0; i < Block; i++) {
                bufs[0][i] = in[i * 2] * a + bufs[0][i] * b;
                bufs[1][i] = in[i * 2 + 1] * a + bufs[1][i] * b;
            }
        }
        if (car) { if (!g_injected.exchange(1)) Log("sound: first block written to Radio_S_%d (submix %zu, %d channels)", slot, id, ch); }
        else { static std::atomic<int> once{0}; if (!once.exchange(1)) Log("places: first block written to Radio_S_%d (submix %zu)", slot, id); }
    }

    // ------------------------------------------------------------------------------------------- now playing
    // the wheel shows a track's song / artist through text labels; ours are fresh labels for every Spotify track (the
    // UI caches a label's text), answered by a stand-in text entry
    struct FakeEntry { void** vt; const char* text; };
    struct NowSlot { uint32_t song, artist; char songText[128], artistText[128]; FakeEntry songEntry, artistEntry; };
    const int Slots = 8;
    NowSlot g_now[Slots];
    std::atomic<int> g_nowCur{-1};
    std::atomic<int> g_textAsked{0};

    void __fastcall FakeNop(void*) {}
    bool __fastcall FakeFill(FakeEntry* self, uint8_t, uint8_t* out) { *(const char**)(out + 0x18) = self->text; return true; }
    uint64_t __fastcall FakeZero(void*) { return 0; }
    void* g_fakeVt[12] = { (void*)FakeNop, (void*)FakeFill, (void*)FakeZero, (void*)FakeZero, (void*)FakeZero, (void*)FakeZero,
                           (void*)FakeZero, (void*)FakeZero, (void*)FakeZero, (void*)FakeZero, (void*)FakeZero, (void*)FakeZero };

    // the station's own name on the wheel. The wheel reads a name's text as the title's own entries do: entries are
    // 16 bytes (vtable, text) in a row, and a text's length runs to the next entry's text. So ours is a real-looking
    // pair, with the vtable of the source station's name entry
    uint32_t g_nameLabel;
    std::atomic<uint32_t> g_srcDisplay{0};
    const char g_nameText[] = "Spotify";
    FakeEntry g_nameEntry[2] = { { g_fakeVt, g_nameText }, { g_fakeVt, g_nameText + sizeof g_nameText } };

    // UTF-8 for the wheel: no '~' (markup), at most `cap` bytes, cut on a character boundary
    void Clean(char* dst, size_t cap, const char* src)
    {
        size_t n = 0;
        for (const char* s = src; *s && n + 1 < cap; s++) {
            if (*s == '~') continue;
            dst[n++] = *s;
        }
        while (n > 0 && ((uint8_t)dst[n - 1] & 0xC0) == 0x80) n--;               // a cut sequence's tail
        if (n > 0 && ((uint8_t)dst[n - 1] & 0xC0) == 0xC0) n--;                  // its lead
        dst[n] = 0;
    }

    void SetNow(const char* song, const char* artist)
    {
        static int serial;
        int k = (g_nowCur.load() + 1 + Slots) % Slots;
        NowSlot& s = g_now[k];
        serial++;
        char name[64];
        snprintf(name, sizeof name, "spotify_np_song_%d", serial); s.song = Joaat(name);
        snprintf(name, sizeof name, "spotify_np_artist_%d", serial); s.artist = Joaat(name);
        Clean(s.songText, sizeof s.songText, song);
        Clean(s.artistText, sizeof s.artistText, artist);
        s.songEntry = { g_fakeVt, s.songText };
        s.artistEntry = { g_fakeVt, s.artistText };
        g_nowCur = k;
    }

    bool Ours(void* track)
    {
        if (!track || !g_station || !g_trackOf) return false;
        return track == g_trackOf(g_station);
    }

    void __fastcall HookSong(uint32_t* out, void* track)
    {
        int k = g_nowCur.load();
        if (k >= 0 && Ours(track)) { *out = g_now[k].song; if (!g_textAsked.exchange(1)) Log("text: the wheel asked for our song"); return; }
        g_origSong(out, track);
    }
    void __fastcall HookArtist(uint32_t* out, void* track)
    {
        int k = g_nowCur.load();
        if (k >= 0 && Ours(track)) { *out = g_now[k].artist; return; }
        g_origArtist(out, track);
    }
    void* __fastcall HookFind(uint64_t* table, uint32_t label, uint8_t flag, uint64_t* keyOut)
    {
        if (g_nameLabel && label == g_nameLabel) {
            static std::atomic<int> once{0};
            if (g_nameEntry[0].vt == g_fakeVt && g_srcDisplay.load()) {
                uint64_t key = 0; void** real = (void**)g_origFind(table, g_srcDisplay.load(), flag, &key);
                if (real) { g_nameEntry[0].vt = g_nameEntry[1].vt = *(void***)real; Log("text: our station's name takes the title's text entries' vtable"); }
            }
            if (!once.exchange(1)) Log("text: the wheel asked for our station's name");
            return g_nameEntry;
        }
        if (g_nowCur.load() >= 0)
            for (auto& s : g_now) {
                if (s.song && label == s.song) return &s.songEntry;
                if (s.artist && label == s.artist) return &s.artistEntry;
            }
        return g_origFind(table, label, flag, keyOut);
    }

    // ------------------------------------------------------------------------------------------- station info
    // the wheel gets a station's display name and icon (texture dictionary + texture) from a table filled from the
    // radio station data file (g_radio+0x08 entries of 0x18 bytes, u16 count at +0x10), searched by name hash. Ours is
    // not in it: the lookup is answered here instead (it replaces the title's small search function).
    struct StationInfo { uint32_t name, display; uint64_t txd; uint32_t tex; };
    std::atomic<int> g_infoAsked{0};
    void SetIcon(StationInfo* out, StationInfo* table, uint16_t count)
    {
        out->txd = 0; out->tex = 0;
        if (!icon::Ready()) return;
        out->txd = icon::VaultKey;
        for (uint16_t i = 0; table && i < count; i++)
            if (table[i].txd == icon::VaultKey) { out->tex = table[i].tex; break; }
    }
    void __fastcall InfoLookup(uint32_t hash, StationInfo* out)
    {
        uint8_t* radio = g_radioPtr ? *g_radioPtr : nullptr;
        StationInfo* table = radio ? *(StationInfo**)(radio + 8) : nullptr;
        uint16_t count = radio ? *(uint16_t*)(radio + 0x10) : 0;
        bool ours = hash == g_hash;
        for (uint16_t i = 0; table && i < count; i++)
            if (table[i].name == (ours ? g_srcHash : hash)) {
                *out = table[i];
                if (ours) { g_srcDisplay = table[i].display; out->name = g_hash; out->display = g_nameLabel; SetIcon(out, table, count); }
                if (ours && !g_infoAsked.exchange(1)) Log("info: the wheel asked for our station's name and icon");
                return;
            }
        if (ours) { out->name = g_hash; out->display = g_nameLabel; SetIcon(out, table, count); return; }
        out->display = 0xA4CB4487;                // (the title's answer for an unknown station)
    }

    // ------------------------------------------------------------------------------------------- the icon (finding it)
    // which image the wheel asks for each station is not known yet: log what it asks for (once per image), and if it
    // asks by our station's own name hash, answer with the copied station's image
    std::mutex g_iconLock;
    std::vector<uint64_t> g_iconSeen;
    void* __fastcall HookIcon(void* ctx, uint32_t use, uint64_t txd, uint32_t tex, float* rect)
    {
        void* r = g_origIcon(ctx, use, txd, tex, rect);
        bool ours = g_srcHash && tex == g_hash;
        if (ours && !r) r = g_origIcon(ctx, use, txd, g_srcHash, rect);
        {
            std::lock_guard<std::mutex> lk(g_iconLock);
            uint64_t key = txd * 1000003ull ^ tex;
            bool seen = false;
            for (uint64_t k : g_iconSeen) if (k == key) { seen = true; break; }
            if (!seen && g_iconSeen.size() < 400) {
                g_iconSeen.push_back(key);
                Log("icon: use %u txd 0x%016llx tex 0x%08x -> %s%s", use, (unsigned long long)txd, tex, r ? "found" : "MISSING",
                    ours ? " (our station: the copied station's image)" : "");
            }
        }
        return r;
    }

    DWORD WINAPI MediaWatch(LPVOID)
    {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        wzspot_media_open(L"Spotify");
        std::string lastT = "\x01", lastA;
        char t[256], a[256], al[256]; int state = 0, art = 0, lastArt = -1;
        for (;;) {
            Sleep(500);
            t[0] = a[0] = al[0] = 0;
            bool has = wzspot_media_get(t, a, al, sizeof t, &state, &art) && t[0];
            bool playing = has && state == 3;
            if (playing != g_spotifyPlaying.exchange(playing)) Log("spotify: %s", playing ? "playing" : "paused (places keep the game's music)");
            std::string T = has ? t : "Spotify", A = has ? a : "Nothing playing";
            if (has && art != lastArt) {
                lastArt = art;
                static std::vector<uint8_t> buf(4 << 20);
                char mime[64] = {};
                int n = wzspot_media_art(buf.data(), (int)buf.size(), mime, sizeof mime);
                std::vector<uint8_t> px;
                if (n > 0 && icon::Decode(buf.data(), (size_t)n, px)) { icon::Set(std::move(px), false); Log("icon: album cover (%d bytes, %s)", n, mime); }
                else { icon::Set({}, true); Log("icon: no album cover, the logo"); }
            } else if (!has && lastArt != -1) { lastArt = -1; icon::Set({}, true); }
            if (T != lastT || A != lastA) {
                lastT = T; lastA = A;
                SetNow(T.c_str(), A.c_str());
                Log("now playing: %s - %s", A.c_str(), T.c_str());
            }
        }
    }

    // ------------------------------------------------------------------------------------------- finding the title
    bool TextOf(uint8_t* b, uint8_t** text, size_t* size)
    {
        uint32_t pe; memcpy(&pe, b + 0x3C, 4);
        uint16_t nsec, opt; memcpy(&nsec, b + pe + 6, 2); memcpy(&opt, b + pe + 0x14, 2);
        uint8_t* sec = b + pe + 0x18 + opt;
        for (int i = 0; i < nsec; i++, sec += 40) {
            if (memcmp(sec, ".text", 6)) continue;
            uint32_t vs, va; memcpy(&vs, sec + 8, 4); memcpy(&va, sec + 12, 4);
            *text = b + va; *size = vs; return true;
        }
        return false;
    }

    // a big x64 PE image that is not the host itself (the title is ~180 MB; its preferred base first)
    bool IsTitle(uint8_t* b)
    {
        if (b == (uint8_t*)GetModuleHandleW(nullptr)) return false;
        MEMORY_BASIC_INFORMATION mi;
        if (!VirtualQuery(b, &mi, sizeof mi) || mi.State != MEM_COMMIT || (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
        if (b[0] != 'M' || b[1] != 'Z') return false;
        uint32_t pe; memcpy(&pe, b + 0x3C, 4);
        if (pe > 0x800 || memcmp(b + pe, "PE\0\0", 4)) return false;
        uint16_t machine; uint32_t size; memcpy(&machine, b + pe + 4, 2); memcpy(&size, b + pe + 0x50, 4);
        if (machine != 0x8664 || size < 0x4000000) return false;
        // another plugin may map a copy of the host itself (same build stamp): that is not the title
        static uint32_t hostStamp = [] {
            uint8_t* h = (uint8_t*)GetModuleHandleW(nullptr); uint32_t hp, s; memcpy(&hp, h + 0x3C, 4); memcpy(&s, h + hp + 8, 4); return s;
        }();
        uint32_t stamp; memcpy(&stamp, b + pe + 8, 4);
        return stamp != hostStamp;
    }

    uint8_t* FindTitle(bool full)
    {
        if (IsTitle((uint8_t*)0x140000000ull)) return (uint8_t*)0x140000000ull;
        if (!full) return nullptr;
        MEMORY_BASIC_INFORMATION mi;
        uint8_t* best = nullptr; uint32_t bestSize = 0;
        for (uint8_t* p = nullptr; VirtualQuery(p, &mi, sizeof mi); p = (uint8_t*)mi.BaseAddress + mi.RegionSize) {
            if (mi.State != MEM_COMMIT || mi.BaseAddress != mi.AllocationBase || mi.RegionSize < 0x1000) continue;
            if (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) continue;
            uint8_t* b = (uint8_t*)mi.BaseAddress;
            if (!IsTitle(b)) continue;
            uint32_t pe, size; memcpy(&pe, b + 0x3C, 4); memcpy(&size, b + pe + 0x50, 4);
            if (size > bestSize) { best = b; bestSize = size; }
        }
        return best;
    }

    bool InVehicle();
    uint8_t* PlayerStation();

    // the game's stations: which ones get Spotify in places ([clubs]), and (for the log) when each becomes audible
    struct Seen { uint8_t* st; uint32_t hash, flags; int slot; bool place; };
    std::vector<Seen> g_seen;
    int g_listed = -1;
    int g_genWas = -1;

    bool ScanStations()       // true when a place's station is audible
    {
        uint8_t* radio = g_radioPtr ? *g_radioPtr : nullptr;
        if (!radio) return false;
        bool audible = false;
        __try {
            int count = *(volatile int*)(radio + RdCount);
            if (count <= 0 || count > (int)RdCap) return false;
            uint8_t** arr = (uint8_t**)(radio + RdArray);
            bool clubsOn = radio::ClubsOn();
            int gen = radio::PlacesGen();
            if (count != g_listed || gen != g_genWas) {
                bool quiet = count == g_listed;          // only the settings changed: no need to list them all again
                // the list (again): log it, and pick the places' stations
                g_seen.clear();
                int n = 0;
                if (!quiet) Log("stations: %d in the game's list", count);
                for (int i = 0; i < count; i++) {
                    uint8_t* st = arr[i];
                    if (!st) continue;
                    uint8_t* set = *(uint8_t**)(st + StSettings);
                    uint32_t hash = 0, flags = 0;
                    if (set) { memcpy(&hash, set + SetHash, 4); memcpy(&flags, set + SetFlags, 4); }
                    bool onWheel = (flags & 0x3C) == 0;
                    bool ours = st == (uint8_t*)g_station;
                    // places play the hidden stations; locked ones are wheel stations still to unlock, 0x400 ones play
                    // at loading screens
                    bool place = !ours && (flags & 0x30) && !(flags & 0x400);
                    bool club = clubsOn && radio::ClubStation(hash, place);
                    if (club && n < MaxClubs) g_club[n++] = st;
                    int slot = SlotOf(st);
                    g_seen.push_back({ st, hash, flags, slot, place });
                    if (!quiet) Log("  #%d 0x%08x flags 0x%08x %s%s%s%s", i, hash, flags, onWheel ? "on the wheel" : (flags & 0x30) ? "hidden" : "locked",
                        ours ? " (ours)" : "", club ? " -> Spotify in places" : "", slot >= 0 ? " (audible now)" : "");
                }
                g_clubCount = n;
                g_listed = count; g_genWas = gen;
                Log("places: %d station(s) get Spotify", n);
            }
            uint8_t* mine = nullptr;
            for (auto& e : g_seen) {
                int slot = SlotOf(e.st);
                bool club = false;
                for (int i = 0, n = g_clubCount.load(); i < n; i++) if (g_club[i].load() == e.st) { club = true; break; }
                if (club && slot >= 0) audible = true;
                if (slot != e.slot) {
                    if (!mine) mine = PlayerStation();
                    Log("audible: 0x%08x slot %d -> %d%s%s%s", e.hash, e.slot, slot, e.st == mine ? " [the player's radio]" : "",
                        e.st == (uint8_t*)g_station ? " [ours]" : "", club ? " [Spotify in places]" : e.place ? " [a place's music]" : "");
                    e.slot = slot;
                }
            }
        } __except (1) { return false; }
        return audible;
    }

    // Ctrl+Shift+C / Ctrl+Shift+X with the game in front: the place music audible now joins / leaves the nightclubs
    void LearnKeys()
    {
        static bool down;
        HWND fg = GetForegroundWindow();
        DWORD pid = 0;
        if (fg) GetWindowThreadProcessId(fg, &pid);
        bool ctrlShift = (GetAsyncKeyState(VK_CONTROL) & 0x8000) && (GetAsyncKeyState(VK_SHIFT) & 0x8000);
        bool c = ctrlShift && (GetAsyncKeyState('C') & 0x8000), x = ctrlShift && (GetAsyncKeyState('X') & 0x8000);
        if (pid != GetCurrentProcessId() || (!c && !x)) { down = false; return; }
        if (down) return;
        down = true;
        uint32_t h[16]; int n = 0;
        for (auto& e : g_seen) if (e.place && SlotOf(e.st) >= 0 && n < 16) h[n++] = e.hash;
        if (!n) { Log("learn: no place music audible here, nothing %s", c ? "added" : "removed"); return; }
        bool had[16] = {};
        int changed = radio::LearnClubs(h, n, c, had);
        for (int i = 0; i < n; i++)
            Log("learn: 0x%08x %s", h[i], c ? (had[i] ? "is already a nightclub" : "joins the nightclubs") : (had[i] ? "leaves the nightclubs" : "was not a nightclub"));
        Log("learn: %d change(s) written to [places] clubs=", changed);
    }

    // Spotify pauses when the game closes: a small process (rundll32 running this dll's WatchExit) waits for the
    // game to end and reads this flag, set while Spotify plays through the game
    static volatile uint8_t* g_exitFlag = nullptr;
    static void StartExitWatch()
    {
        DWORD pid = GetCurrentProcessId();
        std::wstring name = L"Local\\spotify-radio-exit-" + std::to_wstring(pid);
        HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 1, name.c_str());
        if (!map) { Log("exit watch: no shared flag (%lu)", GetLastError()); return; }
        g_exitFlag = (volatile uint8_t*)MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, 1);
        if (!g_exitFlag) { Log("exit watch: no shared flag view (%lu)", GetLastError()); return; }
        HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&StartExitWatch, &self);
        wchar_t dll[MAX_PATH], sys[MAX_PATH];
        GetModuleFileNameW(self, dll, MAX_PATH);
        GetSystemDirectoryW(sys, MAX_PATH);
        std::wstring exe = std::wstring(sys) + L"\\rundll32.exe";
        std::wstring cmd = L"\"" + exe + L"\" \"" + dll + L"\",WatchExit " + std::to_wstring(pid);
        STARTUPINFOW si{ sizeof si }; PROCESS_INFORMATION pi{};
        for (DWORD flags : { (DWORD)(CREATE_NO_WINDOW | CREATE_BREAKAWAY_FROM_JOB), (DWORD)CREATE_NO_WINDOW }) {
            if (CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, flags, nullptr, g_dir.c_str(), &si, &pi)) {
                CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
                Log("exit watch: started (pid %lu)", pi.dwProcessId);
                return;
            }
        }
        Log("exit watch: not started (%lu), Spotify is not paused when the game closes", GetLastError());
    }

    DWORD WINAPI Watch(LPVOID)
    {
        // the title is mapped after the mods load: look for it, wait for its code to be in place, find what we use
        DWORD t0 = GetTickCount();
        for (int k = 0; !(g_base = FindTitle(k % 50 == 0)); k++) {
            if (GetTickCount() - t0 > 180000) { Log("title: not found in 3 minutes, no station"); return 0; }
            Sleep(1);
        }
        if (!TextOf(g_base, &g_text, &g_textSize)) { Log("title: no .text section"); return 0; }
        uint32_t pe, stamp; memcpy(&pe, g_base + 0x3C, 4); memcpy(&stamp, g_base + pe + 8, 4);
        g_stamp = stamp;
        Log("title: found at %p (build stamp 0x%08x) after %lu ms", g_base, stamp, GetTickCount() - t0);
        static HANDLE once = CreateMutexW(nullptr, FALSE, (L"Local\\spotify-radio-" + std::to_wstring(GetCurrentProcessId())).c_str());
        if (GetLastError() == ERROR_ALREADY_EXISTS) { Log("a second copy of the mod in this process: left off"); return 0; }
        StartExitWatch();
        radio::Start(g_dir.c_str());
        uint8_t* addList = nullptr;
        DWORD t1 = GetTickCount();
        for (;;) {
            auto h = Scan(SigAddList);
            if (h.size() == 1) { addList = h[0]; break; }
            if (GetTickCount() - t1 > 30000) { Log("sig AddList: not found (another build?), no station"); return 0; }
            Sleep(20);
        }
        DWORD ts = GetTickCount();
        g_alloc = (AllocFn)Target(addList, OpAddListAlloc);
        g_ctor = (CtorFn)Target(addList, OpAddListCtor);
        uint8_t* pull = One("PullInputs", SigPullInputs);
        if (uint8_t* f = One("RadioIsOn", SigRadioIsOn)) g_radioPtr = (uint8_t**)Target(f, OpRadioIsOnRadio);
        if (uint8_t* f = One("MixerSet", SigMixerSet)) g_mixerPtr = (uint8_t**)Target(f, OpMixerSetMixer);
        if (uint8_t* f = One("RadioSubmix", SigRadioSubmix)) g_radioS = (uint16_t*)(Target(f, OpRadioSubmixBase) + Field(f, OpRadioSubmixS));
        uint8_t *song = nullptr, *artist = nullptr;
        for (uint8_t* f : Scan(SigTrackText)) {
            const char* fmt = (const char*)Target(f, OpTrackTextFmt);
            if (!memcmp(fmt, "%dS", 4)) song = f; else if (!memcmp(fmt, "%dA", 4)) artist = f;
        }
        if (!song || !artist) Log("sig TrackText: song %p artist %p, now-playing text left off", song, artist);
        auto natives = Scan(SigTextNative);
        if (!natives.empty()) g_trackOf = (TrackOfFn)Target(natives[0], OpTextNativeTrack);
        uint8_t* find = nullptr;
        if (uint8_t* f = One("GetText", SigGetText)) find = Target(f, OpGetTextFind);
        uint8_t* icon = One("IconLookup", SigIconLookup);
        Log("sigs: found in %lu ms (radio %p, mixer %p, Radio_S ids %p)", GetTickCount() - ts, g_radioPtr, g_mixerPtr, g_radioS);
        if (g_radioPtr && *g_radioPtr) Log("title: radio already started, the station will not be in the list");

        if (pull && g_mixerPtr && g_radioS) g_origPull = (PullFn)Detour(pull, EntryPull, sizeof EntryPull, (void*)HookPull, "PullInputs");
        if (g_origPull) g_origAddList = (AddListFn)Detour(addList, Push3a, sizeof Push3a, (void*)HookAddList, "AddStationsFromList");
        if (g_origAddList && song && artist && g_trackOf && find) {
            SetNow("Spotify", "Nothing playing");
            g_origFind = (FindFn)Detour(find, Push3a, sizeof Push3a, (void*)HookFind, "FindTextEntry");
            if (g_origFind) {
                g_origSong = (TextFn)Detour(song, EntryText, sizeof EntryText, (void*)HookSong, "SongText");
                g_origArtist = (TextFn)Detour(artist, EntryText, sizeof EntryText, (void*)HookArtist, "ArtistText");
                if (HANDLE h = CreateThread(nullptr, 0, MediaWatch, nullptr, 0, nullptr)) CloseHandle(h);
            }
        }
        if (g_origFind) {
            auto inner = Scan(SigStationInfo);
            if (inner.size() == 1 && g_radioPtr) {
                uint8_t* t = inner[0];
                uint8_t* relay = NearAlloc(14);
                DWORD old;
                if (relay && VirtualProtect(t, 5, PAGE_EXECUTE_READWRITE, &old)) {
                    AbsJmp(relay, (void*)InfoLookup);
                    int32_t rel = (int32_t)((intptr_t)relay - (intptr_t)(t + 5));
                    t[0] = 0xE9; memcpy(t + 1, &rel, 4);
                    VirtualProtect(t, 5, old, &old);
                    FlushInstructionCache(GetCurrentProcess(), t, 5);
                    Log("hook StationInfo at +0x%llx", (unsigned long long)(t - g_base));
                }
            } else Log("sig StationInfo: %zu matches, station name left off", inner.size());
        }
        if (g_origAddList && icon) g_origIcon = (IconFn)Detour(icon, EntryIcon, sizeof EntryIcon, (void*)HookIcon, "IconLookup");

        icon::Start(g_base, g_stamp);
        // tuned in / out: duck Spotify on the speakers while the station plays (in the car or in a place)
        int last = -2, applied = -1, vehicle = -1, tick = 0, ourLast = -2;
        DWORD unduckAt = 0;             // 1: waiting for the pause; else the tick Spotify's volume is given back at
        DWORD changed = 0;
        bool places = false;
        int ourLast2 = -1;
        for (;;) {
            Sleep(100);
            if (g_station) icon::Keep();
            // the trunk rattle only in a vehicle (unless [rattle] vehicleonly=0)
            int inVehicle = (InVehicle() || !radio::VehicleOnly()) ? 1 : 0;
            if (inVehicle != vehicle) {
                radio::SetRattle(inVehicle);
                if (vehicle >= 0) Log("rattle: %s", inVehicle ? "in a vehicle, on" : "out of the vehicle, off");
                vehicle = inVehicle;
            }
            uint8_t* st = (uint8_t*)g_station;
            int ourSlot = st ? SlotOf(st) : -1;
            if (ourSlot >= 0 && ++tick % 100 == 0) radio::LogRattle();
            static DWORD perfAt;
            if (GetTickCount() - perfAt > 30000) {
                perfAt = GetTickCount();
                int dry, skip; wzspot_glitches(&dry, &skip);
                long long n = g_hookBlocks.exchange(0), us = g_hookUs.exchange(0), mx = g_hookMaxUs.exchange(0);
                long long rd, ps; int lvl; wzspot_rates(&rd, &ps, &lvl);
                if (n || dry || skip)
                    Log("perf: audio thread %.0f us/block avg, %lld us max (%lld blocks); Spotify ran dry %d, skipped ahead %d; "
                        "game took %.0f frames/s, Spotify gave %.0f, ring %d",
                        n ? (double)us / n : 0.0, mx, n, dry, skip, rd / 30.0, ps / 30.0, lvl);
            }
            if (ourSlot != ourLast) { if (st) Log("station: slot %d", ourSlot); ourLast = ourSlot; }
            bool heard = st && ScanStations();
            if (st) LearnKeys();
            static DWORD heardAt;
            if (heard) heardAt = GetTickCount();
            bool inPlace = heard || (places && GetTickCount() - heardAt < 3000);   // passing by: no pause for a gap
            if (inPlace != places) { Log("places: %s", inPlace ? "a nightclub's music is audible: Spotify plays there while it plays" : "no nightclub's music audible"); places = inPlace; }
            static int carGate = -1;
            int gate = (inPlace && ourSlot >= 0) ? 1 : 0;
            if (gate != carGate) { if (gate) Log("places: our station plays too, so the nightclub keeps the game's music (no echo)"); carGate = gate; }
            // out of earshot of our station and of every nightclub while Spotify plays: after [places] away seconds
            // it is paused (kept ducked meanwhile, so it does not come out of the speakers); it plays again when a
            // nightclub's music is heard, if we paused it
            static DWORD awaySince = 0;
            static bool autoPaused = false;
            float awaySecs = radio::PlacesAway();
            // a parked car's radio stays in its slot however far away you walk (only quieter): out of the vehicle for
            // [places] away_car seconds, our station counts as out of earshot
            static DWORD outSince = 0;
            bool outOfCar = ourSlot >= 0 && !InVehicle();
            static int outSlot = -1;   // a new slot (tuned in again) starts the count again
            if (!outOfCar || ourSlot != outSlot) outSince = 0;
            if (outOfCar && !outSince) outSince = GetTickCount() | 1;
            outSlot = ourSlot;
            float carSecs = radio::PlacesAwayCar();
            bool carHeard = ourSlot >= 0 && !(carSecs > 0 && outSince && GetTickCount() - outSince >= (DWORD)(carSecs * 1000));
            static bool carWasHeard = false;
            if (ourSlot >= 0 && carHeard != carWasHeard) { if (!carHeard) Log("station: out of the car for %.0f s, counted as out of earshot", carSecs); }
            carWasHeard = carHeard;
            bool heardSomewhere = carHeard || inPlace;
            static bool throughGame = false;   // Spotify was heard in the game since it last paused (not just on the PC)
            if (st && autoPaused && carHeard && !g_spotifyPlaying) {
                wzspot_media_open(L"Spotify");
                wzspot_media_cmd(1);
                Log("spotify: play (back by the car)");
                autoPaused = false;
            }
            if (carHeard) autoPaused = false;
            if (heardSomewhere && g_spotifyPlaying) throughGame = true;
            if (!g_spotifyPlaying && !awaySince) throughGame = false;
            if (g_exitFlag) *g_exitFlag = (g_spotifyPlaying && throughGame && radio::PauseOnExit()) ? 1 : 0;
            if (st && awaySecs > 0 && throughGame && !heardSomewhere && g_spotifyPlaying) {
                if (!awaySince) awaySince = GetTickCount() | 1;
                if (GetTickCount() - awaySince >= (DWORD)(awaySecs * 1000)) {
                    wzspot_media_open(L"Spotify");
                    wzspot_media_cmd(2);
                    Log("spotify: pause (out of earshot of the car and the nightclubs for %.0f s)", awaySecs);
                    autoPaused = true;
                    throughGame = false;
                    awaySince = 0;
                }
            } else awaySince = 0;
            if (st && autoPaused && inPlace && !carHeard && !g_spotifyPlaying) {
                wzspot_media_open(L"Spotify");
                wzspot_media_cmd(1);
                Log("spotify: play (a nightclub's music is heard again)");
                autoPaused = false;
            }
            // Spotify through the game (ducked on the speakers): our station, or a place while Spotify plays there
            int active = (ourSlot >= 0 || (inPlace && g_spotifyPlaying) || awaySince) ? 1 : 0;
            if (active != last) {
                // tuned out while Spotify plays through us: keep it ducked until the pause has gone out (below), so
                // its music does not come back on the speakers for the second Spotify takes to pause
                if (active) { radio::SetListening(true); unduckAt = 0; }
                else if (radio::PlayPause() && applied == 1 && ourSlot < 0 && ourLast2 >= 0) unduckAt = 1;   // waits for the pause
                else radio::SetListening(false);
                last = active;
                changed = GetTickCount();
            }
            ourLast2 = ourSlot;
            if (unduckAt == 1 && GetTickCount() - changed > 3000) unduckAt = GetTickCount();   // no pause went out
            if (unduckAt > 1 && GetTickCount() >= unduckAt) { radio::SetListening(false); unduckAt = 0; }
            // the radio's on/off (and changing station, leaving the car) plays / pauses Spotify, once the choice has
            // held for 0.4 s (scrolling through the wheel passes over the station); nothing before the first tune-in.
            // Places never play or pause it: they follow Spotify's own state
            int want = ourSlot >= 0 ? 1 : 0;
            // leaving the car (or the station) where a nightclub's music is audible: Spotify is not paused, it goes
            // on in the nightclub (crossfaded there); out of earshot it is paused as above ([places] away)
            if (st && !want && applied == 1 && inPlace && g_spotifyPlaying && GetTickCount() - changed >= 400 && radio::PlayPause()) {
                Log("places: left our station by a nightclub, so Spotify goes on there");
                applied = 0;
                unduckAt = 0;
            }
            if (st && want != applied && (applied >= 0 || want) && GetTickCount() - changed >= 400 && radio::PlayPause()) {
                wzspot_media_open(L"Spotify");
                wzspot_media_cmd(want ? 1 : 2);
                Log("spotify: %s", want ? "play" : "pause");
                applied = want;
                if (!want && unduckAt == 1) unduckAt = GetTickCount() + 700;     // Spotify's pause takes effect
            }
        }
    }
}

namespace
{
    // the radio's player emitter (re-work notes section 2): g_radio+0xF90 points at the vehicle's radio emitter while
    // the player is in a vehicle, and is null on foot. Without the radio pointer, the rattle stays on.
    bool InVehicle()
    {
        if (!g_radioPtr) return true;
        uint8_t* radio = *g_radioPtr;
        if (!radio) return false;
        uint64_t v = 0;
        __try { v = *(volatile const uint64_t*)(radio + 0xF90); } __except (1) { return true; }
        return v != 0;
    }

    // the station of the player's vehicle radio (section 2: the emitter at g_radio+0xF90, its station at +0x1C0)
    uint8_t* PlayerStation()
    {
        if (!g_radioPtr) return nullptr;
        uint8_t* radio = *g_radioPtr;
        if (!radio) return nullptr;
        __try {
            uint8_t* e = *(uint8_t* volatile*)(radio + 0xF90);
            return e ? *(uint8_t* volatile*)(e + 0x1C0) : nullptr;
        } __except (1) { return nullptr; }
    }
}

namespace hooks
{
    void Start(const wchar_t* dir)
    {
        g_dir = dir;
        g_hash = Joaat("radio_spotify");
        g_nameLabel = Joaat("spotify_radio_station_name");
        if (HANDLE t = CreateThread(nullptr, 0, Watch, nullptr, 0, nullptr)) CloseHandle(t);
    }
}
