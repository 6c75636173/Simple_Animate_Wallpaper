#define INITGUID
#include <windows.h>
#include <shellapi.h>
#include <commdlg.h>
#include <wtsapi32.h>
#include <dwmapi.h>
#include <d3d11.h>
#include <d3d10.h>
#include <mfapi.h>
#include "mfmediaengine.h"

static HINSTANCE inst;
static HWND ctl, video;
static IMFMediaEngine* engine;
static IMFDXGIDeviceManager* manager;
static ID3D11Device* device;
static bool userPause, locked, screenOff, covered;
static wchar_t file[MAX_PATH];
static NOTIFYICONDATAW nid;
static const wchar_t* KEY = L"Software\\FondAnime";
static const wchar_t* RUN = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
enum { WM_TRAY = WM_APP, WM_META, WM_FAIL, ID_OPEN = 1, ID_PAUSE, ID_BOOT, ID_QUIT };

struct Notify : IMFMediaEngineNotify {
    STDMETHODIMP QueryInterface(REFIID r, void** p) {
        if (r == IID_IUnknown || r == IID_IMFMediaEngineNotify) { *p = this; return S_OK; }
        *p = nullptr; return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() { return 1; }
    STDMETHODIMP_(ULONG) Release() { return 1; }
    STDMETHODIMP EventNotify(DWORD e, DWORD_PTR, DWORD) {
        if (e == MF_MEDIA_ENGINE_EVENT_LOADEDMETADATA) PostMessageW(ctl, WM_META, 0, 0);
        if (e == MF_MEDIA_ENGINE_EVENT_ERROR) PostMessageW(ctl, WM_FAIL, 0, 0);
        return S_OK;
    }
} notify;

static void Apply() {
    if (!engine) return;
    SYSTEM_POWER_STATUS p; GetSystemPowerStatus(&p);
    bool stop = userPause || locked || screenOff || covered || p.ACLineStatus == 0;
    if (stop && !engine->IsPaused()) engine->Pause();
    if (!stop && engine->IsPaused()) engine->Play();
}

static BOOL CALLBACK Covers(HWND w, LPARAM out) {
    if (!IsWindowVisible(w) || IsIconic(w)) return TRUE;
    int cloaked = 0; DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
    if (cloaked || (GetWindowLongW(w, GWL_EXSTYLE) & (WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW))) return TRUE;
    wchar_t c[64]; GetClassNameW(w, c, 64);
    if (!lstrcmpW(c, L"Progman") || !lstrcmpW(c, L"WorkerW")) return TRUE;
    MONITORINFO m = { sizeof m };
    GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &m);
    if (MonitorFromWindow(w, MONITOR_DEFAULTTONULL) != MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY)) return TRUE;
    RECT r; GetWindowRect(w, &r);
    if (IsZoomed(w) || (r.left <= m.rcMonitor.left && r.top <= m.rcMonitor.top &&
        r.right >= m.rcMonitor.right && r.bottom >= m.rcMonitor.bottom)) { *(bool*)out = true; return FALSE; }
    return TRUE;
}

// Place la fenêtre video derriere les icones (ancien et nouveau bureau 24H2)
static void CreateVideoWindow() {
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
    int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN);
    POINT o = {0, 0}; ScreenToClient(parent, &o);
    video = CreateWindowExW(modern ? WS_EX_LAYERED : 0, L"FondVideo", L"", WS_CHILD | WS_VISIBLE,
                            o.x, o.y, w, h, parent, nullptr, inst, nullptr);
    if (modern && video) {
        SetLayeredWindowAttributes(video, 0, 255, LWA_ALPHA);
        SetWindowPos(video, defview, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

static void Stop() {
    if (engine) { engine->Shutdown(); engine->Release(); engine = nullptr; }
}

static void Play() {
    Stop();
    if (!file[0]) return;
    if (!IsWindow(video)) CreateVideoWindow();
    IMFMediaEngineClassFactory* f = nullptr; IMFAttributes* a = nullptr;
    if (FAILED(CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_IMFMediaEngineClassFactory, (void**)&f))) return;
    MFCreateAttributes(&a, 3);
    a->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, &notify);
    a->SetUnknown(MF_MEDIA_ENGINE_DXGI_MANAGER, manager);
    a->SetUINT64(MF_MEDIA_ENGINE_PLAYBACK_HWND, (UINT64)(ULONG_PTR)video);
    if (SUCCEEDED(f->CreateInstance(0, a, &engine))) {
        engine->SetMuted(TRUE);
        engine->SetLoop(TRUE);
        engine->SetAutoPlay(TRUE);
        BSTR s = SysAllocString(file);
        engine->SetSource(s);
        SysFreeString(s);
    }
    a->Release(); f->Release();
}

// Remplit l'ecran sans deformer (rogne ce qui depasse)
static void Fit() {
    IMFMediaEngineEx* ex = nullptr;
    DWORD vw = 0, vh = 0; RECT r; GetClientRect(video, &r);
    if (!engine || FAILED(engine->GetNativeVideoSize(&vw, &vh)) || !vw || !vh || !r.bottom) return;
    if (FAILED(engine->QueryInterface(IID_IMFMediaEngineEx, (void**)&ex))) return;
    float k = ((float)r.right / r.bottom) / ((float)vw / vh);
    MFVideoNormalizedRect src = {0, 0, 1, 1};
    if (k < 1) { src.left = (1 - k) / 2; src.right = 1 - src.left; }
    else { src.top = (1 - 1 / k) / 2; src.bottom = 1 - src.top; }
    MFARGB black = {0, 0, 0, 255};
    ex->UpdateVideoStream(&src, &r, &black);
    ex->Release();
}

