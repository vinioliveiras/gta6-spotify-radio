// wzspot.dll: see wzspot.h. Build: build_msvc.bat
#define WZSPOT_EXPORTS
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <avrt.h>
#include <audiopolicy.h>
#include <shlobj.h>
#include <string>
#include <vector>
#include <set>
#include <map>
#include <mutex>
#include <atomic>
#include <algorithm>
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>
#include "wzspot.h"

using namespace winrt;
using namespace Windows::Media::Control;
using namespace Windows::Storage::Streams;

static HMODULE g_mod;
#ifdef WZSPOT_STATIC
void wzspot_set_module(HMODULE h) { g_mod = h; }    // (built into another module: its DllMain gives it)
#else
BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID) { if (why == DLL_PROCESS_ATTACH) g_mod = h; return TRUE; }
#endif

extern "C" int wzspot_version(void) { return WZSPOT_VERSION; }

// ------------------------------------------------------------------------------------------------ processes
struct Proc { DWORD pid, ppid; std::wstring name; };
static std::vector<Proc> Snapshot()
{
    std::vector<Proc> v;
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (s == INVALID_HANDLE_VALUE) return v;
    PROCESSENTRY32W e{}; e.dwSize = sizeof e;
    if (Process32FirstW(s, &e)) do v.push_back({ e.th32ProcessID, e.th32ParentProcessID, e.szExeFile }); while (Process32NextW(s, &e));
    CloseHandle(s);
    return v;
}
static bool IEq(const std::wstring& a, const std::wstring& b)
{
    return a.size() == b.size() && _wcsicmp(a.c_str(), b.c_str()) == 0;
}
// the root of the app's process tree: a process of that name whose parent is not one too
static DWORD FindRoot(const std::wstring& exe, DWORD pid)
{
    auto ps = Snapshot();
    if (pid) { for (auto& p : ps) if (p.pid == pid) return pid; return 0; }
    for (auto& p : ps) {
        if (!IEq(p.name, exe)) continue;
        bool child = false;
        for (auto& q : ps) if (q.pid == p.ppid && IEq(q.name, exe)) { child = true; break; }
        if (!child) return p.pid;
    }
    return 0;
}
static std::set<DWORD> Tree(DWORD root)
{
    auto ps = Snapshot();
    std::set<DWORD> t; t.insert(root);
    for (bool grew = true; grew;) {
        grew = false;
        for (auto& p : ps) if (!t.count(p.pid) && t.count(p.ppid)) { t.insert(p.pid); grew = true; }
    }
    return t;
}

// ------------------------------------------------------------------------------------------------ sessions (the app's own speakers)
struct SessInfo { DWORD pid; std::wstring ident, inst; ISimpleAudioVolume* vol; };
template <class F> static void EachSession(F fn)
{
    IMMDeviceEnumerator* en = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))) return;
    IMMDeviceCollection* col = nullptr;
    if (SUCCEEDED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &col))) {
        UINT n = 0; col->GetCount(&n);
        for (UINT i = 0; i < n; i++) {
            IMMDevice* dev = nullptr; if (FAILED(col->Item(i, &dev))) continue;
            IAudioSessionManager2* mgr = nullptr;
            if (SUCCEEDED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**)&mgr))) {
                IAudioSessionEnumerator* se = nullptr;
                if (SUCCEEDED(mgr->GetSessionEnumerator(&se))) {
                    int cnt = 0; se->GetCount(&cnt);
                    for (int k = 0; k < cnt; k++) {
                        IAudioSessionControl* c = nullptr; if (FAILED(se->GetSession(k, &c))) continue;
                        IAudioSessionControl2* c2 = nullptr;
                        if (SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(&c2)))) {
                            SessInfo si{}; c2->GetProcessId(&si.pid);
                            LPWSTR s = nullptr;
                            if (SUCCEEDED(c2->GetSessionIdentifier(&s)) && s) { si.ident = s; CoTaskMemFree(s); }
                            s = nullptr;
                            if (SUCCEEDED(c2->GetSessionInstanceIdentifier(&s)) && s) { si.inst = s; CoTaskMemFree(s); }
                            if (SUCCEEDED(c->QueryInterface(IID_PPV_ARGS(&si.vol)))) { fn(si); si.vol->Release(); }
                            c2->Release();
                        }
                        c->Release();
                    }
                    se->Release();
                }
                mgr->Release();
            }
            dev->Release();
        }
        col->Release();
    }
    en->Release();
}

