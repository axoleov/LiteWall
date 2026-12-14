// LiteWall - tiny live wallpaper for Windows 10/11. Pure Win32 + Media Foundation (MFPlay).
#define UNICODE
#define _UNICODE
#define WINVER 0x0601
#define _WIN32_WINNT 0x0601
#define COBJMACROS
#include <windows.h>
#include <shellapi.h>
#include <commdlg.h>
#include <mfapi.h>
#include <mfplay.h>
#include <evr.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <endpointvolume.h>

#define WM_TRAY (WM_APP + 1)
#define WM_MFP  (WM_APP + 2)
#define APPNAME L"LiteWall"

enum {
    ID_OPEN = 1, ID_PAUSE, ID_MUTE, ID_STOP, ID_AUTO, ID_EXIT, ID_START, ID_AMUTE,
    ID_VOL0 = 10,   // 10..14 => 0,25,50,75,100
    ID_FIT0 = 20,   // 20..22 => fill, fit, stretch
    ID_PFULL = 30, ID_PMAX, ID_PBATT, ID_PSAVER,
    ID_G0 = 40      // 40..43 => guard off/low/medium/high
};

typedef struct {
    WCHAR path[MAX_PATH];
    int   volume, mute, fit, autostart;
    int   pFull, pMax, pBatt, pSaver;
    int   autoMute, guard;
} Cfg;

static Cfg   cfg;
static WCHAR iniPath[MAX_PATH];
static HWND  hMain, hWall;
static HICON hIcon;
static BOOL  attached, ready, manualPause, errShown, autoMuted, skipGap;
static UINT  WM_TASKBAR;
static IMFPMediaPlayer *player;
static int   vidW, vidH;

/* ---------- settings ---------- */
static int  GI(const WCHAR *k, int d) { return GetPrivateProfileIntW(L"s", k, d, iniPath); }
static void SI(const WCHAR *k, int v) { WCHAR b[16]; wsprintfW(b, L"%d", v); WritePrivateProfileStringW(L"s", k, b, iniPath); }

