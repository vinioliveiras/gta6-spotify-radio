#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <atomic>
#include <cmath>
#include <mutex>
#include <string>
#include <cstring>
#include <cstdio>
#include <vector>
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
    static std::atomic<float> g_placesFade{6.0f};   // [places] fade: seconds of crossfade
    static std::atomic<float> g_placesAwayCar{0.0f};  // [places] away_car: seconds out of the car before its radio counts as out of earshot
    static std::atomic<float> g_placesAway{2.0f};  // [places] away: seconds out of earshot before Spotify pauses
    static std::atomic<bool> g_playPause{true};
    static std::atomic<bool> g_pauseOnExit{true};  // [station] pauseonexit
    static std::atomic<int> g_placesMode{1};          // 0 off, 1 clubs (the listed stations), 2 all places
    static std::atomic<float> g_clubVolume{1.0f};
    static std::atomic<int> g_placesGen{0};           // bumped when the places settings change
    static std::mutex g_clubLock;
    static std::vector<uint32_t> g_clubList;          // the nightclubs' stations ([places] clubs=)
    // the nightclub stations learned in game 1.0.2.1 (nightclubs, strip clubs, bars): the default when clubs= is absent
    static const wchar_t* kClubs = L"0xae41bfee,0x131e8287,0xad6a81fd,0x6a029c7c,0xe1d1c26d,0x8f9989f8,0x9aa7edd0,0x12dbf847,0xca57d81c,0x3ede9fc8,0xd62ab46e,0x399f7ac7,0xc2faf71c,0xa4957f6f";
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
        "; 1: Spotify pauses when the game closes, if it was playing through the game. 0: it keeps playing.\r\n"
        "pauseonexit=1\r\n"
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

        "adaptive=1\r\n"
        "\r\n"
        "[places]\r\n"
        "; Spotify where the game plays music in places, with no trunk rattle:\r\n"
        ";   clubs = only in nightclubs (the stations in clubs= below)\r\n"
        ";   all   = every place with music (nightclubs, bars, shops)\r\n"
        ";   off   = only the car radio\r\n"
        "mode=clubs\r\n"
        "; loudness of Spotify in places (1 = as loud as the station in the car)\r\n"
        "volume=1.0\r\n"
        "; seconds the music takes to cross over between the game's and Spotify (0 = a cut, up to 20)\r\n"
        "fade=6\r\n"
        "; seconds after the music goes out of earshot (the car radio and every nightclub) before Spotify pauses; it plays again\r\n"
        "; when a nightclub's music is heard (0 = never pauses)\r\n"
        "away=2\r\n"
        "; seconds out of the car before its radio counts as out of earshot (0 = never: a parked car's radio plays on, as\r\n"
        "; the game's own stations do, until the game stops it)\r\n"
        "away_car=0\r\n"
        "; the nightclubs' stations (these come with the mod). Inside a nightclub that still plays the game's music, press\r\n"
        "; Ctrl+Shift+C to add it (Ctrl+Shift+X removes it again); the game keeps no station names, so they are learned.\r\n"
        "clubs=0xae41bfee,0x131e8287,0xad6a81fd,0x6a029c7c,0xe1d1c26d,0x8f9989f8,0x9aa7edd0,0x12dbf847,0xca57d81c,0x3ede9fc8,0xd62ab46e,0x399f7ac7,0xc2faf71c,0xa4957f6f\r\n";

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
        g_pauseOnExit = IniFloat(L"station", L"pauseonexit", 1, 0, 1) >= 0.5f;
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
        {
            wchar_t buf[2048];
            GetPrivateProfileStringW(L"places", L"mode", L"clubs", buf, 64, g_ini.c_str());
            g_placesMode = !_wcsicmp(buf, L"all") ? 2 : !_wcsicmp(buf, L"off") || !wcscmp(buf, L"0") ? 0 : 1;
            g_clubVolume = IniFloat(L"places", L"volume", 1.0f, 0, 4);
            g_placesFade = IniFloat(L"places", L"fade", 6.0f, 0, 20);
            g_placesAway = IniFloat(L"places", L"away", 2.0f, 0, 600);
            g_placesAwayCar = IniFloat(L"places", L"away_car", 0.0f, 0, 3600);
            GetPrivateProfileStringW(L"places", L"clubs", kClubs, buf, 2048, g_ini.c_str());
            std::vector<uint32_t> list;
            for (wchar_t* tok = wcstok(buf, L" ,;\t", nullptr); tok; tok = wcstok(nullptr, L" ,;\t", nullptr)) {
                wchar_t* e; unsigned long v = wcstoul(tok, &e, 16);
                if (*e || wcslen(tok) < 6 || !v) { Log("settings: [places] clubs: '%ls' is not a station hash, left out", tok); continue; }
                list.push_back((uint32_t)v);
            }
            std::lock_guard<std::mutex> lk(g_clubLock);
            g_clubList = list;
            g_placesGen++;
            const char* m[] = { "off (car only)", "clubs", "all places" };
            Log("settings: places %s, volume %.2f, fade %.1f s, away %.0f s, %zu nightclub station(s)", m[g_placesMode.load()], (float)g_clubVolume, (float)g_placesFade, (float)g_placesAway, list.size());
        }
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
    bool PauseOnExit() { return g_pauseOnExit; }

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

    static void Gain(float* out, int frames, float v)
    {
        if (v == 1.0f) return;
        for (int i = 0; i < frames * 2; i++) {
            float x = out[i] * v, a = fabsf(x);
            if (a > 0.8f) x = copysignf(0.8f + 0.2f * tanhf((a - 0.8f) / 0.2f), x);   // soft knee: never past 1
            out[i] = x;
        }
    }

    void Render(float* out, int frames)
    {
        int got = g_started ? wzspot_read(out, frames) : 0;
        if (got < frames) memset(out + (size_t)got * 2, 0, (size_t)(frames - got) * 2 * sizeof(float));
        g_eq.Process(out, frames);
        if (g_rattleOn && !g_rattleForced) g_rattle.Process(out, frames, 2);
        Gain(out, frames, g_volume);
    }

    // one block of the capture shared by every place that plays it (the mixer thread): the car gets the rattle, the
    // places do not; the capture and the rattle each advance once per block
    static const int MaxBlock = 1024;
    static float g_block[MaxBlock * 2], g_car[MaxBlock * 2], g_place[MaxBlock * 2];
    static int g_frames;
    static bool g_carReady, g_placeReady;

    void NextBlock(int frames)
    {
        if (frames > MaxBlock) frames = MaxBlock;
        g_frames = frames;
        int got = g_started ? wzspot_read(g_block, frames) : 0;
        if (got < frames) memset(g_block + (size_t)got * 2, 0, (size_t)(frames - got) * 2 * sizeof(float));
        g_eq.Process(g_block, frames);
        g_carReady = g_placeReady = false;
    }

    const float* Block(bool car)
    {
        if (car) {
            if (!g_carReady) {
                memcpy(g_car, g_block, (size_t)g_frames * 2 * sizeof(float));
                if (g_rattleOn && !g_rattleForced) g_rattle.Process(g_car, g_frames, 2);
                Gain(g_car, g_frames, g_volume);
                g_carReady = true;
            }
            return g_car;
        }
        if (!g_placeReady) {
            memcpy(g_place, g_block, (size_t)g_frames * 2 * sizeof(float));
            Gain(g_place, g_frames, g_volume * g_clubVolume);
            g_placeReady = true;
        }
        return g_place;
    }

    bool ClubsOn() { return g_placesMode != 0; }
    float PlacesFade() { return g_placesFade; }
    float PlacesAway() { return g_placesAway; }
    float PlacesAwayCar() { return g_placesAwayCar; }
    int PlacesGen() { return g_placesGen; }
    bool ClubStation(uint32_t hash, bool place)
    {
        if (!place) return false;
        int mode = g_placesMode;
        if (mode == 2) return true;
        if (mode == 0) return false;
        std::lock_guard<std::mutex> lk(g_clubLock);
        for (uint32_t h : g_clubList) if (h == hash) return true;
        return false;
    }

    // Ctrl+Shift+C / X inside a nightclub: the place music playing there joins / leaves clubs= (written to the ini)
    int LearnClubs(const uint32_t* hashes, int n, bool add, bool* had)
    {
        std::vector<uint32_t> list;
        int changed = 0;
        {
            std::lock_guard<std::mutex> lk(g_clubLock);
            for (int i = 0; i < n; i++) {
                bool has = false;
                for (size_t k = 0; k < g_clubList.size(); k++)
                    if (g_clubList[k] == hashes[i]) { has = true; if (!add) { g_clubList.erase(g_clubList.begin() + k); changed++; } break; }
                had[i] = has;
                if (add && !has) { g_clubList.push_back(hashes[i]); changed++; }
            }
            list = g_clubList;
            g_placesGen++;
        }
        std::wstring v;
        for (uint32_t h : list) { wchar_t t[16]; swprintf(t, 16, L"%s0x%08x", v.empty() ? L"" : L",", h); v += t; }
        WritePrivateProfileStringW(L"places", L"clubs", v.c_str(), g_ini.c_str());
        return changed;
    }

    int Status() { return g_started ? wzspot_status() : 0; }
}
