#define INITGUID
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <commctrl.h>
#include <shobjidl.h>
#include <dxgi1_3.h>
#include <uxtheme.h>
#include <shlwapi.h>
#include <map>
#include <string>
#include <vector>
#include <gdiplus.h>
#include <knownfolders.h>
#include <stdio.h>
#include <wchar.h>
#include <commdlg.h>
#include <wtsapi32.h>
#include <dwmapi.h>
#include <d3d11.h>
#include <d3d10.h>
#include <mfapi.h>
#include "mfmediaengine.h"

static HINSTANCE inst;
static DWORD threshold = 90, delaySec = 30, battery = 1, mode = 0;
static wchar_t except[4096] = L"|";
static HWND cfg, exlist;
static bool excluded;
static DWORD rotMin, randomOrder, favOnly;
static wchar_t favs[8192] = L"|";
static HWND search, favBtn, renBtn;
static std::map<std::wstring, int> cache;
static HWND ctl;
static IMFDXGIDeviceManager* manager;
static ID3D11Device* device;
static bool userPause, locked, screenOff;
static NOTIFYICONDATAW nid;
static const wchar_t* KEY = L"Software\\FondAnime";
static const wchar_t* RUN = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
enum { WM_TRAY = WM_APP, WM_META, WM_FAIL, ID_OPEN = 100, ID_PAUSE, ID_BOOT, ID_QUIT, ID_ADD, ID_APPLY, ID_DEL, ID_DIR, ID_LIST, ID_CFG, ID_TH, ID_DELAY, ID_BAT, ID_MODE, ID_EXC, ID_EXADD, ID_EXDEL, ID_ROT, ID_ORDER, ID_SRC, ID_FAV, ID_REN, ID_NEXT, ID_SEARCH, ID_FADE, ID_DAY, ID_NIGHT, ID_BATIMG, WM_READY = WM_APP + 9 };
static const wchar_t* FILTER = L"Fonds\0*.mp4;*.mov;*.wmv;*.m4v;*.mkv;*.webm;*.gif;*.jpg;*.jpeg;*.png\0";
static DWORD fade = 1;
static wchar_t special[3][MAX_PATH]; // jour, nuit, batterie
static const wchar_t* SPECIAL[] = {L"Day", L"Night", L"BatteryImg"};
static HWND list, combo, ctrls[7];
static HIMAGELIST thumbs;
static HFONT font, title;
static const COLORREF BG = RGB(24, 24, 28), PANEL = RGB(32, 32, 38), BTN = RGB(48, 48, 56),
                      ACCENT = RGB(108, 92, 231), TXT = RGB(240, 240, 245), DIM = RGB(150, 150, 162);
static int S(int v) { return MulDiv(v, GetDpiForWindow(ctl), 96); }
static wchar_t folder[MAX_PATH];