struct Held { float vol; BOOL mute; };
static std::mutex g_heldLock;
static std::map<std::wstring, Held> g_held;          // session identifier -> what the user had
static std::atomic<int> g_silence{0}, g_silMode{0}, g_kick{0};
static std::atomic<float> g_duck{0.004f}, g_comp{0.0f};   // mode 2: the app's session at g_duck, the capture scaled back by g_comp

static std::wstring RestoreFile()
{
    wchar_t p[MAX_PATH]; if (!GetEnvironmentVariableW(L"LOCALAPPDATA", p, MAX_PATH)) return L"";
    std::wstring d = std::wstring(p) + L"\\SpotifyRadio";
    CreateDirectoryW(d.c_str(), nullptr);
    return d + L"\\wzspot_restore.txt";
}
static void SaveHeld()      // (lock held)
{
    auto f = RestoreFile(); if (f.empty()) return;
    if (g_held.empty()) { DeleteFileW(f.c_str()); return; }
    FILE* fp = _wfopen(f.c_str(), L"w, ccs=UTF-8"); if (!fp) return;
    for (auto& kv : g_held) fwprintf(fp, L"%f\t%d\t%s\n", kv.second.vol, (int)kv.second.mute, kv.first.c_str());
    fclose(fp);
}
static void LoadHeld()      // (lock held) the file of an earlier run: what the user had before a crash
{
    auto f = RestoreFile(); if (f.empty()) return;
    FILE* fp = _wfopen(f.c_str(), L"r, ccs=UTF-8"); if (!fp) return;
    wchar_t line[1024];
    while (fgetws(line, 1024, fp)) {
        float v; int m; wchar_t id[900];
        if (swscanf(line, L"%f\t%d\t%899[^\n]", &v, &m, id) == 3 && !g_held.count(id)) g_held[id] = { v, (BOOL)m };
    }
    fclose(fp);
}
// give the sessions their sound back (what is in memory, else what an earlier run left in the file)
static int RestoreHeld()
{
    std::lock_guard<std::mutex> lk(g_heldLock);
    if (g_held.empty()) LoadHeld();
    int n = 0;
    EachSession([&](SessInfo& s) {
        auto it = g_held.find(s.ident); if (it == g_held.end()) return;
        s.vol->SetMute(it->second.mute, nullptr);
        s.vol->SetMasterVolume(it->second.vol, nullptr);
        n++;
    });
    // a session that no longer exists keeps nothing to give back (NAO VERIFICADO: whether Windows remembers it)
    g_held.clear();
    SaveHeld();
    return n;
}
static HANDLE g_guard = nullptr;
static void StartGuard()
{
    if (g_guard && WaitForSingleObject(g_guard, 0) == WAIT_TIMEOUT) return;
    if (g_guard) { CloseHandle(g_guard); g_guard = nullptr; }
    wchar_t dll[MAX_PATH]; GetModuleFileNameW(g_mod, dll, MAX_PATH);
    wchar_t sys[MAX_PATH]; GetSystemDirectoryW(sys, MAX_PATH);
    std::wstring cmd = std::wstring(L"\"") + sys + L"\\rundll32.exe\" \"" + dll + L"\",Guard " + std::to_wstring(GetCurrentProcessId());
    STARTUPINFOW si{}; si.cb = sizeof si; PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) { CloseHandle(pi.hThread); g_guard = pi.hProcess; }
}
// rundll32 wzspot.dll,Guard <game pid>: waits for the game to end (clean or crash) and gives the app its sound back
extern "C" __declspec(dllexport) void CALLBACK Guard(HWND, HINSTANCE, LPSTR cmd, int)
{
    DWORD pid = cmd ? (DWORD)atoi(cmd) : 0;
    HANDLE h = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : nullptr;
    if (h) { WaitForSingleObject(h, INFINITE); CloseHandle(h); }
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    RestoreHeld();
    CoUninitialize();
}
// silence the sessions of the tree (called by the capture thread, every 400 ms while wanted)
static void Enforce(const std::set<DWORD>& tree, int mode)
{
    bool ducked = false;
    std::lock_guard<std::mutex> lk(g_heldLock);
    if (!g_silence) return;     // (a restore got in first: nothing to set)
    if (g_held.empty()) LoadHeld();     // (an earlier crash's file keeps the user's own values: never record "muted" as the original)
    EachSession([&](SessInfo& s) {
        if (!tree.count(s.pid)) return;
        if (!g_held.count(s.ident)) {
            float v = 1; BOOL m = FALSE; s.vol->GetMasterVolume(&v); s.vol->GetMute(&m);
            g_held[s.ident] = { v, m };
            SaveHeld();
            StartGuard();
        }
        if (mode == 0) s.vol->SetMute(TRUE, nullptr);
        else if (mode == 1) s.vol->SetMasterVolume(0.0f, nullptr);
        else {
            float d = g_duck; s.vol->SetMute(FALSE, nullptr); s.vol->SetMasterVolume(d, nullptr);
            float back = 0; s.vol->GetMasterVolume(&back); if (back > 1e-5f) { ducked = true; g_comp = 1.0f / back; }
        }
    });
    if (mode != 2) g_comp = 0.0f; else if (!ducked) g_comp = 0.0f;
}

