/**
 * @file awake.c
 * @brief Awake 的 C 语言微型重写版（参考 D:\Documents\B_Tools\Awake.exe，原版为 C#/.NET 109KB）
 * @details 功能对齐原版：常驻托盘，通过 SetThreadExecutionState 持续阻止系统睡眠
 *          与屏幕关闭（ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED |
 *          ES_AWAYMODE_REQUIRED）。右键托盘图标可在「屏幕常亮 / 仅防睡眠 / 停用」
 *          三种模式间切换，并可退出。
 *          无 CRT 依赖（/NODEFAULTLIB + 自定义入口 + 自带 memset/memcpy），
 *          同一源码编 x64/x86 双架构，单架构产物约 20-40KB，原版 109KB。
 * @note 编译：同目录 build.bat（VS2026 命令行工具链，x64 + x86）
 */

#include <windows.h>
#include <shellapi.h>

/* ------------------------------------------------------------------
 * 入口符号：/NODEFAULTLIB 裸入口（入口即 WinMain）。
 * link 对 /entry 名字自动补平台装饰：x64 用原符号，x86 自动解析为
 * _WinMain@16（实测双下划线或手写装饰名反而解析失败），
 * 因此两架构统一用源码级名字即可。
 * ------------------------------------------------------------------ */
#pragma comment(linker, "/entry:WinMain")

/* =====================================================================
 * 无 CRT 支撑：/NODEFAULTLIB 时编译器/链接器仍可能引用以下基础例程，
 * 提供最小实现避免链接失败。
 * ===================================================================== */

/**
 * @fn void *memcpy(void *, const void *, size_t)
 * @brief 最小内存拷贝（无 CRT 链接支撑）
 * @param[in] dst 目的缓冲
 * @param[in] src 源缓冲（不重叠）
 * @param[in] n 字节数
 * @return dst
 */
void * __cdecl memcpy(void *dst, const void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n--) *d++ = *s++;
    return dst;
}

/**
 * @fn void *memset(void *, int, size_t)
 * @brief 最小内存置值（无 CRT 链接支撑）
 * @param[out] dst 目的缓冲
 * @param[in] v 置入字节值
 * @param[in] n 字节数
 * @return dst
 */
void * __cdecl memset(void *dst, int v, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    while (n--) *d++ = (unsigned char)v;
    return dst;
}

/* =====================================================================
 * 常量与全局
 * ===================================================================== */

#define WM_APP_TRAY  (WM_APP + 1)   /**< 托盘回调消息 */
#define IDM_MODE_ON  100            /**< 菜单：屏幕常亮 + 防睡眠 */
#define IDM_MODE_SYS 101            /**< 菜单：仅防睡眠（屏幕可关） */
#define IDM_MODE_OFF 102            /**< 菜单：停用（恢复系统默认） */
#define IDM_EXIT     103            /**< 菜单：退出 */

/** @brief 运行模式 */
enum { MODE_ON = 0, MODE_SYS = 1, MODE_OFF = 2 };

static HINSTANCE         g_hInst;   /**< 进程实例句柄 */
static HWND              g_hWnd;    /**< 隐藏消息窗口 */
static NOTIFYICONDATAW   g_nid;     /**< 托盘图标数据（全局零初始化） */
static UINT              g_msgTaskbarCreated; /**< explorer 重启广播消息 ID（0=注册失败） */
static DWORD             g_trayLastError;     /**< 最近一次 NIM_ADD 失败的 GetLastError（无文件日志，进程内记录） */
static int               g_mode = MODE_ON; /**< 当前模式，默认屏幕常亮 */

static const wchar_t *const kClassName = L"AwakeTrayWnd";
static const wchar_t *const kModeText[3] =
{
    L"Awake：屏幕保持常亮，系统不睡眠",
    L"Awake：仅阻止系统睡眠",
    L"Awake：已停用（系统按电源计划运行）",
};

/**
 * @fn void ApplyMode(int)
 * @brief 应用指定防休眠模式（对齐原版 ExecutionMode 语义）
 * @param[in] mode 0=屏幕常亮+防睡眠(+AWAYMODE) 1=仅防睡眠 2=停用
 * @note ES_CONTINUOUS 使效果持续到下一次调用；必须始终带上它，
 *       否则标志只生效一次。调用线程即消息循环线程，效果全程保持。
 */