struct Notify : IMFMediaEngineNotify {
    int screen = 0; LONG gen = 0;
    STDMETHODIMP QueryInterface(REFIID r, void** p) {
        if (r == IID_IUnknown || r == IID_IMFMediaEngineNotify) { *p = this; return S_OK; }
        *p = nullptr; return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() { return 1; }
    STDMETHODIMP_(ULONG) Release() { return 1; }
    STDMETHODIMP EventNotify(DWORD e, DWORD_PTR, DWORD) {
        if (e == MF_MEDIA_ENGINE_EVENT_LOADEDMETADATA) PostMessageW(ctl, WM_META, screen, gen);
        if (e == MF_MEDIA_ENGINE_EVENT_FIRSTFRAMEREADY) PostMessageW(ctl, WM_READY, screen, gen);
        if (e == MF_MEDIA_ENGINE_EVENT_ERROR) PostMessageW(ctl, WM_FAIL, screen, gen);
        return S_OK;
    }
};

struct Screen {
    HMONITOR mon; RECT area, work; HWND video; IMFMediaEngine* engine;
    wchar_t file[MAX_PATH]; bool covered, gone; ULONGLONG changed;
    wchar_t shown[MAX_PATH]; IMFMediaEngine* oldEngine; HWND oldVideo; int alpha; bool ready, stopped;
    Gdiplus::Image* img; UINT frames, frame; ULONGLONG started, next; ULONGLONG since; double pos; bool failed;
    Notify notify[2]; int slot; // un par moteur : l'ancien finit son fondu pendant que le nouveau charge
};
static Screen sc[8];
static int count;

static BOOL CALLBACK Covers(HWND w, LPARAM region) {
    if (!IsWindowVisible(w) || IsIconic(w)) return TRUE;
    int cloaked = 0; DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
    LONG ex = GetWindowLongW(w, GWL_EXSTYLE);
    if (cloaked || (ex & (WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW))) return TRUE;
    BYTE alpha = 255; DWORD fl = 0;
    if ((ex & WS_EX_LAYERED) && GetLayeredWindowAttributes(w, nullptr, &alpha, &fl) && (fl & LWA_ALPHA) && alpha < 255) return TRUE;
    wchar_t c[64]; GetClassNameW(w, c, 64);
    if (!lstrcmpW(c, L"Progman") || !lstrcmpW(c, L"WorkerW")) return TRUE;
    RECT r;
    if (FAILED(DwmGetWindowAttribute(w, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r))) GetWindowRect(w, &r);
    HRGN h = CreateRectRgnIndirect(&r);
    CombineRgn((HRGN)region, (HRGN)region, h, RGN_DIFF);
    DeleteObject(h);
    return TRUE;
}

// Vrai si moins de 10 % du bureau reste visible
static void Hidden(const RECT& work, bool& covered, bool& gone) {
    HRGN rg = CreateRectRgnIndirect(&work);
    EnumWindows(Covers, (LPARAM)rg);
    DWORD n = GetRegionData(rg, 0, nullptr);
    RGNDATA* d = (RGNDATA*)HeapAlloc(GetProcessHeap(), 0, n);
    long long left = 0;
    if (d && GetRegionData(rg, n, d)) {
        RECT* r = (RECT*)d->Buffer;
        for (DWORD k = 0; k < d->rdh.nCount; k++) left += (long long)(r[k].right - r[k].left) * (r[k].bottom - r[k].top);
    }
    if (d) HeapFree(GetProcessHeap(), 0, d);
    DeleteObject(rg);
    long long total = (long long)(work.right - work.left) * (work.bottom - work.top);
    covered = left * 100 <= total * (100 - threshold);
    gone = left == 0;
}

// Place la fenêtre video derriere les icones (ancien et nouveau bureau 24H2)
static void CreateVideoWindow(Screen& s) {
    HWND progman = FindWindowW(L"Progman", nullptr);
    SendMessageTimeoutW(progman, 0x052C, 0xD, 1, SMTO_NORMAL, 1000, nullptr);
    HWND worker = nullptr;
    EnumWindows([](HWND w, LPARAM p) -> BOOL {
        if (FindWindowExW(w, nullptr, L"SHELLDLL_DefView", nullptr))
            *(HWND*)p = FindWindowExW(nullptr, w, L"WorkerW", nullptr);
        return TRUE;
    }, (LPARAM)&worker);
    HWND defview = FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr);
    bool modern = !worker && defview;
    HWND parent = modern ? progman : (worker ? worker : progman);
    int w = s.area.right - s.area.left, h = s.area.bottom - s.area.top;
    POINT o = {s.area.left, s.area.top}; ScreenToClient(parent, &o);
    s.video = CreateWindowExW(modern || fade ? WS_EX_LAYERED : 0, L"FondVideo", L"", WS_CHILD | WS_VISIBLE,
                            o.x, o.y, w, h, parent, nullptr, inst, nullptr);
    if (!modern && s.video) { if (fade) SetLayeredWindowAttributes(s.video, 0, 255, LWA_ALPHA); SetWindowPos(s.video, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE); }
    if (modern && s.video) {
        SetLayeredWindowAttributes(s.video, 0, 255, LWA_ALPHA);
        SetWindowPos(s.video, defview, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

static void EndFade(Screen& s) {
    if (s.oldEngine) { s.oldEngine->Shutdown(); s.oldEngine->Release(); s.oldEngine = nullptr; }
    if (s.oldVideo) { DestroyWindow(s.oldVideo); s.oldVideo = nullptr; }
    if (s.video && s.alpha < 255) SetLayeredWindowAttributes(s.video, 0, 255, LWA_ALPHA);
    s.alpha = 255;
}

static void Stop(Screen& s) {
    EndFade(s);
    if (s.engine) { s.engine->Shutdown(); s.engine->Release(); s.engine = nullptr; }
    delete s.img; s.img = nullptr;
}

static const wchar_t* Wanted(const Screen& s) {
    SYSTEM_POWER_STATUS p; GetSystemPowerStatus(&p);
    if (p.ACLineStatus == 0 && special[2][0]) return special[2];
    SYSTEMTIME t; GetLocalTime(&t);
    int k = t.wHour >= 8 && t.wHour < 20 ? 0 : 1;
    return special[k][0] ? special[k] : s.file;
}

static bool IsImage(const wchar_t* f) {
    const wchar_t* x = PathFindExtensionW(f);
    return !lstrcmpiW(x, L".jpg") || !lstrcmpiW(x, L".jpeg") || !lstrcmpiW(x, L".png") || !lstrcmpiW(x, L".gif");
}
static bool IsMedia(const wchar_t* f) {
    const wchar_t* x = PathFindExtensionW(f);
    return IsImage(f) || !lstrcmpiW(x, L".mp4") || !lstrcmpiW(x, L".mov") || !lstrcmpiW(x, L".wmv") || !lstrcmpiW(x, L".m4v") || !lstrcmpiW(x, L".mkv") || !lstrcmpiW(x, L".webm");
}

// Dessin des images et GIF
static LRESULT CALLBACK ImageProc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    if (m != WM_PAINT) return DefWindowProcW(w, m, wp, lp);
    PAINTSTRUCT p; HDC dc = BeginPaint(w, &p);
    for (int i = 0; i < count; i++) {
        Screen& s = sc[i];
        if (s.video != w || !s.img) continue;
        RECT r; GetClientRect(w, &r);
        float iw = (float)s.img->GetWidth(), ih = (float)s.img->GetHeight();
        float a = r.right / iw, b = r.bottom / ih, k = (mode == 1) == (a < b) ? a : b;
        Gdiplus::Bitmap buf(r.right, r.bottom, PixelFormat32bppPARGB);
        Gdiplus::Graphics g(&buf);
        g.Clear(Gdiplus::Color(0, 0, 0));
        g.DrawImage(s.img, Gdiplus::RectF((r.right - iw * k) / 2, (r.bottom - ih * k) / 2, iw * k, ih * k));
        Gdiplus::Graphics(dc).DrawImage(&buf, 0, 0);
    }
    EndPaint(w, &p);
    return 0;
}

// Timer rapide actif seulement pendant un fondu ou un GIF
static void Pace() {
    bool need = false;
    for (int i = 0; i < count; i++) need |= sc[i].alpha < 255 || (sc[i].img && sc[i].frames > 1 && !sc[i].stopped);
    if (need) SetTimer(ctl, 2, 30, nullptr); else KillTimer(ctl, 2);
}

static void Animate() {
    ULONGLONG now = GetTickCount64();
    for (int i = 0; i < count; i++) {
        Screen& s = sc[i];
        if (s.alpha < 255 && (s.ready || now - s.started > 2000)) {
            s.alpha = s.alpha + 15 > 255 ? 255 : s.alpha + 15;
            SetLayeredWindowAttributes(s.video, 0, (BYTE)s.alpha, LWA_ALPHA);
            if (s.alpha == 255) EndFade(s);
        }
        if (s.img && s.frames > 1 && !s.stopped && now >= s.next) {
            s.frame = (s.frame + 1) % s.frames;
            s.img->SelectActiveFrame(&Gdiplus::FrameDimensionTime, s.frame);
            UINT n = s.img->GetPropertyItemSize(PropertyTagFrameDelay), ms = 100;
            if (n) {
                std::vector<BYTE> d(n); auto* it = (Gdiplus::PropertyItem*)d.data();
                if (!s.img->GetPropertyItem(PropertyTagFrameDelay, n, it) && s.frame < it->length / 4) ms = ((UINT*)it->value)[s.frame] * 10;
            }
            s.next = now + (ms < 30 ? 100 : ms);
            InvalidateRect(s.video, nullptr, FALSE);
        }
    }
    Pace();
}

// Signale un fond illisible sans bloquer, et n'y revient plus avant un changement de fond
static void Fail(Screen& s) {
    Stop(s);
    if (IsWindow(s.video)) DestroyWindow(s.video);
    s.video = nullptr; s.failed = true;
    NOTIFYICONDATAW n = nid; n.uFlags = NIF_INFO; n.dwInfoFlags = NIIF_WARNING;
    lstrcpyW(n.szInfoTitle, L"Fond illisible");
    swprintf(n.szInfo, 256, L"%.120ls\nUtilise un MP4 en H.264.", PathFindFileNameW(s.shown));
    Shell_NotifyIconW(NIM_MODIFY, &n);
}

static void Play(Screen& s) {
    const wchar_t* want = Wanted(s);
    EndFade(s);
    s.failed = false;
    bool cross = fade && want[0] && IsWindow(s.video) && (s.engine || s.img);
    if (cross) {
        s.oldVideo = s.video; s.oldEngine = s.engine; s.engine = nullptr; s.video = nullptr;
        if (s.oldEngine) s.oldEngine->Pause();
    }
    if (s.engine) { s.engine->Shutdown(); s.engine->Release(); s.engine = nullptr; }
    delete s.img; s.img = nullptr;
    if (!cross && s.video) { DestroyWindow(s.video); s.video = nullptr; }
    if (lstrcmpiW(want, s.shown)) s.pos = 0;
    lstrcpyW(s.shown, want);
    if (!want[0]) return;
    if (!IsWindow(s.video)) CreateVideoWindow(s);
    if (cross) { s.alpha = 0; s.ready = false; s.started = GetTickCount64(); SetLayeredWindowAttributes(s.video, 0, 0, LWA_ALPHA); }
    if (IsImage(want)) {
        s.img = new Gdiplus::Image(want);
        if (s.img->GetLastStatus() != Gdiplus::Ok) { delete s.img; s.img = nullptr; Fail(s); return; }
        GUID dim = Gdiplus::FrameDimensionTime;
        s.frames = s.img->GetFrameCount(&dim); s.frame = 0; s.next = 0; s.ready = true;
        InvalidateRect(s.video, nullptr, FALSE);
        return;
    }
    static LONG gen = 0;
    s.slot ^= 1; s.notify[s.slot].gen = ++gen;
    s.failed = true;
    IMFMediaEngineClassFactory* f = nullptr; IMFAttributes* a = nullptr;
    if (FAILED(CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_IMFMediaEngineClassFactory, (void**)&f))) return;
    MFCreateAttributes(&a, 3);
    a->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, &s.notify[s.slot]);
    a->SetUnknown(MF_MEDIA_ENGINE_DXGI_MANAGER, manager);
    a->SetUINT64(MF_MEDIA_ENGINE_PLAYBACK_HWND, (UINT64)(ULONG_PTR)s.video);
    if (SUCCEEDED(f->CreateInstance(0, a, &s.engine))) {
        s.failed = false;
        s.engine->SetMuted(TRUE);
        s.engine->SetLoop(TRUE);
        s.engine->SetAutoPlay(TRUE);
        BSTR u = SysAllocString(want);
        s.engine->SetSource(u);
        SysFreeString(u);
    }
    a->Release(); f->Release();
}

