// Records Spotify's sound (as the station gets it) to a WAV, for tuning the rattle offline: record.exe out.wav [seconds]
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "../src/wzspot.h"
int wmain(int argc, wchar_t** argv)
{
    if (argc < 2) { printf("record.exe out.wav [seconds]\n"); return 1; }
    int secs = argc > 2 ? _wtoi(argv[2]) : 60;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (!wzspot_open(L"Spotify.exe", 0)) { printf("no capture\n"); return 1; }
    std::vector<float> all; float buf[48000 * 2];
    DWORD t0 = GetTickCount();
    while (GetTickCount() - t0 < (DWORD)secs * 1000) {
        Sleep(20);
        float vol = 1; int muted = 0;
        wzspot_session_state(wzspot_target_pid(), &vol, &muted);
        int n = wzspot_read(buf, 4800);
        float g = vol > 0.0001f && vol < 0.99f ? 1.0f / vol : 1.0f;    // the station has Spotify ducked: undo it
        for (int i = 0; i < n * 2; i++) all.push_back(buf[i] * g);
    }
    wzspot_close();
    FILE* f = _wfopen(argv[1], L"wb"); if (!f) return 1;
    unsigned data = (unsigned)all.size() * 4, rate = 48000, br = rate * 8; unsigned short fmt = 3, ch = 2, ba = 8, bits = 32; unsigned riff = 36 + data, sz = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&sz, 4, 1, f);
    fwrite(&fmt, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&rate, 4, 1, f); fwrite(&br, 4, 1, f); fwrite(&ba, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f); fwrite(all.data(), 4, all.size(), f); fclose(f);
    printf("%zu frames\n", all.size() / 2);
}