static void ApplyMode(int mode)
{
    DWORD f = ES_CONTINUOUS;
    if (mode == MODE_ON)
        f |= ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED | ES_AWAYMODE_REQUIRED;
    else if (mode == MODE_SYS)
        f |= ES_SYSTEM_REQUIRED;
    /* mode == MODE_OFF: 仅 CONTINUOUS，交还电源计划控制 */
    SetThreadExecutionState(f);
    g_mode = mode;
}

/**
 * @fn void ShowBalloon(const wchar_t *)
 * @brief 通过托盘气泡提示当前模式
 * @param[in] text 气泡正文
 */
static void ShowBalloon(const wchar_t *text)
{
    g_nid.uFlags = NIF_INFO;
    lstrcpynW(g_nid.szInfo, text, ARRAYSIZE(g_nid.szInfo));
    lstrcpynW(g_nid.szInfoTitle, L"Awake", ARRAYSIZE(g_nid.szInfoTitle));
    g_nid.dwInfoFlags = NIIF_INFO;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP; /* 还原常规标志 */
}

/**
 * @fn BOOL TrayAdd(void)
 * @brief 添加托盘图标：检查 NIM_ADD 返回值，失败按 cbSize 逐级降级重试
 * @return 某一级被接受返回 TRUE；全部被拒返回 FALSE
 * @note 新版 SDK 的 sizeof(NOTIFYICONDATAW) 含 Win10 新增的 hBalloonIcon，
 *       老壳层（Win7 时代 32 位系统等）只认历史尺寸，全尺寸会被直接拒绝；
 *       故从全尺寸降级到 V3 级（至 guidItem）/V2 级（至 szInfo）重试。
 *       不用 SDK 的 *_V*_SIZE 宏：其命名与 MSDN 文档不一致且随 SDK 版本漂移。
 */
static BOOL TrayAdd(void)
{
    static const DWORD sizes[3] =
    {
        sizeof(NOTIFYICONDATAW),                 /* Win10 全尺寸（含 hBalloonIcon） */
        FIELD_OFFSET(NOTIFYICONDATAW, guidItem), /* V3 级：XP SP2/Vista 起的尺寸 */
        FIELD_OFFSET(NOTIFYICONDATAW, szInfo)    /* V2 级：2000/ME 历史尺寸 */
    };
    int i;
    for (i = 0; i < 3; i++)
    {
        g_nid.cbSize = sizes[i];
        if (Shell_NotifyIconW(NIM_ADD, &g_nid))
            return TRUE;                  /* 成功：保留生效 cbSize，供 TaskbarCreated 重加复用 */
        g_trayLastError = GetLastError(); /* 失败按 GetLastError 记录后降级到更小 cbSize 重试 */
    }
    return FALSE;
}

/**
 * @fn void OnTrayMenu(void)
 * @brief 托盘图标被点击：弹出模式切换菜单
 * @note TrackPopupMenu 前必须 SetForegroundWindow（系统要求），
 *       收尾发 WM_NULL 是 MSDN 给出的标准 workaround。
 */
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
                         pt.x, pt.y, 0, g_hWnd, NULL);   /* 菜单弹在光标处 */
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

/**
 * @fn LRESULT CALLBACK TrayProc(HWND, UINT, WPARAM, LPARAM)
 * @brief 隐藏消息窗口过程：托盘消息与菜单命令分发
 * @param[in] hwnd 窗口句柄
 * @param[in] msg 消息
 * @param[in] wParam 参数
 * @param[in] lParam 参数
 * @return DefWindowProcW 结果（已处理消息返回 0）
 */
static LRESULT CALLBACK TrayProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_APP_TRAY:                    /* 托盘回调 */
        if (lp == WM_LBUTTONUP || lp == WM_RBUTTONUP ||
            lp == WM_LBUTTONDBLCLK || lp == WM_CONTEXTMENU)
            OnTrayMenu();
        break;
    case WM_DESTROY:
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        PostQuitMessage(0);
        break;
    default:
        /* explorer 重启会清空所有托盘图标并广播 TaskbarCreated，
         * 必须用保存的 g_nid 重新 NIM_ADD，否则图标从此消失 */
        if (g_msgTaskbarCreated && msg == g_msgTaskbarCreated) /* 判空防误伤 WM_NULL */
        {
            TrayAdd(); /* 重加失败同样在 TrayAdd 内记录 GetLastError */
            break;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    return 0;
}

