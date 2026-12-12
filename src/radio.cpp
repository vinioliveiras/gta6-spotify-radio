#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <atomic>
#include <cmath>
#include <mutex>
#include <string>
#include <cstring>
#include <cstdio>
#include "radio.h"
#include "rattle.h"
#include "eq.h"
#include "wzspot.h"
#include "log.h"

namespace radio
{
    static Rattle g_rattle;
    static Eq g_eq;
    static std::atomic<bool> g_started{false}, g_listening{false}, g_rattleOn{true}, g_rattleForced{false}, g_vehicleOnly{true};
    static std::wstring g_ini;
    static std::atomic<float> g_volume{1.2f};
    static std::atomic<bool> g_playPause{true};
    static HANDLE g_iniThread;
    static std::atomic<bool> g_stop{false};

    static const char* kDefaultIni =
        "; Spotify Radio settings. Saved changes apply within a second, also while playing.\r\n"
        "\r\n"
        "[station]\r\n"
        "; The station's loudness in the car (music and rattle): 1 = as Spotify plays it, 2 = twice as loud. Peaks are\r\n"
        "; rounded off softly instead of clipping.\r\n"
        "volume=1.2\r\n"
        "; 1: Spotify plays when you tune in the station and pauses when you turn the radio off, change station or\r\n"
        "; leave the car. 0: Spotify keeps playing as it is.\r\n"
        "playpause=1\r\n"
        "\r\n"
        "[eq]\r\n"
        "; The station's own equalizer, on the music BEFORE the trunk rattle listens for the bass.\r\n"
        "; Turn Spotify's own equalizer off and set it here instead. Values in dB (-12 to 12).\r\n"
        "on=1\r\n"
        "preamp=0\r\n"
        "60=0\r\n"
        "150=0\r\n"
        "400=0\r\n"
        "1000=0\r\n"
        "2400=0\r\n"
        "15000=0\r\n"
        "\r\n"
        "[rattle]\r\n"
        "on=1\r\n"
        "; how loud the trunk metal is against the bass that drives it\r\n"
        "level=2.4\r\n"
        "; how strong a bass hit must be to rattle (0 to 1; higher = only the hard kicks)\r\n"
        "hit=0.3\r\n"
        "; adaptive=0 only: the fastest tempo it follows (BPM), two rattles at least an eighth note of it apart\r\n"
        "maxbpm=180\r\n"
        "; 1: follow each song's own tempo (for the grid below)\r\n"
        "tempo=1\r\n"
        "; 1: a kick is a low rise with a percussive click (a harmonic/percussive split): a bass line alone does not rattle\r\n"
        "hpss=1\r\n"
        "; 1: the rattle only plays in a vehicle; 0: everywhere the station plays\r\n"
        "vehicleonly=1\r\n"
        "; 1: follow the beat's grid: onsets off the places where this song's kicks fall must be much stronger\r\n"
        "grid=1\r\n"

        "; 1: the rattle follows the beats against the music's own bass level, so an equalizer that lifts the bass\r\n"

        "; (Spotify's) keeps its good bass without making the trunk buzz all the time. 0: the old absolute levels.\r\n"

        "adaptive=1\r\n";

    static float IniFloat(const wchar_t* sec, const wchar_t* key, float def, float lo, float hi)
    {
        wchar_t buf[64];
        GetPrivateProfileStringW(sec, key, L"", buf, 64, g_ini.c_str());
        if (!buf[0]) return def;
        float v = (float)_wtof(buf);
        return v < lo ? lo : v > hi ? hi : v;
    }

    static void LoadIni()
    {
        EqSettings s;
        s.on = IniFloat(L"eq", L"on", 1, 0, 1) >= 0.5f;
        s.preampDb = IniFloat(L"eq", L"preamp", 0, -24, 12);
        const wchar_t* keys[EqSettings::Bands] = { L"60", L"150", L"400", L"1000", L"2400", L"15000" };
        for (int i = 0; i < EqSettings::Bands; i++) s.gainDb[i] = IniFloat(L"eq", keys[i], 0, -12, 12);
        g_eq.Set(s, (float)WZSPOT_RATE);
        g_volume = IniFloat(L"station", L"volume", 1.15f, 0, 4);
        g_playPause = IniFloat(L"station", L"playpause", 1, 0, 1) >= 0.5f;
        g_rattleOn = IniFloat(L"rattle", L"on", 1, 0, 1) >= 0.5f;
        g_rattle.recordedLevel = IniFloat(L"rattle", L"level", 2.7f, 0, 4);
        g_rattle.hitAt = IniFloat(L"rattle", L"hit", 0.3f, 0.05f, 1);
        g_rattle.rearmAt = g_rattle.hitAt * 0.5f;
        float maxBpm = IniFloat(L"rattle", L"maxbpm", 180, 60, 400);
        g_rattle.minGap = 30.0f / maxBpm;                  // an eighth note at the fastest tempo
        g_rattle.tempo = IniFloat(L"rattle", L"tempo", 1, 0, 1) >= 0.5f;
        g_rattle.adaptive = IniFloat(L"rattle", L"adaptive", 1, 0, 1) >= 0.5f;
        g_rattle.percussive = IniFloat(L"rattle", L"hpss", 1, 0, 1) >= 0.5f;
        g_rattle.grid = IniFloat(L"rattle", L"grid", 1, 0, 1) >= 0.5f;
        g_vehicleOnly = IniFloat(L"rattle", L"vehicleonly", 1, 0, 1) >= 0.5f;
        Log("settings: volume %.2f, eq %s preamp %.1f [%.1f %.1f %.1f %.1f %.1f %.1f] dB, rattle %s level %.2f hit %.2f maxbpm %.0f adaptive %d hpss %d grid %d vehicleonly %d",
            (float)g_volume, s.on ? "on" : "off", s.preampDb, s.gainDb[0], s.gainDb[1], s.gainDb[2], s.gainDb[3], s.gainDb[4], s.gainDb[5],
            g_rattleOn ? "on" : "off", g_rattle.recordedLevel, g_rattle.hitAt, 30.0f / g_rattle.minGap, (int)g_rattle.adaptive, (int)g_rattle.percussive, (int)g_rattle.grid, (int)g_vehicleOnly.load());
    }