static bool ExeName(wchar_t* out) {
    DWORD pid = 0, n = MAX_PATH; wchar_t path[MAX_PATH];
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return false;
    bool ok = QueryFullProcessImageNameW(p, 0, path, &n);
    CloseHandle(p);
    if (ok) lstrcpyW(out, PathFindFileNameW(path));
    return ok;
}

static bool Excluded() {
    wchar_t exe[MAX_PATH], key[MAX_PATH + 3];
    if (!except[1] || !ExeName(exe)) return false;
    wsprintfW(key, L"|%s|", exe);
    return StrStrIW(except, key) != nullptr;
}

// Pause, puis liberation de la video apres 30 s cachee
// Creer une fenetre dans le bureau laisse entrer des messages systeme : sans garde, un fond serait cree en double
static bool busy, redetect;
static bool DeviceOk();
static void Detect();
static void Apply() {
    if (busy) return;
    busy = true;
    if (!DeviceOk()) { busy = false; return; }
    SYSTEM_POWER_STATUS p; GetSystemPowerStatus(&p);
    for (int i = 0; i < count; i++) {
        Screen& s = sc[i];
        bool unseen = s.gone || locked || screenOff;
        bool stop = unseen || s.covered || userPause || excluded || (battery && p.ACLineStatus == 0);
        if (!unseen) s.since = 0;
        else if (!s.since) s.since = GetTickCount64();
        if (delaySec && s.engine && s.since && GetTickCount64() - s.since > delaySec * 1000ULL) {
            s.pos = s.engine->GetCurrentTime();
            Stop(s);
            IDXGIDevice3* d = nullptr;
            if (SUCCEEDED(device->QueryInterface(IID_IDXGIDevice3, (void**)&d))) { d->Trim(); d->Release(); }
        }
        s.stopped = stop;
        if (s.video && !IsWindow(s.video)) { Stop(s); s.video = nullptr; } // bureau recree par l'Explorateur
        const wchar_t* want = Wanted(s);
        if ((!unseen || !want[0]) && (lstrcmpiW(want, s.shown) || (!s.engine && !s.img && !s.failed && s.shown[0]))) Play(s);
        if (!s.engine) continue;
        if (stop && !s.engine->IsPaused()) s.engine->Pause();
        if (!stop && s.engine->IsPaused()) s.engine->Play();
    }
    busy = false;
    Pace();
    if (redetect) { redetect = false; Detect(); }
}

static bool CreateDevice() {
    const UINT fl = D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, fl, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, nullptr))) return false;
    ID3D10Multithread* mt = nullptr;
    if (SUCCEEDED(device->QueryInterface(IID_ID3D10Multithread, (void**)&mt))) { mt->SetMultithreadProtected(TRUE); mt->Release(); }
    static UINT token;
    if (!manager && FAILED(MFCreateDXGIDeviceManager(&token, &manager))) return false;
    return SUCCEEDED(manager->ResetDevice(device, token));
}

// Pilote graphique mis a jour ou plante : recree le peripherique, reessaye chaque seconde
static bool DeviceOk() {
    if (device && SUCCEEDED(device->GetDeviceRemovedReason())) return true;
    for (int i = 0; i < count; i++) { Stop(sc[i]); sc[i].failed = false; }
    if (device) { device->Release(); device = nullptr; }
    if (CreateDevice()) return true;
    if (device) { device->Release(); device = nullptr; }
    return false;
}

static void Clear() {
    for (int i = 0; i < count; i++) { Stop(sc[i]); if (IsWindow(sc[i].video)) DestroyWindow(sc[i].video); sc[i].video = nullptr; }
    count = 0;
}

static const wchar_t* ValueName(int i) { static wchar_t n[16]; wsprintfW(n, L"Video%d", i); return n; }

// La zone de travail bouge avec la barre des taches : inutile de relancer les videos
static void UpdateWork() {
    for (int i = 0; i < count; i++) { MONITORINFO m = { sizeof m }; if (GetMonitorInfoW(sc[i].mon, &m)) sc[i].work = m.rcWork; }
}

// Detecte les ecrans et relit le fond de chacun
static void Detect() {
    if (busy) { redetect = true; return; }
    Clear();
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR h, HDC, LPRECT, LPARAM) -> BOOL {
        if (count == 8) return FALSE;
        Screen& s = sc[count];
        MONITORINFO m = { sizeof m }; GetMonitorInfoW(h, &m);
        s.mon = h; s.area = m.rcMonitor; s.work = m.rcWork; s.since = 0; s.pos = 0; s.covered = s.gone = false; s.changed = GetTickCount64();
        s.notify[0].screen = s.notify[1].screen = count; s.failed = false; s.file[0] = 0;
        DWORD n = sizeof s.file;
        if (RegGetValueW(HKEY_CURRENT_USER, KEY, ValueName(count), RRF_RT_REG_SZ, 0, s.file, &n)) {
            n = sizeof s.file; RegGetValueW(HKEY_CURRENT_USER, KEY, L"Video", RRF_RT_REG_SZ, 0, s.file, &n);
        }
        count++;
        return TRUE;
    }, 0);
    if (combo) {
        SendMessageW(combo, CB_RESETCONTENT, 0, 0);
        SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)L"Tous les écrans");
        for (int i = 0; i < count; i++) {
            wchar_t t[64]; wsprintfW(t, L"Écran %d (%d×%d)", i + 1, sc[i].area.right - sc[i].area.left, sc[i].area.bottom - sc[i].area.top);
            SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)t);
        }
        SendMessageW(combo, CB_SETCURSEL, 0, 0);
    }
    Apply();
}

// Remplit l'ecran sans deformer (rogne ce qui depasse)
static void Fit(Screen& s) {
    IMFMediaEngine* engine = s.engine;
    IMFMediaEngineEx* ex = nullptr;
    DWORD vw = 0, vh = 0; RECT r; GetClientRect(s.video, &r);
    if (!engine || FAILED(engine->GetNativeVideoSize(&vw, &vh)) || !vw || !vh || !r.bottom) return;
    if (FAILED(engine->QueryInterface(IID_IMFMediaEngineEx, (void**)&ex))) return;
    float k = ((float)r.right / r.bottom) / ((float)vw / vh);
    MFVideoNormalizedRect src = {0, 0, 1, 1};
    if (mode == 1) {}
    else if (k < 1) { src.left = (1 - k) / 2; src.right = 1 - src.left; }
    else { src.top = (1 - 1 / k) / 2; src.bottom = 1 - src.top; }
    MFARGB black = {0, 0, 0, 255};
    ex->UpdateVideoStream(&src, &r, &black);
    ex->Release();
}

// Miniature Windows recadree en 160x90 (unites a 96 ppp)
static int Thumb(const wchar_t* path) {
    int w, h; ImageList_GetIconSize(thumbs, &w, &h);
    HDC screen = GetDC(nullptr), dst = CreateCompatibleDC(screen), src = CreateCompatibleDC(screen);
    HBITMAP out = CreateCompatibleBitmap(screen, w, h);
    HGDIOBJ old = SelectObject(dst, out);
    RECT r = {0, 0, w, h}; SetDCBrushColor(dst, BTN); FillRect(dst, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    IShellItemImageFactory* f = nullptr; HBITMAP bmp = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(path, nullptr, IID_IShellItemImageFactory, (void**)&f))) {
        if (SUCCEEDED(f->GetImage({w, h}, SIIGBF_BIGGERSIZEOK, &bmp))) {
            BITMAP b; GetObjectW(bmp, sizeof b, &b);
            HGDIOBJ o = SelectObject(src, bmp);
            int cw = b.bmWidth, ch = cw * h / w;
            if (ch > b.bmHeight) { ch = b.bmHeight; cw = ch * w / h; }
            SetStretchBltMode(dst, HALFTONE);
            StretchBlt(dst, 0, 0, w, h, src, (b.bmWidth - cw) / 2, (b.bmHeight - ch) / 2, cw, ch, SRCCOPY);
            SelectObject(src, o); DeleteObject(bmp);
        }
        f->Release();
    }
    SelectObject(dst, old);
    int i = ImageList_Add(thumbs, out, nullptr);
    DeleteObject(out); DeleteDC(dst); DeleteDC(src); ReleaseDC(nullptr, screen);
    return i;
}