/**
 * @fn int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
 * @brief 入口：注册隐藏窗口、添加托盘图标、应用默认模式并进入消息循环
 * @param[in] hInstance 实例句柄（同时作为链接入口 /ENTRY:WinMain）
 * @param[in] hPrevInstance 未使用
 * @param[in] lpCmdLine 未使用
 * @param[in] nShowCmd 未使用
 * @return 消息循环退出码
 */
int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance,
                   LPSTR lpCmdLine, int nShowCmd)
{
    WNDCLASSW wc;
    HICON icon;
    MSG m;

    (void)hPrevInstance; (void)lpCmdLine; (void)nShowCmd;
    /* 根因修复：/NODEFAULTLIB 裸入口下 WinMain 收到的 hInstance 参数不可信
     * （x64 实测与 GetModuleHandleW(NULL) 不一致，用它查资源必报
     * ERROR_RESOURCE_NAME_NOT_FOUND，导致托盘图标加载全链路失败），
     * 显式取本模块基址——这也是 CRT 内部的实现方式 */
    g_hInst = GetModuleHandleW(NULL);

    /* 单实例保护：已有实例在跑则直接退出（防止重复托盘图标/重复气泡） */
    {
        HANDLE mtx = CreateMutexW(NULL, TRUE, L"Local\\AwakeC_SingleInstance");
        if (mtx && GetLastError() == ERROR_ALREADY_EXISTS)
        {
            CloseHandle(mtx);
            return 0;
        }
    }

    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc   = TrayProc;
    wc.hInstance     = hInstance;
    wc.lpszClassName = kClassName;

    /* 图标加载一律用 g_hInst（GetModuleHandleW(NULL) 的真实模块基址）：
     * 裸入口下 hInstance 参数无效，用它查资源报 ERROR_RESOURCE_NAME_NOT_FOUND */
    icon = (HICON)LoadImageW(g_hInst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                             GetSystemMetrics(SM_CXSMICON),
                             GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
    if (!icon)
        icon = LoadIconW(g_hInst, MAKEINTRESOURCEW(1)); /* 兜底1：按默认尺寸(32px)取资源图标 */
    if (!icon)
        icon = LoadIconW(NULL, MAKEINTRESOURCEW(32512)); /* 兜底2：IDI_APPLICATION，保证托盘永远有图可挂 */
    wc.hIcon = icon;
    RegisterClassW(&wc);

    /* 消息专用窗口：不显示、无任务栏项 */
    g_hWnd = CreateWindowExW(0, kClassName, L"Awake", WS_OVERLAPPED,
                             0, 0, 0, 0, NULL, NULL, hInstance, NULL);

    /* explorer 重启/崩溃恢复后会广播 TaskbarCreated 且托盘图标不会自动恢复，
     * 必须注册该消息并在窗口过程里重新 NIM_ADD（返回 0 时判空防止误伤 WM_NULL） */
    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    g_nid.cbSize           = sizeof(g_nid);
    g_nid.hWnd             = g_hWnd;
    g_nid.uID              = 1;
    g_nid.uCallbackMessage = WM_APP_TRAY;
    g_nid.hIcon            = icon;
    lstrcpynW(g_nid.szTip, L"Awake", ARRAYSIZE(g_nid.szTip));
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    /* NIM_ADD 返回值不再忽略：TrayAdd 内检查结果、记录错误码并按 cbSize 降级重试 */
    TrayAdd(); /* 先常规添加（成功与否均继续），再用气泡提示 */

    ApplyMode(MODE_ON);
    ShowBalloon(kModeText[MODE_ON]);

    while (GetMessageW(&m, NULL, 0, 0) > 0)
    {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    /* 无 CRT：不依赖入口返回，显式退出进程（wParam 作为退出码） */
    ExitProcess((UINT)m.wParam);
}
