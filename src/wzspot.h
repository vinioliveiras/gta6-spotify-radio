/* wzspot.dll - the car radio's Spotify source (Unity port): the sound of the user's OWN Spotify desktop app, captured
 * with Windows per-process loopback (WASAPI, Windows 10 2004+), and the system media session (SMTC) for what plays and
 * the transport buttons. No account, no token, nothing leaves the PC. Pull API like wzcef_audio_read: 48 kHz stereo float. */
#pragma once
#include <wchar.h>
#ifdef __cplusplus
extern "C" {
#endif
#if defined(WZSPOT_STATIC)
#define WZ_API
#elif defined(WZSPOT_EXPORTS)
#define WZ_API __declspec(dllexport)
#else
#define WZ_API __declspec(dllimport)
#endif
#define WZSPOT_VERSION 1
#define WZSPOT_RATE 48000
WZ_API int  wzspot_version(void);
/* audio: exe = process name (e.g. L"Spotify.exe"; the root of its process tree is captured) or pid > 0. 1 = started
 * (the app may not be running yet: it is looked for every second). */
WZ_API int  wzspot_open(const wchar_t* exe, unsigned pid);
WZ_API void wzspot_close(void);                      /* stops the capture, gives the app its sound back */
/* bit0 the app is running, bit1 the capture is live, bit2 sound within the last second */
WZ_API int  wzspot_status(void);
/* frames of 48 kHz stereo float into out (0 .. frames); never blocks; the caller fills the rest with silence */
WZ_API int  wzspot_read(float* out, int frames);
WZ_API long wzspot_last_error(void);                 /* HRESULT of the last capture start (0 ok) */
WZ_API int  wzspot_buffered(void);                   /* frames waiting */
WZ_API void wzspot_glitches(int* dry, int* skip);   /* times the ring ran dry / skipped ahead since the last call */
WZ_API void wzspot_rates(long long* read, long long* pushed, int* level);   /* frames read / pushed since the last call, and waiting now */
WZ_API float wzspot_peak(void);                      /* peak of the last read blocks, then eased down */
WZ_API unsigned wzspot_target_pid(void);
/* the app's own speakers: 1 = silent (mode 0: session mute flag, 1: volume 0, 2: DUCK: volume g_duck and the capture scaled back, because the loopback is taken AFTER the session volume: measured, see Docs/decisions), 0 = as it was. Restored on
 * close, when the game ends, by a guard process if the game crashes, and by wzspot_restore_stale() on the next start. */
WZ_API int  wzspot_silence(int on, int mode);
WZ_API void wzspot_set_duck(float v);               /* mode 2: the session's volume (default 0.004 = -48 dB) */
WZ_API float wzspot_comp(void);                      /* the gain the capture is scaled back by (0: none) */
WZ_API int  wzspot_restore_stale(void);              /* number of sessions given back */
WZ_API int  wzspot_session_state(unsigned pid, float* volume, int* muted);   /* test: first session of this process tree */
/* media session; filter = part of the app's id (L"Spotify"), empty: whichever is current (tests only) */
WZ_API int  wzspot_media_open(const wchar_t* filter);
WZ_API void wzspot_media_close(void);
/* state: 0 none, 1 stopped, 2 paused, 3 playing; serial changes when the art did; returns 1 when a session exists */
WZ_API int  wzspot_media_get(char* title, char* artist, char* album, int cap, int* state, int* artSerial);
WZ_API int  wzspot_media_art(unsigned char* buf, int cap, char* mime, int mimeCap);   /* bytes (0: none, <0: too small) */
WZ_API long wzspot_media_artdbg(void);             /* why there is no art (diagnostic) */
WZ_API int  wzspot_media_cmd(int cmd);               /* 1 play, 2 pause, 3 toggle, 4 next, 5 previous */
#ifdef __cplusplus
}
#endif