static bool IsFav(const wchar_t* n) {
    wchar_t k[MAX_PATH + 3]; swprintf(k, MAX_PATH + 3, L"|%ls|", n);
    return StrStrIW(favs, k) != nullptr;
}
static void SetFav(const wchar_t* n, bool on) {
    wchar_t k[MAX_PATH + 3]; swprintf(k, MAX_PATH + 3, L"|%ls|", n);
    wchar_t* p = StrStrIW(favs, k);
    if (p && !on) memmove(p + 1, p + wcslen(k), (wcslen(p + wcslen(k)) + 1) * 2);
    if (!p && on && wcslen(favs) + wcslen(n) + 2 < 8192) { wcscat(favs, n); wcscat(favs, L"|"); }
    RegSetKeyValueW(HKEY_CURRENT_USER, KEY, L"Favs", REG_SZ, favs, (lstrlenW(favs) + 1) * 2);
}

static std::vector<std::wstring> Videos() {
    std::vector<std::wstring> v;
    wchar_t pat[MAX_PATH + 8]; wsprintfW(pat, L"%s\\*", folder);
    WIN32_FIND_DATAW d; HANDLE h = FindFirstFileW(pat, &d);
    if (h == INVALID_HANDLE_VALUE) return v;
    do {
        if (IsMedia(d.cFileName))
            v.push_back(d.cFileName);
    } while (FindNextFileW(h, &d));
    FindClose(h);
    return v;
}

static std::wstring NameAt(int i) {
    wchar_t name[MAX_PATH] = L"";
    LVITEMW it = {}; it.pszText = name; it.cchTextMax = MAX_PATH;
    SendMessageW(list, LVM_GETITEMTEXTW, i, (LPARAM)&it);
    return wcsncmp(name, L"★ ", 2) ? name : name + 2;
}

static void Refresh() {
    int cur = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    std::wstring keep = cur >= 0 ? NameAt(cur) : L"";
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(list);
    wchar_t q[128] = L""; GetWindowTextW(search, q, 128);
    for (auto& name : Videos()) {
        if (q[0] && !StrStrIW(name.c_str(), q)) continue;
        std::wstring label = (IsFav(name.c_str()) ? L"★ " : L"") + name;
        LVITEMW it = {}; it.mask = LVIF_TEXT | LVIF_IMAGE; it.iItem = ListView_GetItemCount(list);
        it.pszText = &label[0]; it.iImage = cache.count(name) ? cache[name] : I_IMAGENONE;
        int i = (int)SendMessageW(list, LVM_INSERTITEMW, 0, (LPARAM)&it);
        if (name == keep) { ListView_SetItemState(list, i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED); ListView_EnsureVisible(list, i, FALSE); }
    }
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    SetWindowTextW(ctl, ListView_GetItemCount(list) || q[0] ? L"FondAnime" : L"FondAnime - clique sur « Ajouter » pour commencer");
    SetTimer(ctl, 3, 10, nullptr);
}

// Une miniature par tic : la fenetre reste utilisable pendant le chargement
static void LoadThumb() {
    if (ListView_GetEditControl(list)) return;
    int n = ListView_GetItemCount(list);
    for (int i = 0; i < n; i++) {
        std::wstring name = NameAt(i);
        if (cache.count(name)) continue;
        LVITEMW it = {}; it.mask = LVIF_IMAGE; it.iItem = i;
        it.iImage = cache[name] = Thumb((std::wstring(folder) + L"\\" + name).c_str());
        SendMessageW(list, LVM_SETITEMW, 0, (LPARAM)&it);
        return;
    }
    KillTimer(ctl, 3);
}

static bool Selected(wchar_t* out) {
    int i = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    if (i < 0) return false;
    return swprintf(out, MAX_PATH, L"%ls\\%ls", folder, NameAt(i).c_str()) > 0;
}

static void Assign(int i, const wchar_t* f) {
    Screen& s = sc[i];
    s.pos = 0; s.failed = false; s.changed = GetTickCount64(); lstrcpyW(s.file, f); // Apply lance le fondu
    RegSetKeyValueW(HKEY_CURRENT_USER, KEY, ValueName(i), REG_SZ, f, (lstrlenW(f) + 1) * 2);
}

static void CopyIn(const wchar_t* from) {
    wchar_t to[MAX_PATH + 1] = {}; lstrcpyW(to, folder);
    SHFILEOPSTRUCTW op = {};
    op.hwnd = ctl; op.wFunc = FO_COPY; op.pFrom = from; op.pTo = to;
    op.fFlags = FOF_RENAMEONCOLLISION;
    SHFileOperationW(&op);
    Refresh();
}

static void Drop(HDROP d) {
    std::wstring from;
    wchar_t f[MAX_PATH];
    UINT n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0);
    for (UINT i = 0; i < n; i++) {
        if (!DragQueryFileW(d, i, f, MAX_PATH)) continue;
        if (IsMedia(f)) { from += f; from += L'\0'; }
    }
    DragFinish(d);
    if (!from.empty()) CopyIn(from.c_str());
}

static void Next(int i) {
    std::vector<std::wstring> v;
    for (auto& n : Videos()) if (!favOnly || IsFav(n.c_str())) v.push_back(n);
    if (v.empty()) return;
    int cur = -1, k = (int)v.size();
    for (int j = 0; j < k; j++) if (!lstrcmpiW(v[j].c_str(), PathFindFileNameW(sc[i].file))) cur = j;
    int nx = (cur + 1) % k;
    if (randomOrder && k > 1) do nx = rand() % k; while (nx == cur);
    if (nx == cur) { sc[i].changed = GetTickCount64(); return; }
    Assign(i, (std::wstring(folder) + L"\\" + v[nx]).c_str());
}

static void NextAll() { for (int i = 0; i < count; i++) Next(i); userPause = false; Apply(); }

// Change de fond seulement quand il est visible
static void Rotate() {
    if (!rotMin) return;
    for (int i = 0; i < count; i++)
        if ((sc[i].engine || sc[i].img || sc[i].failed) && !sc[i].stopped && GetTickCount64() - sc[i].changed >= rotMin * 60000ULL) Next(i);
}

static bool Rename(int item, const wchar_t* text) {
    ListView_SetItemState(list, item, LVIS_SELECTED, LVIS_SELECTED);
    wchar_t old[MAX_PATH], now[MAX_PATH];
    if (!text || !*text || wcspbrk(text, L"\\/:*?\"<>|") || !Selected(old)) return false;
    if (swprintf(now, MAX_PATH, L"%ls\\%ls%ls", folder, text, PathFindExtensionW(old)) < 0) return false;
    bool used[8] = {};
    for (int i = 0; i < count; i++) if ((used[i] = !lstrcmpiW(old, sc[i].file))) Stop(sc[i]);
    for (int i = 0; i < count; i++) if (!lstrcmpiW(old, sc[i].shown)) Stop(sc[i]);
    bool ok = MoveFileW(old, now);
    for (int k = 0; k < 3; k++) if (ok && !lstrcmpiW(old, special[k])) {
        lstrcpyW(special[k], now);
        RegSetKeyValueW(HKEY_CURRENT_USER, KEY, SPECIAL[k], REG_SZ, special[k], (lstrlenW(special[k]) + 1) * 2);
    }
    for (int i = 0; i < count; i++) if (used[i]) Assign(i, ok ? now : old);
    if (ok) {
        std::wstring o = PathFindFileNameW(old);
        if (IsFav(o.c_str())) { SetFav(o.c_str(), false); SetFav(PathFindFileNameW(now), true); }
        cache.erase(o);
        ListView_SetItemText(list, item, 0, PathFindFileNameW(now)); // Refresh garde ainsi la selection
        PostMessageW(ctl, WM_COMMAND, ID_SEARCH, 0); // pas de Refresh pendant la notification d'edition
    } else MessageBoxW(ctl, L"Impossible de renommer : ce nom existe déjà ou le fichier est utilisé.", L"FondAnime", MB_ICONWARNING);
    Apply();
    return ok;
}

