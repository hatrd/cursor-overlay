// tray_cursor_overlay_systemcursor_hotspot_magenta.cpp
// Build:
//   MSVC:  cl /EHsc /DUNICODE /D_UNICODE tray_cursor_overlay_systemcursor_hotspot_magenta.cpp user32.lib shell32.lib gdi32.lib
//   MinGW: g++ -municode -O2 tray_cursor_overlay_systemcursor_hotspot_magenta.cpp -o tray_cursor_overlay.exe -luser32 -lshell32 -lgdi32
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <shellapi.h>

static const wchar_t* kMainClass = L"TrayCursorOverlayMainWnd";
static const wchar_t* kOverlayClass = L"TrayCursorOverlayLayerWnd";
static const UINT     WM_TRAY = WM_APP + 1;
static const UINT_PTR kTimerId = 1;

// 用一个不常见的颜色做 ColorKey，避免把光标黑色描边抠掉
static const COLORREF kColorKey = RGB(255, 0, 255); // magenta

static HWND g_hwndMain = NULL;
static HWND g_hwndOverlay = NULL;
static bool g_enabled = false;

static NOTIFYICONDATAW g_nid = {};

// live cursor handle (shared; do not destroy)
static HCURSOR g_liveCursor = NULL;

// current cursor metrics (updated frequently)
static int g_curW = 32;
static int g_curH = 32;
static int g_hotX = 0;
static int g_hotY = 0;

static void DeleteIconInfoBitmaps(ICONINFO& ii)
{
    if (ii.hbmColor) { DeleteObject(ii.hbmColor); ii.hbmColor = NULL; }
    if (ii.hbmMask) { DeleteObject(ii.hbmMask);  ii.hbmMask = NULL; }
}

static void UpdateCursorMetricsFromHandle(HCURSOR hc)
{
    if (!hc) return;

    ICONINFO ii = {};
    if (!GetIconInfo((HICON)hc, &ii)) return;

    g_hotX = (int)ii.xHotspot;
    g_hotY = (int)ii.yHotspot;

    int w = 0, h = 0;
    if (ii.hbmColor) {
        BITMAP bm = {};
        if (GetObjectW(ii.hbmColor, sizeof(bm), &bm) == sizeof(bm)) {
            w = (int)bm.bmWidth;
            h = (int)bm.bmHeight;
        }
    }
    else if (ii.hbmMask) {
        BITMAP bm = {};
        if (GetObjectW(ii.hbmMask, sizeof(bm), &bm) == sizeof(bm)) {
            w = (int)bm.bmWidth;
            h = (int)(bm.bmHeight / 2); // mono mask is double-height
        }
    }

    if (w <= 0) w = GetSystemMetrics(SM_CXCURSOR);
    if (h <= 0) h = GetSystemMetrics(SM_CYCURSOR);

    g_curW = w;
    g_curH = h;

    DeleteIconInfoBitmaps(ii);
}

static void RefreshLiveCursorAndMetrics()
{
    CURSORINFO ci = { sizeof(ci) };
    if (GetCursorInfo(&ci) && ci.hCursor) {
        g_liveCursor = ci.hCursor; // shared handle; do not destroy
    }
    else if (!g_liveCursor) {
        g_liveCursor = LoadCursorW(NULL, IDC_ARROW);
    }
    UpdateCursorMetricsFromHandle(g_liveCursor);
}

