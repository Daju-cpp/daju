// 大橘桌面宠物 · 联网版引导器
// 目标：一个 1MB 级的小包，双击后自动去 GitHub 拉完整安装包（约 241MB），
// 拉完直接运行安装程序。普通版则是把内核一起打进包里、装完不联网也能用。
//
// 下载通道按顺序尝试：
//   1) ghfast.top 镜像（github.com 直连常被 reset，国内基本靠这个）
//   2) github.com 直连
//   3) api.github.com 解析 browser_download_url（资产改名也能跟上）
//
// 编译：见 build_netboot.ps1（静态链接，无运行时依赖）

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wininet.h>
#include <shellapi.h>
#include <commctrl.h>
#include <objbase.h>
#include <cwchar>
#include <string>

#ifndef ASSET_NAME
#define ASSET_NAME L"DajuSetup_v9.0_build29.9.exe"
#endif

#define WM_NB_PROG   (WM_APP + 10)   // lParam = 百分比
#define WM_NB_STATUS (WM_APP + 11)   // lParam = wchar_t*（接收方 free）
#define WM_NB_DONE   (WM_APP + 12)   // lParam = 1 成功 / 0 失败

static HWND  g_hwnd = NULL, g_prog = NULL, g_stat = NULL, g_info = NULL, g_btn = NULL;
static volatile LONG g_cancel = 0;
static std::wstring g_file;      // 下到哪儿
static std::wstring g_override;  // /url= 指定地址（测试用）
static bool g_noexec = false;    // /noexec 只下载不运行

static const wchar_t* REPO = L"Daju-cpp/Daju-download";

static void SetStatus(const wchar_t* fmt, ...)
{
    wchar_t buf[512];
    va_list ap; va_start(ap, fmt);
    _vsnwprintf(buf, 500, fmt, ap);
    va_end(ap);
    if (g_hwnd) PostMessageW(g_hwnd, WM_NB_STATUS, 0, (LPARAM)wcsdup(buf));
}

static std::string HttpGet(const std::wstring& url)
{
    std::string out;
    HINTERNET h = InternetOpenW(L"DajuNetBoot/1.0", INTERNET_OPEN_TYPE_PRECONFIG, NULL, NULL, 0);
    if (!h) return out;
    HINTERNET u = InternetOpenUrlW(h, url.c_str(), NULL, 0,
        INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_SECURE, 0);
    if (u) {
        char buf[4096]; DWORD got = 0;
        while (InternetReadFile(u, buf, sizeof(buf), &got) && got > 0) out.append(buf, got);
        InternetCloseHandle(u);
    }
    InternetCloseHandle(h);
    return out;
}

// 从 release JSON 里挑出资产下载地址
static std::wstring ResolveFromApi()
{
    std::string js = HttpGet(std::wstring(L"https://api.github.com/repos/") + REPO + L"/releases/latest");
    if (js.empty()) return L"";
    const std::string key = "\"browser_download_url\":\"";
    size_t p = js.find(key);
    while (p != std::string::npos) {
        size_t e = js.find('"', p + key.size());
        if (e == std::string::npos) break;
        std::string u = js.substr(p + key.size(), e - p - key.size());
        // 只认完整安装包，别把 exe 单文件或 T 版 / 联网版自己拉下来
        if (u.find("DajuSetup_") != std::string::npos && u.find("_T") == std::string::npos &&
            u.find("Net") == std::string::npos)
        {
            std::wstring w(u.begin(), u.end());
            return w;
        }
        p = js.find(key, e);
    }
    return L"";
}