// Copie les videos choisies dans Videos\FondAnime
static void Add() {
    std::vector<wchar_t> buf(1 << 18); wchar_t* f = buf.data(); // assez pour des milliers de fichiers
    OPENFILENAMEW o = { sizeof o };
    o.hwndOwner = ctl; o.lpstrFile = f; o.nMaxFile = (DWORD)buf.size();
    o.lpstrFilter = FILTER;
    o.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_ALLOWMULTISELECT | OFN_EXPLORER;
    if (!GetOpenFileNameW(&o)) return;
    std::wstring from;
    wchar_t* p = f + lstrlenW(f) + 1;
    if (!*p) { from = f; from += L'\0'; }
    else for (; *p; p += lstrlenW(p) + 1) { from += f; from += L'\\'; from += p; from += L'\0'; }
    CopyIn(from.c_str());
}

static void Use() {
    wchar_t f[MAX_PATH];
    if (!Selected(f)) return;
    int c = (int)SendMessageW(combo, CB_GETCURSEL, 0, 0);
    for (int i = 0; i < count; i++) if (c <= 0 || c - 1 == i) Assign(i, f);
    userPause = false; Apply();
}

// Envoie la video a la corbeille
static void Remove() {
    wchar_t f[MAX_PATH + 1] = {};
    if (!Selected(f)) return;
    const wchar_t* name = PathFindFileNameW(f);
    wchar_t q[MAX_PATH + 64]; swprintf(q, MAX_PATH + 64, L"Envoyer « %ls » à la corbeille ?", name);
    if (MessageBoxW(ctl, q, L"FondAnime", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    // Libere le fichier avant de le supprimer, remet tout en place si la suppression echoue
    bool used[8] = {}, spec[3] = {};
    for (int k = 0; k < 3; k++) if ((spec[k] = !lstrcmpiW(f, special[k]))) special[k][0] = 0;
    for (int i = 0; i < count; i++) {
        if ((used[i] = !lstrcmpiW(f, sc[i].file))) sc[i].file[0] = 0;
        if (!lstrcmpiW(f, sc[i].shown)) Stop(sc[i]);
        else EndFade(sc[i]);
    }
    Apply();
    SHFILEOPSTRUCTW op = {};
    op.hwnd = ctl; op.wFunc = FO_DELETE; op.pFrom = f; op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING;
    SHFileOperationW(&op);
    bool kept = PathFileExistsW(f);
    for (int k = 0; k < 3; k++) if (spec[k]) {
        if (kept) lstrcpyW(special[k], f);
        else RegSetKeyValueW(HKEY_CURRENT_USER, KEY, SPECIAL[k], REG_SZ, L"", 2);
    }
    for (int i = 0; i < count; i++) if (used[i]) Assign(i, kept ? f : L"");
    if (!kept) { SetFav(name, false); cache.erase(name); }
    Apply(); Refresh();
}

static void Show() { Refresh(); ShowWindow(ctl, IsIconic(ctl) || !IsWindowVisible(ctl) ? SW_RESTORE : SW_SHOW); SetForegroundWindow(ctl); SetFocus(list); }

static void Layout() {
    RECT r; GetClientRect(ctl, &r);
    int m = S(20), bh = S(36), top = S(78), y = r.bottom - m - bh;
    MoveWindow(combo, r.right - m - S(240), S(24), S(240), S(300), TRUE);
    MoveWindow(search, m, top + S(5), r.right - 2 * m - S(232), S(24), TRUE);
    MoveWindow(favBtn, r.right - m - S(220), top, S(106), S(32), TRUE);
    MoveWindow(renBtn, r.right - m - S(106), top, S(106), S(32), TRUE);
    MoveWindow(list, m, top + S(42), r.right - 2 * m, y - top - S(58), TRUE);
    MoveWindow(ctrls[0], m, y, S(110), bh, TRUE);
    MoveWindow(ctrls[2], m + S(118), y, S(100), bh, TRUE);
    MoveWindow(ctrls[3], m + S(226), y, S(90), bh, TRUE);
    MoveWindow(ctrls[1], r.right - m - S(120), y, S(120), bh, TRUE);
    MoveWindow(ctrls[4], r.right - m - S(228), y, S(100), bh, TRUE);
    MoveWindow(ctrls[5], r.right - m - S(392), y, S(156), bh, TRUE);
    MoveWindow(ctrls[6], r.right - m - S(368), S(20), S(116), bh, TRUE);
    ListView_Arrange(list, LVA_DEFAULT);
    InvalidateRect(ctl, nullptr, TRUE);
}

static bool Boot();

static void DrawButton(const DRAWITEMSTRUCT* d) {
    bool down = d->itemState & ODS_SELECTED, focus = d->itemState & ODS_FOCUS;
    COLORREF fill = d->CtlID == ID_APPLY ? ACCENT : BTN;
    if (down) fill = RGB(GetRValue(fill) * 3 / 4, GetGValue(fill) * 3 / 4, GetBValue(fill) * 3 / 4);
    HDC dc = d->hDC; RECT r = d->rcItem;
    SetDCBrushColor(dc, BG); FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, fill); SetDCPenColor(dc, focus ? DIM : fill);
    SelectObject(dc, GetStockObject(DC_BRUSH)); SelectObject(dc, GetStockObject(DC_PEN));
    RoundRect(dc, r.left, r.top, r.right, r.bottom, S(12), S(12));
    wchar_t t[128]; GetWindowTextW(d->hwndItem, t, 128);
    if (d->CtlID == ID_PAUSE) lstrcpyW(t, userPause ? L"Reprendre" : L"Pause");
    if (d->CtlID == ID_BOOT) lstrcpyW(t, Boot() ? L"Démarrage : oui" : L"Démarrage : non");
    SetBkMode(dc, TRANSPARENT); SetTextColor(dc, TXT); SelectObject(dc, font);
    DrawTextW(dc, t, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

static void Paint() {
    PAINTSTRUCT p; HDC dc = BeginPaint(ctl, &p);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, TXT); SelectObject(dc, title); TextOutW(dc, S(20), S(12), L"FondAnime", 9);
    const wchar_t* sub = L"Double-clique sur un fond pour l'appliquer";
    SetTextColor(dc, DIM); SelectObject(dc, font); TextOutW(dc, S(20), S(50), sub, lstrlenW(sub));
    EndPaint(ctl, &p);
}

static DWORD Get(const wchar_t* name, DWORD def) {
    DWORD v, n = sizeof v;
    return RegGetValueW(HKEY_CURRENT_USER, KEY, name, RRF_RT_REG_DWORD, 0, &v, &n) ? def : v;
}
static void Set(const wchar_t* name, DWORD v) { RegSetKeyValueW(HKEY_CURRENT_USER, KEY, name, REG_DWORD, &v, sizeof v); }

static void LoadSettings() {
    threshold = Get(L"Threshold", 90); delaySec = Get(L"Delay", 30);
    battery = Get(L"Battery", 1); mode = Get(L"Mode", 0);
    DWORD n = sizeof except;
    fade = Get(L"Fade", 1);
    for (int i = 0; i < 3; i++) { DWORD sn = sizeof special[i]; if (RegGetValueW(HKEY_CURRENT_USER, KEY, SPECIAL[i], RRF_RT_REG_SZ, 0, special[i], &sn)) special[i][0] = 0; }
    rotMin = Get(L"Rotate", 0); randomOrder = Get(L"Random", 0); favOnly = Get(L"FavOnly", 0);
    DWORD fn = sizeof favs;
    if (RegGetValueW(HKEY_CURRENT_USER, KEY, L"Favs", RRF_RT_REG_SZ, 0, favs, &fn)) lstrcpyW(favs, L"|");
    if (RegGetValueW(HKEY_CURRENT_USER, KEY, L"Except", RRF_RT_REG_SZ, 0, except, &n)) lstrcpyW(except, L"|");
}

static void SaveExceptions() {
    lstrcpyW(except, L"|");
    wchar_t t[MAX_PATH];
    int n = (int)SendMessageW(exlist, LB_GETCOUNT, 0, 0);
    for (int i = 0; i < n; i++) {
        if (SendMessageW(exlist, LB_GETTEXTLEN, i, 0) >= MAX_PATH) continue;
        SendMessageW(exlist, LB_GETTEXT, i, (LPARAM)t);
        if (lstrlenW(except) + lstrlenW(t) + 2 < 4096) { lstrcatW(except, t); lstrcatW(except, L"|"); }
    }
    RegSetKeyValueW(HKEY_CURRENT_USER, KEY, L"Except", REG_SZ, except, (lstrlenW(except) + 1) * 2);
}

static const DWORD TH[] = {75, 90, 100}, DL[] = {10, 30, 120, 0}, RT[] = {0, 5, 15, 60};

static HWND Child(const wchar_t* cls, const wchar_t* text, DWORD style, int id, int x, int y, int w, int h) {
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, S(x), S(y), S(w), S(h), cfg, (HMENU)(INT_PTR)id, inst, nullptr);
    SendMessageW(c, WM_SETFONT, (WPARAM)font, TRUE);
    return c;
}

static void Choice(int id, int y, const wchar_t* label, const wchar_t* items, int sel) {
    Child(L"STATIC", label, 0, 0, 20, y + 4, 220, 24);
    HWND c = Child(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, id, 250, y, 180, 200);
    SetWindowTheme(c, L"DarkMode_CFD", nullptr);
    for (; *items; items += lstrlenW(items) + 1) SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)items);
    SendMessageW(c, CB_SETCURSEL, sel, 0);
}

