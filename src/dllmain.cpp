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
        // (nothing heavy under the loader lock: a thread of its own)
        if (HANDLE t = CreateThread(nullptr, 0, Boot, nullptr, 0, nullptr)) CloseHandle(t);
    }
    else if (why == DLL_PROCESS_DETACH && !reserved) {
        radio::Stop();
    }
    return TRUE;
}
