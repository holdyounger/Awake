/**
 * @file awake_diag.c
 * @brief Awake 托盘诊断版（QA 取证工具）：功能与正式版一致，另将托盘初始化
 *        全链路（OS/DPI/图标加载/Shell_NotifyIconW 每次调用）逐条写入
 *        exe 同目录 tray_diag.log，每条立即落盘。
 * @note 诊断版与正式版差异：类名 AwakeDiagWnd、单实例 mutex 独立
 *       （Local\\AwakeC_Diag，可与正式版并存运行）、托盘 uID=99。
 *       无 CRT 约束与正式版相同（日志用 user32 的 wsprintfA 格式化）。
 */

#include <windows.h>
#include <shellapi.h>

#pragma comment(linker, "/entry:WinMain")

/* ---- 无 CRT 支撑（同正式版） ---- */
void * __cdecl memcpy(void *dst, const void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n--) *d++ = *s++;
    return dst;
}
void * __cdecl memset(void *dst, int v, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    while (n--) *d++ = (unsigned char)v;
    return dst;
}

/* ---- 诊断日志层（每条立即落盘） ---- */
static HANDLE g_log = INVALID_HANDLE_VALUE;

static void LogA(const char *s)
{
    DWORD w;
    if (g_log == INVALID_HANDLE_VALUE) return;
    WriteFile(g_log, s, lstrlenA(s), &w, NULL);
    WriteFile(g_log, "\r\n", 2, &w, NULL);
    FlushFileBuffers(g_log);
}
static void LogU(const char *prefix, DWORD v)
{
    char buf[160];
    wsprintfA(buf, "%s%u", prefix, v);
    LogA(buf);
}
static void LogPtr(const char *prefix, void *v)
{
    char buf[160];
    wsprintfA(buf, "%s%08X", prefix, (DWORD)(ULONG_PTR)v);
    LogA(buf);
}

static void InitLog(HINSTANCE h)
{
    wchar_t path[MAX_PATH];
    wchar_t *slash;
    GetModuleFileNameW(h, path, MAX_PATH);
    slash = path + lstrlenW(path);
    while (slash > path && slash[-1] != L'\\') slash--;
    *slash = 0;
    lstrcpynW(slash, L"tray_diag.log", 14);
    g_log = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                        CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    LogA("--- Awake diag start ---");
    LogPtr("exe_hwnd_path_marker=", (void *)(ULONG_PTR)0);
}

/* ---- 常量与全局（同正式版，类名/mutex/uID 换诊断专用） ---- */
#define WM_APP_TRAY  (WM_APP + 1)
#define IDM_MODE_ON  100
#define IDM_MODE_SYS 101
#define IDM_MODE_OFF 102
#define IDM_EXIT     103
enum { MODE_ON = 0, MODE_SYS = 1, MODE_OFF = 2 };

static HINSTANCE         g_hInst;
static HWND              g_hWnd;
static NOTIFYICONDATAW   g_nid;
static UINT              g_msgTaskbarCreated;
static DWORD             g_trayLastError;
static int               g_mode = MODE_ON;

static const wchar_t *const kClassName = L"AwakeDiagWnd";   /* 诊断专用类名 */
static const wchar_t *const kModeText[3] =
{
    L"Awake-DIAG：屏幕保持常亮，系统不睡眠",
    L"Awake-DIAG：仅阻止系统睡眠",
    L"Awake-DIAG：已停用",
};

/* ---- 环境取证：OS 版本/WOW64/DPI/explorer ---- */
typedef LONG (WINAPI *FN_RtlGetVersion)(PRTL_OSVERSIONINFOW);
typedef BOOL (WINAPI *FN_IsWow64)(HANDLE, PBOOL);

static void LogEnvironment(void)
{
    RTL_OSVERSIONINFOW ovi;
    FN_RtlGetVersion frg;
    FN_IsWow64 fiw;
    BOOL wow = FALSE;
    HDC dc;
    HWND tray;
    DWORD pid = 0;

    LogA("[env]");
    ZeroMemory(&ovi, sizeof(ovi));
    ovi.dwOSVersionInfoSize = sizeof(ovi);
    frg = (FN_RtlGetVersion)(void *)GetProcAddress(GetModuleHandleW(L"ntdll"), "RtlGetVersion");
    if (frg && frg(&ovi) == 0)
    {
        LogU("os_major=", ovi.dwMajorVersion);
        LogU("os_minor=", ovi.dwMinorVersion);
        LogU("os_build=", ovi.dwBuildNumber);
    }
    else LogA("os_version=UNAVAILABLE");

    fiw = (FN_IsWow64)(void *)GetProcAddress(GetModuleHandleW(L"kernel32"), "IsWow64Process");
    if (fiw && fiw(GetCurrentProcess(), &wow)) LogU("is_wow64=", (DWORD)wow);
    else LogA("is_wow64=UNAVAILABLE");

    dc = GetDC(NULL);
    if (dc)
    {
        LogU("logpixels_x=", (DWORD)GetDeviceCaps(dc, LOGPIXELSX));
        LogU("logpixels_y=", (DWORD)GetDeviceCaps(dc, LOGPIXELSY));
        ReleaseDC(NULL, dc);
    }
    LogU("sm_cxsmicon=", (DWORD)GetSystemMetrics(SM_CXSMICON));
    LogU("sm_cysmicon=", (DWORD)GetSystemMetrics(SM_CYSMICON));

    tray = FindWindowW(L"Shell_TrayWnd", NULL);
    if (tray) { GetWindowThreadProcessId(tray, &pid); LogU("explorer_pid=", pid); }
    else LogA("explorer_traywnd=NOT_FOUND");
}

