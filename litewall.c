// LiteWall 1.4.0 - tiny live wallpaper for Windows 10/11. Pure Win32 + Media Foundation (MFPlay).
#define UNICODE
#define _UNICODE
#define WINVER 0x0A00
#define _WIN32_WINNT 0x0A00
#define COBJMACROS
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <commdlg.h>
#include <tlhelp32.h>
#include <wtsapi32.h>
#include <mfapi.h>
#include <mfplay.h>
#include <evr.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include "rotmft.h"

#define WM_TRAY (WM_APP + 1)
#define WM_MFP  (WM_APP + 2)
#define APPNAME L"LiteWall"
#define MAXAPPS 20

enum {
    ID_OPEN = 1, ID_PAUSE, ID_MUTE, ID_STOP, ID_AUTO, ID_EXIT, ID_START, ID_AMUTE,
    ID_VOL0 = 10,   // 10..14 => 0,25,50,75,100
    ID_FIT0 = 20,   // 20..22 => fill, fit, stretch
    ID_PFULL = 30, ID_PMAX, ID_PBATT, ID_PSAVER, ID_PLOCK, ID_PDISP, ID_PREMOTE,
    ID_G0 = 40,     // 40..43 => guard off/low/medium/high
    ID_PLI0 = 50,   // 50..54 => change video: on end / 5 / 15 / 30 / 60 min
    ID_SPD0 = 60,   // 60..65 => speed
    ID_SCH0 = 70,   // 70..73 => schedule off + 3 presets
    ID_ROT0 = 80,   // 80..83 => rotate 0/90/180/270
    ID_TR0 = 90,    // 90..93 => transition off/fast/normal/slow
    ID_APPADD0 = 100, // 100..123
    ID_APPDEL0 = 130, // 130..149
    ID_FOLDER = 200, ID_NEXT, ID_SHUF, ID_PURGE
};

typedef struct {
    WCHAR path[MAX_PATH], folder[MAX_PATH];
    int   volume, mute, fit, autostart;
    int   pFull, pMax, pBatt, pSaver, pLock, pDisp, pRemote;
    int   autoMute, guard;
    int   plMode, shuffle, plInt;
    int   speed;                      // percent
    int   rot, transMs;               // rotation degrees, transition length
    int   sched, schedStart, schedEnd;
    int   nApps;
    WCHAR apps[MAXAPPS][64];
} Cfg;

static Cfg   cfg;
static WCHAR iniPath[MAX_PATH], cur[MAX_PATH];
static HWND  hMain, hFade;
static HICON hIcon;
static BOOL  attached, manualPause, errShown, autoMuted, skipGap, sbPlaying, sbFail;
static BOOL  sessLocked, dispOff, appBlocked, schedOff, switching, purged;
static int   trans;                       // 0 idle, 1 fade out, 2 loading, 3 fade in
static ULONGLONG tT0, loopHold;
static UINT loopIv = 40;                 // loop timer period (shorter near the end of a video)
static const WCHAR *pauseWhy;
static WCHAR whyBuf[96], blockedBy[64], removeWhy[128], tipLast[128];
static UINT  WM_TASKBAR;
static int   vidW, vidH;
static ULONGLONG gStart, plNextAt;
static const int speeds[] = {25, 50, 75, 100, 150, 200};
static const int plInts[] = {0, 5, 15, 30, 60};
static const int presets[3][2] = {{18, 6}, {6, 18}, {22, 6}};
static const int rots[] = {0, 90, 180, 270};
static const int transMss[] = {0, 300, 600, 1000};

static const GUID G_DISP_STATE = {0x6fe69556,0x704a,0x47a0,{0x8f,0x24,0xc2,0x8d,0x93,0x6f,0xda,0x47}};

static DWORD rs;
static DWORD Rnd(void) { if (!rs) rs = GetTickCount() | 1; rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }

static void Balloon(const WCHAR *title, const WCHAR *text) {
    NOTIFYICONDATAW n = { sizeof(n) };
    n.hWnd = hMain; n.uID = 1; n.uFlags = NIF_INFO; n.dwInfoFlags = NIIF_INFO;
    lstrcpynW(n.szInfoTitle, title, 64);
    lstrcpynW(n.szInfo, text, 256);
    Shell_NotifyIconW(NIM_MODIFY, &n);
}

static void SetFade(int a) { if (hFade) SetLayeredWindowAttributes(hFade, 0, (BYTE)a, LWA_ALPHA); }
static void TransAbort(void) {
    if (!trans) return;
    trans = 0; KillTimer(hMain, 5);
    if (hFade && IsWindow(hFade)) ShowWindow(hFade, SW_HIDE);
}

/* ---------- settings ---------- */
static int  GI(const WCHAR *k, int d) { return GetPrivateProfileIntW(L"s", k, d, iniPath); }
static void SI(const WCHAR *k, int v) { WCHAR b[16]; wsprintfW(b, L"%d", v); WritePrivateProfileStringW(L"s", k, b, iniPath); }

static void LoadCfg(void) {
    WCHAR dir[MAX_PATH], buf[1400];
    GetEnvironmentVariableW(L"APPDATA", dir, MAX_PATH);
    lstrcatW(dir, L"\\" APPNAME);
    CreateDirectoryW(dir, NULL);
    wsprintfW(iniPath, L"%s\\settings.ini", dir);
    GetPrivateProfileStringW(L"s", L"path", L"", cfg.path, MAX_PATH, iniPath);
    GetPrivateProfileStringW(L"s", L"folder", L"", cfg.folder, MAX_PATH, iniPath);
    cfg.volume    = GI(L"volume", 50);
    cfg.mute      = GI(L"mute", 0);
    cfg.fit       = GI(L"fit", 0);
    cfg.autostart = GI(L"autostart", 0);
    cfg.pFull     = GI(L"pauseFullscreen", 1);
    cfg.pMax      = GI(L"pauseMaximized", 0);
    cfg.pBatt     = GI(L"pauseBattery", 1);
    cfg.pSaver    = GI(L"pauseBatterySaver", 1);
    cfg.pLock     = GI(L"pauseLock", 1);
    cfg.pDisp     = GI(L"pauseDisplayOff", 1);
    cfg.pRemote   = GI(L"pauseRemote", 1);
    cfg.autoMute  = GI(L"autoMute", 1);
    cfg.guard     = GI(L"guard", 2);
    cfg.plMode    = GI(L"playlist", 0);
    cfg.shuffle   = GI(L"shuffle", 1);
    cfg.plInt     = GI(L"changeEveryMin", 0);
    cfg.speed     = GI(L"speedPercent", 100);
    cfg.sched      = GI(L"schedule", 0);
    cfg.schedStart = GI(L"scheduleStartHour", 18);
    cfg.schedEnd   = GI(L"scheduleEndHour", 6);
    cfg.rot       = GI(L"rotate", 0);
    cfg.transMs   = GI(L"transitionMs", 600);
    if (cfg.speed < 10 || cfg.speed > 400) cfg.speed = 100;
    if (cfg.rot != 90 && cfg.rot != 180 && cfg.rot != 270) cfg.rot = 0;
    if (cfg.transMs < 0 || cfg.transMs > 3000) cfg.transMs = 600;
    GetPrivateProfileStringW(L"s", L"blockApps", L"", buf, 1400, iniPath);
    cfg.nApps = 0;
    for (WCHAR *p = buf; *p && cfg.nApps < MAXAPPS; ) {
        WCHAR *e = p; while (*e && *e != L';') e++;
        WCHAR sv = *e; *e = 0;
        if (*p) { lstrcpynW(cfg.apps[cfg.nApps], p, 64); cfg.nApps++; }
        if (!sv) break;
        p = e + 1;
    }
}
static void SaveCfg(void) {
    if (purged) return;                  /* "Remove LiteWall" was used: never write settings again */
    WCHAR buf[1400] = L"";
    WritePrivateProfileStringW(L"s", L"path", cfg.path, iniPath);
    WritePrivateProfileStringW(L"s", L"folder", cfg.folder, iniPath);
    SI(L"volume", cfg.volume);   SI(L"mute", cfg.mute);   SI(L"fit", cfg.fit);
    SI(L"autostart", cfg.autostart);
    SI(L"pauseFullscreen", cfg.pFull);  SI(L"pauseMaximized", cfg.pMax);
    SI(L"pauseBattery", cfg.pBatt);     SI(L"pauseBatterySaver", cfg.pSaver);
    SI(L"pauseLock", cfg.pLock);        SI(L"pauseDisplayOff", cfg.pDisp);
    SI(L"pauseRemote", cfg.pRemote);
    SI(L"autoMute", cfg.autoMute);      SI(L"guard", cfg.guard);
    SI(L"playlist", cfg.plMode);        SI(L"shuffle", cfg.shuffle);
    SI(L"changeEveryMin", cfg.plInt);   SI(L"speedPercent", cfg.speed);
    SI(L"schedule", cfg.sched);
    SI(L"rotate", cfg.rot);             SI(L"transitionMs", cfg.transMs);
    SI(L"scheduleStartHour", cfg.schedStart); SI(L"scheduleEndHour", cfg.schedEnd);
    for (int i = 0; i < cfg.nApps; i++) { if (i) lstrcatW(buf, L";"); lstrcatW(buf, cfg.apps[i]); }
    WritePrivateProfileStringW(L"s", L"blockApps", buf, iniPath);
}
static void SetAutostart(BOOL on) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_SET_VALUE, &k)) return;
    if (on) {
        WCHAR exe[MAX_PATH], cmd[MAX_PATH + 32];
        GetModuleFileNameW(NULL, exe, MAX_PATH);
        wsprintfW(cmd, L"\"%s\" --autostart", exe);
        RegSetValueExW(k, APPNAME, 0, REG_SZ, (BYTE *)cmd, (lstrlenW(cmd) + 1) * sizeof(WCHAR));
    } else RegDeleteValueW(k, APPNAME);
    RegCloseKey(k);
}