static void OverlayUpdatePos()
{
    if (!g_hwndOverlay) return;

    POINT pt;
    if (!GetCursorPos(&pt)) return;

    // Align overlay so cursor hotspot matches the real cursor position.
    int x = pt.x - g_hotX;
    int y = pt.y - g_hotY;

    SetWindowPos(g_hwndOverlay, HWND_TOPMOST, x, y, g_curW, g_curH,
        SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

static void OverlayShow(bool show)
{
    if (!g_hwndOverlay) return;
    ShowWindow(g_hwndOverlay, show ? SW_SHOWNOACTIVATE : SW_HIDE);
}

static void TrayUpdateTipAndIcon()
{
    g_nid.uFlags = NIF_TIP | NIF_ICON;

    HICON trayIcon = NULL;
    if (g_liveCursor) trayIcon = CopyIcon((HICON)g_liveCursor);
    if (!trayIcon) trayIcon = LoadIconW(NULL, IDI_APPLICATION);

    g_nid.hIcon = trayIcon;

    lstrcpynW(g_nid.szTip,
        g_enabled ? L"Cursor Overlay: ON (Left click toggle, Right click exit)"
        : L"Cursor Overlay: OFF (Left click toggle, Right click exit)",
        ARRAYSIZE(g_nid.szTip));

    Shell_NotifyIconW(NIM_MODIFY, &g_nid);

    if (g_liveCursor && trayIcon && trayIcon != LoadIconW(NULL, IDI_APPLICATION)) {
        DestroyIcon(trayIcon);
    }
}

static void EnableOverlay(bool enable)
{
    if (enable == g_enabled) return;
    g_enabled = enable;

    if (g_enabled) {
        RefreshLiveCursorAndMetrics();
        OverlayShow(true);
        SetTimer(g_hwndMain, kTimerId, 10, NULL);
        OverlayUpdatePos();
        InvalidateRect(g_hwndOverlay, NULL, TRUE);
    }
    else {
        KillTimer(g_hwndMain, kTimerId);
        OverlayShow(false);
    }

    TrayUpdateTipAndIcon();
}

static LRESULT CALLBACK OverlayProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_NCHITTEST:
        return HTTRANSPARENT;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);

        // 关键：背景填充为 ColorKey（洋红），然后用 ColorKey 透明掉
        RECT rc;
        GetClientRect(hwnd, &rc);
        HBRUSH br = CreateSolidBrush(kColorKey);
        FillRect(hdc, &rc, br);
        DeleteObject(br);

        if (g_liveCursor) {
            DrawIconEx(hdc, 0, 0, (HICON)g_liveCursor, g_curW, g_curH, 0, NULL, DI_NORMAL);
        }

        EndPaint(hwnd, &ps);
        return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static bool CreateOverlayWindow(HINSTANCE hInst)
{
    WNDCLASSW wc = {};
    wc.lpfnWndProc = OverlayProc;
    wc.hInstance = hInst;
    wc.lpszClassName = kOverlayClass;

    if (!RegisterClassW(&wc)) {
        if (GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    }

    DWORD ex = WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW;
    DWORD style = WS_POPUP;

    g_hwndOverlay = CreateWindowExW(
        ex, kOverlayClass, L"",
        style,
        0, 0, g_curW, g_curH,
        NULL, NULL, hInst, NULL);

    if (!g_hwndOverlay) return false;

    // 关键：用洋红作为透明键，保留光标的黑色描边
    SetLayeredWindowAttributes(g_hwndOverlay, kColorKey, 255, LWA_COLORKEY);

    ShowWindow(g_hwndOverlay, SW_HIDE);
    return true;
}

static bool InitTrayIcon()
{
    g_nid = {};
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = g_hwndMain;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    lstrcpynW(g_nid.szTip,
        L"Cursor Overlay: OFF (Left click toggle, Right click exit)",
        ARRAYSIZE(g_nid.szTip));

    return Shell_NotifyIconW(NIM_ADD, &g_nid) == TRUE;
}

static void Cleanup()
{
    if (g_hwndMain) KillTimer(g_hwndMain, kTimerId);
    Shell_NotifyIconW(NIM_DELETE, &g_nid);
    if (g_hwndOverlay) DestroyWindow(g_hwndOverlay);
}

static LRESULT CALLBACK MainProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_TIMER:
        if (wParam == kTimerId && g_enabled) {
            RefreshLiveCursorAndMetrics();
            OverlayUpdatePos();
            InvalidateRect(g_hwndOverlay, NULL, TRUE);
        }
        return 0;

    case WM_TRAY:
        if (lParam == WM_LBUTTONUP || lParam == NIN_SELECT) {
            EnableOverlay(!g_enabled);
            return 0;
        }
        if (lParam == WM_RBUTTONUP) {
            PostQuitMessage(0);
            return 0;
        }
        return 0;

    case WM_DESTROY:
        Cleanup();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int)
{
    WNDCLASSW wc = {};
    wc.lpfnWndProc = MainProc;
    wc.hInstance = hInst;
    wc.lpszClassName = kMainClass;

    if (!RegisterClassW(&wc)) {
        if (GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return 0;
    }

    g_hwndMain = CreateWindowExW(
        0, kMainClass, L"",
        WS_OVERLAPPEDWINDOW,
        0, 0, 0, 0,
        NULL, NULL, hInst, NULL);

    if (!g_hwndMain) return 0;

    g_liveCursor = LoadCursorW(NULL, IDC_ARROW);
    RefreshLiveCursorAndMetrics();

    if (!CreateOverlayWindow(hInst)) return 0;
    if (!InitTrayIcon()) return 0;

    EnableOverlay(false);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