/* ---- 托盘模式（同正式版） ---- */
static void ApplyMode(int mode)
{
    DWORD f = ES_CONTINUOUS;
    if (mode == MODE_ON)
        f |= ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED | ES_AWAYMODE_REQUIRED;
    else if (mode == MODE_SYS)
        f |= ES_SYSTEM_REQUIRED;
    SetThreadExecutionState(f);
    g_mode = mode;
}

static void ShowBalloon(const wchar_t *text)
{
    BOOL ok;
    g_nid.uFlags = NIF_INFO;
    lstrcpynW(g_nid.szInfo, text, ARRAYSIZE(g_nid.szInfo));
    lstrcpynW(g_nid.szInfoTitle, L"Awake-DIAG", ARRAYSIZE(g_nid.szInfoTitle));
    g_nid.dwInfoFlags = NIIF_INFO;
    ok = Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    LogA(ok ? "balloon_nim_modify=OK" : "balloon_nim_modify=FAILED");
    if (!ok) LogU("balloon_gle=", GetLastError());
}

/* ---- TrayAdd：同正式版降级重试，另加逐级日志 ---- */
static BOOL TrayAdd(void)
{
    static const DWORD sizes[3] =
    {
        sizeof(NOTIFYICONDATAW),
        FIELD_OFFSET(NOTIFYICONDATAW, guidItem),
        FIELD_OFFSET(NOTIFYICONDATAW, szInfo)
    };
    int i;
    BOOL ret;
    for (i = 0; i < 3; i++)
    {
        char buf[160];
        g_nid.cbSize = sizes[i];
        ret = Shell_NotifyIconW(NIM_ADD, &g_nid);
        wsprintfA(buf, "nim_add level=%d cbsize=%u ret=%u gle=%u hicon=%08X flags=%u",
                  i, (unsigned)sizes[i], (unsigned)ret,
                  (unsigned)(ret ? 0 : GetLastError()),
                  (unsigned)(ULONG_PTR)g_nid.hIcon, (unsigned)g_nid.uFlags);
        LogA(buf);
        if (ret) return TRUE;
        g_trayLastError = GetLastError();
    }
    return FALSE;
}

static void OnTrayMenu(void)
{
    HMENU m = CreatePopupMenu();
    int cmd;
    POINT pt;
    GetCursorPos(&pt);
    AppendMenuW(m, (g_mode == MODE_ON ? MF_CHECKED : MF_STRING),
                IDM_MODE_ON, L"屏幕常亮 + 防睡眠");
    AppendMenuW(m, (g_mode == MODE_SYS ? MF_CHECKED : MF_STRING),
                IDM_MODE_SYS, L"仅防睡眠");
    AppendMenuW(m, (g_mode == MODE_OFF ? MF_CHECKED : MF_STRING),
                IDM_MODE_OFF, L"停用");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, IDM_EXIT, L"退出");

    SetForegroundWindow(g_hWnd);
    cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
                         pt.x, pt.y, 0, g_hWnd, NULL);
    PostMessageW(g_hWnd, WM_NULL, 0, 0);
    DestroyMenu(m);

    if (cmd == IDM_EXIT)
        PostMessageW(g_hWnd, WM_CLOSE, 0, 0);
    else if (cmd == IDM_MODE_ON || cmd == IDM_MODE_SYS || cmd == IDM_MODE_OFF)
    {
        ApplyMode(cmd - IDM_MODE_ON);
        ShowBalloon(kModeText[g_mode]);
    }
}