/* ---------- MFPlay callback (COM object in plain C) ---------- */
static const GUID IID_CB = {0x766C8FFB,0x5FDB,0x4fea,{0xA2,0x8D,0xB9,0x12,0x99,0x6F,0x51,0xBD}};
typedef struct { IMFPMediaPlayerCallbackVtbl *lpVtbl; int slot; } CB;
/* Two player "slots": the front one is on screen, the other one is a pre-rolled standby used for the seamless loop. */
typedef struct { IMFPMediaPlayer *p; HWND wnd; BOOL rdy; LONGLONG dur; UINT8 gen; CB cb; } Slot;
static Slot S[2];
static int  fr;                                    /* index of the front slot */
#define player (S[fr].p)
#define hWall  (S[fr].wnd)
#define ready  (S[fr].rdy)
#define gDur   (S[fr].dur)
static HRESULT STDMETHODCALLTYPE CB_QI(IMFPMediaPlayerCallback *t, REFIID r, void **o) {
    if (IsEqualIID(r, &IID_IUnknown) || IsEqualIID(r, &IID_CB)) { *o = t; return S_OK; }
    *o = NULL; return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE CB_AddRef(IMFPMediaPlayerCallback *t) { (void)t; return 2; }
static ULONG STDMETHODCALLTYPE CB_Release(IMFPMediaPlayerCallback *t) { (void)t; return 1; }
static void STDMETHODCALLTYPE CB_Event(IMFPMediaPlayerCallback *t, MFP_EVENT_HEADER *h) {
    CB *c = (CB *)t;
    PostMessageW(hMain, WM_MFP, ((WPARAM)S[c->slot].gen << 24) | ((WPARAM)c->slot << 16) | ((WPARAM)h->eEventType & 0xffff),
                 (LPARAM)h->hrEvent);
}
static IMFPMediaPlayerCallbackVtbl cbVtbl = { CB_QI, CB_AddRef, CB_Release, CB_Event };

/* ---------- playlist ---------- */
static WCHAR **plist;
static int plN, plIdx = -1;
static BOOL IsVid(const WCHAR *n) {
    static const WCHAR *ex[] = {L".mp4", L".m4v", L".mov", L".wmv", L".avi", L".mpg", L".mpeg"};
    const WCHAR *d = NULL;
    for (const WCHAR *p = n; *p; p++) if (*p == L'.') d = p;
    if (!d) return FALSE;
    for (int i = 0; i < 7; i++) if (!lstrcmpiW(d, ex[i])) return TRUE;
    return FALSE;
}
static void PlFree(void) {
    for (int i = 0; i < plN; i++) HeapFree(GetProcessHeap(), 0, plist[i]);
    if (plist) HeapFree(GetProcessHeap(), 0, plist);
    plist = NULL; plN = 0; plIdx = -1;
}
static int PlScan(void) {
    PlFree();
    if (!cfg.folder[0]) return 0;
    WCHAR pat[MAX_PATH + 8];
    wsprintfW(pat, L"%s\\*", cfg.folder);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    int cap = 0;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !IsVid(fd.cFileName)) continue;
        if (plN >= cap) {
            cap = cap ? cap * 2 : 32;
            plist = plist ? HeapReAlloc(GetProcessHeap(), 0, plist, cap * sizeof(WCHAR *))
                          : HeapAlloc(GetProcessHeap(), 0, cap * sizeof(WCHAR *));
            if (!plist) { plN = 0; break; }
        }
        int n = lstrlenW(cfg.folder) + lstrlenW(fd.cFileName) + 2;
        WCHAR *s = HeapAlloc(GetProcessHeap(), 0, n * sizeof(WCHAR));
        if (!s) break;
        wsprintfW(s, L"%s\\%s", cfg.folder, fd.cFileName);
        plist[plN++] = s;
    } while (FindNextFileW(h, &fd) && plN < 2000);
    FindClose(h);
    return plN;
}
static void PlInit(void) {
    if (PlScan() > 0) {
        plIdx = cfg.shuffle ? (int)(Rnd() % plN) : 0;
        lstrcpynW(cur, plist[plIdx], MAX_PATH);
    } else cur[0] = 0;
}
static BOOL HaveSource(void) { return cfg.plMode ? plN > 0 : cfg.path[0] != 0; }