    static FILETIME IniTime()
    {
        WIN32_FILE_ATTRIBUTE_DATA a{};
        GetFileAttributesExW(g_ini.c_str(), GetFileExInfoStandard, &a);
        return a.ftLastWriteTime;
    }

    static DWORD WINAPI IniWatch(LPVOID)
    {
        FILETIME last = IniTime();
        while (!g_stop) {
            Sleep(1000);
            FILETIME t = IniTime();
            if (CompareFileTime(&t, &last)) { last = t; Sleep(100); LoadIni(); }
        }
        return 0;
    }

    bool Start(const wchar_t* folder)
    {
        if (g_started) return true;
        std::wstring wav = std::wstring(folder) + L"\\rattle_long.wav";
        if (g_rattle.Load(wav.c_str(), (float)WZSPOT_RATE)) Log("rattle: loaded %ls", wav.c_str());
        else Log("rattle: %ls missing, no trunk rattle", wav.c_str());
        g_ini = std::wstring(folder) + L"\\spotify-radio.ini";
        if (GetFileAttributesW(g_ini.c_str()) == INVALID_FILE_ATTRIBUTES) {
            if (FILE* f = _wfopen(g_ini.c_str(), L"wb")) { fputs(kDefaultIni, f); fclose(f); Log("settings: wrote %ls", g_ini.c_str()); }
        }
        LoadIni();
        g_stop = false;
        g_iniThread = CreateThread(nullptr, 0, IniWatch, nullptr, 0, nullptr);
        int stale = wzspot_restore_stale();
        if (stale) Log("spotify: gave back %d session volume(s) left by an earlier crash", stale);
        if (!wzspot_open(L"Spotify.exe", 0)) { Log("spotify: capture did not start"); return false; }
        wzspot_set_duck(0.004f);
        g_started = true;
        Log("spotify: capture started (waits for Spotify.exe)");
        return true;
    }

    void Stop()
    {
        if (!g_started) return;
        g_stop = true;
        wzspot_silence(0, 0);
        wzspot_close();
        g_started = false;
    }

    void SetListening(bool on)
    {
        if (g_listening.exchange(on) == on) return;
        // mode 2: Spotify's session is ducked to -48 dB and the capture scaled back (loopback is taken after the session volume)
        wzspot_silence(on ? 1 : 0, 2);
        Log("station %s", on ? "tuned in: Spotify ducked on the speakers" : "left: Spotify's volume given back");
    }

    bool PlayPause() { return g_playPause; }

    void SetRattle(bool on) { g_rattleForced = !on; }
    bool VehicleOnly() { return g_vehicleOnly; }
    // the rattle's counts since the last call (the Watch thread, every ~10 s while the station plays)
    void LogRattle()
    {
        static int hits, kicks, off;
        int h = g_rattle.hits, k = g_rattle.kicks, o = g_rattle.offGrid;
        if (h == hits && k == kicks && o == off) return;
        Log("rattle: %d hits, %d kicks, %d bass notes left out; %.1f BPM", h - hits, k - kicks, o - off, g_rattle.Bpm());
        hits = h; kicks = k; off = o;
    }

    void Render(float* out, int frames)
    {
        int got = g_started ? wzspot_read(out, frames) : 0;
        if (got < frames) memset(out + (size_t)got * 2, 0, (size_t)(frames - got) * 2 * sizeof(float));
        g_eq.Process(out, frames);
        if (g_rattleOn && !g_rattleForced) g_rattle.Process(out, frames, 2);
        float v = g_volume;
        if (v != 1.0f)
            for (int i = 0; i < frames * 2; i++) {
                float x = out[i] * v, a = fabsf(x);
                if (a > 0.8f) x = copysignf(0.8f + 0.2f * tanhf((a - 0.8f) / 0.2f), x);   // soft knee: never past 1
                out[i] = x;
            }
    }

    int Status() { return g_started ? wzspot_status() : 0; }
}