// ------------------------------------------------------------------------------------------------ capture
struct ActHandler : IActivateAudioInterfaceCompletionHandler, IAgileObject
{
    std::atomic<long> rc{1}; HANDLE ev; IAudioClient* client = nullptr; HRESULT hr = E_FAIL;
    ActHandler() { ev = CreateEventW(nullptr, TRUE, FALSE, nullptr); }
    ~ActHandler() { CloseHandle(ev); }
    STDMETHOD(QueryInterface)(REFIID r, void** o) override {
        if (r == IID_IUnknown || r == __uuidof(IActivateAudioInterfaceCompletionHandler)) *o = static_cast<IActivateAudioInterfaceCompletionHandler*>(this);
        else if (r == __uuidof(IAgileObject)) *o = static_cast<IAgileObject*>(this);
        else { *o = nullptr; return E_NOINTERFACE; }
        AddRef(); return S_OK; }
    STDMETHOD_(ULONG, AddRef)() override { return ++rc; }
    STDMETHOD_(ULONG, Release)() override { long n = --rc; if (!n) delete this; return n; }
    STDMETHOD(ActivateCompleted)(IActivateAudioInterfaceAsyncOperation* op) override {
        HRESULT ar = E_FAIL; IUnknown* u = nullptr;
        hr = op->GetActivateResult(&ar, &u);
        if (SUCCEEDED(hr)) hr = ar;
        if (SUCCEEDED(hr) && u) { hr = u->QueryInterface(IID_PPV_ARGS(&client)); u->Release(); }
        SetEvent(ev); return S_OK; }
};

static std::mutex g_ringLock;
static std::vector<float> g_ring(WZSPOT_RATE * 2, 0.0f);   // 1 s of stereo
static size_t g_rHead = 0, g_rCount = 0;                    // in frames
static bool g_primed = false;
static std::atomic<float> g_peak{0.0f};
static float g_limGain = 0.0f;          // the capture thread's limiter gain (0: not started)
static std::atomic<DWORD> g_lastSound{0}, g_lastPacket{0};
// 160 ms to start, drop to 250 ms past 600 ms: the title's mixer pulls in uneven bursts when the game runs slow (frame
// generation, a busy CPU), and an 80 ms ring still ran dry 20-40 times in 30 s (a stutter each time). The delay is
// not heard on a radio
static const size_t kPrime = 7680, kMax = 28800, kKeep = 12000;
static std::atomic<int> g_dry{0}, g_skip{0};
static std::atomic<long long> g_readFrames{0}, g_pushFrames{0};