static void LoadCfg(void) {
    WCHAR dir[MAX_PATH];
    GetEnvironmentVariableW(L"APPDATA", dir, MAX_PATH);
    lstrcatW(dir, L"\\" APPNAME);
    CreateDirectoryW(dir, NULL);
    wsprintfW(iniPath, L"%s\\settings.ini", dir);
    GetPrivateProfileStringW(L"s", L"path", L"", cfg.path, MAX_PATH, iniPath);
    cfg.volume    = GI(L"volume", 50);
    cfg.mute      = GI(L"mute", 0);
    cfg.fit       = GI(L"fit", 0);
    cfg.autostart = GI(L"autostart", 0);
    cfg.pFull     = GI(L"pauseFullscreen", 1);
    cfg.pMax      = GI(L"pauseMaximized", 0);
    cfg.pBatt     = GI(L"pauseBattery", 1);
    cfg.pSaver    = GI(L"pauseBatterySaver", 1);
    cfg.autoMute  = GI(L"autoMute", 1);
    cfg.guard     = GI(L"guard", 2);
}
static void SaveCfg(void) {
    WritePrivateProfileStringW(L"s", L"path", cfg.path, iniPath);
    SI(L"volume", cfg.volume);   SI(L"mute", cfg.mute);   SI(L"fit", cfg.fit);
    SI(L"autostart", cfg.autostart);
    SI(L"pauseFullscreen", cfg.pFull);  SI(L"pauseMaximized", cfg.pMax);
    SI(L"pauseBattery", cfg.pBatt);     SI(L"pauseBatterySaver", cfg.pSaver);
    SI(L"autoMute", cfg.autoMute);      SI(L"guard", cfg.guard);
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
typedef struct { IMFPMediaPlayerCallbackVtbl *lpVtbl; } CB;
static HRESULT STDMETHODCALLTYPE CB_QI(IMFPMediaPlayerCallback *t, REFIID r, void **o) {
    if (IsEqualIID(r, &IID_IUnknown) || IsEqualIID(r, &IID_CB)) { *o = t; return S_OK; }
    *o = NULL; return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE CB_AddRef(IMFPMediaPlayerCallback *t) { (void)t; return 2; }
static ULONG STDMETHODCALLTYPE CB_Release(IMFPMediaPlayerCallback *t) { (void)t; return 1; }
static void STDMETHODCALLTYPE CB_Event(IMFPMediaPlayerCallback *t, MFP_EVENT_HEADER *h) {
    (void)t;
    PostMessageW(hMain, WM_MFP, (WPARAM)h->eEventType, (LPARAM)h->hrEvent);
}
static IMFPMediaPlayerCallbackVtbl cbVtbl = { CB_QI, CB_AddRef, CB_Release, CB_Event };
static CB cbObj = { &cbVtbl };

/* ---------- player ---------- */
static void ApplyAudio(void) {
    if (!player) return;
    IMFPMediaPlayer_SetMute(player, cfg.mute || autoMuted);
    IMFPMediaPlayer_SetVolume(player, cfg.volume / 100.0f);
}
static void Layout(void) {
    if (!hWall) return;
    HWND par = GetParent(hWall);
    int W = GetSystemMetrics(SM_CXSCREEN), H = GetSystemMetrics(SM_CYSCREEN);
    POINT p = {0, 0};
    ScreenToClient(par, &p);
    SetWindowPos(hWall, HWND_BOTTOM, p.x, p.y, W, H,
                 SWP_NOACTIVATE | (ready ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
    if (!player || !ready) return;

    MFVideoNormalizedRect src = {0.f, 0.f, 1.f, 1.f};
    DWORD ar = MFVideoARMode_None;
    if (cfg.fit == 1) ar = MFVideoARMode_PreservePicture;
    else if (cfg.fit == 0 && vidW > 0 && vidH > 0) {
        double va = (double)vidW / vidH, wa = (double)W / H;
        if (va > wa) { float f = (float)(wa / va); src.left = (1.f - f) / 2; src.right = src.left + f; }
        else         { float f = (float)(va / wa); src.top  = (1.f - f) / 2; src.bottom = src.top + f; }
    }
    IMFPMediaPlayer_SetAspectRatioMode(player, ar);
    IMFPMediaPlayer_SetVideoSourceRect(player, &src);
    IMFPMediaPlayer_UpdateVideo(player);
}
static void CloseVideo(void) {
    ready = FALSE; autoMuted = FALSE;
    if (player) { IMFPMediaPlayer_Shutdown(player); IMFPMediaPlayer_Release(player); player = NULL; }
    if (hWall && IsWindow(hWall)) ShowWindow(hWall, SW_HIDE);
}
static void Fail(const WCHAR *why, HRESULT hr) {
    if (errShown) return;
    errShown = TRUE;
    WCHAR msg[700];
    wsprintfW(msg, L"%s\n\nFile: %s\nError: 0x%08X\n\n"
              L"Tip: use H.264 mp4. HEVC/VP9/AV1/mkv/webm need extra codecs.", why, cfg.path, (unsigned)hr);
    MessageBoxW(NULL, msg, APPNAME, MB_ICONERROR);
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
    CloseVideo();
    GuardReset();
    NOTIFYICONDATAW n = { sizeof(n) };
    n.hWnd = hMain; n.uID = 1; n.uFlags = NIF_INFO; n.dwInfoFlags = NIIF_WARNING;
    lstrcpyW(n.szInfoTitle, APPNAME L" stopped");
    wsprintfW(n.szInfo, L"%s. Wallpaper removed to free resources. Tray > Start wallpaper to resume.", why);
    Shell_NotifyIconW(NIM_MODIFY, &n);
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
static void StartVideo(void) {
    CloseVideo();
    GuardReset(); gGrace = GetTickCount64() + 30000; gStrike[0] = gStrike[1] = gStrike[2] = 0;
    errShown = FALSE;
    if (!hWall || !cfg.path[0]) return;
    if (GetFileAttributesW(cfg.path) == INVALID_FILE_ATTRIBUTES) { Fail(L"File not found.", 0x80070002); return; }
    HRESULT hr = MFPCreateMediaPlayer(cfg.path, !manualPause, 0, (IMFPMediaPlayerCallback *)&cbObj, hWall, &player);
    if (FAILED(hr)) { player = NULL; Fail(L"Cannot create player.", hr); }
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
    switch (m) {
    case WM_ERASEBKGND: {
        RECT r; GetClientRect(h, &r);
        FillRect((HDC)w, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
        return 1;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps; BeginPaint(h, &ps);
        if (player && ready) IMFPMediaPlayer_UpdateVideo(player);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SIZE:
        if (player && ready) IMFPMediaPlayer_UpdateVideo(player);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
static BOOL TryAttach(void) {
    HWND worker = FindWorker();
    if (!worker) return FALSE;
    if (!hWall) {
        hWall = CreateWindowExW(WS_EX_NOACTIVATE, L"LiteWallWall", APPNAME, WS_POPUP,
                                0, 0, 100, 100, NULL, NULL, GetModuleHandleW(NULL), NULL);
        if (!hWall) return FALSE;
    }
    SetParent(hWall, worker);
    LONG_PTR st = GetWindowLongPtrW(hWall, GWL_STYLE);
    SetWindowLongPtrW(hWall, GWL_STYLE, (st & ~(WS_POPUP | WS_VISIBLE)) | WS_CHILD | WS_CLIPCHILDREN);
    attached = TRUE;
    Layout();
    if (cfg.path[0] && !player) StartVideo();
    return TRUE;
}
static void ResetWall(void) {          // explorer restarted
    CloseVideo();
    if (hWall && IsWindow(hWall)) DestroyWindow(hWall);
    hWall = NULL; attached = FALSE;
}

/* ---------- power saving ---------- */
static BOOL IsShellWnd(HWND w) {
    WCHAR c[64];
    if (w == hMain) return TRUE;
    GetClassNameW(w, c, 64);
    return !lstrcmpW(c, L"Progman") || !lstrcmpW(c, L"WorkerW") ||
           !lstrcmpW(c, L"Shell_TrayWnd") || !lstrcmpW(c, L"SHELLDLL_DefView") ||
           !lstrcmpW(c, L"#32768");
}
static BOOL ShouldPause(void) {
    SYSTEM_POWER_STATUS s;
    if (GetSystemPowerStatus(&s)) {
        if (cfg.pBatt  && s.ACLineStatus == 0) return TRUE;
        if (cfg.pSaver && (s.SystemStatusFlag & 1)) return TRUE;
    }
    if (cfg.pFull || cfg.pMax) {
        HWND fg = GetForegroundWindow();
        if (fg && IsWindowVisible(fg) && !IsIconic(fg) && !IsShellWnd(fg)) {
            if (cfg.pMax && IsZoomed(fg)) return TRUE;
            if (cfg.pFull) {
                RECT r; MONITORINFO mi = { sizeof(mi) };
                GetWindowRect(fg, &r);
                if (GetMonitorInfoW(MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST), &mi) &&
                    r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top &&
                    r.right >= mi.rcMonitor.right && r.bottom >= mi.rcMonitor.bottom)
                    return TRUE;
            }
        }
    }
    return FALSE;
}
static void Tick(void) {
    if (hWall && !IsWindow(hWall)) ResetWall();
    if (!attached) { TryAttach(); return; }
    if (!player || !ready) { GuardReset(); return; }
    MFP_MEDIAPLAYER_STATE st;
    if (FAILED(IMFPMediaPlayer_GetState(player, &st))) return;
    BOOL want = !manualPause && !ShouldPause();
    if (!want && st == MFP_MEDIAPLAYER_STATE_PLAYING) IMFPMediaPlayer_Pause(player);
    else if (want && st == MFP_MEDIAPLAYER_STATE_PAUSED) IMFPMediaPlayer_Play(player);
    if (want && st == MFP_MEDIAPLAYER_STATE_PLAYING) GuardTick(); else GuardReset();
}
static void OnMfp(int type, HRESULT hr) {
    if (!player) return;
    if (FAILED(hr) && type != MFP_EVENT_TYPE_PLAYBACK_ENDED) {
        if (!ready) { CloseVideo(); Fail(L"Cannot play this video.", hr); }
        return;
    }
    if (type == MFP_EVENT_TYPE_MEDIAITEM_SET) {
        SIZE sz = {0}, ar = {0};
        if (SUCCEEDED(IMFPMediaPlayer_GetNativeVideoSize(player, &sz, &ar))) { vidW = sz.cx; vidH = sz.cy; }
        ready = TRUE;
        ApplyAudio();
        Layout();
        if (manualPause) IMFPMediaPlayer_Pause(player);
    } else if (type == MFP_EVENT_TYPE_PLAYBACK_ENDED) {
        PROPVARIANT v; v.vt = VT_I8; v.hVal.QuadPart = 0;
        IMFPMediaPlayer_SetPosition(player, &MFP_POSITIONTYPE_100NS, &v);
        IMFPMediaPlayer_Play(player);
    }
}

/* ---------- tray ---------- */
static HICON MakeIcon(void) {
    HDC dc = GetDC(NULL), mem = CreateCompatibleDC(dc);
    HBITMAP col = CreateCompatibleBitmap(dc, 16, 16);
    HBITMAP msk = CreateBitmap(16, 16, 1, 1, NULL);
    HGDIOBJ old = SelectObject(mem, col);
    HBRUSH bg = CreateSolidBrush(RGB(30, 120, 220)), fg = CreateSolidBrush(RGB(255, 255, 255));
    RECT r = {0, 0, 16, 16};
    FillRect(mem, &r, bg);
    SelectObject(mem, fg); SelectObject(mem, GetStockObject(NULL_PEN));
    POINT t[3] = {{5, 3}, {5, 13}, {13, 8}};
    Polygon(mem, t, 3);
    SelectObject(mem, old);
    ICONINFO ii = { TRUE, 0, 0, msk, col };
    HICON ic = CreateIconIndirect(&ii);
    DeleteObject(bg); DeleteObject(fg); DeleteObject(col); DeleteObject(msk);
    DeleteDC(mem); ReleaseDC(NULL, dc);
    return ic;
}
static void TrayAdd(void) {
    NOTIFYICONDATAW n = { sizeof(n) };
    n.hWnd = hMain; n.uID = 1; n.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    n.uCallbackMessage = WM_TRAY; n.hIcon = hIcon;
    lstrcpyW(n.szTip, APPNAME L" - live wallpaper");
    Shell_NotifyIconW(NIM_ADD, &n);
}
static void TrayDel(void) {
    NOTIFYICONDATAW n = { sizeof(n) }; n.hWnd = hMain; n.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &n);
}
#define CK(b) ((b) ? MF_CHECKED : 0)
static void ShowMenu(void) {
    HMENU m = CreatePopupMenu(), v = CreatePopupMenu(), f = CreatePopupMenu(), p = CreatePopupMenu(), g = CreatePopupMenu();
    static const int vols[] = {0, 25, 50, 75, 100};
    static const WCHAR *vn[] = {L"0%", L"25%", L"50%", L"75%", L"100%"};
    static const WCHAR *fn[] = {L"Fill (crop)", L"Fit (bars)", L"Stretch"};
    for (int i = 0; i < 5; i++) AppendMenuW(v, MF_STRING | CK(cfg.volume == vols[i]), ID_VOL0 + i, vn[i]);
    for (int i = 0; i < 3; i++) AppendMenuW(f, MF_STRING | CK(cfg.fit == i), ID_FIT0 + i, fn[i]);
    AppendMenuW(p, MF_STRING | CK(cfg.pFull),  ID_PFULL,  L"Pause on fullscreen app");
    AppendMenuW(p, MF_STRING | CK(cfg.pMax),   ID_PMAX,   L"Pause on maximized window");
    AppendMenuW(p, MF_STRING | CK(cfg.pBatt),  ID_PBATT,  L"Pause on battery");
    AppendMenuW(p, MF_STRING | CK(cfg.pSaver), ID_PSAVER, L"Pause in battery saver");

    static const WCHAR *gn[] = {L"Off", L"Low sensitivity", L"Medium", L"High sensitivity"};
    for (int i = 0; i < 4; i++) AppendMenuW(g, MF_STRING | CK(cfg.guard == i), ID_G0 + i, gn[i]);
    if (!player && cfg.path[0]) AppendMenuW(m, MF_STRING, ID_START, L"Start wallpaper");
    AppendMenuW(m, MF_STRING, ID_OPEN, L"Choose video...");
    AppendMenuW(m, MF_STRING | CK(manualPause), ID_PAUSE, L"Pause");
    AppendMenuW(m, MF_STRING | CK(cfg.mute), ID_MUTE, L"Mute");
    AppendMenuW(m, MF_STRING | CK(cfg.autoMute), ID_AMUTE, L"Mute when other sound plays");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)v, L"Volume");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)f, L"Scaling");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)p, L"Power saving");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)g, L"Remove wallpaper on lag");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING | CK(cfg.autostart), ID_AUTO, L"Start with Windows");
    AppendMenuW(m, MF_STRING, ID_STOP, L"Remove wallpaper");
    AppendMenuW(m, MF_STRING, ID_EXIT, L"Exit");

    POINT pt; GetCursorPos(&pt);
    SetForegroundWindow(hMain);
    TrackPopupMenu(m, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hMain, NULL);
    PostMessageW(hMain, WM_NULL, 0, 0);
    DestroyMenu(m);
}
static void ChooseVideo(void) {
    WCHAR f[MAX_PATH] = L"";
    OPENFILENAMEW o = { sizeof(o) };
    o.lpstrFilter = L"Video\0*.mp4;*.m4v;*.mov;*.wmv;*.avi;*.mpg;*.mpeg\0All files\0*.*\0";
    o.lpstrFile = f; o.nMaxFile = MAX_PATH;
    o.lpstrTitle = L"Choose wallpaper video";
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&o)) {
        lstrcpyW(cfg.path, f); SaveCfg();
        manualPause = FALSE;
        if (!attached) TryAttach(); else StartVideo();
    }
}
static LRESULT CALLBACK MainProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (WM_TASKBAR && m == WM_TASKBAR) { TrayAdd(); ResetWall(); return 0; }
    switch (m) {
    case WM_TRAY:
        if (l == WM_RBUTTONUP || l == WM_CONTEXTMENU) ShowMenu();
        else if (l == WM_LBUTTONDBLCLK) ChooseVideo();
        return 0;
    case WM_MFP: OnMfp((int)w, (HRESULT)l); return 0;
    case WM_TIMER:
        if (w == 1) Tick(); else if (w == 3) AudioTick();
        return 0;
    case WM_POWERBROADCAST:
        skipGap = TRUE; GuardReset();
        return TRUE;
    case WM_DISPLAYCHANGE: Layout(); return 0;
    case WM_COMMAND: {
        int id = LOWORD(w);
        if (id == ID_OPEN) ChooseVideo();
        else if (id == ID_PAUSE) {
            manualPause = !manualPause;
            if (player && ready) manualPause ? IMFPMediaPlayer_Pause(player) : IMFPMediaPlayer_Play(player);
        }
        else if (id == ID_MUTE) { cfg.mute = !cfg.mute; ApplyAudio(); }
        else if (id >= ID_VOL0 && id < ID_VOL0 + 5) { cfg.volume = (id - ID_VOL0) * 25; cfg.mute = 0; ApplyAudio(); }
        else if (id >= ID_FIT0 && id < ID_FIT0 + 3) { cfg.fit = id - ID_FIT0; Layout(); }
        else if (id == ID_START)  { manualPause = FALSE; if (!attached) TryAttach(); else StartVideo(); }
        else if (id == ID_AMUTE)  { cfg.autoMute = !cfg.autoMute; if (!cfg.autoMute) { autoMuted = FALSE; ApplyAudio(); } }
        else if (id >= ID_G0 && id < ID_G0 + 4) { cfg.guard = id - ID_G0; GuardReset(); }
        else if (id == ID_PFULL)  cfg.pFull  = !cfg.pFull;
        else if (id == ID_PMAX)   cfg.pMax   = !cfg.pMax;
        else if (id == ID_PBATT)  cfg.pBatt  = !cfg.pBatt;
        else if (id == ID_PSAVER) cfg.pSaver = !cfg.pSaver;
        else if (id == ID_AUTO)   { cfg.autostart = !cfg.autostart; SetAutostart(cfg.autostart); }
        else if (id == ID_STOP)   { CloseVideo(); cfg.path[0] = 0; }
        else if (id == ID_EXIT)   { DestroyWindow(h); return 0; }
        SaveCfg();
        return 0;
    }
    case WM_DESTROY:
        KillTimer(h, 1); KillTimer(h, 3);
        CloseVideo();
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
    SetProcessDPIAware();
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    LoadCfg();
    hIcon = MakeIcon();

    WNDCLASSW wc = {0};
    wc.lpfnWndProc = MainProc; wc.hInstance = hi; wc.lpszClassName = L"LiteWallMain"; wc.hIcon = hIcon;
    RegisterClassW(&wc);
    WNDCLASSW ww = {0};
    ww.lpfnWndProc = WallProc; ww.hInstance = hi; ww.lpszClassName = L"LiteWallWall";
    RegisterClassW(&ww);

    WM_TASKBAR = RegisterWindowMessageW(L"TaskbarCreated");
    hMain = CreateWindowExW(0, L"LiteWallMain", APPNAME, WS_POPUP, 0, 0, 0, 0, NULL, NULL, hi, NULL);
    TrayAdd();
    TryAttach();
    SetTimer(hMain, 1, 1000, NULL);
    SetTimer(hMain, 3, 700, NULL);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    CoUninitialize();
    ReleaseMutex(mx);
    return 0;
}