static void SpecialText(int i) {
    const wchar_t* t[] = {L"Jour (8h-20h)", L"Nuit (20h-8h)", L"Sur batterie"};
    wchar_t b[MAX_PATH + 40];
    swprintf(b, MAX_PATH + 40, L"%ls : %ls", t[i], special[i][0] ? PathFindFileNameW(special[i]) : L"choisir…");
    SetDlgItemTextW(cfg, ID_DAY + i, b);
}

static LRESULT CALLBACK CfgProc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_DRAWITEM) { DrawButton((DRAWITEMSTRUCT*)lp); return TRUE; }
    if (m == WM_CTLCOLORSTATIC || m == WM_CTLCOLORLISTBOX) {
        SetTextColor((HDC)wp, TXT); SetBkColor((HDC)wp, m == WM_CTLCOLORSTATIC ? BG : PANEL);
        SetDCBrushColor((HDC)wp, m == WM_CTLCOLORSTATIC ? BG : PANEL);
        return (LRESULT)GetStockObject(DC_BRUSH);
    }
    if (m == WM_DESTROY) cfg = nullptr;
    if (m == WM_COMMAND) {
        int id = LOWORD(wp);
        if (id == IDCANCEL) { DestroyWindow(w); return 0; }
        if (HIWORD(wp) == CBN_SELCHANGE && id >= ID_TH && id <= ID_MODE) {
            int i = (int)SendMessageW((HWND)lp, CB_GETCURSEL, 0, 0);
            if (id == ID_TH) Set(L"Threshold", threshold = TH[i]);
            if (id == ID_DELAY) Set(L"Delay", delaySec = DL[i]);
            if (id == ID_BAT) Set(L"Battery", battery = !i);
            if (id == ID_MODE) { Set(L"Mode", mode = i); for (int k = 0; k < count; k++) { Fit(sc[k]); InvalidateRect(sc[k].video, nullptr, FALSE); } }
        }
        if (HIWORD(wp) == CBN_SELCHANGE && id >= ID_ROT && id <= ID_SRC) {
            int i = (int)SendMessageW((HWND)lp, CB_GETCURSEL, 0, 0);
            if (id == ID_ROT) { Set(L"Rotate", rotMin = RT[i]); for (int k = 0; k < count; k++) sc[k].changed = GetTickCount64(); }
            if (id == ID_ORDER) Set(L"Random", randomOrder = i);
            if (id == ID_SRC) Set(L"FavOnly", favOnly = i);
        }
        if (HIWORD(wp) == CBN_SELCHANGE && id == ID_FADE) Set(L"Fade", fade = !SendMessageW((HWND)lp, CB_GETCURSEL, 0, 0));
        if (id >= ID_DAY && id <= ID_BATIMG) {
            int i = id - ID_DAY;
            if (special[i][0]) special[i][0] = 0;
            else {
                OPENFILENAMEW o = { sizeof o };
                o.hwndOwner = w; o.lpstrFile = special[i]; o.nMaxFile = MAX_PATH; o.lpstrInitialDir = folder;
                o.lpstrFilter = FILTER; o.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
                if (!GetOpenFileNameW(&o)) special[i][0] = 0;
            }
            RegSetKeyValueW(HKEY_CURRENT_USER, KEY, SPECIAL[i], REG_SZ, special[i], (lstrlenW(special[i]) + 1) * 2);
            SpecialText(i); Apply();
        }
        if (id == ID_EXADD) {
            wchar_t f[MAX_PATH] = L"";
            OPENFILENAMEW o = { sizeof o };
            o.hwndOwner = w; o.lpstrFile = f; o.nMaxFile = MAX_PATH;
            o.lpstrFilter = L"Programmes\0*.exe\0"; o.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
            if (GetOpenFileNameW(&o)) { SendMessageW(exlist, LB_ADDSTRING, 0, (LPARAM)PathFindFileNameW(f)); SaveExceptions(); }
        }
        if (id == ID_EXDEL) {
            SendMessageW(exlist, LB_DELETESTRING, SendMessageW(exlist, LB_GETCURSEL, 0, 0), 0);
            SaveExceptions();
        }
        return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

static void Settings() {
    if (cfg) { SetForegroundWindow(cfg); return; }
    RECT r = {0, 0, S(880), S(556)};
    AdjustWindowRect(&r, WS_CAPTION | WS_SYSMENU, FALSE);
    cfg = CreateWindowExW(0, L"FondCfg", L"Paramètres", WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                          r.right - r.left, r.bottom - r.top, ctl, nullptr, inst, nullptr);
    BOOL dark = TRUE; DwmSetWindowAttribute(cfg, 20, &dark, sizeof dark);
    Choice(ID_TH, 20, L"Pause si le bureau est caché à", L"75 %\0" L"90 %\0" L"100 %\0", threshold == 75 ? 0 : threshold == 100 ? 2 : 1);
    Choice(ID_DELAY, 62, L"Libérer la mémoire après", L"10 secondes\0" L"30 secondes\0" L"2 minutes\0" L"Jamais\0", delaySec == 10 ? 0 : delaySec == 120 ? 2 : delaySec == 0 ? 3 : 1);
    Choice(ID_BAT, 104, L"Pause sur batterie", L"Oui\0" L"Non\0", !battery);
    Choice(ID_MODE, 146, L"Affichage de l'image", L"Remplir\0" L"Ajuster\0", mode);
    Choice(ID_ROT, 188, L"Changer de fond", L"Jamais\0" L"Toutes les 5 min\0" L"Toutes les 15 min\0" L"Toutes les heures\0", rotMin == 5 ? 1 : rotMin == 15 ? 2 : rotMin == 60 ? 3 : 0);
    Choice(ID_ORDER, 230, L"Ordre", L"Alphabétique\0" L"Aléatoire\0", randomOrder);
    Choice(ID_SRC, 272, L"Fonds utilisés", L"Tous\0" L"Favoris seulement\0", favOnly);
    Child(L"STATIC", L"Toujours mettre en pause quand ces applications sont au premier plan :", 0, 0, 20, 322, 410, 40);
    exlist = Child(L"LISTBOX", L"", WS_VSCROLL | LBS_NOINTEGRALHEIGHT, ID_EXC, 20, 366, 410, 126);
    SetWindowTheme(exlist, L"DarkMode_Explorer", nullptr);
    for (wchar_t* p = except + 1; *p; ) {
        wchar_t* e = wcschr(p, L'|'); if (!e) break;
        *e = 0; SendMessageW(exlist, LB_ADDSTRING, 0, (LPARAM)p); *e = L'|'; p = e + 1;
    }
    Child(L"BUTTON", L"+ Ajouter", BS_OWNERDRAW | WS_TABSTOP, ID_EXADD, 20, 504, 120, 34);
    Child(L"BUTTON", L"Retirer", BS_OWNERDRAW | WS_TABSTOP, ID_EXDEL, 150, 504, 100, 34);
    Child(L"STATIC", L"Fondu entre les fonds", 0, 0, 460, 24, 220, 24);
    HWND fc = Child(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, ID_FADE, 680, 20, 180, 200);
    SetWindowTheme(fc, L"DarkMode_CFD", nullptr);
    SendMessageW(fc, CB_ADDSTRING, 0, (LPARAM)L"Oui"); SendMessageW(fc, CB_ADDSTRING, 0, (LPARAM)L"Non");
    SendMessageW(fc, CB_SETCURSEL, !fade, 0);
    Child(L"STATIC", L"Fonds spéciaux, pour tous les écrans (cliquer à nouveau pour retirer) :", 0, 0, 460, 70, 400, 40);
    for (int i = 0; i < 3; i++) { Child(L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, ID_DAY + i, 460, 116 + i * 46, 400, 36); SpecialText(i); }
    ShowWindow(cfg, SW_SHOW);
}

static void Fonts() {
    if (font) { DeleteObject(font); DeleteObject(title); }
    font = CreateFontW(-S(14), 0, 0, 0, 400, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    title = CreateFontW(-S(28), 0, 0, 0, 600, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    for (HWND c : {combo, list, search}) if (c) SendMessageW(c, WM_SETFONT, (WPARAM)font, TRUE);
}

static void BuildUi() {
    const wchar_t* t[] = { L"+ Ajouter", L"Appliquer", L"Supprimer", L"Dossier", L"Pause", L"Démarrage" };
    int id[] = { ID_ADD, ID_APPLY, ID_DEL, ID_DIR, ID_PAUSE, ID_BOOT };
    Fonts();
    BOOL dark = TRUE; DwmSetWindowAttribute(ctl, 20, &dark, sizeof dark);
    combo = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST, 0, 0, 0, 0, ctl, nullptr, inst, nullptr);
    SetWindowTheme(combo, L"DarkMode_CFD", nullptr);
    SendMessageW(combo, WM_SETFONT, (WPARAM)font, TRUE);
    thumbs = ImageList_Create(S(208), S(117), ILC_COLOR32, 16, 16);
    list = CreateWindowExW(0, WC_LISTVIEWW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_ICON | LVS_SINGLESEL | LVS_AUTOARRANGE | LVS_SHOWSELALWAYS | LVS_EDITLABELS,
                           0, 0, 0, 0, ctl, (HMENU)ID_LIST, inst, nullptr);
    SetWindowTheme(list, L"DarkMode_Explorer", nullptr);
    SendMessageW(list, WM_SETFONT, (WPARAM)font, TRUE);
    ListView_SetExtendedListViewStyle(list, LVS_EX_DOUBLEBUFFER);
    ListView_SetImageList(list, thumbs, LVSIL_NORMAL);
    ListView_SetIconSpacing(list, S(230), S(170));
    ListView_SetBkColor(list, PANEL); ListView_SetTextBkColor(list, PANEL); ListView_SetTextColor(list, TXT);
    ctrls[6] = CreateWindowExW(0, L"BUTTON", L"Paramètres", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 0, 0, ctl, (HMENU)ID_CFG, inst, nullptr);
    search = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 0, 0, 0, 0, ctl, (HMENU)ID_SEARCH, inst, nullptr);
    SendMessageW(search, WM_SETFONT, (WPARAM)font, TRUE);
    SendMessageW(search, 0x1501 /* EM_SETCUEBANNER */, TRUE, (LPARAM)L"Rechercher un fond…");
    favBtn = CreateWindowExW(0, L"BUTTON", L"★ Favori", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 0, 0, ctl, (HMENU)ID_FAV, inst, nullptr);
    renBtn = CreateWindowExW(0, L"BUTTON", L"Renommer", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 0, 0, ctl, (HMENU)ID_REN, inst, nullptr);
    DragAcceptFiles(ctl, TRUE);
    for (int i = 0; i < 6; i++)
        ctrls[i] = CreateWindowExW(0, L"BUTTON", t[i], WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                   0, 0, 0, 0, ctl, (HMENU)(INT_PTR)id[i], inst, nullptr);
}

static bool Boot() { return !RegGetValueW(HKEY_CURRENT_USER, RUN, L"FondAnime", RRF_RT_REG_SZ, 0, 0, 0); }

static void ToggleBoot() {
    if (Boot()) RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN, L"FondAnime");
    else {
        wchar_t e[MAX_PATH], q[MAX_PATH + 16];
        GetModuleFileNameW(nullptr, e, MAX_PATH); wsprintfW(q, L"\"%s\" --tray", e);
        RegSetKeyValueW(HKEY_CURRENT_USER, RUN, L"FondAnime", REG_SZ, q, (lstrlenW(q) + 1) * 2);
    }
    InvalidateRect(ctrls[5], nullptr, TRUE);
}