static void RingPush(const float* d, size_t frames)
{
    std::lock_guard<std::mutex> lk(g_ringLock);
    g_pushFrames += frames;
    size_t cap = g_ring.size() / 2;
    for (size_t i = 0; i < frames; i++) {
        size_t w = (g_rHead + g_rCount) % cap;
        g_ring[w * 2] = d[i * 2]; g_ring[w * 2 + 1] = d[i * 2 + 1];
        if (g_rCount < cap) g_rCount++; else g_rHead = (g_rHead + 1) % cap;
    }
}
static std::atomic<int> g_open{0}, g_stop{0};
static std::atomic<unsigned> g_targetPid{0}, g_wantPid{0};
static std::atomic<int> g_found{0}, g_live{0};
static std::wstring g_exe;
static HANDLE g_thread = nullptr, g_stopEv = nullptr;

static std::atomic<long> g_err{0};
static bool StartCapture(DWORD pid, IAudioClient** outAc, IAudioCaptureClient** outCc, HANDLE ev)
{
    AUDIOCLIENT_ACTIVATION_PARAMS p{};
    p.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    p.ProcessLoopbackParams.TargetProcessId = pid;
    p.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;
    PROPVARIANT pv{}; pv.vt = VT_BLOB; pv.blob.cbSize = sizeof p; pv.blob.pBlobData = (BYTE*)&p;
    ActHandler* h = new ActHandler();
    IActivateAudioInterfaceAsyncOperation* op = nullptr;
    HRESULT hr = ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient), &pv, h, &op);
    bool ok = false; g_err = hr;
    if (SUCCEEDED(hr)) {
        WaitForSingleObject(h->ev, 5000); g_err = h->hr;
        if (h->client) {
            WAVEFORMATEX f{}; f.wFormatTag = WAVE_FORMAT_IEEE_FLOAT; f.nChannels = 2; f.nSamplesPerSec = WZSPOT_RATE;
            f.wBitsPerSample = 32; f.nBlockAlign = 8; f.nAvgBytesPerSec = WZSPOT_RATE * 8;
            hr = h->client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 0, 0, &f, nullptr);
            g_err = hr;
            if (SUCCEEDED(hr)) hr = h->client->SetEventHandle(ev);
            IAudioCaptureClient* cc = nullptr;
            if (SUCCEEDED(hr)) hr = h->client->GetService(IID_PPV_ARGS(&cc));
            if (SUCCEEDED(hr)) hr = h->client->Start();
            if (FAILED(hr)) g_err = hr;
            if (SUCCEEDED(hr)) { *outAc = h->client; *outCc = cc; h->client = nullptr; ok = true; }
            else { if (cc) cc->Release(); }
        }
    }
    if (op) op->Release();
    if (h->client) h->client->Release();
    h->Release();
    return ok;
}