/* ---------- player ---------- */
static void ApplyAudio(void) {
    if (!player) return;
    IMFPMediaPlayer_SetMute(player, cfg.mute || autoMuted);
    IMFPMediaPlayer_SetVolume(player, cfg.volume / 100.0f);
}
static void ApplySpeed(void) {
    for (int k = 0; k < 2; k++) if (S[k].p) IMFPMediaPlayer_SetRate(S[k].p, cfg.speed / 100.0f);
}
static void LayoutSlot(int k) {
    if (!S[k].p || !S[k].rdy) return;
    int W = GetSystemMetrics(SM_CXSCREEN), H = GetSystemMetrics(SM_CYSCREEN);
    MFVideoNormalizedRect src = {0.f, 0.f, 1.f, 1.f};
    DWORD ar = MFVideoARMode_None;
    if (cfg.fit == 1) ar = MFVideoARMode_PreservePicture;
    else if (cfg.fit == 0 && vidW > 0 && vidH > 0) {
        double va = (double)vidW / vidH, wa = (double)W / H;
        if (va > wa) { float f = (float)(wa / va); src.left = (1.f - f) / 2; src.right = src.left + f; }
        else         { float f = (float)(va / wa); src.top  = (1.f - f) / 2; src.bottom = src.top + f; }
    }
    IMFPMediaPlayer_SetAspectRatioMode(S[k].p, ar);
    IMFPMediaPlayer_SetVideoSourceRect(S[k].p, &src);
    IMFPMediaPlayer_UpdateVideo(S[k].p);
}
static void Layout(void) {
    if (!hWall) return;
    HWND par = GetParent(hWall);
    int W = GetSystemMetrics(SM_CXSCREEN), H = GetSystemMetrics(SM_CYSCREEN);
    POINT p = {0, 0};
    ScreenToClient(par, &p);
    for (int k = 0; k < 2; k++) {
        if (!S[k].wnd || !IsWindow(S[k].wnd)) continue;
        UINT f = SWP_NOACTIVATE | SWP_NOZORDER;
        if (k == fr) f |= ready ? SWP_SHOWWINDOW : SWP_HIDEWINDOW;
        SetWindowPos(S[k].wnd, NULL, p.x, p.y, W, H, f);
    }
    if (S[1 - fr].wnd && S[fr].wnd)             /* the standby window always stays behind the front one */
        SetWindowPos(S[1 - fr].wnd, S[fr].wnd, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    if (hFade && IsWindow(hFade)) SetWindowPos(hFade, NULL, p.x, p.y, W, H, SWP_NOZORDER | SWP_NOACTIVATE);
    LayoutSlot(0); LayoutSlot(1);
}
static void CloseSlot(int k, BOOL hide) {
    S[k].rdy = FALSE; S[k].dur = 0; S[k].gen++;
    if (S[k].p) { IMFPMediaPlayer_Shutdown(S[k].p); IMFPMediaPlayer_Release(S[k].p); S[k].p = NULL; }
    if (hide && S[k].wnd && IsWindow(S[k].wnd)) ShowWindow(S[k].wnd, SW_HIDE);
}
static void CloseVideo(void) {
    autoMuted = FALSE; sbPlaying = FALSE; sbFail = FALSE;
    if (!switching) TransAbort();
    CloseSlot(0, TRUE); CloseSlot(1, TRUE);
    MSG m; while (PeekMessageW(&m, hMain, WM_MFP, WM_MFP, PM_REMOVE)) {}   // drop stale events
}
static void Fail(const WCHAR *why, HRESULT hr) {
    lstrcpynW(removeWhy, why, 128);
    if (errShown) return;
    errShown = TRUE;
    WCHAR msg[700];
    wsprintfW(msg, L"%s\n\nFile: %s\nError: 0x%08X\n\n"
              L"Tip: use H.264 mp4. HEVC/VP9/AV1/mkv/webm need extra codecs.", why, cur, (unsigned)hr);
    MessageBoxW(NULL, msg, APPNAME, MB_ICONERROR);
}

/* ---------- schedule ---------- */
static BOOL InSchedule(void) {
    SYSTEMTIME t; GetLocalTime(&t);
    int h = t.wHour, s = cfg.schedStart, e = cfg.schedEnd;
    if (s == e) return TRUE;
    return s < e ? (h >= s && h < e) : (h >= s || h < e);
}

/* ---------- auto-mute: other app plays sound ---------- */
static const GUID G_ENUM_CLS = {0xBCDE0395,0xE52F,0x467C,{0x8E,0x3D,0xC4,0x57,0x92,0x91,0x69,0x2E}};
static const GUID G_ENUM_IID = {0xA95664D2,0x9614,0x4F35,{0xA7,0x46,0xDE,0x8D,0xB6,0x36,0x17,0xE6}};
static const GUID G_MGR2_IID = {0x77AA99A0,0x1BD6,0x484F,{0x8B,0xC7,0x2C,0x65,0x4C,0x9A,0x9B,0x6F}};
static const GUID G_CTL2_IID = {0xBFB7FF88,0x7239,0x4FC9,{0x8F,0xA2,0x07,0xC9,0x50,0xBE,0x9C,0x6D}};
static const GUID G_METER_IID= {0xC02216F6,0x8C67,0x4B5B,{0x9D,0x00,0xD0,0x08,0xE7,0x3E,0x00,0x64}};

typedef struct MeterVtbl {
    HRESULT (STDMETHODCALLTYPE *QI)(void *, REFIID, void **);
    ULONG   (STDMETHODCALLTYPE *AddRef)(void *);
    ULONG   (STDMETHODCALLTYPE *Release)(void *);
    HRESULT (STDMETHODCALLTYPE *GetPeakValue)(void *, float *);
} MeterVtbl;
typedef struct { MeterVtbl *lpVtbl; } Meter;

static BOOL OtherAudioPlaying(void) {
    BOOL found = FALSE;
    IMMDeviceEnumerator *en = NULL; IMMDevice *dev = NULL;
    IAudioSessionManager2 *mgr = NULL; IAudioSessionEnumerator *se = NULL;
    if (FAILED(CoCreateInstance(&G_ENUM_CLS, NULL, CLSCTX_ALL, &G_ENUM_IID, (void **)&en))) return FALSE;
    if (SUCCEEDED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(en, eRender, eMultimedia, &dev)) &&
        SUCCEEDED(IMMDevice_Activate(dev, &G_MGR2_IID, CLSCTX_ALL, NULL, (void **)&mgr)) &&
        SUCCEEDED(IAudioSessionManager2_GetSessionEnumerator(mgr, &se))) {
        int n = 0;
        IAudioSessionEnumerator_GetCount(se, &n);
        for (int i = 0; i < n && !found; i++) {
            IAudioSessionControl *c = NULL;
            if (FAILED(IAudioSessionEnumerator_GetSession(se, i, &c)) || !c) continue;
            IAudioSessionControl2 *c2 = NULL;
            if (SUCCEEDED(IAudioSessionControl_QueryInterface(c, &G_CTL2_IID, (void **)&c2))) {
                DWORD pid = 0; AudioSessionState st = AudioSessionStateInactive;
                if (IAudioSessionControl2_IsSystemSoundsSession(c2) != S_OK &&
                    SUCCEEDED(IAudioSessionControl2_GetProcessId(c2, &pid)) && pid != GetCurrentProcessId() &&
                    SUCCEEDED(IAudioSessionControl_GetState(c, &st)) && st == AudioSessionStateActive) {
                    Meter *mi = NULL; float pk = 0;
                    if (SUCCEEDED(IAudioSessionControl_QueryInterface(c, &G_METER_IID, (void **)&mi))) {
                        mi->lpVtbl->GetPeakValue(mi, &pk);
                        mi->lpVtbl->Release(mi);
                        if (pk > 0.001f) found = TRUE;
                    }
                }
                IAudioSessionControl2_Release(c2);
            }
            IAudioSessionControl_Release(c);
        }
    }
    if (se)  IAudioSessionEnumerator_Release(se);
    if (mgr) IAudioSessionManager2_Release(mgr);
    if (dev) IMMDevice_Release(dev);
    IMMDeviceEnumerator_Release(en);
    return found;
}
static void AudioTick(void) {
    static int quiet;
    if (!cfg.autoMute || !player || !ready || manualPause || cfg.mute) {
        if (autoMuted) { autoMuted = FALSE; ApplyAudio(); }
        return;
    }
    if (OtherAudioPlaying()) {
        quiet = 0;
        if (!autoMuted) { autoMuted = TRUE; ApplyAudio(); }
    } else if (autoMuted && ++quiet >= 3) {   // ~2s of silence => unmute
        autoMuted = FALSE; ApplyAudio();
    }
}

/* ---------- performance guard: remove wallpaper when PC struggles ---------- */
static ULONGLONG gLast, gGrace, gI, gK, gU, gStrike[3];
static int gCpuN, gMemN, gIdx;
static void GuardReset(void) { gLast = 0; gK = 0; gCpuN = gMemN = 0; }
static ULONGLONG FT(FILETIME f) { return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime; }
static void Trip(const WCHAR *why) {
    WCHAR b[256];
    CloseVideo();
    GuardReset();
    lstrcpynW(removeWhy, why, 128);
    wsprintfW(b, L"%s. Wallpaper removed to free resources. Tray > Start wallpaper to resume.", why);
    Balloon(APPNAME L" stopped", b);
}
static void GuardTick(void) {
    int g = cfg.guard;
    if (g < 1 || g > 3) return;
    static const double cpuT[4] = {0, 97, 92, 85}, memT[4] = {0, 95, 92, 88};
    static const int need[4] = {0, 20, 12, 8};
    ULONGLONG now = GetTickCount64();
    ULONGLONG gap = gLast ? now - gLast : 1000;
    gLast = now;
    FILETIME i, k, u;
    GetSystemTimes(&i, &k, &u);
    ULONGLONG I = FT(i), K = FT(k), U = FT(u);
    double busy = 0;
    if (gK) {
        ULONGLONG dt = (K - gK) + (U - gU), di = I - gI;     // kernel time includes idle
        if (dt) busy = 100.0 * (double)(dt - di) / (double)dt;
    }
    gI = I; gK = K; gU = U;
    if (skipGap) { skipGap = FALSE; gCpuN = gMemN = 0; return; }   // resume from sleep
    if (now < gGrace) { gCpuN = gMemN = 0; return; }
    MEMORYSTATUSEX ms = { sizeof(ms) };
    GlobalMemoryStatusEx(&ms);
    gCpuN = (busy >= cpuT[g]) ? gCpuN + 1 : 0;
    gMemN = (ms.dwMemoryLoad >= memT[g]) ? gMemN + 1 : 0;
    if (gap > 2500) {                                        // our 1s tick was delayed => system stalled
        gStrike[gIdx] = now; gIdx = (gIdx + 1) % 3;
        if (gStrike[gIdx] && now - gStrike[gIdx] < 30000) { Trip(L"System lag detected"); return; }
    }
    if (gCpuN >= need[g]) { Trip(L"CPU usage stayed very high"); return; }
    if (gMemN >= need[g]) { Trip(L"RAM almost full"); return; }
}