static LRESULT CALLBACK TrayProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_APP_TRAY:
        if (lp == WM_LBUTTONUP || lp == WM_RBUTTONUP ||
            lp == WM_LBUTTONDBLCLK || lp == WM_CONTEXTMENU)
            OnTrayMenu();
        break;
    case WM_CLOSE:
        LogA("wm_close received");
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        LogA("nim_delete done");
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        LogA("wm_destroy -> postquitmessage");
        PostQuitMessage(0);
        break;
    default:
        if (g_msgTaskbarCreated && msg == g_msgTaskbarCreated)
        {
            LogA("taskbar_created broadcast -> re-add tray");
            TrayAdd();
            break;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    return 0;
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance,
                   LPSTR lpCmdLine, int nShowCmd)
{
    WNDCLASSW wc;
    HICON icon = NULL;
    MSG m;
    UINT trySizes[6];
    int nTry = 0, i;
    UINT cx = (UINT)GetSystemMetrics(SM_CXSMICON);
    UINT cy = (UINT)GetSystemMetrics(SM_CYSMICON);
    DWORD gle;

    (void)hPrevInstance; (void)lpCmdLine; (void)nShowCmd;
    LogA("fix: g_hInst = GetModuleHandleW(NULL) (hInstance param untrustworthy)");
    g_hInst = GetModuleHandleW(NULL);

    InitLog(hInstance);
    LogPtr("hinstance_param=", (void *)hInstance);
    LogPtr("module_handle=", (void *)GetModuleHandleW(NULL));
    LogEnvironment();

    /* 单实例：诊断专用 mutex，可与正式版并存 */
    {
        HANDLE mtx = CreateMutexW(NULL, TRUE, L"Local\\AwakeC_Diag");
        if (mtx && GetLastError() == ERROR_ALREADY_EXISTS)
        {
            LogA("single_instance: diag already running, exit");
            CloseHandle(mtx);
            ExitProcess(0);
        }
    }

    /* 图标加载逐尺寸矩阵（每档独立记录，加载即销毁，仅取证） */
    LogA("[icon loading matrix]");
    trySizes[nTry++] = cx;
    if (cx != 16 && cx != 20 && cx != 24 && cx != 32 && cx != 48)
        trySizes[nTry++] = 16;
    trySizes[nTry++] = 24; trySizes[nTry++] = 32; trySizes[nTry++] = 48;
    for (i = 0; i < nTry; i++)
    {
        char buf[160];
        HICON t = (HICON)LoadImageW(hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                    trySizes[i], trySizes[i], LR_DEFAULTCOLOR);
        gle = t ? 0 : GetLastError();
        wsprintfA(buf, "load_image %ux%u -> %08X gle=%u",
                  (unsigned)trySizes[i], (unsigned)trySizes[i],
                  (unsigned)(ULONG_PTR)t, (unsigned)gle);
        LogA(buf);
        if (t) DestroyIcon(t);
    }

    /* 正式加载 + 三级兜底（记录命中层级） */
    icon = (HICON)LoadImageW(g_hInst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                             cx, cy, LR_DEFAULTCOLOR);
    LogA(icon ? "icon_final: level0 smallsize OK" : "icon_final: level0 FAILED");
    if (!icon)
    {
        icon = LoadIconW(g_hInst, MAKEINTRESOURCEW(1));
        LogA(icon ? "icon_final: level1 default32 OK" : "icon_final: level1 FAILED");
    }
    if (!icon)
    {
        icon = LoadIconW(NULL, MAKEINTRESOURCEW(32512));
        LogA(icon ? "icon_final: level2 IDI_APPLICATION OK" : "icon_final: level2 FAILED");
    }
    LogPtr("icon_handle=", (void *)icon);

    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc   = TrayProc;
    wc.hInstance     = hInstance;
    wc.lpszClassName = kClassName;
    wc.hIcon = icon;
    if (!RegisterClassW(&wc)) { LogU("register_class FAILED gle=", GetLastError()); }
    else LogA("register_class OK");

    g_hWnd = CreateWindowExW(0, kClassName, L"Awake-DIAG", WS_OVERLAPPED,
                             0, 0, 0, 0, NULL, NULL, hInstance, NULL);
    if (!g_hWnd) LogU("create_window FAILED gle=", GetLastError());
    else LogPtr("create_window hwnd=", (void *)g_hWnd);

    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    LogU("taskbarcreated_msg_id=", (DWORD)g_msgTaskbarCreated);

    g_nid.cbSize           = sizeof(g_nid);
    g_nid.hWnd             = g_hWnd;
    g_nid.uID              = 99;              /* 诊断专用 ID，避开正式版 */
    g_nid.uCallbackMessage = WM_APP_TRAY;
    g_nid.hIcon            = icon;
    lstrcpynW(g_nid.szTip, L"Awake-DIAG", ARRAYSIZE(g_nid.szTip));
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    TrayAdd();

    ApplyMode(MODE_ON);
    ShowBalloon(kModeText[MODE_ON]);
    LogA("--- diag ready, running message loop ---");

    while (GetMessageW(&m, NULL, 0, 0) > 0)
    {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    LogA("--- exit ---");
    if (g_log != INVALID_HANDLE_VALUE) { FlushFileBuffers(g_log); CloseHandle(g_log); }
    ExitProcess((UINT)m.wParam);
}