static DWORD WINAPI CapThread(LPVOID)
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    // an audio thread's priority (MMCSS "Pro Audio"): with the game busy, a normal thread missed capture packets and
    // Spotify gave the ring 1-5% less than real time
    { DWORD task = 0; if (!AvSetMmThreadCharacteristicsW(L"Pro Audio", &task)) SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL); }
    HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    IAudioClient* ac = nullptr; IAudioCaptureClient* cc = nullptr;
    HANDLE proc = nullptr; DWORD cur = 0, lastTry = 0, lastEnf = 0, lastCheck = 0;
    std::set<DWORD> tree; std::vector<float> scratch;
    while (!g_stop) {
        DWORD now = GetTickCount();
        if (!ac) {
            g_live = 0;
            if (now - lastTry >= 1000 || lastTry == 0) {
                lastTry = now ? now : 1;
                DWORD pid = FindRoot(g_exe, g_wantPid);
                g_targetPid = pid; g_found = pid ? 1 : 0;
                if (pid && StartCapture(pid, &ac, &cc, ev)) {
                    cur = pid; proc = OpenProcess(SYNCHRONIZE, FALSE, pid); g_live = 1; lastCheck = now;
                }
            }
            if (!ac) { WaitForSingleObject(g_stopEv, 100); continue; }
        }
        WaitForSingleObject(ev, 20);
        for (;;) {   // drain
            UINT32 n = 0;
            if (FAILED(cc->GetNextPacketSize(&n)) || n == 0) break;
            BYTE* data = nullptr; DWORD fl = 0;
            if (FAILED(cc->GetBuffer(&data, &n, &fl, nullptr, nullptr))) break;
            DWORD t = GetTickCount(); g_lastPacket = t;
            if (!(fl & AUDCLNT_BUFFERFLAGS_SILENT) && n) {
                const float* f = (const float*)data; float pk = 0;
                for (UINT32 i = 0; i < n * 2; i++) pk = std::max(pk, fabsf(f[i]));
                float comp = g_comp;
                if (comp > 0.0f) {
                    // the session is ducked and the capture scaled back. 2026-12-05 (the user: "o grave do portamalas funciona
                    // perfeitamente no youtube, mas no spotify fica bugado ... o equalizador do spotify"): a block louder than 2.5x
                    // a ducked full scale was DROPPED, meant for a new session not ducked yet; but the app's equalizer lifting the
                    // bass takes its stream past full scale on the kicks, so the beats themselves were thrown away (a gap, the
                    // ring ran dry and primed again: the music stuttered and the rattle lost its beat). Now nothing is dropped:
                    // a limiter holds the scaled sound under kLimit (gain down at once, back up over ~100 ms, ramped across the
                    // block so it does not click), which also keeps an un-ducked moment out of the ears; the re-duck is asked as before
                    const float kLimit = 1.5f;
                    if (pk > g_duck * 2.5f) g_kick = 1;
                    float want = pk * comp > kLimit ? kLimit / pk : comp;
                    float from = g_limGain > 0.0f ? std::min(g_limGain, comp) : want;
                    float to = want < from ? want : from + (want - from) * (1.0f - expf(-(float)n / (0.1f * WZSPOT_RATE)));
                    if (want < from) from = want;      // (down at once: never over the limit)
                    g_limGain = to;
                    scratch.resize((size_t)n * 2);
                    for (UINT32 i = 0; i < n; i++) {
                        float g = from + (to - from) * ((float)i / (float)n);
                        scratch[i * 2] = f[i * 2] * g; scratch[i * 2 + 1] = f[i * 2 + 1] * g;
                    }
                    f = scratch.data(); pk *= to;
                }
                else g_limGain = 0.0f;
                if (pk > 1e-4f) g_lastSound = t;
                RingPush(f, n);
            }
            cc->ReleaseBuffer(n);
        }
        now = GetTickCount();
        if (now - lastCheck >= 500) {
            lastCheck = now;
            if (proc && WaitForSingleObject(proc, 0) == WAIT_OBJECT_0) {   // the app closed: look for it again
                ac->Stop(); cc->Release(); ac->Release(); ac = nullptr; cc = nullptr; CloseHandle(proc); proc = nullptr; g_live = 0; lastTry = 0; continue;
            }
        }
        if (g_silence && (now - lastEnf >= (g_silMode == 2 ? 150u : 400u) || g_kick.exchange(0))) {
            lastEnf = now;
            if (cur) { tree = Tree(cur); Enforce(tree, g_silMode); }
        }
    }
    if (ac) { ac->Stop(); cc->Release(); ac->Release(); }
    if (proc) CloseHandle(proc);
    CloseHandle(ev);
    CoUninitialize();
    return 0;
}