static bool DownloadTo(const std::wstring& url, const std::wstring& path, std::wstring& err)
{
    HINTERNET h = InternetOpenW(L"DajuNetBoot/1.0", INTERNET_OPEN_TYPE_PRECONFIG, NULL, NULL, 0);
    if (!h) { err = L"无法初始化网络组件"; return false; }
    HINTERNET u = InternetOpenUrlW(h, url.c_str(), NULL, 0,
        INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_SECURE | INTERNET_FLAG_NO_UI, 0);
    if (!u) { err = L"连不上下载地址"; InternetCloseHandle(h); return false; }

    DWORD code = 0, len = sizeof(code);
    HttpQueryInfoW(u, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &code, &len, NULL);
    if (code != 200) { err = L"服务器返回 " + std::to_wstring(code); InternetCloseHandle(u); InternetCloseHandle(h); return false; }

    LARGE_INTEGER total; total.QuadPart = 0;
    DWORD sz = sizeof(total);
    HttpQueryInfoW(u, HTTP_QUERY_CONTENT_LENGTH | HTTP_QUERY_FLAG_NUMBER64, &total, &sz, NULL);

    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) { err = L"临时文件写不进去"; InternetCloseHandle(u); InternetCloseHandle(h); return false; }

    char buf[16384];
    DWORD got = 0;
    __int64 done = 0;
    bool ok = true;
    while (true) {
        if (InterlockedCompareExchange(&g_cancel, 0, 0) != 0) { ok = false; err = L"已取消"; break; }
        if (!InternetReadFile(u, buf, sizeof(buf), &got)) { ok = false; err = L"下载中断"; break; }
        if (got == 0) break;
        DWORD wr = 0;
        if (!WriteFile(f, buf, got, &wr, NULL) || wr != got) { ok = false; err = L"写入失败"; break; }
        done += got;
        int pct = (total.QuadPart > 0) ? (int)(done * 100 / total.QuadPart) : 0;
        if (g_hwnd) PostMessageW(g_hwnd, WM_NB_PROG, pct, 0);
        SetStatus(L"正在下载完整安装包… %d%%（%.1f / %.1f MB）", pct,
                  done / 1048576.0, total.QuadPart > 0 ? total.QuadPart / 1048576.0 : 0.0);
    }
    CloseHandle(f);
    InternetCloseHandle(u);
    InternetCloseHandle(h);

    if (ok && total.QuadPart > 0 && done != total.QuadPart) { ok = false; err = L"下载不完整"; }
    if (!ok) DeleteFileW(path.c_str());
    return ok;
}

static DWORD WINAPI Worker(LPVOID)
{
    wchar_t temp[MAX_PATH]; GetTempPathW(MAX_PATH, temp);
    std::wstring path = std::wstring(temp) + L"DajuSetup_full.exe";
    g_file = path;

    std::wstring base = std::wstring(L"https://github.com/") + REPO + L"/releases/latest/download/" ASSET_NAME;
    std::wstring urls[3];
    urls[0] = L"https://ghfast.top/" + base;   // 镜像优先
    urls[1] = base;                            // 直连
    urls[2] = L"";                             // 留给 API 解析

    if (!g_override.empty()) { urls[0] = g_override; urls[1] = L""; urls[2] = L""; }

    bool ok = false;
    std::wstring err;
    for (int i = 0; i < 3 && !ok; i++) {
        std::wstring u = urls[i];
        if (u.empty()) {
            SetStatus(L"直连不通，改为查询接口…");
            u = ResolveFromApi();
            if (u.empty()) { err = L"接口里也没找到安装包"; break; }
        }
        SetStatus(i == 0 ? L"正在通过镜像通道下载…" : L"正在尝试直连下载…");
        ok = DownloadTo(u, path, err);
    }

    if (ok) {
        SetStatus(L"下载完成，正在启动安装程序…");
        if (g_hwnd) PostMessageW(g_hwnd, WM_NB_PROG, 100, 0);
        PostMessageW(g_hwnd, WM_NB_DONE, 1, 0);
    } else {
        PostMessageW(g_hwnd, WM_NB_DONE, 0, 0);
    }
    return 0;
}