/* ---------- start / next ---------- */
static HRESULT StartRotated(int k) {      // software rotation: our own MFT inserted as an MFPlay effect
    IMFPMediaPlayer *p = NULL;
    HRESULT hr = MFPCreateMediaPlayer(NULL, FALSE, 0, (IMFPMediaPlayerCallback *)&S[k].cb, S[k].wnd, &p);
    if (FAILED(hr)) return hr;
    IMFTransform *mft = RotMftCreate(cfg.rot);
    if (!mft) { IMFPMediaPlayer_Shutdown(p); IMFPMediaPlayer_Release(p); return E_OUTOFMEMORY; }
    hr = IMFPMediaPlayer_InsertEffect(p, (IUnknown *)mft, FALSE);          /* required effect */
    IMFTransform_Release(mft);
    IMFPMediaItem *it = NULL;
    if (SUCCEEDED(hr)) hr = IMFPMediaPlayer_CreateMediaItemFromURL(p, cur, TRUE, 0, &it);
    if (SUCCEEDED(hr)) { hr = IMFPMediaPlayer_SetMediaItem(p, it); IMFPMediaItem_Release(it); }
    if (FAILED(hr)) { IMFPMediaPlayer_Shutdown(p); IMFPMediaPlayer_Release(p); return hr; }
    S[k].p = p;
    return S_OK;
}
static void RotateFailed(HRESULT hr) {   // turn rotation off and say so
    WCHAR b[160];
    cfg.rot = 0;
    SaveCfg();
    wsprintfW(b, L"Rotation could not be applied (error 0x%08X) and was turned off.", (unsigned)hr);
    Balloon(APPNAME, b);
}
static void StartVideo(BOOL notify) {
    CloseVideo();
    GuardReset(); gGrace = GetTickCount64() + 30000; gStrike[0] = gStrike[1] = gStrike[2] = 0;
    errShown = FALSE; plNextAt = 0;
    if (!cfg.plMode) lstrcpynW(cur, cfg.path, MAX_PATH);
    if (!hWall || !cur[0]) return;
    if (cfg.sched && !InSchedule()) {
        schedOff = TRUE;
        wsprintfW(removeWhy, L"outside schedule (%02d:00-%02d:00)", cfg.schedStart, cfg.schedEnd);
        if (notify) {
            WCHAR b[128];
            wsprintfW(b, L"Outside schedule. Wallpaper starts at %02d:00.", cfg.schedStart);
            Balloon(APPNAME, b);
        }
        return;
    }
    schedOff = FALSE;
    if (GetFileAttributesW(cur) == INVALID_FILE_ATTRIBUTES) { Fail(L"File not found.", 0x80070002); return; }
    HRESULT hr = S_OK;
    if (cfg.rot) { hr = StartRotated(fr); if (FAILED(hr)) { player = NULL; RotateFailed(hr); } }
    if (!cfg.rot) hr = MFPCreateMediaPlayer(cur, !manualPause, 0, (IMFPMediaPlayerCallback *)&S[fr].cb, hWall, &player);
    if (FAILED(hr)) { player = NULL; Fail(L"Cannot create player.", hr); return; }
    removeWhy[0] = 0;
    gStart = GetTickCount64();
    if (cfg.plMode && plN > 1 && cfg.plInt > 0) plNextAt = gStart + (ULONGLONG)cfg.plInt * 60000;
}
static void PlNext(void) {
    if (!cfg.plMode || plN < 1) return;
    if (plN == 1) plIdx = 0;
    else if (cfg.shuffle) { int n; do n = (int)(Rnd() % plN); while (n == plIdx); plIdx = n; }
    else plIdx = (plIdx + 1) % plN;
    lstrcpynW(cur, plist[plIdx], MAX_PATH);
    StartVideo(FALSE);
}
/* switch to the next playlist video with a fade through black */
static void BeginSwitch(void) {
    if (!cfg.plMode || plN < 1 || trans) return;
    if (cfg.transMs <= 0 || !hFade || !IsWindow(hFade) || !ready) { PlNext(); return; }
    Layout();
    SetFade(0);
    SetWindowPos(hFade, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    trans = 1; tT0 = GetTickCount64();
    SetTimer(hMain, 5, 15, NULL);
}
static void TransTick(void) {
    ULONGLONG now = GetTickCount64(), e = now - tT0;
    ULONGLONG ms = cfg.transMs > 0 ? (ULONGLONG)cfg.transMs : 1;
    if (trans == 1) {
        SetFade(e >= ms ? 255 : (int)(255 * e / ms));
        if (e >= ms) { switching = TRUE; PlNext(); switching = FALSE; trans = 2; tT0 = now; }
    } else if (trans == 2) {
        if (!player || (ready && e > 250) || e > 5000) { trans = 3; tT0 = now; }
    } else if (trans == 3) {
        SetFade(e >= ms ? 0 : 255 - (int)(255 * e / ms));
        if (e >= ms) TransAbort();
    }
}
/* ---------- seamless infinite loop ----------
 * A single player always shows a hitch when it rewinds. So, about 2.5 s before the end, a second player is opened
 * in a hidden-behind window and pre-rolled (first frame decoded and shown, muted). A few ms before the end it is
 * started and its window is raised over the first one: the picture never stops. The finished player is closed. */
static void LoopTimer(UINT iv) { if (iv != loopIv) { loopIv = iv; SetTimer(hMain, 4, iv, NULL); } }
static void StartStandby(void) {
    int k = 1 - fr;
    if (S[k].p || !S[k].wnd || sbFail) return;
    HRESULT hr = cfg.rot ? StartRotated(k)
                         : MFPCreateMediaPlayer(cur, FALSE, 0, (IMFPMediaPlayerCallback *)&S[k].cb, S[k].wnd, &S[k].p);
    if (FAILED(hr)) { S[k].p = NULL; sbFail = TRUE; return; }
    sbPlaying = FALSE;
}
static void SwapToStandby(void) {
    int old = fr, nw = 1 - fr;
    if (!S[nw].p || !S[nw].rdy) return;
    if (!sbPlaying) IMFPMediaPlayer_Play(S[nw].p);
    SetWindowPos(S[nw].wnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    IMFPMediaPlayer_UpdateVideo(S[nw].p);
    fr = nw;
    ApplyAudio();                               /* the new front player gets the real volume / mute state */
    CloseSlot(old, FALSE);                      /* finished player: window stays, hidden behind the new one */
    sbPlaying = FALSE; sbFail = FALSE;
    gStart = GetTickCount64(); loopHold = gStart + 500;
}
static void LoopTick(void) {
    if (!player || !ready || gDur <= 0 || trans) return;
    ULONGLONG now = GetTickCount64();
    if (now < loopHold) return;
    MFP_MEDIAPLAYER_STATE st;
    if (FAILED(IMFPMediaPlayer_GetState(player, &st)) || st != MFP_MEDIAPLAYER_STATE_PLAYING) { LoopTimer(100); return; }
    PROPVARIANT p; p.vt = VT_EMPTY;
    if (FAILED(IMFPMediaPlayer_GetPosition(player, &MFP_POSITIONTYPE_100NS, &p)) || p.vt != VT_I8) return;
    double spd = cfg.speed / 100.0;
    double totalMs = (double)gDur / 10000.0 / spd;
    double remMs = (double)(gDur - p.hVal.QuadPart) / 10000.0 / spd;        /* real time left in this video */
    BOOL advance = cfg.plMode && plN > 1 && cfg.plInt == 0;

    if (advance) {                                                          /* playlist: go to the next video */
        double leadMs = 120.0 + (cfg.transMs > 0 ? cfg.transMs : 0);
        if (totalMs < leadMs * 2 || remMs > leadMs) { LoopTimer(remMs < leadMs + 400.0 ? 15 : 100); return; }
        loopHold = now + 3000; BeginSwitch(); return;
    }
    int k = 1 - fr;
    BOOL longClip = totalMs >= 3000.0;
    if (longClip) {                                                         /* seamless loop with the standby player */
        if (remMs > 2500.0) { LoopTimer(100); return; }
        if (!S[k].p) StartStandby();
        LoopTimer(remMs > 400.0 ? 50 : 10);
        if (S[k].p && S[k].rdy) {
            if (!sbPlaying && remMs <= 60.0) { IMFPMediaPlayer_Play(S[k].p); sbPlaying = TRUE; }
            if (remMs <= 15.0) { SwapToStandby(); return; }
            return;
        }
    }
    if (remMs <= 120.0) {                                                   /* fallback: short clip or standby not ready */
        PROPVARIANT v; v.vt = VT_I8; v.hVal.QuadPart = 0;
        IMFPMediaPlayer_SetPosition(player, &MFP_POSITIONTYPE_100NS, &v);
        loopHold = now + 800;
    }
}

/* ---------- "Remove LiteWall": erase every trace except the exe ---------- */
static void DelRegValue(const WCHAR *sub, const WCHAR *val) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, sub, 0, KEY_SET_VALUE, &k) == ERROR_SUCCESS) { RegDeleteValueW(k, val); RegCloseKey(k); }
}
static BOOL PurgeAll(void) {
    if (MessageBoxW(NULL,
            L"Remove LiteWall from this PC?\n\n"
            L"This deletes all LiteWall settings and saved data and the Windows startup entry, "
            L"so it is as if LiteWall never ran on this PC.\n"
            L"The LiteWall.exe file itself is NOT deleted.\n\n"
            L"LiteWall will close. Continue?", APPNAME, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return FALSE;
    purged = TRUE;                                   /* from now on SaveCfg() does nothing */
    CloseVideo();
    SetAutostart(FALSE);                             /* HKCU\...\Run\LiteWall */
    DelRegValue(L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run", APPNAME);
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\" APPNAME);
    WCHAR dir[MAX_PATH + 2];
    GetEnvironmentVariableW(L"APPDATA", dir, MAX_PATH);
    lstrcatW(dir, L"\\" APPNAME);                    /* %APPDATA%\LiteWall (settings.ini lives here) */
    dir[lstrlenW(dir) + 1] = 0;                      /* double NUL for SHFileOperation */
    SHFILEOPSTRUCTW op = {0};
    op.wFunc = FO_DELETE; op.pFrom = dir;
    op.fFlags = FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
    SHFileOperationW(&op);
    MessageBoxW(NULL, L"All LiteWall data was removed from this PC.\nYou can delete LiteWall.exe now if you want.",
                APPNAME, MB_ICONINFORMATION);
    return TRUE;
}

/* ---------- WorkerW attach ---------- */
static BOOL CALLBACK EnumProc(HWND top, LPARAM lp) {
    if (FindWindowExW(top, NULL, L"SHELLDLL_DefView", NULL))
        *(HWND *)lp = FindWindowExW(NULL, top, L"WorkerW", NULL);
    return TRUE;
}
static HWND FindWorker(void) {
    HWND prog = FindWindowW(L"Progman", NULL);
    if (!prog) return NULL;
    DWORD_PTR r;
    SendMessageTimeoutW(prog, 0x052C, 0xD, 1, SMTO_NORMAL, 1000, &r);
    SendMessageTimeoutW(prog, 0x052C, 0, 0, SMTO_NORMAL, 1000, &r);
    HWND w = NULL;
    EnumWindows(EnumProc, (LPARAM)&w);
    if (!w) w = FindWindowExW(prog, NULL, L"WorkerW", NULL);
    return w;
}
static LRESULT CALLBACK WallProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    Slot *s = &S[(int)GetWindowLongPtrW(h, GWLP_USERDATA) & 1];
    switch (m) {
    case WM_ERASEBKGND: {
        if (s->rdy) return 1;                /* never paint black over a playing video */
        RECT r; GetClientRect(h, &r);
        FillRect((HDC)w, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
        return 1;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps; BeginPaint(h, &ps);
        if (s->p && s->rdy) IMFPMediaPlayer_UpdateVideo(s->p);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SIZE:
        if (s->p && s->rdy) IMFPMediaPlayer_UpdateVideo(s->p);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
static BOOL TryAttach(void) {
    HWND worker = FindWorker();
    if (!worker) return FALSE;
    LONG_PTR st;
    for (int k = 0; k < 2; k++) {
        if (!S[k].wnd || !IsWindow(S[k].wnd)) {
            S[k].wnd = CreateWindowExW(WS_EX_NOACTIVATE, L"LiteWallWall", APPNAME, WS_POPUP,
                                       0, 0, 100, 100, NULL, NULL, GetModuleHandleW(NULL), NULL);
            if (!S[k].wnd) return FALSE;
            SetWindowLongPtrW(S[k].wnd, GWLP_USERDATA, (LONG_PTR)k);
        }
        SetParent(S[k].wnd, worker);
        st = GetWindowLongPtrW(S[k].wnd, GWL_STYLE);
        SetWindowLongPtrW(S[k].wnd, GWL_STYLE, (st & ~(WS_POPUP | WS_VISIBLE)) | WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS);
        SetWindowPos(S[k].wnd, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    if (!hFade || !IsWindow(hFade))
        hFade = CreateWindowExW(WS_EX_LAYERED | WS_EX_NOACTIVATE, L"LiteWallFade", APPNAME, WS_POPUP,
                                0, 0, 100, 100, NULL, NULL, GetModuleHandleW(NULL), NULL);
    if (hFade) {
        SetParent(hFade, worker);
        st = GetWindowLongPtrW(hFade, GWL_STYLE);
        SetWindowLongPtrW(hFade, GWL_STYLE, (st & ~(WS_POPUP | WS_VISIBLE)) | WS_CHILD);
        SetFade(0);
    }
    attached = TRUE;
    Layout();
    if (HaveSource() && !player && !schedOff) StartVideo(FALSE);
    return TRUE;
}
static void ResetWall(void) {          // explorer restarted
    CloseVideo();
    lstrcpyW(removeWhy, L"restarting after Explorer restart");
    if (hFade && IsWindow(hFade)) DestroyWindow(hFade);
    for (int k = 0; k < 2; k++) { if (S[k].wnd && IsWindow(S[k].wnd)) DestroyWindow(S[k].wnd); S[k].wnd = NULL; }
    hFade = NULL; attached = FALSE;
}

/* ---------- pause rules ---------- */
static BOOL IsShellWnd(HWND w) {
    WCHAR c[64];
    if (w == hMain) return TRUE;
    GetClassNameW(w, c, 64);
    return !lstrcmpW(c, L"Progman") || !lstrcmpW(c, L"WorkerW") ||
           !lstrcmpW(c, L"Shell_TrayWnd") || !lstrcmpW(c, L"SHELLDLL_DefView") ||
           !lstrcmpW(c, L"#32768");
}
static void CheckApps(void) {
    appBlocked = FALSE;
    if (!cfg.nApps) return;
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (s == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe = { sizeof(pe) };
    if (Process32FirstW(s, &pe)) {
        do {
            for (int i = 0; i < cfg.nApps; i++)
                if (!lstrcmpiW(pe.szExeFile, cfg.apps[i])) { appBlocked = TRUE; lstrcpynW(blockedBy, cfg.apps[i], 64); break; }
        } while (!appBlocked && Process32NextW(s, &pe));
    }
    CloseHandle(s);
}
static BOOL ShouldPause(void) {
    pauseWhy = NULL;
    if (appBlocked) { wsprintfW(whyBuf, L"app running: %s", blockedBy); pauseWhy = whyBuf; return TRUE; }
    if (cfg.pLock && sessLocked) { pauseWhy = L"PC is locked"; return TRUE; }
    if (cfg.pDisp && dispOff) { pauseWhy = L"display is off"; return TRUE; }
    if (cfg.pRemote && GetSystemMetrics(SM_REMOTESESSION)) { pauseWhy = L"remote session"; return TRUE; }
    SYSTEM_POWER_STATUS s;
    if (GetSystemPowerStatus(&s)) {
        if (cfg.pBatt  && s.ACLineStatus == 0) { pauseWhy = L"running on battery"; return TRUE; }
        if (cfg.pSaver && (s.SystemStatusFlag & 1)) { pauseWhy = L"battery saver is on"; return TRUE; }
    }
    if (cfg.pFull || cfg.pMax) {
        HWND fg = GetForegroundWindow();
        if (fg && IsWindowVisible(fg) && !IsIconic(fg) && !IsShellWnd(fg)) {
            if (cfg.pMax && IsZoomed(fg)) { pauseWhy = L"maximized window"; return TRUE; }
            if (cfg.pFull) {
                RECT r; MONITORINFO mi = { sizeof(mi) };
                GetWindowRect(fg, &r);
                if (GetMonitorInfoW(MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST), &mi) &&
                    r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top &&
                    r.right >= mi.rcMonitor.right && r.bottom >= mi.rcMonitor.bottom) {
                    pauseWhy = L"fullscreen app"; return TRUE;
                }
            }
        }
    }
    return FALSE;
}

/* ---------- status text (menu + tray tooltip) ---------- */
static void StatusText(WCHAR *o) {          // o: at least 128 WCHARs
    if (!HaveSource())  { lstrcpyW(o, L"No wallpaper selected"); return; }
    if (!attached)      { lstrcpyW(o, L"Waiting for the desktop"); return; }
    if (!player)        { wsprintfW(o, removeWhy[0] ? L"Removed - %s" : L"Removed", removeWhy); return; }
    if (!ready)         { lstrcpyW(o, L"Loading..."); return; }
    MFP_MEDIAPLAYER_STATE st = MFP_MEDIAPLAYER_STATE_EMPTY;
    IMFPMediaPlayer_GetState(player, &st);
    if (st == MFP_MEDIAPLAYER_STATE_PAUSED) {
        if (manualPause) lstrcpyW(o, L"Paused - by you");
        else wsprintfW(o, L"Paused - %s", pauseWhy ? pauseWhy : L"pause rule");
    } else if (st == MFP_MEDIAPLAYER_STATE_PLAYING) {
        lstrcpyW(o, autoMuted ? L"Running (muted: other sound is playing)" : L"Running");
    } else lstrcpyW(o, L"Stopped");
}
static void UpdateTip(void) {
    WCHAR s[128], t[128];
    StatusText(s);
    wsprintfW(t, APPNAME L": %s", s);
    if (!lstrcmpW(t, tipLast)) return;
    lstrcpyW(tipLast, t);
    NOTIFYICONDATAW n = { sizeof(n) };
    n.hWnd = hMain; n.uID = 1; n.uFlags = NIF_TIP;
    lstrcpynW(n.szTip, t, 128);
    Shell_NotifyIconW(NIM_MODIFY, &n);
}
static void Tick(void) {
    static int appN;
    if ((S[0].wnd && !IsWindow(S[0].wnd)) || (S[1].wnd && !IsWindow(S[1].wnd))) ResetWall();
    if (hFade && !IsWindow(hFade)) hFade = NULL;
    if (!attached) { TryAttach(); UpdateTip(); return; }

    if (cfg.sched) {                                   // schedule: stop outside window, start inside
        BOOL in = InSchedule();
        if (!in && player) {
            CloseVideo(); schedOff = TRUE;
            wsprintfW(removeWhy, L"outside schedule (%02d:00-%02d:00)", cfg.schedStart, cfg.schedEnd);
        }
        else if (in && schedOff && HaveSource()) StartVideo(FALSE);
    }
    if (++appN >= 3) { appN = 0; CheckApps(); }

    if (!player || !ready) { GuardReset(); UpdateTip(); return; }
    MFP_MEDIAPLAYER_STATE st;
    if (FAILED(IMFPMediaPlayer_GetState(player, &st))) return;
    BOOL want = !manualPause && !ShouldPause();
    if (!want && st == MFP_MEDIAPLAYER_STATE_PLAYING) IMFPMediaPlayer_Pause(player);
    else if (want && st == MFP_MEDIAPLAYER_STATE_PAUSED) IMFPMediaPlayer_Play(player);
    if (want && st == MFP_MEDIAPLAYER_STATE_PLAYING) {
        if (plNextAt && GetTickCount64() >= plNextAt) { plNextAt = 0; BeginSwitch(); UpdateTip(); return; }
        GuardTick();
    } else GuardReset();
    UpdateTip();
}
static void OnStandby(int k, int type, HRESULT hr) {    // events of the pre-rolled standby player
    if (!S[k].p) return;
    if (FAILED(hr)) { if (!S[k].rdy) { CloseSlot(k, FALSE); sbFail = TRUE; } return; }
    if (type == MFP_EVENT_TYPE_MEDIAITEM_SET) {
        PROPVARIANT dv; dv.vt = VT_EMPTY; S[k].dur = 0;
        if (SUCCEEDED(IMFPMediaPlayer_GetDuration(S[k].p, &MFP_POSITIONTYPE_100NS, &dv)) && dv.vt == VT_I8) S[k].dur = dv.hVal.QuadPart;
        S[k].rdy = TRUE;
        IMFPMediaPlayer_SetMute(S[k].p, TRUE);                           /* silent until it takes over */
        IMFPMediaPlayer_SetRate(S[k].p, cfg.speed / 100.0f);
        LayoutSlot(k);
        IMFPMediaPlayer_Play(S[k].p);                                    /* pre-roll: decode + show the first frame, then wait */
        IMFPMediaPlayer_Pause(S[k].p);
        SetWindowPos(S[k].wnd, S[fr].wnd, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        IMFPMediaPlayer_UpdateVideo(S[k].p);
    }
}
static void OnMfp(int slot, int gen, int type, HRESULT hr) {
    if (slot < 0 || slot > 1 || (UINT8)gen != S[slot].gen) return;      // stale event of a closed player
    if (slot != fr) { OnStandby(slot, type, hr); return; }
    if (!player) return;
    if (FAILED(hr) && type != MFP_EVENT_TYPE_PLAYBACK_ENDED) {
        if (!ready && cfg.rot) { CloseVideo(); RotateFailed(hr); StartVideo(FALSE); return; }
        if (!ready) { CloseVideo(); Fail(L"Cannot play this video.", hr); }
        return;
    }
    if (type == MFP_EVENT_TYPE_MEDIAITEM_SET) {
        SIZE sz = {0}, ar = {0};
        if (SUCCEEDED(IMFPMediaPlayer_GetNativeVideoSize(player, &sz, &ar))) { vidW = sz.cx; vidH = sz.cy; }
        if (cfg.rot && g_rotOutW > 0 && g_rotOutH > 0) { vidW = (int)g_rotOutW; vidH = (int)g_rotOutH; }   /* rotated size */
        PROPVARIANT dv; dv.vt = VT_EMPTY; gDur = 0;
        if (SUCCEEDED(IMFPMediaPlayer_GetDuration(player, &MFP_POSITIONTYPE_100NS, &dv)) && dv.vt == VT_I8)
            gDur = dv.hVal.QuadPart;
        ready = TRUE; loopHold = GetTickCount64() + 1000;
        ApplyAudio();
        ApplySpeed();
        Layout();
        if (manualPause) IMFPMediaPlayer_Pause(player); else IMFPMediaPlayer_Play(player);
    } else if (type == MFP_EVENT_TYPE_PLAYBACK_ENDED) {
        if (GetTickCount64() - gStart < 1500 || trans) return;
        if (cfg.plMode && plN > 1 && cfg.plInt == 0) { BeginSwitch(); return; }
        if (S[1 - fr].p && S[1 - fr].rdy) { SwapToStandby(); return; }   // missed the swap point: take over now
        PROPVARIANT v; v.vt = VT_I8; v.hVal.QuadPart = 0;
        IMFPMediaPlayer_SetPosition(player, &MFP_POSITIONTYPE_100NS, &v);
        IMFPMediaPlayer_Play(player);
    }
}

/* ---------- tray ---------- */
static void TrayAdd(void) {
    NOTIFYICONDATAW n = { sizeof(n) };
    n.hWnd = hMain; n.uID = 1; n.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    n.uCallbackMessage = WM_TRAY; n.hIcon = hIcon;
    lstrcpyW(n.szTip, APPNAME L" - live wallpaper");
    tipLast[0] = 0;
    Shell_NotifyIconW(NIM_ADD, &n);
}
static void TrayDel(void) {
    NOTIFYICONDATAW n = { sizeof(n) }; n.hWnd = hMain; n.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &n);
}

static WCHAR pick[24][64];
static int nPick;
static BOOL CALLBACK PickEnum(HWND w, LPARAM lp) {
    (void)lp;
    if (nPick >= 24 || !IsWindowVisible(w) || GetWindow(w, GW_OWNER) ||
        (GetWindowLongW(w, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) || GetWindowTextLengthW(w) == 0) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId()) return TRUE;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return TRUE;
    WCHAR full[MAX_PATH]; DWORD n = MAX_PATH;
    if (QueryFullProcessImageNameW(h, 0, full, &n)) {
        const WCHAR *b = full;
        for (const WCHAR *p = full; *p; p++) if (*p == L'\\') b = p + 1;
        static const WCHAR *skip[] = {L"explorer.exe", L"ApplicationFrameHost.exe", L"TextInputHost.exe", L"SearchHost.exe"};
        BOOL ok = TRUE;
        for (int i = 0; i < 4; i++) if (!lstrcmpiW(b, skip[i])) ok = FALSE;
        for (int i = 0; i < cfg.nApps && ok; i++) if (!lstrcmpiW(b, cfg.apps[i])) ok = FALSE;
        for (int i = 0; i < nPick && ok; i++) if (!lstrcmpiW(b, pick[i])) ok = FALSE;
        if (ok) lstrcpynW(pick[nPick++], b, 64);
    }
    CloseHandle(h);
    return TRUE;
}
#define CK(b) ((b) ? MF_CHECKED : 0)
static void ShowMenu(void) {
    HMENU m = CreatePopupMenu(), vol = CreatePopupMenu(), fit = CreatePopupMenu(), pw = CreatePopupMenu();
    HMENU gd = CreatePopupMenu(), pl = CreatePopupMenu(), pli = CreatePopupMenu(), sp = CreatePopupMenu();
    HMENU sc = CreatePopupMenu(), ap = CreatePopupMenu(), apAdd = CreatePopupMenu(), apDel = CreatePopupMenu();
    HMENU rt = CreatePopupMenu(), tr = CreatePopupMenu();
    static const int vols[] = {0, 25, 50, 75, 100};
    static const WCHAR *vn[] = {L"0%", L"25%", L"50%", L"75%", L"100%"};
    static const WCHAR *fn[] = {L"Fill (crop)", L"Fit (bars)", L"Stretch"};
    static const WCHAR *gn[] = {L"Off", L"Low sensitivity", L"Medium", L"High sensitivity"};
    static const WCHAR *pn[] = {L"When video ends", L"Every 5 minutes", L"Every 15 minutes", L"Every 30 minutes", L"Every hour"};
    static const WCHAR *sn[] = {L"0.25x", L"0.5x", L"0.75x", L"Normal (1x)", L"1.5x", L"2x"};
    static const WCHAR *rn[] = {L"Normal (0\x00b0)", L"90\x00b0 clockwise", L"180\x00b0", L"90\x00b0 counter-clockwise"};
    static const WCHAR *tn[] = {L"Off", L"Fast (0.3 s)", L"Normal (0.6 s)", L"Slow (1 s)"};
    static const WCHAR *schn[] = {L"Always on", L"Only 6 PM - 6 AM", L"Only 6 AM - 6 PM", L"Only 10 PM - 6 AM"};

    for (int i = 0; i < 5; i++) AppendMenuW(vol, MF_STRING | CK(cfg.volume == vols[i]), ID_VOL0 + i, vn[i]);
    for (int i = 0; i < 3; i++) AppendMenuW(fit, MF_STRING | CK(cfg.fit == i), ID_FIT0 + i, fn[i]);
    for (int i = 0; i < 4; i++) AppendMenuW(gd, MF_STRING | CK(cfg.guard == i), ID_G0 + i, gn[i]);
    for (int i = 0; i < 5; i++) AppendMenuW(pli, MF_STRING | CK(cfg.plInt == plInts[i]), ID_PLI0 + i, pn[i]);
    for (int i = 0; i < 6; i++) AppendMenuW(sp, MF_STRING | CK(cfg.speed == speeds[i]), ID_SPD0 + i, sn[i]);

    AppendMenuW(pl, MF_STRING, ID_FOLDER, L"Choose folder...");
    for (int i = 0; i < 4; i++) AppendMenuW(rt, MF_STRING | CK(cfg.rot == rots[i]), ID_ROT0 + i, rn[i]);
    for (int i = 0; i < 4; i++) AppendMenuW(tr, MF_STRING | CK(cfg.transMs == transMss[i]), ID_TR0 + i, tn[i]);
    AppendMenuW(pl, MF_STRING | (cfg.plMode && plN > 1 ? 0 : MF_GRAYED), ID_NEXT, L"Next video");
    AppendMenuW(pl, MF_STRING | CK(cfg.shuffle), ID_SHUF, L"Shuffle");
    AppendMenuW(pl, MF_POPUP, (UINT_PTR)pli, L"Change video");
    AppendMenuW(pl, MF_POPUP, (UINT_PTR)tr, L"Transition effect");

    AppendMenuW(pw, MF_STRING | CK(cfg.pFull),  ID_PFULL,  L"Pause on fullscreen app");
    AppendMenuW(pw, MF_STRING | CK(cfg.pMax),   ID_PMAX,   L"Pause on maximized window");
    AppendMenuW(pw, MF_STRING | CK(cfg.pBatt),  ID_PBATT,  L"Pause on battery");
    AppendMenuW(pw, MF_STRING | CK(cfg.pSaver), ID_PSAVER, L"Pause in battery saver");
    AppendMenuW(pw, MF_SEPARATOR, 0, NULL);
    AppendMenuW(pw, MF_STRING | CK(cfg.pLock),   ID_PLOCK,   L"Pause when PC is locked");
    AppendMenuW(pw, MF_STRING | CK(cfg.pDisp),   ID_PDISP,   L"Pause when display is off");
    AppendMenuW(pw, MF_STRING | CK(cfg.pRemote), ID_PREMOTE, L"Pause in remote session");

    nPick = 0;
    EnumWindows(PickEnum, 0);
    for (int i = 0; i < nPick; i++) AppendMenuW(apAdd, MF_STRING, ID_APPADD0 + i, pick[i]);
    if (!nPick) AppendMenuW(apAdd, MF_STRING | MF_GRAYED, 0, L"(no other apps open)");
    for (int i = 0; i < cfg.nApps; i++) AppendMenuW(apDel, MF_STRING, ID_APPDEL0 + i, cfg.apps[i]);
    if (!cfg.nApps) AppendMenuW(apDel, MF_STRING | MF_GRAYED, 0, L"(list is empty)");
    AppendMenuW(ap, MF_STRING | MF_GRAYED, 0, L"Pause while these apps run:");
    AppendMenuW(ap, MF_POPUP, (UINT_PTR)apAdd, L"Add running app");
    AppendMenuW(ap, MF_POPUP, (UINT_PTR)apDel, L"Remove from list");

    BOOL custom = cfg.sched;
    for (int i = 0; i < 3; i++) {
        BOOL on = cfg.sched && cfg.schedStart == presets[i][0] && cfg.schedEnd == presets[i][1];
        if (on) custom = FALSE;
        AppendMenuW(sc, MF_STRING | CK(on), ID_SCH0 + 1 + i, schn[1 + i]);
    }
    AppendMenuW(sc, MF_STRING | CK(!cfg.sched), ID_SCH0, schn[0]);
    if (custom) {
        WCHAR t[96];
        wsprintfW(t, L"Custom %02d:00 - %02d:00 (edit settings.ini)", cfg.schedStart, cfg.schedEnd);
        AppendMenuW(sc, MF_STRING | MF_CHECKED | MF_GRAYED, 0, t);
    }

    {
        WCHAR st[128], line[192], nm[MAX_PATH] = L"";
        StatusText(st);
        wsprintfW(line, L"Status: %s", st);
        AppendMenuW(m, MF_STRING | MF_GRAYED, 0, line);
        if (cur[0] && HaveSource()) {
            const WCHAR *b = cur;
            for (const WCHAR *q = cur; *q; q++) if (*q == L'\\') b = q + 1;
            lstrcpynW(nm, b, 60);
            if (cfg.plMode && plN > 1) wsprintfW(line, L"Video: %s (%d of %d)", nm, plIdx + 1, plN);
            else wsprintfW(line, L"Video: %s", nm);
            AppendMenuW(m, MF_STRING | MF_GRAYED, 0, line);
        }
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    }
    if (!player && HaveSource()) AppendMenuW(m, MF_STRING, ID_START, L"Start wallpaper");
    AppendMenuW(m, MF_STRING, ID_OPEN, L"Choose video...");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)pl, L"Playlist / folder");
    AppendMenuW(m, MF_STRING | CK(manualPause), ID_PAUSE, L"Pause");
    AppendMenuW(m, MF_STRING | CK(cfg.mute), ID_MUTE, L"Mute");
    AppendMenuW(m, MF_STRING | CK(cfg.autoMute), ID_AMUTE, L"Mute when other sound plays");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)vol, L"Volume");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)sp, L"Playback speed");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)fit, L"Scaling");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)rt, L"Rotate video");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_POPUP, (UINT_PTR)pw, L"Power saving");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)ap, L"Pause when apps run");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)sc, L"Schedule");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)gd, L"Remove wallpaper on lag");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING | CK(cfg.autostart), ID_AUTO, L"Start with Windows");
    AppendMenuW(m, MF_STRING, ID_STOP, L"Remove wallpaper");
    AppendMenuW(m, MF_STRING, ID_PURGE, L"Remove LiteWall (delete all data)...");
    AppendMenuW(m, MF_STRING, ID_EXIT, L"Exit");

    POINT pt; GetCursorPos(&pt);
    SetForegroundWindow(hMain);
    TrackPopupMenu(m, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hMain, NULL);
    PostMessageW(hMain, WM_NULL, 0, 0);
    DestroyMenu(m);
}
static void BeginSource(void) {
    manualPause = FALSE;
    SaveCfg();
    if (!attached) TryAttach(); else StartVideo(TRUE);
}
static void ChooseVideo(void) {
    WCHAR f[MAX_PATH] = L"";
    OPENFILENAMEW o = { sizeof(o) };
    o.lpstrFilter = L"Video\0*.mp4;*.m4v;*.mov;*.wmv;*.avi;*.mpg;*.mpeg\0All files\0*.*\0";
    o.lpstrFile = f; o.nMaxFile = MAX_PATH;
    o.lpstrTitle = L"Choose wallpaper video";
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&o)) {
        lstrcpyW(cfg.path, f);
        cfg.plMode = 0;
        BeginSource();
    }
}
static void ChooseFolder(void) {
    BROWSEINFOW bi = {0};
    bi.hwndOwner = NULL;
    bi.lpszTitle = L"Choose a folder with videos";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return;
    WCHAR p[MAX_PATH];
    BOOL ok = SHGetPathFromIDListW(pidl, p);
    CoTaskMemFree(pidl);
    if (!ok) return;
    WCHAR old[MAX_PATH]; lstrcpyW(old, cfg.folder);
    BOOL oldMode = cfg.plMode;
    lstrcpyW(cfg.folder, p);
    cfg.plMode = 1;
    PlInit();
    if (plN == 0) {
        MessageBoxW(NULL, L"No supported videos found in that folder.\n(mp4, m4v, mov, wmv, avi, mpg, mpeg)", APPNAME, MB_ICONINFORMATION);
        lstrcpyW(cfg.folder, old); cfg.plMode = oldMode;
        if (cfg.plMode) PlInit();
        return;
    }
    BeginSource();
}
static LRESULT CALLBACK MainProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (WM_TASKBAR && m == WM_TASKBAR) { TrayAdd(); ResetWall(); return 0; }
    switch (m) {
    case WM_TRAY:
        if (l == WM_RBUTTONUP || l == WM_CONTEXTMENU) ShowMenu();
        else if (l == WM_LBUTTONDBLCLK) ChooseVideo();
        return 0;
    case WM_MFP: OnMfp((int)((w >> 16) & 0xff), (int)((w >> 24) & 0xff), (int)(w & 0xffff), (HRESULT)l); return 0;
    case WM_TIMER:
        if (w == 1) Tick(); else if (w == 3) AudioTick(); else if (w == 4) LoopTick(); else if (w == 5) TransTick();
        return 0;
    case WM_POWERBROADCAST:
        if (w == PBT_POWERSETTINGCHANGE) {
            POWERBROADCAST_SETTING *ps = (POWERBROADCAST_SETTING *)l;
            if (ps && IsEqualGUID(&ps->PowerSetting, &G_DISP_STATE) && ps->DataLength >= sizeof(DWORD)) {
                dispOff = (*(DWORD *)ps->Data == 0);
                Tick();
            }
        } else { skipGap = TRUE; GuardReset(); }
        return TRUE;
    case WM_WTSSESSION_CHANGE:
        if (w == WTS_SESSION_LOCK)        { sessLocked = TRUE;  Tick(); }
        else if (w == WTS_SESSION_UNLOCK) { sessLocked = FALSE; Tick(); }
        return 0;
    case WM_DISPLAYCHANGE: Layout(); return 0;
    case WM_COMMAND: {
        int id = LOWORD(w);
        if (id == ID_OPEN) ChooseVideo();
        else if (id == ID_FOLDER) ChooseFolder();
        else if (id == ID_NEXT) BeginSwitch();
        else if (id >= ID_ROT0 && id < ID_ROT0 + 4) {
            cfg.rot = rots[id - ID_ROT0];
            if (player) StartVideo(FALSE);
        }
        else if (id >= ID_TR0 && id < ID_TR0 + 4) cfg.transMs = transMss[id - ID_TR0];
        else if (id == ID_SHUF) cfg.shuffle = !cfg.shuffle;
        else if (id >= ID_PLI0 && id < ID_PLI0 + 5) {
            cfg.plInt = plInts[id - ID_PLI0];
            plNextAt = (cfg.plMode && plN > 1 && cfg.plInt > 0 && player) ? GetTickCount64() + (ULONGLONG)cfg.plInt * 60000 : 0;
        }
        else if (id == ID_PAUSE) {
            manualPause = !manualPause;
            if (player && ready) manualPause ? IMFPMediaPlayer_Pause(player) : IMFPMediaPlayer_Play(player);
        }
        else if (id == ID_MUTE) { cfg.mute = !cfg.mute; ApplyAudio(); }
        else if (id >= ID_VOL0 && id < ID_VOL0 + 5) { cfg.volume = (id - ID_VOL0) * 25; cfg.mute = 0; ApplyAudio(); }
        else if (id >= ID_SPD0 && id < ID_SPD0 + 6) { cfg.speed = speeds[id - ID_SPD0]; ApplySpeed(); }
        else if (id >= ID_FIT0 && id < ID_FIT0 + 3) { cfg.fit = id - ID_FIT0; Layout(); }
        else if (id == ID_START)  { manualPause = FALSE; if (!attached) TryAttach(); else StartVideo(TRUE); }
        else if (id == ID_AMUTE)  { cfg.autoMute = !cfg.autoMute; if (!cfg.autoMute) { autoMuted = FALSE; ApplyAudio(); } }
        else if (id >= ID_G0 && id < ID_G0 + 4) { cfg.guard = id - ID_G0; GuardReset(); }
        else if (id == ID_PFULL)  cfg.pFull   = !cfg.pFull;
        else if (id == ID_PMAX)   cfg.pMax    = !cfg.pMax;
        else if (id == ID_PBATT)  cfg.pBatt   = !cfg.pBatt;
        else if (id == ID_PSAVER) cfg.pSaver  = !cfg.pSaver;
        else if (id == ID_PLOCK)  cfg.pLock   = !cfg.pLock;
        else if (id == ID_PDISP)  cfg.pDisp   = !cfg.pDisp;
        else if (id == ID_PREMOTE) cfg.pRemote = !cfg.pRemote;
        else if (id >= ID_APPADD0 && id < ID_APPADD0 + 24) {
            int i = id - ID_APPADD0;
            if (i < nPick && cfg.nApps < MAXAPPS) { lstrcpynW(cfg.apps[cfg.nApps++], pick[i], 64); CheckApps(); Tick(); }
        }
        else if (id >= ID_APPDEL0 && id < ID_APPDEL0 + MAXAPPS) {
            int i = id - ID_APPDEL0;
            if (i < cfg.nApps) {
                for (int j = i; j < cfg.nApps - 1; j++) lstrcpyW(cfg.apps[j], cfg.apps[j + 1]);
                cfg.nApps--; CheckApps(); Tick();
            }
        }
        else if (id >= ID_SCH0 && id < ID_SCH0 + 4) {
            int i = id - ID_SCH0;
            if (i == 0) {
                cfg.sched = 0;
                if (schedOff && HaveSource()) StartVideo(TRUE);
            } else {
                cfg.sched = 1; cfg.schedStart = presets[i - 1][0]; cfg.schedEnd = presets[i - 1][1];
                Tick();
            }
        }
        else if (id == ID_AUTO)   { cfg.autostart = !cfg.autostart; SetAutostart(cfg.autostart); }
        else if (id == ID_STOP)   {
            CloseVideo(); PlFree();
            cfg.path[0] = 0; cfg.folder[0] = 0; cfg.plMode = 0; cur[0] = 0; schedOff = FALSE; removeWhy[0] = 0;
        }
        else if (id == ID_PURGE)  { if (PurgeAll()) DestroyWindow(h); return 0; }
        else if (id == ID_EXIT)   { DestroyWindow(h); return 0; }
        SaveCfg();
        return 0;
    }
    case WM_DESTROY:
        KillTimer(h, 1); KillTimer(h, 3); KillTimer(h, 4); KillTimer(h, 5);
        WTSUnRegisterSessionNotification(h);
        CloseVideo();
        PlFree();
        if (hFade && IsWindow(hFade)) DestroyWindow(hFade);
        if (hWall && IsWindow(hWall)) DestroyWindow(hWall);
        TrayDel();
        SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, NULL, 0);  // repaint desktop
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI WinMain(HINSTANCE hi, HINSTANCE hp, LPSTR cl, int sh) {
    (void)hp; (void)cl; (void)sh;
    HANDLE mx = CreateMutexW(NULL, TRUE, L"LiteWall_SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    LoadCfg();
    hIcon = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(1), IMAGE_ICON,
                              GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    if (!hIcon) hIcon = LoadIconW(NULL, IDI_APPLICATION);

    for (int k = 0; k < 2; k++) { S[k].cb.lpVtbl = &cbVtbl; S[k].cb.slot = k; }
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = MainProc; wc.hInstance = hi; wc.lpszClassName = L"LiteWallMain"; wc.hIcon = hIcon;
    RegisterClassW(&wc);
    WNDCLASSW fw = {0};
    fw.lpfnWndProc = DefWindowProcW; fw.hInstance = hi; fw.lpszClassName = L"LiteWallFade";
    fw.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    RegisterClassW(&fw);
    WNDCLASSW ww = {0};
    ww.lpfnWndProc = WallProc; ww.hInstance = hi; ww.lpszClassName = L"LiteWallWall";
    RegisterClassW(&ww);

    WM_TASKBAR = RegisterWindowMessageW(L"TaskbarCreated");
    hMain = CreateWindowExW(0, L"LiteWallMain", APPNAME, WS_POPUP, 0, 0, 0, 0, NULL, NULL, hi, NULL);
    WTSRegisterSessionNotification(hMain, NOTIFY_FOR_THIS_SESSION);
    HPOWERNOTIFY hpn = RegisterPowerSettingNotification(hMain, &G_DISP_STATE, DEVICE_NOTIFY_WINDOW_HANDLE);
    TrayAdd();
    if (cfg.plMode) PlInit();
    CheckApps();
    TryAttach();
    SetTimer(hMain, 1, 1000, NULL);
    SetTimer(hMain, 3, 700, NULL);
    SetTimer(hMain, 4, 40, NULL);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    if (hpn) UnregisterPowerSettingNotification(hpn);
    CoUninitialize();
    ReleaseMutex(mx);
    return 0;
}