extern "C" int wzspot_open(const wchar_t* exe, unsigned pid)
{
    if (g_open) return 1;
    g_exe = exe ? exe : L"";
    if (g_exe.empty() && !pid) return 0;
    g_wantPid = pid; g_stop = 0; g_targetPid = 0; g_found = 0; g_live = 0;
    { std::lock_guard<std::mutex> lk(g_ringLock); g_rHead = g_rCount = 0; g_primed = false; }
    g_peak = 0; g_lastSound = 0; g_lastPacket = 0;
    g_stopEv = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_thread = CreateThread(nullptr, 0, CapThread, nullptr, 0, nullptr);
    g_open = g_thread ? 1 : 0;
    return g_open;
}
extern "C" void wzspot_close(void)
{
    if (!g_open) return;
    g_stop = 1; SetEvent(g_stopEv);
    WaitForSingleObject(g_thread, 3000);
    CloseHandle(g_thread); CloseHandle(g_stopEv); g_thread = g_stopEv = nullptr;
    g_open = 0; g_live = 0; g_found = 0;
    if (g_silence) { g_silence = 0; g_comp = 0.0f; HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED); RestoreHeld(); if (SUCCEEDED(hr)) CoUninitialize(); }
}
extern "C" int wzspot_status(void)
{
    int s = 0; DWORD now = GetTickCount();
    if (g_found) s |= 1;
    if (g_live) s |= 2;
    DWORD ls = g_lastSound; if (ls && now - ls < 1000) s |= 4;
    return s;
}
extern "C" int wzspot_read(float* out, int frames)
{
    std::lock_guard<std::mutex> lk(g_ringLock);
    size_t cap = g_ring.size() / 2;
    if (g_rCount > kMax) { size_t drop = g_rCount - kKeep; g_rHead = (g_rHead + drop) % cap; g_rCount -= drop; g_skip++; }   // drift: skip ahead
    if (!g_primed) { if (g_rCount < kPrime) return 0; g_primed = true; }
    g_readFrames += frames;
    // clock drift: Spotify's sound comes at the sound card's pace, the title's mixer pulls at its own (slower or
    // faster when the game runs heavy), so the ring slowly empties or fills. Below the prime level a little less is
    // taken and stretched over the block (up to 1% slower), above 1.5x a little more (up to 0.5% faster): the ring
    // stays near its level and never runs dry from drift, and 0.5% of pitch is not heard
    static double acc = 0;
    double rate = 1.0;
    if (g_rCount < kPrime) rate = 1.0 - 0.01 * (1.0 - (double)g_rCount / kPrime);
    else if (g_rCount > kPrime * 3 / 2) rate = 1.0 + 0.005 * std::min(1.0, (double)(g_rCount - kPrime * 3 / 2) / kPrime);
    acc += frames * rate;
    size_t take = (size_t)acc;
    acc -= (double)take;
    if (take < 1) take = 1;
    size_t n = std::min(take, g_rCount);
    float pk = 0;
    if (n == take && take != (size_t)frames) {
        // resample `take` frames to `frames` (linear)
        for (int i = 0; i < frames; i++) {
            double x = frames > 1 ? (double)i * (double)(take - 1) / (double)(frames - 1) : 0.0;
            size_t i0 = (size_t)x; size_t i1 = std::min(i0 + 1, take - 1); float t = (float)(x - (double)i0);
            size_t r0 = (g_rHead + i0) % cap, r1 = (g_rHead + i1) % cap;
            out[i * 2] = g_ring[r0 * 2] + (g_ring[r1 * 2] - g_ring[r0 * 2]) * t;
            out[i * 2 + 1] = g_ring[r0 * 2 + 1] + (g_ring[r1 * 2 + 1] - g_ring[r0 * 2 + 1]) * t;
            pk = std::max(pk, std::max(fabsf(out[i * 2]), fabsf(out[i * 2 + 1])));
        }
        g_rHead = (g_rHead + n) % cap; g_rCount -= n;
        n = (size_t)frames;
    } else {
        n = std::min((size_t)frames, g_rCount);
        for (size_t i = 0; i < n; i++) {
            size_t r = (g_rHead + i) % cap;
            out[i * 2] = g_ring[r * 2]; out[i * 2 + 1] = g_ring[r * 2 + 1];
            pk = std::max(pk, std::max(fabsf(out[i * 2]), fabsf(out[i * 2 + 1])));
        }
        g_rHead = (g_rHead + n) % cap; g_rCount -= n;
    }
    if (n < (size_t)frames) { g_primed = false; g_dry++; }   // ran dry: refill a little before starting again
    float o = g_peak; g_peak = std::max(pk, o * 0.995f);
    return (int)n;
}
extern "C" void wzspot_glitches(int* dry, int* skip) { *dry = g_dry.exchange(0); *skip = g_skip.exchange(0); }
extern "C" void wzspot_rates(long long* read, long long* pushed, int* level) { *read = g_readFrames.exchange(0); *pushed = g_pushFrames.exchange(0); std::lock_guard<std::mutex> lk(g_ringLock); *level = (int)g_rCount; }
extern "C" long wzspot_last_error(void) { return g_err; }
extern "C" int wzspot_buffered(void) { std::lock_guard<std::mutex> lk(g_ringLock); return (int)g_rCount; }
extern "C" float wzspot_peak(void) { return g_peak; }
extern "C" unsigned wzspot_target_pid(void) { return g_targetPid; }
extern "C" int wzspot_silence(int on, int mode)
{
    if (on) { g_silMode = mode; g_silence = 1; return 1; }
    if (g_silence) {
        g_silence = 0; g_comp = 0.0f;
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        int n = RestoreHeld();
        if (SUCCEEDED(hr)) CoUninitialize();
        return n;
    }
    return 0;
}
extern "C" void wzspot_set_duck(float v) { g_duck = v < 0.0005f ? 0.0005f : v > 0.5f ? 0.5f : v; }
extern "C" float wzspot_comp(void) { return g_comp; }
extern "C" int wzspot_restore_stale(void)
{
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    int n = RestoreHeld();
    if (SUCCEEDED(hr)) CoUninitialize();
    return n;
}
extern "C" int wzspot_session_state(unsigned pid, float* volume, int* muted)
{
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    auto t = Tree(pid); int found = 0;
    EachSession([&](SessInfo& s) {
        if (found || !t.count(s.pid)) return;
        float v = 1; BOOL m = 0; s.vol->GetMasterVolume(&v); s.vol->GetMute(&m);
        if (volume) *volume = v;
        if (muted) *muted = m ? 1 : 0;
        found = 1;
    });
    if (SUCCEEDED(hr)) CoUninitialize();
    return found;
}