static void Menu() {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, 0, ID_OPEN, L"Ouvrir la bibliothèque");
    AppendMenuW(m, 0, ID_NEXT, L"Fond suivant\tCtrl+Alt+N");
    AppendMenuW(m, userPause ? MF_CHECKED : 0, ID_PAUSE, L"Pause");
    AppendMenuW(m, Boot() ? MF_CHECKED : 0, ID_BOOT, L"Lancer au démarrage");
    AppendMenuW(m, 0, ID_QUIT, L"Quitter");
    POINT p; GetCursorPos(&p); SetForegroundWindow(ctl);
    int c = TrackPopupMenu(m, TPM_RETURNCMD, p.x, p.y, 0, ctl, nullptr);
    DestroyMenu(m);
    if (c == ID_OPEN) Show();
    if (c == ID_NEXT) NextAll();
    if (c == ID_PAUSE) { userPause = !userPause; Apply(); InvalidateRect(ctrls[4], nullptr, TRUE); }
    if (c == ID_BOOT) ToggleBoot();
    if (c == ID_QUIT) DestroyWindow(ctl);
}

// Faux pour un message venant d'un moteur deja remplace
static bool Current(WPARAM i, LPARAM gen) { return (int)i < count && sc[i].engine && sc[i].notify[sc[i].slot].gen == gen; }