static void Choose() {
    wchar_t f[MAX_PATH] = L"";
    OPENFILENAMEW o = { sizeof o };
    o.hwndOwner = ctl; o.lpstrFile = f; o.nMaxFile = MAX_PATH;
    o.lpstrFilter = L"Vidéos\0*.mp4;*.mov;*.wmv;*.m4v\0";
    o.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&o)) return;
    lstrcpyW(file, f);
    RegSetKeyValueW(HKEY_CURRENT_USER, KEY, L"Video", REG_SZ, file, (lstrlenW(file) + 1) * 2);
    Play();
}

static bool Boot() { return !RegGetValueW(HKEY_CURRENT_USER, RUN, L"FondAnime", RRF_RT_REG_SZ, 0, 0, 0); }

static void Menu() {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, 0, ID_OPEN, L"Choisir une vidéo…");
    AppendMenuW(m, userPause ? MF_CHECKED : 0, ID_PAUSE, L"Pause");
    AppendMenuW(m, Boot() ? MF_CHECKED : 0, ID_BOOT, L"Lancer au démarrage");
    AppendMenuW(m, 0, ID_QUIT, L"Quitter");
    POINT p; GetCursorPos(&p); SetForegroundWindow(ctl);
    int c = TrackPopupMenu(m, TPM_RETURNCMD, p.x, p.y, 0, ctl, nullptr);
    DestroyMenu(m);
    if (c == ID_OPEN) Choose();
    if (c == ID_PAUSE) { userPause = !userPause; Apply(); }
    if (c == ID_BOOT) {
        if (Boot()) RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN, L"FondAnime");
        else {
            wchar_t e[MAX_PATH], q[MAX_PATH + 2];
            GetModuleFileNameW(nullptr, e, MAX_PATH); wsprintfW(q, L"\"%s\"", e);
            RegSetKeyValueW(HKEY_CURRENT_USER, RUN, L"FondAnime", REG_SZ, q, (lstrlenW(q) + 1) * 2);
        }
    }
    if (c == ID_QUIT) DestroyWindow(ctl);
}

static LRESULT CALLBACK Proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    static UINT taskbar = RegisterWindowMessageW(L"TaskbarCreated");
    if (m == taskbar) { Shell_NotifyIconW(NIM_ADD, &nid); Stop(); if (IsWindow(video)) DestroyWindow(video); video = nullptr; Play(); }
    switch (m) {
    case WM_TRAY: if (lp == WM_RBUTTONUP || lp == WM_LBUTTONUP) Menu(); return 0;
    case WM_META: Fit(); Apply(); return 0;
    case WM_FAIL: MessageBoxW(w, L"Vidéo illisible. Utilise un MP4 en H.264.", L"FondAnime", MB_ICONWARNING); return 0;
    case WM_TIMER: covered = false; EnumWindows(Covers, (LPARAM)&covered); Apply(); return 0;
    case WM_WTSSESSION_CHANGE:
        if (wp == WTS_SESSION_LOCK) locked = true;
        if (wp == WTS_SESSION_UNLOCK) locked = false;
        Apply(); return 0;
    case WM_POWERBROADCAST:
        if (wp == PBT_POWERSETTINGCHANGE) screenOff = ((POWERBROADCAST_SETTING*)lp)->Data[0] == 0;
        Apply(); return TRUE;
    case WM_DISPLAYCHANGE: Stop(); if (IsWindow(video)) DestroyWindow(video); video = nullptr; Play(); return 0;
    case WM_DESTROY: Stop(); if (IsWindow(video)) DestroyWindow(video); Shell_NotifyIconW(NIM_DELETE, &nid); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

int WINAPI wWinMain(HINSTANCE h, HINSTANCE, PWSTR, int) {
    inst = h;
    CreateMutexW(nullptr, TRUE, L"FondAnimeUnique");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    MFStartup(MF_VERSION);
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
            D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, nullptr))) return 1;
    ID3D10Multithread* mt = nullptr;
    if (SUCCEEDED(device->QueryInterface(IID_ID3D10Multithread, (void**)&mt))) { mt->SetMultithreadProtected(TRUE); mt->Release(); }
    UINT token; MFCreateDXGIDeviceManager(&token, &manager); manager->ResetDevice(device, token);

    WNDCLASSW c = {}; c.hInstance = h; c.lpfnWndProc = DefWindowProcW; c.lpszClassName = L"FondVideo";
    RegisterClassW(&c);
    c.lpfnWndProc = Proc; c.lpszClassName = L"FondCtl"; RegisterClassW(&c);
    ctl = CreateWindowExW(0, L"FondCtl", L"FondAnime", WS_OVERLAPPED, 0, 0, 0, 0, nullptr, nullptr, h, nullptr);
    nid.cbSize = sizeof nid; nid.hWnd = ctl; nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP; nid.uCallbackMessage = WM_TRAY;
    nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION); lstrcpyW(nid.szTip, L"Fond animé");
    Shell_NotifyIconW(NIM_ADD, &nid);
    WTSRegisterSessionNotification(ctl, NOTIFY_FOR_THIS_SESSION);
    RegisterPowerSettingNotification(ctl, &GUID_CONSOLE_DISPLAY_STATE, DEVICE_NOTIFY_WINDOW_HANDLE);
    SetTimer(ctl, 1, 1000, nullptr);
    DWORD n = sizeof file;
    RegGetValueW(HKEY_CURRENT_USER, KEY, L"Video", RRF_RT_REG_SZ, 0, file, &n);
    if (file[0]) Play(); else Choose();
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    MFShutdown();
    return 0;
}