// ------------------------------------------------------------------------------------------------ media session (SMTC)
static std::mutex g_mLock;
static std::string g_title, g_artist, g_album, g_mime;
static std::vector<unsigned char> g_art;
static int g_mState = 0, g_artSerial = 0, g_mHas = 0;
static std::wstring g_filter;
static std::atomic<int> g_mOpen{0}, g_mStop{0}, g_cmd{0};
static HANDLE g_mThread = nullptr;
static std::atomic<long> g_artDbg{0};   // 0 none yet, 1 no thumbnail, 2 empty stream, 3 ok, negative: exception code

static std::string U8(const hstring& h)
{
    std::wstring w(h.c_str()); if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0); WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}
static bool Has(const std::wstring& hay, const std::wstring& needle)
{
    if (needle.empty()) return true;
    std::wstring a = hay, b = needle;
    std::transform(a.begin(), a.end(), a.begin(), ::towlower); std::transform(b.begin(), b.end(), b.begin(), ::towlower);
    return a.find(b) != std::wstring::npos;
}
static DWORD WINAPI MediaThread(LPVOID)
{
    try {
        init_apartment(apartment_type::multi_threaded);
        auto mgr = GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
        std::string lastKey; int artTries = 0; DWORD lastArt = 0;
        while (!g_mStop) {
            try {
                GlobalSystemMediaTransportControlsSession ses{ nullptr };
                if (g_filter.empty()) ses = mgr.GetCurrentSession();
                else for (auto s : mgr.GetSessions()) if (Has(s.SourceAppUserModelId().c_str(), g_filter)) { ses = s; break; }
                if (!ses) {
                    std::lock_guard<std::mutex> lk(g_mLock);
                    g_mHas = 0; g_mState = 0; g_title.clear(); g_artist.clear(); g_album.clear();
                    if (!g_art.empty()) { g_art.clear(); g_artSerial++; }
                    lastKey.clear();
                } else {
                    int cmd = g_cmd.exchange(0);
                    if (cmd) {
                        switch (cmd) {
                        case 1: ses.TryPlayAsync().get(); break;
                        case 2: ses.TryPauseAsync().get(); break;
                        case 3: ses.TryTogglePlayPauseAsync().get(); break;
                        case 4: ses.TrySkipNextAsync().get(); break;
                        case 5: ses.TrySkipPreviousAsync().get(); break;
                        }
                    }
                    auto props = ses.TryGetMediaPropertiesAsync().get();
                    auto st = ses.GetPlaybackInfo().PlaybackStatus();
                    std::string t = U8(props.Title()), a = U8(props.Artist()), al = U8(props.AlbumTitle());
                    std::string key = t + "\x01" + a + "\x01" + al;
                    if (key != lastKey) { lastKey = key; artTries = 4; lastArt = 0; }
                    std::vector<unsigned char> art; std::string mime; bool gotArt = false;
                    DWORD now = GetTickCount();
                    bool haveArt; { std::lock_guard<std::mutex> lk(g_mLock); haveArt = !g_art.empty(); }
                    if (artTries > 0 && now - lastArt > 700 && (!haveArt || lastArt == 0)) {
                        lastArt = now ? now : 1; artTries--;
                        auto th = props.Thumbnail();
                        g_artDbg = 1;
                        if (th) {
                            try {
                            auto stm = th.OpenReadAsync().get();
                            uint64_t sz = stm.Size();
                            g_artDbg = sz ? 3 : 2;
                            if (sz > 0 && sz < 4000000) {
                                DataReader rd(stm); rd.LoadAsync((uint32_t)sz).get();
                                art.resize((size_t)sz); rd.ReadBytes(array_view<uint8_t>(art.data(), art.data() + art.size()));
                                mime = U8(stm.ContentType()); gotArt = true;
                            }
                            } catch (winrt::hresult_error const& e) { g_artDbg = -(long)(e.code().value & 0x7fffffff); }
                        }
                    }
                    std::lock_guard<std::mutex> lk(g_mLock);
                    g_mHas = 1;
                    g_mState = st == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing ? 3
                             : st == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Paused ? 2 : 1;
                    g_title = t; g_artist = a; g_album = al;
                    if (gotArt && !art.empty()) { g_art = art; g_mime = mime; g_artSerial++; }
                }
            } catch (...) {}
            for (int i = 0; i < 6 && !g_mStop && !g_cmd; i++) Sleep(50);
        }
    } catch (...) {}
    return 0;
}
extern "C" int wzspot_media_open(const wchar_t* filter)
{
    if (g_mOpen) return 1;
    g_filter = filter ? filter : L""; g_mStop = 0; g_cmd = 0; g_mHas = 0; g_mState = 0;
    g_mThread = CreateThread(nullptr, 0, MediaThread, nullptr, 0, nullptr);
    g_mOpen = g_mThread ? 1 : 0;
    return g_mOpen;
}
extern "C" void wzspot_media_close(void)
{
    if (!g_mOpen) return;
    g_mStop = 1; WaitForSingleObject(g_mThread, 5000); CloseHandle(g_mThread); g_mThread = nullptr; g_mOpen = 0;
}
static void CopyU8(const std::string& s, char* d, int cap) { if (!d || cap <= 0) return; int n = std::min((int)s.size(), cap - 1); memcpy(d, s.data(), n); d[n] = 0; }
extern "C" int wzspot_media_get(char* title, char* artist, char* album, int cap, int* state, int* artSerial)
{
    std::lock_guard<std::mutex> lk(g_mLock);
    CopyU8(g_title, title, cap); CopyU8(g_artist, artist, cap); CopyU8(g_album, album, cap);
    if (state) *state = g_mState;
    if (artSerial) *artSerial = g_artSerial;
    return g_mHas;
}
extern "C" int wzspot_media_art(unsigned char* buf, int cap, char* mime, int mimeCap)
{
    std::lock_guard<std::mutex> lk(g_mLock);
    if (g_art.empty()) return 0;
    CopyU8(g_mime, mime, mimeCap);
    if ((int)g_art.size() > cap) return -(int)g_art.size();
    memcpy(buf, g_art.data(), g_art.size());
    return (int)g_art.size();
}
extern "C" long wzspot_media_artdbg(void) { return g_artDbg; }
extern "C" int wzspot_media_cmd(int cmd) { if (!g_mOpen || cmd < 1 || cmd > 5) return 0; g_cmd = cmd; return 1; }
