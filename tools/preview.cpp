// preview.exe: the Spotify station outside the game. Spotify's own output is ducked and its captured sound plays here,
// with the trunk rattle, on the default device: to hear the rattle's sync before the game hook exists.
//   preview.exe [seconds, default 0 = until Enter]   (R toggles the rattle)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <conio.h>
#include <cstdio>
#include <vector>
#include <string>
#include "../src/radio.h"
#include "../src/log.h"

int wmain(int argc, wchar_t** argv)
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    wchar_t dir[MAX_PATH]; GetModuleFileNameW(nullptr, dir, MAX_PATH); *wcsrchr(dir, L'\\') = 0;
    LogOpen(dir);
    int seconds = argc > 1 ? _wtoi(argv[1]) : 0;
    if (!radio::Start(dir)) { printf("capture failed\n"); return 1; }
    radio::SetListening(true);

    IMMDeviceEnumerator* en = nullptr; IMMDevice* dev = nullptr; IAudioClient* ac = nullptr; IAudioRenderClient* rc = nullptr;
    CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en));
    en->GetDefaultAudioEndpoint(eRender, eConsole, &dev);
    dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&ac);
    WAVEFORMATEX f{}; f.wFormatTag = WAVE_FORMAT_IEEE_FLOAT; f.nChannels = 2; f.nSamplesPerSec = 48000;
    f.wBitsPerSample = 32; f.nBlockAlign = 8; f.nAvgBytesPerSec = 48000 * 8;
    HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HRESULT hr = ac->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
        AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, 200000, 0, &f, nullptr);
    if (FAILED(hr)) { printf("render init 0x%08lx\n", hr); radio::Stop(); return 1; }
    ac->SetEventHandle(ev);
    ac->GetService(IID_PPV_ARGS(&rc));
    UINT32 size = 0; ac->GetBufferSize(&size);
    ac->Start();
    printf("Spotify station preview: play something in Spotify. R = rattle on/off, Enter = quit\n");
    DWORD t0 = GetTickCount(), lastStat = 0; bool rattle = true;
    std::vector<float> tmp;
    for (;;) {
        WaitForSingleObject(ev, 50);
        UINT32 pad = 0; ac->GetCurrentPadding(&pad);
        UINT32 n = size - pad;
        if (n) {
            BYTE* buf = nullptr;
            if (SUCCEEDED(rc->GetBuffer(n, &buf))) { radio::Render((float*)buf, (int)n); rc->ReleaseBuffer(n, 0); }
        }
        if (_kbhit()) {
            int c = _getch();
            if (c == '\r') break;
            if (c == 'r' || c == 'R') { rattle = !rattle; radio::SetRattle(rattle); printf("rattle %s\n", rattle ? "on" : "off"); }
        }
        DWORD now = GetTickCount();
        if (now - lastStat > 2000) { lastStat = now; printf("status %d\r", radio::Status()); }
        if (seconds && now - t0 > (DWORD)seconds * 1000) break;
    }
    ac->Stop();
    radio::SetListening(false);
    radio::Stop();
    rc->Release(); ac->Release(); dev->Release(); en->Release();
    CoUninitialize();
    return 0;
}