static void LaunchInstaller()
{
    if (g_file.empty() || g_noexec) return;
    ShellExecuteW(NULL, L"open", g_file.c_str(), NULL, NULL, SW_SHOWNORMAL);
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_CREATE: {
        HFONT f = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        g_info = CreateWindowW(L"STATIC",
            L"联网版：这个包只有一个小引导器，\r\n双击后会去 GitHub 拉完整安装包（约 241 MB），拉完自动安装。\r\n"
            L"装好之后浏览器内核是本机自带的，不用再联网下载。",
            WS_CHILD | WS_VISIBLE | SS_LEFT, 16, 12, 448, 62, h, NULL, NULL, NULL);
        g_stat = CreateWindowW(L"STATIC", L"准备就绪", WS_CHILD | WS_VISIBLE, 16, 78, 448, 20, h, NULL, NULL, NULL);
        g_prog = CreateWindowW(PROGRESS_CLASSW, NULL, WS_CHILD | WS_VISIBLE | PBS_SMOOTH,
                               16, 102, 448, 22, h, NULL, NULL, NULL);
        SendMessageW(g_prog, PBM_SETRANGE32, 0, 100);
        g_btn = CreateWindowW(L"BUTTON", L"开始下载", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                              396, 134, 68, 26, h, (HMENU)1001, NULL, NULL);
        for (HWND x : { g_info, g_stat, g_btn }) SendMessageW(x, WM_SETFONT, (WPARAM)f, TRUE);
        SetStatus(L"点「开始下载」，全程自动");
        break;
    }
    case WM_NB_PROG:
        SendMessageW(g_prog, PBM_SETPOS, w, 0);
        return 0;
    case WM_NB_STATUS: {
        wchar_t* s = (wchar_t*)l;
        if (s) { SetWindowTextW(g_stat, s); free(s); }
        return 0;
    }
    case WM_NB_DONE:
        if (l == 1) {
            LaunchInstaller();
            // 安装程序已经在跑，这个引导窗可以直接收掉
            PostMessageW(h, WM_CLOSE, 0, 0);
        } else {
            MessageBoxW(h,
                L"没下载下来。常见原因是网络被拦或者 GitHub 暂时不通。\n\n"
                L"可以手动去 https://github.com/Daju-cpp/Daju-download/releases 下载完整版安装包。",
                L"大橘 · 联网版", MB_ICONWARNING);
            SetWindowTextW(g_btn, L"重试");
            EnableWindow(g_btn, TRUE);
        }
        return 0;
    case WM_COMMAND:
        if (LOWORD(w) == 1001) {
            EnableWindow(g_btn, FALSE);
            SetWindowTextW(g_btn, L"下载中…");
            InterlockedExchange(&g_cancel, 0);
            CreateThread(NULL, 0, Worker, NULL, 0, NULL);
        }
        return 0;
    case WM_CLOSE:
        if (IsWindowEnabled(g_btn) == FALSE) {
            if (MessageBoxW(h, L"还在下载，确定退出？", L"大橘 · 联网版", MB_YESNO | MB_ICONQUESTION) != IDYES)
                return 0;
            InterlockedExchange(&g_cancel, 1);
        }
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE, LPWSTR, int)
{
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    InitCommonControls();

    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hi;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"DajuNetBootWnd";
    wc.hIcon = LoadIcon(hi, L"APPICON");
    wc.hIconSm = wc.hIcon;
    RegisterClassExW(&wc);

    // 固定尺寸窗，居中
    int W = 496, H = 210;
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    HWND h = CreateWindowExW(0, wc.lpszClassName, L"大橘桌面宠物 · 联网版安装",
                             WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                             (sw - W) / 2, (sh - H) / 2, W, H, NULL, NULL, hi, NULL);
    if (!h) return 1;
    g_hwnd = h;
    ShowWindow(h, SW_SHOW);
    UpdateWindow(h);

    // 命令行带 /auto 就直接开始下（给愿意一把梭的人）
    bool autoStart = false;
    for (int i = 1; i < __argc; i++) {
        std::wstring a = __wargv[i];
        if (_wcsicmp(a.c_str(), L"/auto") == 0) autoStart = true;
        else if (_wcsicmp(a.c_str(), L"/noexec") == 0) g_noexec = true;
        else if (a.rfind(L"/url=", 0) == 0) g_override = a.substr(5);
    }
    if (autoStart) PostMessageW(h, WM_COMMAND, 1001, 0);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