static LRESULT CALLBACK Proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    static UINT taskbar = RegisterWindowMessageW(L"TaskbarCreated");
    if (m == taskbar) { Shell_NotifyIconW(NIM_ADD, &nid); Detect(); }
    switch (m) {
    case WM_TRAY: if (lp == WM_RBUTTONUP) Menu(); if (lp == WM_LBUTTONUP) Show(); return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_DPICHANGED: {
        RECT* r = (RECT*)lp;
        if (cfg) DestroyWindow(cfg); // construite pour l'ancienne echelle
        Fonts();
        SetWindowPos(w, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        Layout(); return 0;
    }
    case WM_PAINT: Paint(); return 0;
    case WM_DROPFILES: Drop((HDROP)wp); return 0;
    case WM_HOTKEY: NextAll(); return 0;
    case WM_CTLCOLOREDIT: SetTextColor((HDC)wp, TXT); SetBkColor((HDC)wp, PANEL); SetDCBrushColor((HDC)wp, PANEL); return (LRESULT)GetStockObject(DC_BRUSH);
    case WM_DRAWITEM: DrawButton((DRAWITEMSTRUCT*)lp); return TRUE;
    case WM_GETMINMAXINFO: ((MINMAXINFO*)lp)->ptMinTrackSize = { S(800), S(480) }; return 0;
    case WM_CLOSE: ShowWindow(w, SW_HIDE); return 0;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDOK: if (GetFocus() == list) Use(); break;
        case IDCANCEL: ShowWindow(w, SW_HIDE); break;
        case ID_CFG: Settings(); break;
        case ID_SEARCH: if (HIWORD(wp) == EN_CHANGE || !lp) Refresh(); break;
        case ID_FAV: { wchar_t f[MAX_PATH]; if (Selected(f)) { const wchar_t* n = PathFindFileNameW(f); SetFav(n, !IsFav(n)); Refresh(); } break; }
        case ID_REN: { int i = ListView_GetNextItem(list, -1, LVNI_SELECTED); if (i >= 0) { SetFocus(list); SendMessageW(list, LVM_EDITLABELW, i, 0); } break; }
        case ID_ADD: Add(); break;
        case ID_APPLY: Use(); break;
        case ID_DEL: Remove(); break;
        case ID_DIR: ShellExecuteW(w, L"open", folder, nullptr, nullptr, SW_SHOWNORMAL); break;
        case ID_PAUSE: userPause = !userPause; Apply(); InvalidateRect(ctrls[4], nullptr, TRUE); break;
        case ID_BOOT: ToggleBoot(); break;
        }
        return 0;
    case WM_META: if (Current(wp, lp)) { Fit(sc[wp]); if (sc[wp].pos > 0) sc[wp].engine->SetCurrentTime(sc[wp].pos); } Apply(); return 0;
    case WM_FAIL: if (Current(wp, lp)) Fail(sc[wp]); return 0;
    case WM_READY: if (Current(wp, lp)) sc[wp].ready = true; return 0;
    case WM_TIMER: if (wp == 2) { Animate(); return 0; } if (wp == 3) { LoadThumb(); return 0; } Rotate(); excluded = Excluded(); for (int i = 0; i < count; i++) Hidden(sc[i].work, sc[i].covered, sc[i].gone); Apply(); return 0;
    case WM_NOTIFY:
        if (((NMHDR*)lp)->code == (UINT)LVN_BEGINLABELEDITW) {
            wchar_t f[MAX_PATH];
            if (Selected(f)) { PathRemoveExtensionW(f); SetWindowTextW(ListView_GetEditControl(list), PathFindFileNameW(f)); }
            return FALSE;
        }
        if (((NMHDR*)lp)->code == (UINT)LVN_ENDLABELEDITW) {
            NMLVDISPINFOW* d = (NMLVDISPINFOW*)lp;
            if (d->item.pszText) Rename(d->item.iItem, d->item.pszText);
            return FALSE;
        }
        if (((NMHDR*)lp)->code == (UINT)LVN_KEYDOWN) {
            WORD k = ((NMLVKEYDOWN*)lp)->wVKey;
            if (k == VK_DELETE) Remove();
            if (k == VK_F2) SendMessageW(w, WM_COMMAND, ID_REN, 0);
            return 0;
        }
        if (((NMHDR*)lp)->hwndFrom == list && ((NMHDR*)lp)->code == (UINT)NM_DBLCLK) Use();
        return 0;
    case WM_SETTINGCHANGE: if (wp == SPI_SETWORKAREA) UpdateWork(); return 0;
    case WM_WTSSESSION_CHANGE:
        if (wp == WTS_SESSION_LOCK) locked = true;
        if (wp == WTS_SESSION_UNLOCK) locked = false;
        Apply(); return 0;
    case WM_POWERBROADCAST:
        if (wp == PBT_POWERSETTINGCHANGE) screenOff = ((POWERBROADCAST_SETTING*)lp)->Data[0] == 0;
        Apply(); return TRUE;
    case WM_DISPLAYCHANGE: Detect(); return 0;
    case WM_DESTROY: Clear(); Shell_NotifyIconW(NIM_DELETE, &nid); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

int WINAPI wWinMain(HINSTANCE h, HINSTANCE, PWSTR cmd, int) {
    inst = h;
    CreateMutexW(nullptr, TRUE, L"FondAnimeUnique");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        AllowSetForegroundWindow(ASFW_ANY);
        PostMessageW(FindWindowW(L"FondCtl", nullptr), WM_TRAY, 0, WM_LBUTTONUP); return 0;
    }
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    MFStartup(MF_VERSION);
    ULONG_PTR gdi; Gdiplus::GdiplusStartupInput gin; Gdiplus::GdiplusStartup(&gdi, &gin, nullptr);
    if (!CreateDevice()) { MessageBoxW(nullptr, L"Carte graphique compatible Direct3D 11 introuvable.", L"FondAnime", MB_ICONERROR); return 1; }

    WNDCLASSW c = {}; c.hInstance = h; c.lpfnWndProc = ImageProc; c.lpszClassName = L"FondVideo";
    RegisterClassW(&c);
    c.lpfnWndProc = Proc; c.lpszClassName = L"FondCtl"; c.hbrBackground = CreateSolidBrush(BG); c.hIcon = LoadIconW(h, MAKEINTRESOURCEW(2)); c.hCursor = LoadCursorW(nullptr, IDC_ARROW); RegisterClassW(&c);
    c.lpfnWndProc = CfgProc; c.lpszClassName = L"FondCfg"; RegisterClassW(&c);
    c.lpfnWndProc = Proc; c.lpszClassName = L"FondCtl";
    ctl = CreateWindowExW(0, L"FondCtl", L"FondAnime - Bibliothèque", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, 700, 460, nullptr, nullptr, h, nullptr);
    nid.cbSize = sizeof nid; nid.hWnd = ctl; nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP; nid.uCallbackMessage = WM_TRAY;
    nid.hIcon = LoadIconW(h, MAKEINTRESOURCEW(2)); lstrcpyW(nid.szTip, L"Fond animé");
    Shell_NotifyIconW(NIM_ADD, &nid);
    WTSRegisterSessionNotification(ctl, NOTIFY_FOR_THIS_SESSION);
    RegisterPowerSettingNotification(ctl, &GUID_CONSOLE_DISPLAY_STATE, DEVICE_NOTIFY_WINDOW_HANDLE);
    SetTimer(ctl, 1, 1000, nullptr);
    RegisterHotKey(ctl, 1, MOD_CONTROL | MOD_ALT | 0x4000, 'N');
    srand(GetTickCount());
    INITCOMMONCONTROLSEX ic = { sizeof ic, ICC_LISTVIEW_CLASSES }; InitCommonControlsEx(&ic);
    PWSTR v = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Videos, 0, nullptr, &v))) {
        swprintf(folder, MAX_PATH, L"%ls\\FondAnime", v); CoTaskMemFree(v);
        CreateDirectoryW(folder, nullptr);
    }
    int u = GetDpiForWindow(ctl);
    SetWindowPos(ctl, 0, 0, 0, MulDiv(960, u, 96), MulDiv(620, u, 96), SWP_NOMOVE | SWP_NOZORDER);
    LoadSettings(); BuildUi(); Layout();
    Detect();
    if (!wcsstr(cmd, L"--tray")) Show();
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if ((cfg && IsDialogMessageW(cfg, &msg)) || (msg.hwnd != ctl && IsDialogMessageW(ctl, &msg))) continue;
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
    MFShutdown();
    return 0;
}
