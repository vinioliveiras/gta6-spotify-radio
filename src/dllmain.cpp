// spotify-radio.dll: a native mod for VODKA (its `mods` folder, loaded before the title starts). It adds a Spotify
// station to the title's radio: the user's own Spotify desktop app, with a trunk rattle on its bass.
// The capture starts once the title is found in this process (hooks.cpp); helper processes that load it stay idle.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <objbase.h>
#include <string>
#include "radio.h"
#include "log.h"
#include "hooks.h"

static wchar_t g_dir[MAX_PATH];
void wzspot_set_module(HMODULE h);

#include "wzspot.h"

// rundll32 "spotify-radio.dll",WatchExit <game pid>: started by the mod in the game; when the game ends, pauses
// Spotify if it was playing through the game (the flag the mod keeps in shared memory)
extern "C" __declspec(dllexport) void CALLBACK WatchExit(HWND, HINSTANCE, LPSTR cmd, int)
{
    DWORD pid = strtoul(cmd ? cmd : "", nullptr, 10);
    if (!pid) return;
    HANDLE game = OpenProcess(SYNCHRONIZE, FALSE, pid);
    HANDLE map = OpenFileMappingW(FILE_MAP_READ, FALSE, (L"Local\\spotify-radio-exit-" + std::to_wstring(pid)).c_str());
    const volatile uint8_t* flag = map ? (const volatile uint8_t*)MapViewOfFile(map, FILE_MAP_READ, 0, 0, 1) : nullptr;
    if (!game || !flag) return;
    WaitForSingleObject(game, INFINITE);
    if (!*flag) return;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    LogOpen(g_dir);
    if (!wzspot_media_open(L"Spotify")) return;
    int state = 0;
    for (int i = 0; i < 50 && !wzspot_media_get(nullptr, nullptr, nullptr, 0, &state, nullptr); i++) Sleep(100);
    if (state == 3) {
        wzspot_media_cmd(2);
        for (int i = 0; i < 30 && state == 3; i++) { Sleep(100); wzspot_media_get(nullptr, nullptr, nullptr, 0, &state, nullptr); }
        Log("spotify: pause (the game closed)%s", state == 3 ? ", but it still plays" : "");
    }
    wzspot_media_close();
}

static DWORD WINAPI Boot(LPVOID)
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    LogOpen(g_dir);
    Log("spotify-radio: loaded from %ls", g_dir);
    hooks::Start(g_dir);   // the capture starts only once the title is found in this process
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID reserved)
{
    if (why == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        wzspot_set_module(h);
        GetModuleFileNameW(h, g_dir, MAX_PATH);
        if (wchar_t* s = wcsrchr(g_dir, L'\\')) *s = 0;
        // in rundll32 (WatchExit) the mod stays idle
        wchar_t host[MAX_PATH]; GetModuleFileNameW(nullptr, host, MAX_PATH);
        const wchar_t* hn = wcsrchr(host, L'\\');
        if (hn && !_wcsicmp(hn + 1, L"rundll32.exe")) return TRUE;
        // (nothing heavy under the loader lock: a thread of its own)
        if (HANDLE t = CreateThread(nullptr, 0, Boot, nullptr, 0, nullptr)) CloseHandle(t);
    }
    else if (why == DLL_PROCESS_DETACH && !reserved) {
        radio::Stop();
    }
    return TRUE;
}
