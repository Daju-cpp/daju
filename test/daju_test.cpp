/*
 * Daju developer platform - test harness.
 * 28 cases across environment checks, the AI engine, the browser sheet (real WebView2
 * in an offscreen window) and the pet itself; six-page UI, CLI runner, reports and a
 * data restore backstop. The Build page compiles the main app and the DajuT slim line
 * only; the harness itself is never rebuilt from inside the platform. Manual: test/README.md.
 */

// ============================================================================
//  大橘 · 开发者平台（离线版）  DajuPlatform v2.0
//  ---------------------------------------------------------------------------
//  干什么：一个独立 exe，把大橘的 测试/构建/日志/数据/报告/诊断 收在一处；
//          不打包、不改主程序、不进 dist。
//  怎么测：本文件直接链接真实的 src\browser.cpp 与 src\ai_engine.cpp（不改一行），
//          浏览器用例在离屏宿主窗口里真跑 WebView2；本体用例通过进程/窗口/文件
//          观测，不注入消息循环、不改本体代码。
//  离线版：默认不发起任何外网请求。标 needsNet 的用例（云端余额/真实对话/联网搜索）
//          在离线模式下根本不执行，直接记 SKIP；要联网用 --online 或取消界面上的
//          「离线模式」勾选。本机 127.0.0.1 回环（内网导航、端口探测）不算外连。
//
//  构建页：只编译大橘本体与源码 —— 完整版 build_inc.ps1 / build.ps1，T 精简版
//          C:\DesktopPetT\build_T.ps1；平台自身不在本平台内编译。
//  运行：双击                      →  图形界面（测试/构建/日志/数据/报告/诊断 六页）
//        DajuTest.exe --cli        →  只跑安全用例，写报告，退出码 0=全通 / 1=有失败
//        DajuTest.exe --cli --all  →  连"写测试"一起跑（会自动备份并还原大橘配置）
//        DajuTest.exe --online     →  放开外网用例（默认离线）
//
//  安全约定（重要）：
//    凡会改动大橘配置/数据的用例，一律标 risky=true，并在用例内部先 BackupFile /
//    RegSnap 再 restore。图形界面默认只勾安全项；命令行必须显式 --all 才跑写测试。
//
//  新增用例：写一个 static Outcome tc_xxx()，然后在 kCases 里加一行即可。
// ============================================================================
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#define _WIN32_WINNT 0x0A00

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <objbase.h>
#include <shlobj.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <winver.h>

#include <string>
#include <vector>
#include <algorithm>
#include <functional>
#include <thread>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstdarg>
#include <cwchar>

#include "browser.h"
#include "ai_engine.h"

static const wchar_t* kTestVer = L"DajuPlatform v2.0";

// ---------------------------------------------------------------- 基础工具
// 注意（踩过的坑）：MinGW/UCRT 的 vswprintf 里 "%s" 指窄字符串，宽字符串必须用 "%ls"。
// 本文件所有 %s 实参都是 wchar_t*，所以在 Fmt 里统一把 s/S 转换符补成 ls，
// 免得每处手写 %ls（漏一处就是"字符串被截成一个字母 + 中文乱码"）
static std::wstring PatchFmt(const wchar_t* fmt) {
    std::wstring out;
    for (size_t i = 0; fmt[i]; ++i) {
        if (fmt[i] != L'%') { out += fmt[i]; continue; }
        out += fmt[i];
        if (fmt[i + 1] == L'%') { out += fmt[++i]; continue; }
        size_t j = i + 1;
        while (fmt[j] && !wcschr(L"diouxXfFeEgGaAcspS", fmt[j])) { out += fmt[j]; ++j; }
        if (fmt[j] == L's' || fmt[j] == L'S') out += L'l';
        if (fmt[j]) { out += fmt[j]; i = j; }
    }
    return out;
}

static std::wstring Fmt(const wchar_t* fmt, ...) {
    wchar_t buf[4096] = {};
    std::wstring f = PatchFmt(fmt);
    va_list ap;
    va_start(ap, fmt);
    vswprintf(buf, 4096, f.c_str(), ap);
    va_end(ap);
    return std::wstring(buf);
}

static std::string Narrow(const std::wstring& w) {
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s;
    s.resize((size_t)(n > 0 ? n : 0));
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

static std::wstring LowerW(const std::wstring& s) {
    std::wstring r = s;
    for (size_t i = 0; i < r.size(); ++i) r[i] = (wchar_t)towlower(r[i]);
    return r;
}

static bool ContainsW(const std::wstring& s, const wchar_t* p) {
    return s.find(p) != std::wstring::npos;
}

static std::wstring TrimW(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return L"";
    size_t b = s.find_last_not_of(L" \t\r\n");
    return s.substr(a, b - a + 1);
}

static std::wstring ExeDir() {
    wchar_t p[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    std::wstring full = p;
    size_t i = full.find_last_of(L"\\/");
    return i == std::wstring::npos ? full : full.substr(0, i);
}

static std::wstring ParentDir(const std::wstring& p) {
    if (p.size() <= 3) return p;
    std::wstring t = p;
    while (t.size() > 3 && (t.back() == L'\\' || t.back() == L'/')) t.pop_back();
    size_t i = t.find_last_of(L"\\/");
    if (i == std::wstring::npos) return t;
    std::wstring r = t.substr(0, i);
    if (r.size() == 2 && r[1] == L':') r += L"\\";
    return r;
}

static std::wstring FileNameOf(const std::wstring& p) {
    size_t i = p.find_last_of(L"\\/");
    return i == std::wstring::npos ? p : p.substr(i + 1);
}

static bool FileExists(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static bool DirExists(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static bool ReadAll(const std::wstring& p, std::string& out) {
    out.clear();
    FILE* f = _wfopen(p.c_str(), L"rb");
    if (!f) return false;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out.append(buf, n);
    fclose(f);
    return true;
}

static bool WriteAll(const std::wstring& p, const std::string& data) {
    FILE* f = _wfopen(p.c_str(), L"wb");
    if (!f) return false;
    bool ok = data.empty() || fwrite(data.data(), 1, data.size(), f) == data.size();
    fclose(f);
    return ok;
}

static std::wstring ReadTextFileW(const std::wstring& p) {
    std::string s;
    if (!ReadAll(p, s)) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring w;
    w.resize((size_t)n);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

static std::wstring NowStr() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    return Fmt(L"%04d-%02d-%02d %02d:%02d:%02d", st.wYear, st.wMonth, st.wDay,
               st.wHour, st.wMinute, st.wSecond);
}

static std::wstring StampStr() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    return Fmt(L"%04d%02d%02d_%02d%02d%02d", st.wYear, st.wMonth, st.wDay,
               st.wHour, st.wMinute, st.wSecond);
}

// 文件备份 / 还原（写测试专用）
struct FileBackup {
    std::wstring path;
    bool existed = false;
    std::string bytes;
};

static FileBackup BackupFile(const std::wstring& p) {
    FileBackup b;
    b.path = p;
    b.existed = ReadAll(p, b.bytes);
    return b;
}

static void RestoreFile(const FileBackup& b) {
    if (b.existed) WriteAll(b.path, b.bytes);
    else DeleteFileW(b.path.c_str());
}

// 注册表键值快照（只在 AI 配置往返用例里用）
struct RegValue {
    std::wstring name;
    DWORD type = REG_SZ;
    std::vector<BYTE> data;
};

struct RegSnap {
    std::wstring key;
    bool exists = false;
    std::vector<RegValue> vals;
};

static RegSnap RegSnapKey(const std::wstring& sub) {
    RegSnap s;
    s.key = sub;
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, sub.c_str(), 0, KEY_READ, &k) != ERROR_SUCCESS) return s;
    s.exists = true;
    DWORD idx = 0;
    for (;;) {
        wchar_t name[512] = {};
        DWORD nameLen = 512;
        DWORD type = 0, size = 0;
        LONG r = RegEnumValueW(k, idx, name, &nameLen, nullptr, &type, nullptr, &size);
        if (r != ERROR_SUCCESS) break;
        std::vector<BYTE> buf(size ? size : 1, 0);
        DWORD got = size;
        if (RegQueryValueExW(k, name, nullptr, &type, buf.data(), &got) == ERROR_SUCCESS) {
            RegValue v;
            v.name = name;
            v.type = type;
            v.data.assign(buf.begin(), buf.begin() + (size_t)got);
            s.vals.push_back(v);
        }
        ++idx;
    }
    RegCloseKey(k);
    return s;
}

static void RegRestoreKey(const RegSnap& s) {
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, s.key.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS)
        return;
    DWORD idx = 0;
    for (;;) {   // 先清空现有值，再按快照写回
        wchar_t name[512] = {};
        DWORD nameLen = 512;
        if (RegEnumValueW(k, idx, name, &nameLen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        RegDeleteValueW(k, name);
    }
    for (size_t i = 0; i < s.vals.size(); ++i) {
        const RegValue& v = s.vals[i];
        RegSetValueExW(k, v.name.c_str(), 0, v.type, v.data.empty() ? nullptr : v.data.data(),
                       (DWORD)v.data.size());
    }
    RegCloseKey(k);
    if (!s.exists) RegDeleteKeyW(HKEY_CURRENT_USER, s.key.c_str());
}

static std::wstring RegStr(HKEY root, const wchar_t* sub, const wchar_t* name, const std::wstring& def) {
    HKEY k = nullptr;
    std::wstring out = def;
    if (RegOpenKeyExW(root, sub, 0, KEY_READ, &k) == ERROR_SUCCESS) {
        wchar_t buf[1024] = {};
        DWORD sz = sizeof(buf), type = 0;
        if (RegQueryValueExW(k, name, nullptr, &type, (BYTE*)buf, &sz) == ERROR_SUCCESS && type == REG_SZ)
            out = buf;
        RegCloseKey(k);
    }
    return out;
}

// 消息泵：浏览器模块全靠窗口消息驱动，等待时必须持续 Dispatch
static void Pump(int ms) {
    ULONGLONG end = GetTickCount64() + (ULONGLONG)(ms < 0 ? 0 : ms);
    for (;;) {
        int guard = 0;
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            // 护栏：浏览器模块导航失败时会有重试风暴，一次 Pump 里塞几千条消息会把
            // 整个测试台卡死。单批超过 4000 条就先让出，交给下一轮继续。
            if (++guard > 4000) break;
        }
        if (GetTickCount64() >= end) break;
        Sleep(5);
    }
}

static bool WaitUntil(const std::function<bool()>& pred, int timeoutMs) {
    ULONGLONG end = GetTickCount64() + (ULONGLONG)timeoutMs;
    for (;;) {
        Pump(20);
        if (pred()) return true;
        if (GetTickCount64() >= end) return false;
    }
}

static int CountFiles(const std::wstring& dir, const wchar_t* pattern) {
    int n = 0;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\" + pattern).c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) ++n;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return n;
}

static std::wstring FileNewest(const std::wstring& dir, const wchar_t* pattern) {
    std::wstring best;
    FILETIME bestT = {};
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\" + pattern).c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return L"";
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (best.empty() || CompareFileTime(&fd.ftLastWriteTime, &bestT) > 0) {
            bestT = fd.ftLastWriteTime;
            best = dir + L"\\" + fd.cFileName;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return best;
}

// ---------------------------------------------------------------- 全局状态
static std::wstring g_root;        // C:\DesktopPet（完整版工程）
static std::wstring g_testDir;     // C:\DesktopPet\test
static std::wstring g_tRoot;       // C:\DesktopPetT（T 精简版工程）
static std::wstring g_dataDir;     // %LOCALAPPDATA%\DajuPet
static std::wstring g_reportDir;   // C:\DesktopPet\test\reports

static bool g_dajuRunning = false;
static DWORD g_dajuPid = 0;

static bool g_browserCreated = false;
static bool g_navOk = false;
static HWND g_hostParent = nullptr;

// ---------------------------------------------------------------- 迷你 HTTP 服务
// 目的：不依赖外网验证"内网地址识别 + 导航 + 标题回填"整条链路。
// 只监听 127.0.0.1 的随机端口，判断条件全部落在本机回环，不碰真实网站。
class MiniHttp {
public:
    MiniHttp() = default;
    ~MiniHttp() { Stop(); }   // 没这句：进程退出时 th_ 还 joinable，std::thread 析构直接 terminate
    bool Start(std::wstring& err);
    void Stop();
    int Port() const { return port_; }

private:
    void Loop();
    void Serve(SOCKET c);
    void Register(SOCKET c, bool add);

    SOCKET ls_ = INVALID_SOCKET;
    std::thread th_;
    std::atomic<bool> stop_{false};
    int port_ = 0;
    CRITICAL_SECTION cs_{};
    bool csInit_ = false;
    std::vector<SOCKET> live_;
    std::vector<std::thread> workers_;   // 每条连接一个线程，Stop 时统一 join
};

static bool g_wsaReady = false;

bool MiniHttp::Start(std::wstring& err) {
    if (!g_wsaReady) {
        WSADATA wsa{};
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
            err = L"WSAStartup 失败";
            return false;
        }
        g_wsaReady = true;
    }
    ls_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (ls_ == INVALID_SOCKET) {
        err = L"创建监听 socket 失败";
        return false;
    }
    BOOL on = TRUE;
    setsockopt(ls_, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&on, sizeof(on));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (bind(ls_, (sockaddr*)&addr, sizeof(addr)) != 0) {
        err = Fmt(L"绑定 127.0.0.1 失败 (%d)", WSAGetLastError());
        Stop();
        return false;
    }
    int len = sizeof(addr);
    if (getsockname(ls_, (sockaddr*)&addr, &len) != 0) {
        err = L"取端口失败";
        Stop();
        return false;
    }
    port_ = ntohs(addr.sin_port);
    if (listen(ls_, 8) != 0) {
        err = L"listen 失败";
        Stop();
        return false;
    }
    if (!csInit_) {
        InitializeCriticalSection(&cs_);
        csInit_ = true;
    }
    stop_ = false;
    th_ = std::thread(&MiniHttp::Loop, this);
    return true;
}

void MiniHttp::Loop() {
    for (;;) {
        SOCKET c = accept(ls_, nullptr, nullptr);
        if (c == INVALID_SOCKET) break;
        if (stop_) {
            closesocket(c);
            break;
        }
        // 每条连接单独一个线程。
        // 原来这里是串行的：accept → Serve → 关连接。WebView2 启动时常常先开一个
        // 预连接（preconnect）却不立即发请求，串行版就会卡在这个连接上干等 3 秒，
        // 真正的页面请求排在 backlog 里超时 → 内核报 connection aborted 并开始
        // 50ms 一次的重试风暴（browser.log 直接刷到几 MB），br-nav 于是时快时卡。
        std::thread w([this, c]() {
            Register(c, true);
            Serve(c);
            Register(c, false);
            closesocket(c);
        });
        EnterCriticalSection(&cs_);
        workers_.push_back(std::move(w));
        LeaveCriticalSection(&cs_);
    }
}

void MiniHttp::Serve(SOCKET c) {
    DWORD to = 1000;   // recv 最多等 1 秒（预连接不说话就别等它，赶紧让给真正的请求）
    setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, (const char*)&to, sizeof(to));
    char req[2048] = {};
    int n = recv(c, req, sizeof(req) - 1, 0);
    // 收到 0 或超时（n<=0）说明这条连接压根没发请求 —— 很可能是 WebView2 的
    // 预连接/探测连接。这种连接不能硬塞一个 200 回去，否则内核会把这坨"多余响应"
    // 当成非法数据，直接报 CONNECTION_ABORTED（st=9）然后开始重试风暴。直接关掉。
    if (n <= 0) return;
    std::wstring body = Fmt(
        L"<!doctype html><meta charset=\"utf-8\"><title>DAJU-TEST-PAGE</title>"
        L"<body style=\"font:20px 'Microsoft YaHei UI',sans-serif;background:#fff8f0;color:#2d2318\">"
        L"<h1 id=\"h\">DAJU TEST OK</h1><p id=\"p\">port=%d</p></body>", port_);
    std::string bodyU = Narrow(body);
    std::string header = "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " +
                         std::to_string(bodyU.size()) + "\r\nConnection: close\r\n\r\n";
    send(c, header.c_str(), (int)header.size(), 0);
    if (!bodyU.empty()) send(c, bodyU.c_str(), (int)bodyU.size(), 0);
    // 收尾：先半关，再把残留的入站数据读干净，最后才关 socket。
    // 直接 closesocket 时缓冲区里还有没读走的请求数据，会发 RST，内核那边就报
    // CONNECTION_ABORTED（st=9）并开始 50ms 一次的重试风暴 —— 这是 br-nav 偶发的根因。
    shutdown(c, SD_SEND);
    char tmp[512];
    for (int i = 0; i < 4; ++i) {
        int r = recv(c, tmp, sizeof(tmp), 0);
        if (r <= 0) break;
    }
}

void MiniHttp::Register(SOCKET c, bool add) {
    if (!csInit_) return;
    EnterCriticalSection(&cs_);
    if (add) {
        live_.push_back(c);
    } else {
        for (size_t i = 0; i < live_.size(); ++i) {
            if (live_[i] == c) { live_.erase(live_.begin() + (ptrdiff_t)i); break; }
        }
    }
    LeaveCriticalSection(&cs_);
}

void MiniHttp::Stop() {
    stop_ = true;
    if (ls_ != INVALID_SOCKET) {
        closesocket(ls_);   // 让阻塞的 accept 立刻返回
        ls_ = INVALID_SOCKET;
    }
    // 关掉在途连接：否则 Serve 里的 recv 会一直等到超时，join 卡住
    if (csInit_) {
        EnterCriticalSection(&cs_);
        for (size_t i = 0; i < live_.size(); ++i) closesocket(live_[i]);
        live_.clear();
        LeaveCriticalSection(&cs_);
    }
    if (th_.joinable()) th_.join();
    // 连接线程：socket 已关，Serve 的 recv/send 会立刻返回，join 不会卡
    EnterCriticalSection(&cs_);
    std::vector<std::thread> ws;
    ws.swap(workers_);
    LeaveCriticalSection(&cs_);
    for (size_t i = 0; i < ws.size(); ++i) if (ws[i].joinable()) ws[i].join();
}

static MiniHttp g_http;

// ---------------------------------------------------------------- 用例框架
enum class St { NONE, PASS, FAIL, SKIP, RUN };

struct Outcome {
    St st = St::NONE;
    std::wstring detail;
};

struct CaseDef {
    const wchar_t* id;
    const wchar_t* name;
    bool risky;         // true = 会改动大橘配置/数据（默认不勾）
    bool needsBrowser;  // true = 依赖浏览器内核
    bool needsNet;      // true = 需要外网（离线模式下直接跳过，不外连）
    Outcome (*fn)();
};

static Outcome OK(const std::wstring& d) { return Outcome{St::PASS, d}; }
static Outcome BAD(const std::wstring& d) { return Outcome{St::FAIL, d}; }
static Outcome SKIP(const std::wstring& d) { return Outcome{St::SKIP, d}; }

static std::wstring DataPath(const wchar_t* name) { return g_dataDir + L"\\" + name; }

// 浏览器用例统前置检查：本体在跑 → 用户数据目录被占，内核起不来（这是环境限制，不算 bug）
static bool BrowserPrecheck(Outcome& skip) {
    if (g_dajuRunning) {
        skip = SKIP(Fmt(L"大橘正在运行（PID %lu），%s 被本体占用；关闭大橘后重跑本类用例",
                        (unsigned long)g_dajuPid, (g_dataDir + L"\\BrowserData").c_str()));
        return false;
    }
    return true;
}

static void DetectDaju() {
    HANDLE g = OpenMutexW(SYNCHRONIZE, FALSE, L"Global\\DajuDesktopPet_Singleton");
    HANDLE l = OpenMutexW(SYNCHRONIZE, FALSE, L"Local\\DajuDesktopPet_Singleton");
    if (g) CloseHandle(g);
    if (l) CloseHandle(l);
    HWND w = FindWindowW(L"DajuDesktopPetWnd", nullptr);
    if (w) GetWindowThreadProcessId(w, &g_dajuPid);
    g_dajuRunning = (g != nullptr || l != nullptr || w != nullptr);
}

// ---------------------------------------------------------------- 环境类用例
static Outcome tc_env_toolchain() {
    std::wstring gpp = g_root + L"\\toolchain\\root\\ucrt64\\bin\\g++.exe";
    std::wstring wr = g_root + L"\\toolchain\\root\\ucrt64\\bin\\windres.exe";
    std::wstring inc = g_root + L"\\toolchain\\webview2\\pkg\\build\\native\\include\\WebView2.h";
    if (!FileExists(gpp)) return BAD(L"缺 g++.exe：" + gpp);
    if (!FileExists(wr)) return BAD(L"缺 windres.exe：" + wr);
    if (!FileExists(inc)) return BAD(L"缺 WebView2 头文件：" + inc);
    return OK(L"g++ / windres / WebView2 头文件齐全");
}

static Outcome tc_env_sources() {
    const wchar_t* files[] = {L"main.cpp", L"ai_engine.cpp", L"ai_engine.h", L"browser.cpp",
                              L"browser.h", L"app.rc", L"app.manifest", L"resource.h"};
    std::wstring miss;
    for (int i = 0; i < 8; ++i) {
        if (!FileExists(g_root + L"\\src\\" + files[i]))
            miss += std::wstring(files[i]) + L" ";
    }
    if (!miss.empty()) return BAD(L"缺源文件：" + miss);
    // 素材抽查（动画帧/声音，缺失会导致本体画不出来）
    const wchar_t* assets[] = {L"idle_0.png", L"idle_1.png", L"walk_0.png", L"walk_3.png",
                              L"squat_0.png", L"meow_clean.wav", L"daju.ico"};
    std::wstring amiss;
    for (int i = 0; i < 7; ++i) {
        if (!FileExists(g_root + L"\\assets\\" + assets[i]))
            amiss += std::wstring(assets[i]) + L" ";
    }
    if (!amiss.empty()) return BAD(L"缺素材：" + amiss);
    return OK(L"源码 8 个 + 素材 7 个齐全");
}

static Outcome tc_env_datadir() {
    if (!DirExists(g_dataDir)) {
        if (CreateDirectoryW(g_dataDir.c_str(), nullptr) && !DirExists(g_dataDir))
            return BAD(L"数据目录建不出来：" + g_dataDir);
    }
    std::wstring probe = g_dataDir + L"\\_dajutest_probe.tmp";
    std::string d = "dajutest";
    if (!WriteAll(probe, d)) return BAD(L"数据目录不可写：" + g_dataDir);
    std::string back;
    bool ok = ReadAll(probe, back) && back == d;
    DeleteFileW(probe.c_str());
    if (!ok) return BAD(L"写入后读回不一致");
    return OK(L"可写 + 读回一致：" + g_dataDir);
}

static Outcome tc_env_webview2() {
    std::wstring localExe = g_root + L"\\dist\\WebView2Runtime\\msedgewebview2.exe";
    bool localOk = FileExists(localExe);
    const wchar_t* k64 = L"SOFTWARE\\Microsoft\\EdgeUpdate\\Clients\\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}";
    const wchar_t* k32 = L"SOFTWARE\\WOW6432Node\\Microsoft\\EdgeUpdate\\Clients\\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}";
    std::wstring sysVer = RegStr(HKEY_LOCAL_MACHINE, k64, L"pv", L"");
    if (sysVer.empty()) sysVer = RegStr(HKEY_LOCAL_MACHINE, k32, L"pv", L"");
    if (!localOk && sysVer.empty())
        return BAD(L"系统未装 WebView2 运行时，dist\\WebView2Runtime 里也没有固定版");
    std::wstring d;
    if (localOk) d = L"固定版：" + localExe;
    if (!sysVer.empty()) d += (d.empty() ? L"" : L"；") + std::wstring(L"系统版：" + sysVer);
    return OK(d);
}

// ---------------------------------------------------------------- AI 引擎用例
static Outcome tc_ai_load() {
    AiConfig c = AiLoadConfig();
    if (c.baseUrl.empty()) return BAD(L"AiLoadConfig 返回空 baseUrl");
    std::wstring d = Fmt(L"engine=%d baseUrl=%s model=%s keyLen=%d",
                         c.engine, c.baseUrl.c_str(), c.model.c_str(), (int)c.apiKey.size());
    return OK(d);
}

static Outcome tc_ai_roundtrip() {
    const std::wstring key = L"Software\\DajuPet\\AI";
    RegSnap snap = RegSnapKey(key);
    AiConfig orig = AiLoadConfig();

    AiConfig t;
    t.engine = 0;
    t.baseUrl = L"https://daju-test.invalid";
    t.apiKey = L"dajutest-key-0123456789";
    t.model = L"daju-test-model";
    AiSaveConfig(t);

    AiConfig r = AiLoadConfig();
    bool wrote = (r.baseUrl == t.baseUrl && r.model == t.model && r.apiKey == t.apiKey);
    RegRestoreKey(snap);
    AiConfig back = AiLoadConfig();
    bool restored = (back.baseUrl == orig.baseUrl && back.model == orig.model && back.apiKey == orig.apiKey);

    if (!wrote) return BAD(Fmt(L"写入后读回不一致：%s / %s", r.baseUrl.c_str(), r.model.c_str()));
    if (!restored) return BAD(L"还原失败，注册表未回到原值（请手工核对 HKCU\\Software\\DajuPet\\AI）");
    return OK(Fmt(L"写入回读一致，已还原（engine=%d model=%s）", back.engine, back.model.c_str()));
}

static Outcome tc_ai_chat_empty() {
    AiConfig c;
    c.engine = 0;
    c.baseUrl = L"";
    c.model = L"x";
    std::wstring err;
    std::wstring r = AiChat(c, L"测试", L"ping", err);
    if (!r.empty()) return BAD(L"空地址本应失败，却返回了内容");
    if (err.empty()) return BAD(L"失败但没写错误原因");
    return OK(L"已按预期失败：" + err);
}

static Outcome tc_ai_chat_refused() {
    AiConfig c;
    c.engine = 0;
    c.baseUrl = L"http://127.0.0.1:9";   // discard 端口，本机必然拒绝
    c.model = L"x";
    std::wstring err;
    ULONGLONG t0 = GetTickCount64();
    std::wstring r = AiChat(c, L"测试", L"ping", err);
    DWORD ms = (DWORD)(GetTickCount64() - t0);
    if (!r.empty()) return BAD(L"连接被拒却拿到回复");
    if (err.empty()) return BAD(L"连接被拒但 err 为空（无法定位问题）");
    return OK(Fmt(L"%lums 内失败并给出原因：%s", (unsigned long)ms, err.c_str()));
}

static Outcome tc_ai_detect_local() {
    std::wstring addr, model, err;
    if (AiDetectLocal(addr, model, err))
        return OK(L"检测到本地服务：" + addr + L" / " + model);
    return SKIP(err.empty() ? L"未检测到本地推理服务（未装 Ollama/llama.cpp 属正常）" : err);
}

static Outcome tc_ai_balance() {
    AiConfig c = AiLoadConfig();
    if (c.apiKey.empty()) return SKIP(L"当前配置没有 API Key，跳过余额查询");
    bool avail = false;
    std::wstring text;
    if (AiCloudBalance(c, avail, text)) return OK(Fmt(L"avail=%d %s", (int)avail, text.c_str()));
    return SKIP(L"该接口不支持 /user/balance（非 DeepSeek）或无 Key，属正常");
}

static Outcome tc_ai_chat_live() {
    AiConfig c = AiLoadConfig();
    if (c.apiKey.empty()) return SKIP(L"没有 API Key，跳过真实对话（不消耗额度）");
    if (c.engine == 1 && c.baseUrl.empty()) return SKIP(L"本地引擎未配置地址");
    std::wstring err;
    ULONGLONG t0 = GetTickCount64();
    std::wstring r = AiChat(c, L"你是测试助手，回答尽量短。", L"只回复四个字：测试通过", err);
    DWORD ms = (DWORD)(GetTickCount64() - t0);
    if (r.empty()) return BAD(Fmt(L"%lums 后失败：%s", (unsigned long)ms, err.c_str()));
    std::wstring one = r.substr(0, r.size() > 80 ? 80 : r.size());
    return OK(Fmt(L"%lums 收到回复：%s", (unsigned long)ms, one.c_str()));
}

// ---------------------------------------------------------------- 浏览器用例
static HWND EnsureHostParent() {
    if (g_hostParent && IsWindow(g_hostParent)) return g_hostParent;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"DajuTestHostWnd";
    RegisterClassExW(&wc);

    // 离屏但可见：WebView2 的截图（CapturePreview）在完全隐藏的窗口上不可靠，
    // 摆在屏幕外既不影响用户桌面，又能正常渲染。
    g_hostParent = CreateWindowExW(WS_EX_TOOLWINDOW, L"DajuTestHostWnd", L"",
                                  WS_POPUP | WS_CLIPCHILDREN, -4000, -4000, 1024, 720,
                                  nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (g_hostParent) ShowWindow(g_hostParent, SW_SHOWNA);
    return g_hostParent;
}

static Outcome tc_br_version() {
    std::wstring v = BrowserVersion();
    if (v != L"browser v1.0") return BAD(L"版本串不符：" + v);
    return OK(L"版本串：" + v);
}

static Outcome tc_br_create() {
    Outcome skip;
    if (!BrowserPrecheck(skip)) return skip;
    if (!EnsureHostParent()) return BAD(L"离屏宿主窗口创建失败");

    RECT rc = {0, 0, 1024, 720};
    ULONGLONG t0 = GetTickCount64();
    HWND host = CreateBrowserSheet(g_hostParent, rc);
    if (!host) return BAD(L"CreateBrowserSheet 返回 nullptr");
    g_browserCreated = true;

    bool ready = WaitUntil([]() { return BrowserSheetReady(); }, 25000);
    DWORD ms = (DWORD)(GetTickCount64() - t0);
    if (!ready) {
        std::wstring logTail = ReadTextFileW(DataPath(L"browser.log"));
        if (logTail.size() > 600) logTail = logTail.substr(logTail.size() - 600);
        return BAD(Fmt(L"25 秒内内核未就绪（宿主 %p）。browser.log 尾部：%s",
                       (void*)host, logTail.c_str()));
    }
    return OK(Fmt(L"宿主已建，内核 %lums 就绪", (unsigned long)ms));
}

// 自检临时网页服务本身是否正常：把"内核起不来"和"服务没响应"两种失败分开，
// 否则 br-nav 一 FAIL 就分不清是产品问题还是测试台自己的锅。
static bool HttpSelfTest(int port, std::wstring& why) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) { why = L"自检用 socket 建不出来"; return false; }
    DWORD to = 2000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&to, sizeof(to));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char*)&to, sizeof(to));
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons((u_short)port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(s, (sockaddr*)&a, sizeof(a)) != 0) {
        why = Fmt(L"连不上本机的 %d 端口（%d）", port, WSAGetLastError());
        closesocket(s);
        return false;
    }
    const char* req = "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
    send(s, req, (int)strlen(req), 0);
    char buf[512] = {};
    int n = recv(s, buf, sizeof(buf) - 1, 0);
    closesocket(s);
    if (n <= 0) { why = L"接到连接但没返回内容"; return false; }
    if (strstr(buf, "200") == nullptr) { why = L"返回里没有 200"; return false; }
    why.clear();
    return true;
}

static Outcome tc_br_nav() {
    Outcome skip;
    if (!BrowserPrecheck(skip)) return skip;
    if (!g_browserCreated || !BrowserSheetReady()) return SKIP(L"浏览器内核未就绪（先跑「面板创建」用例）");
    if (g_http.Port() == 0) {
        std::wstring err;
        if (!g_http.Start(err)) return BAD(L"临时网页服务起不来：" + err);
    }
    // 用带协议的完整地址：本用例只验证"导航→落地→标题回填"这条路。
    // 不带协议的 host:port 形态单独用 br-hostport 用例盯着（那是已知缺陷，别混在一起）。
    std::wstring url = Fmt(L"http://127.0.0.1:%d/", g_http.Port());
    if (!BrowserNavigate(url.c_str())) return BAD(L"BrowserNavigate 返回 false");
    bool ok = WaitUntil([&url]() {
        std::wstring u = BrowserSheetUrl();
        std::wstring t = BrowserSheetTitle();
        return ContainsW(u, L"127.0.0.1") && ContainsW(t, L"DAJU-TEST") && !BrowserIsLoading();
    // 冷启动（第一次起内核、profile 刚重建）实测要 20 秒以上，给到 30 秒
    }, 30000);
    // 第一次没落地就再导一次：内核首次导航常常因为还在初始化被打断（日志是一串 st=9），
    // 重导一次基本都能上。比"整条用例重跑"更省时间。
    if (!ok) {
        Sleep(1500);
        if (BrowserNavigate(url.c_str()))
            ok = WaitUntil([&url]() {
                std::wstring u = BrowserSheetUrl();
                std::wstring t = BrowserSheetTitle();
                return ContainsW(u, L"127.0.0.1") && ContainsW(t, L"DAJU-TEST") && !BrowserIsLoading();
            }, 15000);
    }
    // 第二次还不行就先把文档复位到 about:blank 再导 —— 内核偶发卡在"上一次导航被中断"
    // 的状态里，blank 能把加载器复位，比反复重导同一个地址有效。
    if (!ok && BrowserNavigate(L"about:blank")) {
        Sleep(600);
        if (BrowserNavigate(url.c_str()))
            ok = WaitUntil([&url]() {
                std::wstring u = BrowserSheetUrl();
                std::wstring t = BrowserSheetTitle();
                return ContainsW(u, L"127.0.0.1") && ContainsW(t, L"DAJU-TEST") && !BrowserIsLoading();
            }, 15000);
    }
    std::wstring u = BrowserSheetUrl(), t = BrowserSheetTitle();
    if (!ok) {
        // 分清责任：服务自检正常就说明是内核侧没落地，不是测试台自己的服务挂了
        std::wstring why;
        bool srvOk = HttpSelfTest(g_http.Port(), why);
        return BAD(Fmt(L"没到位。url=%s title=%s；临时服务自检=%s", u.c_str(), t.c_str(),
                       srvOk ? L"正常（问题在内核侧）" : why.c_str()));
    }
    g_navOk = true;
    return OK(Fmt(L"导航→落地→标题回填正常：url=%s title=%s", u.c_str(), t.c_str()));
}

// 已知缺陷盯梢（build26.8 实测）：地址栏输入不带协议的 "IP:端口"，被 NormalizeUrl 当成
// "scheme:rest" 的非法协议名拦掉，最后退回搜索引擎 —— 内网设备最常见的就是这种写法。
// 这里只用 BrowserGotoUrlOnly 做判定（传入非法输入时它不会真的导航，不会触发导航风暴），
// 期望 true、实际 false 即暴露问题；修好之后这条会自动转 PASS。
static Outcome tc_br_hostport() {
    Outcome skip;
    if (!BrowserPrecheck(skip)) return skip;
    if (!g_browserCreated) return SKIP(L"浏览器内核未就绪（先跑「面板创建」用例）");

    // 用临时网页服务的真实端口：既验证 "IP:端口" 形态，又让页面落到可达地址。
    // 原来写死 8080，机器上没有服务时会把页面停在错误页，导致后面的
    // 「收藏往返」（取不到有效地址）和「页面截图」（CapturePreview 返回 0x8000ffff）连带失败。
    if (g_http.Port() == 0) {
        std::wstring err;
        if (!g_http.Start(err)) return SKIP(L"临时网页服务起不来：" + err);
    }
    std::wstring hp = Fmt(L"127.0.0.1:%d", g_http.Port());
    if (!BrowserGotoUrlOnly(hp.c_str()))
        return BAD(L"带端口的内网地址 \"" + hp + L"\" 被判成非网址（NormalizeUrl 把它当成非法 scheme 拦掉了）"
                   L" —— 地址栏输入 IP:端口 会变成搜索引擎搜索，内网设备打不开");
    WaitUntil([]() { return !BrowserIsLoading(); }, 8000);
    return OK(L"带端口的内网地址识别正常（" + hp + L"）");
}

static Outcome tc_br_urlonly() {
    Outcome skip;
    if (!BrowserPrecheck(skip)) return skip;
    if (!g_browserCreated) return SKIP(L"浏览器内核未就绪（先跑「面板创建」用例）");

    bool text = BrowserGotoUrlOnly(L"随便一段中文不是网址");
    if (text) return BAD(L"非网址输入被当成网址放行（应返回 false 让外壳提示）");

    if (g_http.Port() == 0) {
        std::wstring err;
        if (!g_http.Start(err)) return SKIP(L"临时网页服务起不来：" + err);
    }
    std::wstring url = Fmt(L"http://127.0.0.1:%d/", g_http.Port());
    bool okUrl = BrowserGotoUrlOnly(url.c_str());
    if (!okUrl) return BAD(L"完整 http 地址被判成非网址");
    WaitUntil([]() { return !BrowserIsLoading(); }, 8000);
    return OK(L"文字输入→拒绝；完整地址→放行");
}

static Outcome tc_br_state() {
    Outcome skip;
    if (!BrowserPrecheck(skip)) return skip;
    if (!g_browserCreated) return SKIP(L"浏览器内核未就绪（先跑「面板创建」用例）");

    FileBackup bk = BackupFile(DataPath(L"browser.ini"));
    bool inc0 = BrowserIncognitoOn();
    BrowserSetIncognito(!inc0);
    bool inc1 = BrowserIncognitoOn();
    BrowserSetIncognito(inc0);
    bool fv0 = BrowserFavBarVisible();
    BrowserSetFavBar(!fv0);
    bool fv1 = BrowserFavBarVisible();
    BrowserSetFavBar(fv0);
    bool ss0 = BrowserSessionOn();
    BrowserSetSessionOn(!ss0);
    bool ss1 = BrowserSessionOn();
    BrowserSetSessionOn(ss0);
    BrowserZoomIn();
    BrowserZoomOut();
    BrowserZoomReset();
    RestoreFile(bk);

    if (inc1 != !inc0) return BAD(L"无痕开关写入后读回不一致");
    if (fv1 != !fv0) return BAD(L"书签栏开关写入后读回不一致");
    if (ss1 != !ss0) return BAD(L"会话开关写入后读回不一致");
    return OK(Fmt(L"无痕/书签栏/会话开关可读写并已还原；缩放 in/out/reset 无异常（初始 inc=%d fav=%d ses=%d）",
                 (int)inc0, (int)fv0, (int)ss0));
}

static Outcome tc_br_session() {
    Outcome skip;
    if (!BrowserPrecheck(skip)) return skip;
    if (!g_browserCreated) return SKIP(L"浏览器内核未就绪（先跑「面板创建」用例）");

    FileBackup bk = BackupFile(DataPath(L"browser.ini"));
    int port = g_http.Port() > 0 ? g_http.Port() : 8080;
    std::wstring lines = Fmt(L"http://127.0.0.1:%d|测试页一\r\nhttps://example.com|示例二", port);
    BrowserSaveSession(lines.c_str());
    int n = BrowserSessionCount();
    std::wstring a0 = n > 0 ? BrowserSessionAt(0) : L"";
    BrowserSaveSession(L"");
    RestoreFile(bk);

    if (n != 2) return BAD(Fmt(L"会话应存 2 条，实际 %d 条", n));
    if (!ContainsW(a0, L"127.0.0.1")) return BAD(L"第一条会话内容不对：" + a0);
    return OK(Fmt(L"会话记忆读写正常（2 条，首条=%s）", a0.c_str()));
}

static Outcome tc_br_fav() {
    Outcome skip;
    if (!BrowserPrecheck(skip)) return skip;
    if (!g_browserCreated || !BrowserSheetReady()) return SKIP(L"浏览器内核未就绪（先跑「面板创建」用例）");
    if (!g_navOk) return SKIP(L"当前页不是真实网页（导航用例未通过，收藏无从校验）");

    FileBackup bk = BackupFile(DataPath(L"browser.ini"));
    int n0 = BrowserFavCount();
    bool added = BrowserAddFavoriteCurrent();
    int n1 = BrowserFavCount();
    RestoreFile(bk);

    if (!added) return BAD(L"BrowserAddFavoriteCurrent 返回 false");
    if (n1 != n0 + 1) return BAD(Fmt(L"收藏计数没加 1：%d → %d", n0, n1));
    return OK(Fmt(L"收藏往返正常：%d → %d（已还原 browser.ini）", n0, n1));
}

static Outcome tc_br_capture() {
    Outcome skip;
    if (!BrowserPrecheck(skip)) return skip;
    if (!g_browserCreated || !BrowserSheetReady()) return SKIP(L"浏览器内核未就绪（先跑「面板创建」用例）");

    std::wstring dir = BrowserShotDir();
    if (dir.empty()) return BAD(L"BrowserShotDir 返回空");
    int before = CountFiles(dir, L"shot_*.png");
    if (!BrowserCapturePage()) return BAD(L"BrowserCapturePage 返回 false");
    bool got = WaitUntil([dir, before]() { return CountFiles(dir, L"shot_*.png") > before; }, 8000);
    if (!got) return BAD(L"8 秒内没有新 PNG 落盘");
    std::wstring newest = FileNewest(dir, L"shot_*.png");
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    LARGE_INTEGER sz{};
    if (GetFileAttributesExW(newest.c_str(), GetFileExInfoStandard, &fad))
        sz.HighPart = fad.nFileSizeHigh, sz.LowPart = fad.nFileSizeLow;
    std::wstring name = FileNameOf(newest);
    DeleteFileW(newest.c_str());   // 测试截图不留在"我的截图"相册里
    return OK(Fmt(L"截图成功：%s（%.1f KB，已删除测试图）", name.c_str(),
                  (double)sz.QuadPart / 1024.0));
}

// build28 守卫：IPv6 字面地址（[::1]:8080）原来被 NormalizeUrl 当非法 scheme 拦掉——
// 冒号前是 '[' 不属于协议名字符集，整串被判非法，地址栏输 IPv6 内网设备会变成一次搜索。
// LooksLikeIntranetHost / ParseUrlParts 都认 IPv6，只有归一化这一步断掉。
// 只用 loopback ::1（未监听时立即拒绝，不像 fe80 link-local 那样等超时），收尾切回临时网页服务。
static Outcome tc_br_ipv6() {
    Outcome skip;
    if (!BrowserPrecheck(skip)) return skip;
    if (!g_browserCreated) return SKIP(L"浏览器内核未就绪（先跑「面板创建」用例）");

    if (!BrowserGotoUrlOnly(L"[::1]:8080"))
        return BAD(L"IPv6 字面地址 \"[::1]:8080\" 被判成非网址（NormalizeUrl 把 '[' 当非法协议字符拦掉了）"
                   L" —— 地址栏输 IPv6 内网设备会变成搜索");
    WaitUntil([]() { return !BrowserIsLoading(); }, 6000);
    // 收尾：::1 上没有服务，页面会停在错误页；切回临时网页服务，别把后面的用例带崩。
    if (g_http.Port() != 0) {
        std::wstring back = Fmt(L"http://127.0.0.1:%d/", g_http.Port());
        BrowserGotoUrlOnly(back.c_str());
        WaitUntil([]() { return !BrowserIsLoading(); }, 8000);
    }
    return OK(L"IPv6 字面地址识别正常（[::1]:8080）");
}

static Outcome tc_br_vault() {
    Outcome skip;
    if (!BrowserPrecheck(skip)) return skip;
    if (!g_browserCreated) return SKIP(L"浏览器内核未就绪（先跑「面板创建」用例）");

    FileBackup bk = BackupFile(DataPath(L"vault.dat"));
    BrowserVaultLock();
    bool hasMaster = BrowserVaultHasMaster();

    std::wstring detail;
    bool ok = false;
    if (hasMaster) {
        // 已有主密码：不能去改它，只验证"错密码必须被拒"
        bool denied = !BrowserVaultUnlock(L"daju-test-wrong-password-123");
        ok = denied;
        detail = denied ? L"已有保险箱：错密码被正确拒绝（未改动用户保险箱）"
                       : L"错密码居然解锁了 —— 密码校验有严重问题";
    } else {
        BrowserVaultSetup(L"daju-test-pw", L"测试问题", L"测试答案");
        BrowserVaultAdd(L"test.local", L"tester", L"pass-123");
        int cnt = BrowserVaultCount();
        bool passOk = BrowserVaultPass(cnt - 1) == L"pass-123";
        BrowserVaultLock();
        bool unlockOk = BrowserVaultUnlock(L"daju-test-pw");
        ok = (cnt >= 1 && passOk && unlockOk);
        detail = Fmt(L"新建往返：条目=%d 解密%s 重锁后解锁%s", cnt,
                     passOk ? L"一致" : L"不一致", unlockOk ? L"成功" : L"失败");
    }
    RestoreFile(bk);
    if (!ok) return BAD(detail);
    return OK(detail + L"；vault.dat 已还原");
}

static Outcome tc_br_search() {
    std::wstring out;
    ULONGLONG t0 = GetTickCount64();
    bool ok = BrowserWebSearch(L"大橘 桌面宠物", out);
    DWORD ms = (DWORD)(GetTickCount64() - t0);
    if (!ok || out.empty()) return SKIP(Fmt(L"联网搜索无结果（%lums，可能无网络/被拦），不计为失败",
                                            (unsigned long)ms));
    if (!ContainsW(out, L"http")) return BAD(L"搜索返回了内容但没有链接行");
    std::wstring one = out.substr(0, out.size() > 120 ? 120 : out.size());
    return OK(Fmt(L"%lums 返回 %d 字：%s…", (unsigned long)ms, (int)out.size(), one.c_str()));
}

static Outcome tc_br_destroy() {
    Outcome skip;
    if (!BrowserPrecheck(skip)) return skip;
    if (!g_browserCreated) return SKIP(L"浏览器面板没建过（无面板可销毁）");
    DestroyBrowserSheet();
    bool alive = BrowserSheetAlive();
    g_browserCreated = false;
    g_navOk = false;
    if (g_hostParent && IsWindow(g_hostParent)) {
        DestroyWindow(g_hostParent);
        g_hostParent = nullptr;
    }
    if (g_http.Port() > 0) g_http.Stop();
    if (alive) return BAD(L"DestroyBrowserSheet 后 BrowserSheetAlive 仍为 true");
    return OK(L"面板与宿主窗口已销毁，临时网页服务已停");
}

// ---------------------------------------------------------------- 本体用例
static std::wstring FileVersionOf(const std::wstring& path) {
    DWORD dummy = 0;
    DWORD sz = GetFileVersionInfoSizeW(path.c_str(), &dummy);
    if (!sz) return L"";
    std::vector<BYTE> buf(sz);
    if (!GetFileVersionInfoW(path.c_str(), 0, sz, buf.data())) return L"";
    VS_FIXEDFILEINFO* fi = nullptr;
    UINT flen = 0;
    if (!VerQueryValueW(buf.data(), L"\\", (void**)&fi, &flen) || !fi) return L"";
    return Fmt(L"%u.%u.%u.%u",
               (unsigned)(fi->dwFileVersionMS >> 16), (unsigned)(fi->dwFileVersionMS & 0xFFFF),
               (unsigned)(fi->dwFileVersionLS >> 16), (unsigned)(fi->dwFileVersionLS & 0xFFFF));
}

static Outcome tc_pet_exe() {
    std::wstring exe = g_root + L"\\dist\\Daju.exe";
    if (!FileExists(exe)) return BAD(L"找不到 " + exe);
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    GetFileAttributesExW(exe.c_str(), GetFileExInfoStandard, &fad);
    double mb = ((double)fad.nFileSizeHigh * 4294967296.0 + (double)fad.nFileSizeLow) / (1024.0 * 1024.0);
    std::wstring ver = FileVersionOf(exe);
    if (ver.empty()) return BAD(L"exe 没有版本资源");
    return OK(Fmt(L"%.2f MB，文件版本 %s", mb, ver.c_str()));
}

// 识别某一版本体产物：存在就给体积 + 文件版本；不存在给缺失说明。
static std::wstring EditionInfoLine(const std::wstring& exe) {
    if (!FileExists(exe)) return L"未构建（" + exe + L"）";
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    GetFileAttributesExW(exe.c_str(), GetFileExInfoStandard, &fad);
    double mb = ((double)fad.nFileSizeHigh * 4294967296.0 + (double)fad.nFileSizeLow) / (1024.0 * 1024.0);
    std::wstring ver = FileVersionOf(exe);
    return Fmt(L"%.2f MB · 文件版本 %s", mb, ver.empty() ? L"无版本资源" : ver.c_str());
}

// 双版本识别：完整版 Daju.exe 与 T 精简版 DajuT.exe 都在不在、各是什么版本。
static Outcome tc_pet_edition() {
    std::wstring full = g_root + L"\\dist\\Daju.exe";
    std::wstring slim = g_tRoot + L"\\dist\\DajuT.exe";
    if (!FileExists(full) && !FileExists(slim))
        return BAD(L"两版产物都找不到：" + full + L" / " + slim);
    std::wstring r = L"完整版：" + EditionInfoLine(full) + L"\r\nT 精简版：" + EditionInfoLine(slim);
    return OK(r);
}

// 构建页初始摘要：把两版产物的识别结果先摆出来，不用等跑完用例。
static std::wstring BuildEditionSummary() {
    std::wstring s = L"当前识别到的本体产物：\r\n";
    s += L"  完整版 ：" + EditionInfoLine(g_root + L"\\dist\\Daju.exe") + L"\r\n";
    s += L"  T 精简版：" + EditionInfoLine(g_tRoot + L"\\dist\\DajuT.exe") + L"\r\n";
    s += L"\r\n本平台只编译大橘本体与源码，不编译平台自身。\r\n";
    return s;
}

static Outcome tc_pet_state() {
    HWND w = FindWindowW(L"DajuDesktopPetWnd", nullptr);
    if (!w) {
        if (g_dajuRunning) return OK(L"互斥体存在但主窗口未找到（可能正在启动/已收缩）");
        return OK(L"大橘当前未运行（互斥体与主窗口均未发现）");
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    PROCESS_MEMORY_COUNTERS pmc{};
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
    if (h) {
        GetProcessMemoryInfo(h, &pmc, sizeof(pmc));
        CloseHandle(h);
    }
    return OK(Fmt(L"运行中：PID %lu，主窗口 %p，工作集 %.1f MB", (unsigned long)pid, (void*)w,
                  (double)pmc.WorkingSetSize / (1024.0 * 1024.0)));
}

static Outcome tc_pet_smoke() {
    if (g_dajuRunning)
        return SKIP(Fmt(L"大橘已在运行（PID %lu），冒烟测试只在未运行时执行（避免撞单实例）",
                        (unsigned long)g_dajuPid));
    std::wstring exe = g_root + L"\\dist\\Daju.exe";
    if (!FileExists(exe)) return BAD(L"找不到 " + exe);

    std::wstring workDir = g_root + L"\\dist";   // 注意：必须是具名变量，临时串的 c_str() 会立刻失效
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    sei.lpFile = exe.c_str();
    sei.lpDirectory = workDir.c_str();
    sei.nShow = SW_SHOWNORMAL;
    ULONGLONG t0 = GetTickCount64();
    if (!ShellExecuteExW(&sei) || !sei.hProcess) return BAD(L"启动 Daju.exe 失败");

    bool appeared = WaitUntil([]() { return FindWindowW(L"DajuDesktopPetWnd", nullptr) != nullptr; }, 20000);
    DWORD ms = (DWORD)(GetTickCount64() - t0);
    if (!appeared) {
        CloseHandle(sei.hProcess);
        return BAD(Fmt(L"20 秒内没看到主窗口（用时 %lums）", (unsigned long)ms));
    }
    HWND w = FindWindowW(L"DajuDesktopPetWnd", nullptr);
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    PROCESS_MEMORY_COUNTERS pmc{};
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, pid);
    if (h) {
        GetProcessMemoryInfo(h, &pmc, sizeof(pmc));
        CloseHandle(h);
    }
    PostMessageW(w, WM_CLOSE, 0, 0);
    bool exited = WaitForSingleObject(sei.hProcess, 10000) == WAIT_OBJECT_0;
    CloseHandle(sei.hProcess);
    if (!exited)
        return BAD(Fmt(L"启动正常（%lums，%.1f MB）但 WM_CLOSE 后 10 秒未退出", (unsigned long)ms,
                       (double)pmc.WorkingSetSize / (1024.0 * 1024.0)));
    return OK(Fmt(L"启动→主窗口 %lums 内出现，工作集 %.1f MB，WM_CLOSE 后正常退出",
                  (unsigned long)ms, (double)pmc.WorkingSetSize / (1024.0 * 1024.0)));
}

static Outcome tc_pet_selftest() {
    std::wstring p = DataPath(L"selftest.txt");
    if (!FileExists(p)) return SKIP(L"没有 selftest.txt（自检通道没被用过，属正常）");
    std::wstring t = TrimW(ReadTextFileW(p));
    if (t.empty()) return BAD(L"selftest.txt 存在但内容为空（自检通道会读不到地址）");
    return OK(L"自检文件内容：" + t);
}

// ---------------------------------------------------------------- 用例清单
static const CaseDef kCases[] = {
    {L"env-toolchain", L"环境 · 编译工具链", false, false, false, tc_env_toolchain},
    {L"env-sources",   L"环境 · 源码与素材", false, false, false, tc_env_sources},
    {L"env-datadir",   L"环境 · 数据目录可写", false, false, false, tc_env_datadir},
    {L"env-webview2",  L"环境 · WebView2 运行时", false, false, false, tc_env_webview2},

    {L"ai-load",       L"AI · 读取当前配置", false, false, false, tc_ai_load},
    {L"ai-roundtrip",  L"AI · 配置写入/回读（自动还原）", true, false, false, tc_ai_roundtrip},
    {L"ai-chat-empty", L"AI · 空地址应报错", false, false, false, tc_ai_chat_empty},
    {L"ai-chat-refused", L"AI · 连接被拒应报错", false, false, false, tc_ai_chat_refused},
    {L"ai-detect-local", L"AI · 探测本地推理服务", false, false, false, tc_ai_detect_local},
    {L"ai-balance",    L"AI · 云端余额查询（需联网）", false, false, true, tc_ai_balance},
    {L"ai-chat-live",  L"AI · 云端真实对话（耗额度 · 需联网）", true, false, true, tc_ai_chat_live},

    {L"br-version",    L"浏览器 · 版本串", false, false, false, tc_br_version},
    {L"br-create",     L"浏览器 · 面板创建/内核就绪", false, true, false, tc_br_create},
    {L"br-nav",        L"浏览器 · 内网地址导航", false, true, false, tc_br_nav},
    {L"br-urlonly",    L"浏览器 · 网址框只认网址", false, true, false, tc_br_urlonly},
    {L"br-hostport",   L"浏览器 · 带端口内网地址识别", false, true, false, tc_br_hostport},
    {L"br-state",      L"浏览器 · 开关状态读写（自动还原）", true, true, false, tc_br_state},
    {L"br-session",    L"浏览器 · 会话记忆读写（自动还原）", true, true, false, tc_br_session},
    {L"br-fav",        L"浏览器 · 收藏往返（自动还原）", true, true, false, tc_br_fav},
    {L"br-capture",    L"浏览器 · 页面截图", false, true, false, tc_br_capture},
    {L"br-ipv6",       L"浏览器 · IPv6 字面地址识别", false, true, false, tc_br_ipv6},
    {L"br-vault",      L"浏览器 · 密码保险箱（自动还原）", true, true, false, tc_br_vault},
    {L"br-search",     L"浏览器 · 联网搜索（需联网）", false, false, true, tc_br_search},
    {L"br-destroy",    L"浏览器 · 销毁面板", false, true, false, tc_br_destroy},

    {L"pet-exe",       L"本体 · exe 与版本信息", false, false, false, tc_pet_exe},
    {L"pet-edition",   L"本体 · 双版本识别（完整版 / T 版）", false, false, false, tc_pet_edition},
    {L"pet-state",     L"本体 · 运行状态", false, false, false, tc_pet_state},
    {L"pet-smoke",     L"本体 · 启动冒烟（启动→关窗）", true, false, false, tc_pet_smoke},
    {L"pet-selftest",  L"本体 · 自检文件通道", false, false, false, tc_pet_selftest},
};

static const int kCaseCount = (int)(sizeof(kCases) / sizeof(kCases[0]));

static Outcome g_res[sizeof(kCases) / sizeof(kCases[0])];
static DWORD g_ms[sizeof(kCases) / sizeof(kCases[0])];
static bool g_ran[sizeof(kCases) / sizeof(kCases[0])];

// ---------------------------------------------------------------- 环境信息 / 报告
static std::wstring SysInfoLine() {
    std::wstring os = RegStr(HKEY_LOCAL_MACHINE,
                             L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"ProductName", L"Windows");
    std::wstring build = RegStr(HKEY_LOCAL_MACHINE,
                                L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"CurrentBuild", L"");
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    GlobalMemoryStatusEx(&ms);
    SYSTEM_INFO si{};
    GetNativeSystemInfo(&si);
    return Fmt(L"%s build %s · %s · 内存 %.1f GB · 逻辑核 %lu", os.c_str(), build.c_str(),
               (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ? L"x64" : L"x86"),
               (double)ms.ullTotalPhys / (1024.0 * 1024.0 * 1024.0), (unsigned long)si.dwNumberOfProcessors);
}

static std::wstring StatusWord(St s) {
    switch (s) {
        case St::PASS: return L"PASS";
        case St::FAIL: return L"FAIL";
        case St::SKIP: return L"SKIP";
        case St::RUN:  return L"RUN ";
        default:       return L"—   ";
    }
}

static void CountSummary(int& pass, int& fail, int& skip, int& total) {
    pass = fail = skip = total = 0;
    for (int i = 0; i < kCaseCount; ++i) {
        if (!g_ran[i]) continue;
        ++total;
        if (g_res[i].st == St::PASS) ++pass;
        else if (g_res[i].st == St::FAIL) ++fail;
        else if (g_res[i].st == St::SKIP) ++skip;
    }
}

static std::wstring BuildReport() {
    int pass, fail, skip, total;
    CountSummary(pass, fail, skip, total);
    std::wstring r;
    r += L"大橘 · 独立测试台 报告\r\n";
    r += L"============================================================\r\n";
    r += L"生成时间：" + NowStr() + L"\r\n";
    r += L"测试版本：" + std::wstring(kTestVer) + L"\r\n";
    r += L"系统环境：" + SysInfoLine() + L"\r\n";
    r += L"工程目录：" + g_root + L"\r\n";
    r += L"大橘 exe：" + FileVersionOf(g_root + L"\\dist\\Daju.exe") +
         (FileExists(g_root + L"\\dist\\Daju.exe") ? L"" : L"（缺失）") + L"\r\n";
    r += Fmt(L"大橘运行中：%s%s\r\n", g_dajuRunning ? L"是" : L"否",
             g_dajuRunning ? Fmt(L"（PID %lu）", (unsigned long)g_dajuPid).c_str() : L"");
    r += L"------------------------------------------------------------\r\n";
    r += Fmt(L"结果：通过 %d · 失败 %d · 跳过 %d（共 %d 条）\r\n", pass, fail, skip, total);
    r += L"------------------------------------------------------------\r\n";
    for (int i = 0; i < kCaseCount; ++i) {
        if (!g_ran[i]) continue;
        r += Fmt(L"[%s] %-46s %5lums  %s\r\n", StatusWord(g_res[i].st).c_str(),
                 kCases[i].name, (unsigned long)g_ms[i], g_res[i].detail.c_str());
    }
    r += L"\r\n============================================================\r\n";
    r += L"失败项明细（排查用）\r\n";
    bool any = false;
    for (int i = 0; i < kCaseCount; ++i) {
        if (g_ran[i] && g_res[i].st == St::FAIL) {
            any = true;
            r += Fmt(L"· %s（%s）\r\n  %s\r\n", kCases[i].name, kCases[i].id, g_res[i].detail.c_str());
        }
    }
    if (!any) r += L"无失败项。\r\n";
    r += L"\r\n跳过项说明\r\n";
    any = false;
    for (int i = 0; i < kCaseCount; ++i) {
        if (g_ran[i] && g_res[i].st == St::SKIP) {
            any = true;
            r += Fmt(L"· %s → %s\r\n", kCases[i].name, g_res[i].detail.c_str());
        }
    }
    if (!any) r += L"无跳过项。\r\n";
    return r;
}

static std::wstring SaveReport() {
    if (!DirExists(g_reportDir)) CreateDirectoryW(g_reportDir.c_str(), nullptr);
    std::wstring path = g_reportDir + L"\\dajutest_" + StampStr() + L".txt";
    std::wstring body = BuildReport();
    std::string u = Narrow(body);
    std::string bom = "\xEF\xBB\xBF";
    WriteAll(path, bom + u);
    return path;
}

// ---------------------------------------------------------------- 运行调度
static bool g_gui = true;
static bool g_offline = true;   // 离线版：默认不发起任何外网请求；--online 或界面开关可放开
static bool g_retry = true;     // FAIL 自动重跑一次（--no-retry 关掉）
static HWND g_hMain = nullptr;
static HWND g_hList = nullptr;
static HWND g_hStatus = nullptr;
static HWND g_hProg = nullptr;

// ------------------------------------------------ 开发者平台：页面骨架
enum PageId { P_TEST = 0, P_BUILD, P_LOG, P_DATA, P_REPORT, P_DIAG, P_COUNT };
static const wchar_t* kNavText[P_COUNT] = {L"测试", L"构建", L"日志", L"数据", L"报告", L"诊断"};
static HWND g_hNav[P_COUNT] = {};
static HWND g_hCloseBtn = nullptr;
static int g_page = P_TEST;
static HWND g_pageCtl[P_COUNT][16] = {};
static int g_pageCtlCount[P_COUNT] = {};
static HWND g_hOffline = nullptr;      // 测试页：离线开关
static HWND g_hBuildFull = nullptr;    // 构建页
static HWND g_hBuildProd = nullptr;
static HWND g_hBuildProdT = nullptr;
static HWND g_hBuildOpen = nullptr;
static HWND g_hBuildOut = nullptr;
static HWND g_hLogGo = nullptr;        // 日志页
static HWND g_hLogOpen = nullptr;
static HWND g_hLogOut = nullptr;
static HWND g_hDataGo = nullptr;       // 数据页
static HWND g_hDataOpen = nullptr;
static HWND g_hDataOut = nullptr;
static HWND g_hRepList = nullptr;      // 报告页
static HWND g_hRepGo = nullptr;
static HWND g_hRepOpen = nullptr;
static HWND g_hRepDir = nullptr;
static HWND g_hDiagGo = nullptr;       // 诊断页
static HWND g_hDiagOut = nullptr;
static std::vector<std::wstring> g_reportFiles;
static bool g_building = false;

static void GuiSetRow(int i, St st, const std::wstring& detail, DWORD ms) {
    if (!g_gui || !g_hList) return;
    std::wstring s = StatusWord(st);
    std::wstring m = Fmt(L"%lu", (unsigned long)ms);
    ListView_SetItemText(g_hList, i, 0, (LPWSTR)s.c_str());
    ListView_SetItemText(g_hList, i, 2, (LPWSTR)m.c_str());
    ListView_SetItemText(g_hList, i, 3, (LPWSTR)detail.c_str());
    ListView_EnsureVisible(g_hList, i, FALSE);
}

// 逐条落 trace.log：测试台被写测试/浏览器模块卡住时，能看出最后跑到哪一条
static void TraceLine(const std::wstring& s) {
    if (!DirExists(g_reportDir)) CreateDirectoryW(g_reportDir.c_str(), nullptr);
    FILE* f = _wfopen((g_reportDir + L"\\trace.log").c_str(), L"a");
    if (!f) return;
    std::string u = Narrow(s);
    fwrite(u.data(), 1, u.size(), f);
    fputc('\n', f);
    fclose(f);
}

// ---------------------------------------------------------------- 数据目录快照
// 教训：有一次跑完测试，%LOCALAPPDATA%\DajuPet 整个目录没了（不是测试台干的，测试台
// 只做单文件备份/还原，没有删目录的代码；同时 dist 里冒出一个新安装包，怀疑是打包/卸载
// 流程清了用户数据）。为了不再靠"运气"，跑写测试前后对数据目录顶层文件做快照，
// 跑完发现少了或变了就自动还原。BrowserData 子目录（WebView2 配置，几十 MB）不纳入。
struct DataSnap {
    std::wstring dir;
    std::vector<std::pair<std::wstring, std::string>> files;   // 文件名 → 内容
};

static bool SkipFromSnap(const std::wstring& name) {
    // 日志文件本来就是每次运行都写的，还原它没意义
    return ContainsW(LowerW(name), L".log");
}

static void SnapDataDir(DataSnap& s) {
    s.dir = g_dataDir;
    s.files.clear();
    WIN32_FIND_DATAW fd{};
    HANDLE hf = FindFirstFileW((g_dataDir + L"\\*").c_str(), &fd);
    if (hf == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (SkipFromSnap(fd.cFileName)) continue;
        std::string bytes;
        if (ReadAll(g_dataDir + L"\\" + fd.cFileName, bytes))
            s.files.push_back(std::make_pair(std::wstring(fd.cFileName), bytes));
    } while (FindNextFileW(hf, &fd));
    FindClose(hf);
}

// 跑完检查：目录没了就重建，文件少了/变了就写回
static int RestoreDataDir(const DataSnap& s) {
    if (s.files.empty()) return 0;
    int fixed = 0;
    if (!DirExists(s.dir)) { CreateDirectoryW(s.dir.c_str(), nullptr); ++fixed; }
    for (size_t i = 0; i < s.files.size(); ++i) {
        std::wstring p = s.dir + L"\\" + s.files[i].first;
        std::string cur;
        if (!ReadAll(p, cur) || cur != s.files[i].second) {
            if (WriteAll(p, s.files[i].second)) ++fixed;
        }
    }
    return fixed;
}

static void PrintUtf8(const std::wstring& s);   // 定义在后面（CLI 输出）
static bool HasArg(const wchar_t* a);           // 定义在后面（argv 精确匹配）
static int KillOrphanWebView2();                // 定义在后面（清孤儿内核）

static void RunSet(const std::vector<int>& idxs) {
    int pass, fail, skip, total;
    DataSnap snap;
    SnapDataDir(snap);   // 跑之前拍个快照，跑完发现数据被改/删就还原
    // 要跑浏览器用例：先把父进程已死的孤儿 WebView2 内核清掉，
    // 否则它会攥着用户数据目录，新内核起不来（br-nav 卡 20 秒就是这么来的）
    bool needBr = false;
    for (size_t n = 0; n < idxs.size(); ++n)
        if (kCases[idxs[n]].needsBrowser) { needBr = true; break; }
    if (needBr && !HasArg(L"--keep-wv2")) {
        int k = KillOrphanWebView2();
        if (k > 0) {
            TraceLine(Fmt(L"%s CLEAN 清理孤儿 WebView2 内核 %d 个", NowStr().c_str(), k));
            Sleep(400);
        }
    }
    for (size_t n = 0; n < idxs.size(); ++n) {
        int i = idxs[n];
        if (i < 0 || i >= kCaseCount) continue;
        // 离线门禁：需要外网的用例根本不发起，直接记 SKIP（不是失败，也不误报通过）
        if (g_offline && kCases[i].needsNet) {
            g_res[i] = SKIP(L"离线模式：本用例需要外网，已跳过（外连已被禁用）");
            g_ms[i] = 0;
            g_ran[i] = true;
            TraceLine(Fmt(L"%s END   %s [SKIP] 离线模式", NowStr().c_str(), kCases[i].id));
            if (g_gui) GuiSetRow(i, St::SKIP, g_res[i].detail, 0);
            continue;
        }
        TraceLine(Fmt(L"%s START %s", NowStr().c_str(), kCases[i].id));
        if (g_gui) {
            GuiSetRow(i, St::RUN, L"运行中…", 0);
            std::wstring prog = Fmt(L"正在运行 %d/%d：%s", (int)n + 1, (int)idxs.size(), kCases[i].name);
            SetWindowTextW(g_hProg, prog.c_str());
            UpdateWindow(g_hMain);
        }
        ULONGLONG t0 = GetTickCount64();
        Outcome o = kCases[i].fn();
        // FAIL 自动重跑一次：偶发抖动（内核冷启动慢、端口没立刻回）很常见，
        // 但只放宽"确认还能过"的用例，报告里会写清首次失败原因，不掩盖真 bug。
        // 第一次就跑成"长挂"（超过 15 秒）的，不重跑：那种是把消息泵拖死的场景，
        // 再跑一遍只会把 20 秒变成 10 分钟。
        if (o.st == St::FAIL && g_retry && (DWORD)(GetTickCount64() - t0) < 32000) {
            TraceLine(Fmt(L"%s RETRY %s", NowStr().c_str(), kCases[i].id));
            if (g_gui) {
                GuiSetRow(i, St::RUN, L"失败，自动重跑一次…", 0);
                UpdateWindow(g_hMain);
            }
            std::wstring first = o.detail;
            Outcome o2 = kCases[i].fn();
            if (o2.st == St::PASS) {
                o = o2;
                o.detail = L"重试后通过（首次失败：" + first + L"）";
            } else {
                o = o2;
                o.detail += L"（重试仍失败；首次：" + first + L"）";
            }
        }
        g_ms[i] = (DWORD)(GetTickCount64() - t0);
        g_ran[i] = true;
        g_res[i] = o;
        TraceLine(Fmt(L"%s END   %s [%s] %lums", NowStr().c_str(), kCases[i].id,
                      StatusWord(o.st).c_str(), (unsigned long)g_ms[i]));
        if (g_gui) {
            GuiSetRow(i, o.st, o.detail, g_ms[i]);
            UpdateWindow(g_hMain);
        }
    }
    int fixed = RestoreDataDir(snap);
    if (fixed > 0) {
        TraceLine(Fmt(L"%s DATA RESTORE 还原 %d 项", NowStr().c_str(), fixed));
        PrintUtf8(Fmt(L"注意：数据目录有 %d 项在跑测试期间被改动或删除，已按快照还原\n", fixed));
    }
    if (g_gui) {
        SetWindowTextW(g_hProg, L"");
        CountSummary(pass, fail, skip, total);
        std::wstring sum = Fmt(L"通过 %d · 失败 %d · 跳过 %d（共 %d）", pass, fail, skip, total);
        if (fixed > 0) sum += Fmt(L" · 数据目录已还原 %d 项", fixed);
        SetWindowTextW(g_hStatus, sum.c_str());
        std::wstring rp = SaveReport();
        (void)rp;
    }
}

// ---------------------------------------------------------------- 图形界面
#define IDC_LIST   3001
#define IDC_RUNSEL 3002
#define IDC_RUNALL 3003
#define IDC_SAVE   3004
#define IDC_OPEN   3005
#define IDC_CLOSE  3006

// ---------------------------------------------------------------- 图形界面（开发者平台 · 离线版）
#define IDC_LIST    3001
#define IDC_RUNSEL  3002
#define IDC_RUNALL  3003
#define IDC_SAVE    3004
#define IDC_OPEN    3005
#define IDC_CLOSE   3006
#define IDC_OFFLINE 3010

#define IDC_NAV0       3100
#define IDC_BUILD_FULL 3201
#define IDC_BUILD_PROD 3203
#define IDC_BUILD_PROD_T 3207
#define IDC_BUILD_OPEN 3204
#define IDC_BUILD_OUT  3205
#define IDC_LOG_GO     3301
#define IDC_LOG_OPEN   3302
#define IDC_LOG_OUT    3303
#define IDC_DATA_GO    3401
#define IDC_DATA_OPEN  3402
#define IDC_DATA_OUT   3403
#define IDC_REP_LIST   3501
#define IDC_REP_GO     3502
#define IDC_REP_OPEN   3503
#define IDC_REP_DIR    3504
#define IDC_DIAG_GO    3601
#define IDC_DIAG_OUT   3602

static HFONT g_fTitle = nullptr, g_fSub = nullptr, g_fUi = nullptr, g_fBold = nullptr, g_fMono = nullptr;
static HBRUSH g_brBg = nullptr, g_brWhite = nullptr;
static COLORREF C_BG = RGB(247, 244, 239);
static COLORREF C_CARD = RGB(255, 255, 255);
static COLORREF C_ACCENT = RGB(235, 120, 60);
static COLORREF C_TEXT = RGB(45, 35, 24);
static COLORREF C_MUTED = RGB(138, 122, 106);

static void SetStatus(const std::wstring& s) {
    if (g_hStatus) SetWindowTextW(g_hStatus, s.c_str());
}

static void EditSet(HWND e, const std::wstring& s) {
    if (e) SetWindowTextW(e, s.c_str());
}

static void EditAppend(HWND e, const std::wstring& s) {
    if (!e || s.empty()) return;
    int len = GetWindowTextLengthW(e);
    SendMessageW(e, EM_SETSEL, len, len);
    SendMessageW(e, EM_REPLACESEL, FALSE, (LPARAM)s.c_str());
    SendMessageW(e, EM_SCROLLCARET, 0, 0);
}

static std::wstring Utf8ToW(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

// 取文本文件末尾 N 行（日志动辄几十 KB，全塞进编辑框没意义）
static std::wstring ReadTailLines(const std::wstring& path, int maxLines) {
    std::string raw;
    if (!ReadAll(path, raw)) return Fmt(L"（读不到：%s）", path.c_str());
    std::wstring w = Utf8ToW(raw);
    int nl = 0;
    size_t cut = 0;
    for (size_t i = w.size(); i > 0; --i) {
        if (w[i - 1] == L'\n' && ++nl >= maxLines) { cut = i; break; }
    }
    if (cut) w = w.substr(cut);
    return w;
}

// 子进程输出可能是 UTF-8，也可能是系统 ANSI（GBK）——先严格按 UTF-8 解，失败退回 CP_ACP
static std::wstring BytesToW(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.c_str(), (int)s.size(), nullptr, 0);
    UINT cp = CP_UTF8;
    if (n <= 0) {
        cp = CP_ACP;
        n = MultiByteToWideChar(cp, 0, s.c_str(), (int)s.size(), nullptr, 0);
        if (n <= 0) return std::wstring();
    }
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(cp, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

// pwsh 有时会吐 ANSI 颜色转义（[32;1m ... [0m），进编辑框只会变成乱码，先剥掉
static std::wstring StripAnsi(const std::wstring& s) {
    std::wstring o;
    o.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == 0x1b && i + 1 < s.size() && s[i + 1] == L'[') {
            i += 2;
            while (i < s.size() && !(s[i] >= L'@' && s[i] <= L'~')) ++i;
            continue;
        }
        o += s[i];
    }
    return o;
}

// 跑一个子进程，边跑边把输出追加到编辑框，同时保持界面响应（编译要 40 秒以上）
static int RunProcStream(const std::wstring& cmd, HWND outEdit, std::wstring* all) {
    SECURITY_ATTRIBUTES sa = {sizeof(sa), nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = wr;
    si.hStdError = wr;
    si.hStdInput = nullptr;
    PROCESS_INFORMATION pi{};
    std::wstring cmdBuf = cmd;   // CreateProcessW 会就地改写这块缓冲
    BOOL ok = CreateProcessW(nullptr, (LPWSTR)cmdBuf.c_str(), nullptr, nullptr, TRUE,
                             CREATE_NO_WINDOW, nullptr, g_testDir.c_str(), &si, &pi);
    CloseHandle(wr);
    if (!ok) {
        CloseHandle(rd);
        return -1;
    }
    std::string pending;
    std::wstring collected;
    ULONGLONG lastFlush = GetTickCount64();
    auto flush = [&](bool drainAll) {
        if (pending.empty()) return;
        size_t cut = pending.size();
        if (!drainAll) {   // 只冲到最后一个换行，避免把多字节字符切成两半
            size_t p = pending.rfind('\n');
            cut = (p == std::string::npos) ? 0 : p + 1;
            if (cut == 0) return;
        }
        std::string part = pending.substr(0, cut);
        pending.erase(0, cut);
        std::wstring w = StripAnsi(BytesToW(part));
        collected += w;
        if (outEdit) EditAppend(outEdit, w);
    };
    for (;;) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        DWORD avail = 0;
        bool piped = PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr) != 0;
        if (piped && avail > 0) {
            char chunk[8192];
            DWORD got = 0;
            if (ReadFile(rd, chunk, (DWORD)(avail < sizeof(chunk) ? avail : sizeof(chunk)), &got, nullptr) && got)
                pending.append(chunk, got);
            continue;
        }
        // 边跑边显示，别等 40 秒一次性刷出来
        if (GetTickCount64() - lastFlush > 900) { flush(false); lastFlush = GetTickCount64(); }
        if (WaitForSingleObject(pi.hProcess, 0) == WAIT_OBJECT_0) break;
        Sleep(15);
    }
    // 进程结束后把管道余量读干净
    for (;;) {
        DWORD avail = 0;
        if (!PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr) || avail == 0) break;
        char chunk[8192];
        DWORD got = 0;
        if (!ReadFile(rd, chunk, (DWORD)(avail < sizeof(chunk) ? avail : sizeof(chunk)), &got, nullptr) || !got) break;
        pending.append(chunk, got);
    }
    CloseHandle(rd);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    flush(true);
    if (all) *all = collected;
    return (int)code;
}

static bool FileExistsW(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

// ---- 日志页 ----------------------------------------------------------------
static void RefreshLogView() {
    if (!g_hLogOut) return;
    std::wstring t;
    t += Fmt(L"=== browser.log（末尾 200 行） ===\r\n%s\r\n\r\n", ReadTailLines(g_dataDir + L"\\browser.log", 200).c_str());
    t += Fmt(L"=== reports\\trace.log（末尾 200 行） ===\r\n%s\r\n", ReadTailLines(g_reportDir + L"\\trace.log", 200).c_str());
    EditSet(g_hLogOut, t);
    SetStatus(Fmt(L"日志已刷新 · %s", NowStr().c_str()));
}

// ---- 数据页 ----------------------------------------------------------------
static std::wstring HumanSize(ULONGLONG n) {
    if (n < 1024) return Fmt(L"%llu B", n);
    if (n < 1024 * 1024) return Fmt(L"%.1f KB", n / 1024.0);
    return Fmt(L"%.2f MB", n / (1024.0 * 1024.0));
}

// 注册表值可能是 REG_SZ 也可能是 REG_DWORD（比如 Engine 存的就是 DWORD），统一读出来
static std::wstring RegAny(HKEY root, const wchar_t* sub, const wchar_t* name) {
    HKEY k = nullptr;
    if (RegOpenKeyExW(root, sub, 0, KEY_READ, &k) != ERROR_SUCCESS) return L"（未设置）";
    DWORD type = 0, bytes = 0;
    std::wstring out = L"（未设置）";
    if (RegQueryValueExW(k, name, nullptr, &type, nullptr, &bytes) == ERROR_SUCCESS && bytes) {
        if (type == REG_DWORD) {
            DWORD v = 0;
            RegQueryValueExW(k, name, nullptr, &type, (LPBYTE)&v, &bytes);
            out = Fmt(L"%lu", (unsigned long)v);
        } else if (type == REG_SZ || type == REG_EXPAND_SZ) {
            std::vector<wchar_t> b((size_t)(bytes / sizeof(wchar_t)) + 1, L'\0');
            RegQueryValueExW(k, name, nullptr, &type, (LPBYTE)b.data(), &bytes);
            out = b.data();
        }
    }
    RegCloseKey(k);
    return out;
}

static void RefreshDataView() {
    if (!g_hDataOut) return;
    std::wstring t;
    t += Fmt(L"数据目录：%s\r\n", g_dataDir.c_str());
    t += Fmt(L"目录存在：%s\r\n\r\n", DirExists(g_dataDir) ? L"是" : L"否");

    t += L"【browser.ini】\r\n";
    std::wstring ini = ReadTextFileW(g_dataDir + L"\\browser.ini");
    t += ini.empty() ? std::wstring(L"（文件不存在或为空）\r\n") : ini + L"\r\n";

    t += L"\r\n【AI 配置 · HKCU\\Software\\DajuPet\\AI】\r\n";
    t += Fmt(L"Engine   = %s\r\n", RegAny(HKEY_CURRENT_USER, L"Software\\DajuPet\\AI", L"Engine").c_str());
    t += Fmt(L"BaseUrl  = %s\r\n", RegAny(HKEY_CURRENT_USER, L"Software\\DajuPet\\AI", L"BaseUrl").c_str());
    t += Fmt(L"Model    = %s\r\n", RegAny(HKEY_CURRENT_USER, L"Software\\DajuPet\\AI", L"Model").c_str());
    std::wstring key = RegStr(HKEY_CURRENT_USER, L"Software\\DajuPet\\AI", L"ApiKey", L"");
    t += Fmt(L"ApiKey   = %s\r\n", key.empty() ? L"（空）" : Fmt(L"已设置（%d 字符）", (int)key.size()).c_str());

    t += L"\r\n【目录里的文件】\r\n";
    WIN32_FIND_DATAW fd{};
    HANDLE hf = FindFirstFileW((g_dataDir + L"\\*").c_str(), &fd);
    if (hf != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (wcscmp(fd.cFileName, L".") && wcscmp(fd.cFileName, L".."))
                    t += Fmt(L"  [目录] %s\r\n", fd.cFileName);
                continue;
            }
            ULONGLONG sz = ((ULONGLONG)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            t += Fmt(L"  %-28s %10s\r\n", fd.cFileName, HumanSize(sz).c_str());
        } while (FindNextFileW(hf, &fd));
        FindClose(hf);
    }
    EditSet(g_hDataOut, t);
    SetStatus(L"数据已刷新（只读展示，不改任何配置）");
}

// ---- 报告页 ----------------------------------------------------------------
static void RefreshReportList() {
    if (!g_hRepList) return;
    ListView_DeleteAllItems(g_hRepList);
    g_reportFiles.clear();
    struct Ent { std::wstring name; std::wstring time; std::wstring size; FILETIME ft; };
    std::vector<Ent> ents;
    WIN32_FIND_DATAW fd{};
    HANDLE hf = FindFirstFileW((g_reportDir + L"\\*.txt").c_str(), &fd);
    if (hf != INVALID_HANDLE_VALUE) {
        do {
            ULONGLONG sz = ((ULONGLONG)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            SYSTEMTIME st;
            FILETIME lt;
            FileTimeToLocalFileTime(&fd.ftLastWriteTime, &lt);
            FileTimeToSystemTime(&lt, &st);
            Ent e;
            e.name = fd.cFileName;
            e.time = Fmt(L"%04d-%02d-%02d %02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
            e.size = HumanSize(sz);
            e.ft = fd.ftLastWriteTime;
            ents.push_back(e);
        } while (FindNextFileW(hf, &fd));
        FindClose(hf);
    }
    std::sort(ents.begin(), ents.end(), [](const Ent& a, const Ent& b) {
        return CompareFileTime(&a.ft, &b.ft) > 0;
    });
    for (size_t i = 0; i < ents.size(); ++i) {
        LVITEMW it{};
        it.mask = LVIF_TEXT;
        it.iItem = (int)i;
        it.pszText = (LPWSTR)ents[i].name.c_str();
        ListView_InsertItem(g_hRepList, &it);
        ListView_SetItemText(g_hRepList, (int)i, 1, (LPWSTR)ents[i].time.c_str());
        ListView_SetItemText(g_hRepList, (int)i, 2, (LPWSTR)ents[i].size.c_str());
        g_reportFiles.push_back(g_reportDir + L"\\" + ents[i].name);
    }
    SetStatus(Fmt(L"报告目录共 %d 份报告", (int)ents.size()));
}

// ---- 诊断页 ----------------------------------------------------------------
static std::wstring DiagText() {
    std::wstring t;
    t += SysInfoLine() + L"\r\n";
    t += Fmt(L"工程根：%s\r\n测试台：%s\r\n", g_root.c_str(), g_testDir.c_str());
    t += Fmt(L"离线模式：%s（不发起任何外网请求）\r\n\r\n", g_offline ? L"开" : L"关");
    t += L"【工具链】\r\n";
    std::wstring gpp = g_root + L"\\toolchain\\root\\ucrt64\\bin\\g++.exe";
    t += Fmt(L"g++      ：%s%s\r\n", FileExistsW(gpp) ? gpp.c_str() : L"未找到 ", L"");
    std::wstring ver;
    if (FileExistsW(gpp)) {
        RunProcStream(Fmt(L"\"%s\" --version", gpp.c_str()), nullptr, &ver);
        size_t p = ver.find(L'\n');
        if (p != std::wstring::npos) ver = ver.substr(0, p);
        ver = TrimW(ver);
        t += Fmt(L"版本     ：%s\r\n", ver.c_str());
    }
    t += Fmt(L"windres  ：%s\r\n", FileExistsW(g_root + L"\\toolchain\\root\\ucrt64\\bin\\windres.exe") ? L"在" : L"缺");
    t += Fmt(L"WebView2 头：%s\r\n", FileExistsW(g_root + L"\\toolchain\\webview2\\pkg\\build\\native\\include\\WebView2.h") ? L"在" : L"缺");

    t += L"\r\n【本体】\r\n";
    t += Fmt(L"完整版：%s（%s）\r\n", (g_root + L"\\dist\\Daju.exe").c_str(),
             FileVersionOf(g_root + L"\\dist\\Daju.exe").c_str());
    t += Fmt(L"T 版  ：%s（%s）\r\n", (g_tRoot + L"\\dist\\DajuT.exe").c_str(),
             FileVersionOf(g_tRoot + L"\\dist\\DajuT.exe").c_str());
    t += g_dajuRunning ? Fmt(L"运行中：PID %lu\r\n", (unsigned long)g_dajuPid) : std::wstring(L"运行中：否\r\n");
    std::wstring st = ReadTextFileW(g_dataDir + L"\\selftest.txt");
    t += Fmt(L"自检文件：%s\r\n", st.empty() ? L"（无）" : TrimW(st).c_str());

    t += L"\r\n【磁盘】\r\n";
    ULARGE_INTEGER freeB{}, totalB{}, totalFreeB{};
    if (GetDiskFreeSpaceExW(L"C:\\", &freeB, &totalB, &totalFreeB)) {
        t += Fmt(L"C: 可用 %s / 共 %s\r\n", HumanSize(freeB.QuadPart).c_str(), HumanSize(totalB.QuadPart).c_str());
    }
    return t;
}

static void RefreshDiag() {
    if (!g_hDiagOut) return;
    EditSet(g_hDiagOut, DiagText());
    SetStatus(L"体检完成");
}

// PowerShell 5.1 按 ANSI 解码 UTF-8 脚本，中文注释会变乱码并报 ParserError；
// 优先用 pwsh 7（默认 UTF-8），没有才退回 powershell.exe
static std::wstring PSExe() {
    wchar_t p[MAX_PATH] = {};
    if (SearchPathW(nullptr, L"pwsh.exe", nullptr, MAX_PATH, p, nullptr)) return p;
    return L"powershell.exe";
}

// ---- 构建页 ----------------------------------------------------------------
// 构建目标：完整版主线 / T 精简版。平台只编译本体与源码，不再编译测试台自身。
enum { TARGET_FULL = 0, TARGET_T = 1 };

static void DoBuild(int target, bool full) {
    if (g_building) { SetStatus(L"上一轮编译还没结束"); return; }
    g_building = true;
    EnableWindow(g_hBuildProd, FALSE);
    EnableWindow(g_hBuildProdT, FALSE);
    SetStatus(L"编译中…（界面保持响应，可切页看日志）");

    std::wstring script, targetName;
    if (target == TARGET_T) {
        targetName = L"T 精简版";
        script = g_tRoot + L"\\build_T.ps1";
        if (!FileExistsW(script))
            EditSet(g_hBuildOut, L"找不到 T 版构建脚本：" + script + L"\r\n");
        else
            EditSet(g_hBuildOut, L"");
    } else {
        targetName = L"完整版";
        script = (full ? g_root + L"\\build.ps1" : g_root + L"\\build_inc.ps1");
        if (g_dajuRunning)
            EditSet(g_hBuildOut, L"注意：大橘正在运行，dist\\Daju.exe 被占用，链接阶段会失败。先退出大橘再编译。\r\n\r\n");
        else
            EditSet(g_hBuildOut, L"");
    }
    std::wstring cmd = Fmt(L"\"%s\" -NoProfile -ExecutionPolicy Bypass -File \"%s\"",
                           PSExe().c_str(), script.c_str());
    EditAppend(g_hBuildOut, Fmt(L"$ 编译 %s\r\n%s\r\n\r\n", targetName.c_str(), cmd.c_str()));

    int rc = RunProcStream(cmd, g_hBuildOut, nullptr);
    EditAppend(g_hBuildOut, Fmt(L"\r\n[退出码 %d] %s\r\n", rc, rc == 0 ? L"编译成功" : L"编译失败，看上面的报错"));
    SetStatus(rc == 0 ? L"编译成功（详见构建页输出）" : L"编译失败（详见构建页输出）");
    g_building = false;
    EnableWindow(g_hBuildProd, TRUE);
    EnableWindow(g_hBuildProdT, TRUE);
}

// ---------------------------------------------------------------- 控件创建 / 页面切换
static HWND MakeCtl(int page, const wchar_t* cls, const wchar_t* txt, DWORD style, DWORD exStyle,
                    int id, HFONT font) {
    HWND c = CreateWindowExW(exStyle, cls, txt, WS_CHILD | style, 0, 0, 10, 10, g_hMain,
                             (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    if (font) SendMessageW(c, WM_SETFONT, (WPARAM)font, TRUE);
    if (page >= 0 && g_pageCtlCount[page] < 16) g_pageCtl[page][g_pageCtlCount[page]++] = c;
    return c;
}

static void BuildListColumns(HWND hList) {
    struct Col { const wchar_t* t; int w; };
    Col cols[] = {{L"状态", 78}, {L"用例", 340}, {L"耗时", 74}, {L"说明", 430}};
    for (int i = 0; i < 4; ++i) {
        LVCOLUMNW c{};
        c.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
        c.pszText = (LPWSTR)cols[i].t;
        c.cx = cols[i].w;
        c.iSubItem = i;
        ListView_InsertColumn(hList, i, &c);
    }
    for (int i = 0; i < kCaseCount; ++i) {
        LVITEMW it{};
        it.mask = LVIF_TEXT;
        it.iItem = i;
        it.iSubItem = 0;
        it.pszText = (LPWSTR)L"—";
        ListView_InsertItem(hList, &it);
        ListView_SetItemText(hList, i, 1, (LPWSTR)kCases[i].name);
        const wchar_t* note = kCases[i].risky ? L"写测试（自动备份还原）"
                             : (kCases[i].needsNet ? L"需外网（离线模式跳过）" : L"");
        ListView_SetItemText(hList, i, 3, (LPWSTR)note);
        ListView_SetCheckState(hList, i, kCases[i].risky ? FALSE : TRUE);
    }
}

static void ShowPage(int p) {
    if (p < 0 || p >= P_COUNT) return;
    g_page = p;
    for (int i = 0; i < P_COUNT; ++i)
        for (int j = 0; j < g_pageCtlCount[i]; ++j)
            ShowWindow(g_pageCtl[i][j], i == p ? SW_SHOW : SW_HIDE);
    for (int i = 0; i < P_COUNT; ++i)
        if (g_hNav[i]) InvalidateRect(g_hNav[i], nullptr, TRUE);
    // 切到需要读数据的页面时自动刷新一次
    if (p == P_LOG) RefreshLogView();
    else if (p == P_DATA) RefreshDataView();
    else if (p == P_REPORT) RefreshReportList();
    else if (p == P_DIAG) RefreshDiag();
    InvalidateRect(g_hMain, nullptr, TRUE);
}

static void LayoutChildren(HWND h) {
    RECT rc;
    GetClientRect(h, &rc);
    int W = rc.right, H = rc.bottom;
    int top = 104, navW = 148, navH = 34, navGap = 40;
    int cx = 24 + navW + 18;
    int cw = W - cx - 24;
    int cb = H - 44;                       // 内容区底部（状态栏上方）
    if (cw < 300) cw = 300;
    if (cb < top + 160) cb = top + 160;

    for (int i = 0; i < P_COUNT; ++i)
        if (g_hNav[i]) MoveWindow(g_hNav[i], 24, top + i * navGap, navW, navH, TRUE);
    if (g_hCloseBtn) MoveWindow(g_hCloseBtn, 24, H - 68, navW, 30, TRUE);
    if (g_hStatus) MoveWindow(g_hStatus, 24, H - 32, W - 48, 20, TRUE);

    // 测试页
    if (g_hProg) MoveWindow(g_hProg, cx, top, cw - 170, 20, TRUE);
    if (g_hOffline) MoveWindow(g_hOffline, cx + cw - 160, top - 2, 160, 22, TRUE);
    int listTop = top + 26;
    int listH = cb - listTop - 48;
    if (listH < 100) listH = 100;
    if (g_hList) MoveWindow(g_hList, cx, listTop, cw, listH, TRUE);
    {
        int by = cb - 40, bh = 32, gap = 8, x = cx + cw;
        int ids[] = {IDC_OPEN, IDC_SAVE, IDC_RUNALL, IDC_RUNSEL};
        int ws[] = {112, 100, 172, 132};
        for (int i = 0; i < 4; ++i) {
            x -= ws[i];
            HWND b = GetDlgItem(h, ids[i]);
            if (b) MoveWindow(b, x, by, ws[i], bh, TRUE);
            x -= gap;
        }
    }

    // 构建页
    if (g_hBuildFull) MoveWindow(g_hBuildFull, cx, top + 5, 170, 22, TRUE);
    if (g_hBuildProd) MoveWindow(g_hBuildProd, cx + 182, top, 132, 30, TRUE);
    if (g_hBuildProdT) MoveWindow(g_hBuildProdT, cx + 322, top, 132, 30, TRUE);
    if (g_hBuildOpen) MoveWindow(g_hBuildOpen, cx + 462, top, 132, 30, TRUE);
    if (g_hBuildOut) MoveWindow(g_hBuildOut, cx, top + 40, cw, cb - top - 40, TRUE);

    // 日志页 / 数据页
    if (g_hLogGo) MoveWindow(g_hLogGo, cx, top, 122, 30, TRUE);
    if (g_hLogOpen) MoveWindow(g_hLogOpen, cx + 134, top, 148, 30, TRUE);
    if (g_hLogOut) MoveWindow(g_hLogOut, cx, top + 40, cw, cb - top - 40, TRUE);
    if (g_hDataGo) MoveWindow(g_hDataGo, cx, top, 122, 30, TRUE);
    if (g_hDataOpen) MoveWindow(g_hDataOpen, cx + 134, top, 148, 30, TRUE);
    if (g_hDataOut) MoveWindow(g_hDataOut, cx, top + 40, cw, cb - top - 40, TRUE);

    // 报告页
    if (g_hRepGo) MoveWindow(g_hRepGo, cx, top, 110, 30, TRUE);
    if (g_hRepOpen) MoveWindow(g_hRepOpen, cx + 122, top, 150, 30, TRUE);
    if (g_hRepDir) MoveWindow(g_hRepDir, cx + 284, top, 140, 30, TRUE);
    if (g_hRepList) MoveWindow(g_hRepList, cx, top + 40, cw, cb - top - 40, TRUE);

    // 诊断页
    if (g_hDiagGo) MoveWindow(g_hDiagGo, cx, top, 132, 30, TRUE);
    if (g_hDiagOut) MoveWindow(g_hDiagOut, cx, top + 40, cw, cb - top - 40, TRUE);

    // 最后一列吃满剩余宽度：最大化时不会在右边留一大片空白
    if (g_hList) {
        int last = cw - 78 - 340 - 74 - 26;
        if (last < 200) last = 200;
        ListView_SetColumnWidth(g_hList, 3, last);
    }
    if (g_hRepList) {
        int last = cw - 300 - 160 - 26;
        if (last < 80) last = 80;
        ListView_SetColumnWidth(g_hRepList, 2, last);
    }
}

static void CreatePages(HWND h) {
    g_brBg = CreateSolidBrush(C_BG);
    g_brWhite = CreateSolidBrush(RGB(255, 255, 255));
    g_fTitle = CreateFontW(-27, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                           DEFAULT_PITCH, L"Microsoft YaHei UI");
    g_fSub = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                         DEFAULT_PITCH, L"Microsoft YaHei UI");
    g_fUi = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                        DEFAULT_PITCH, L"Microsoft YaHei UI");
    g_fBold = CreateFontW(-16, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                          OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          DEFAULT_PITCH, L"Microsoft YaHei UI");
    g_fMono = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                          OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                          FIXED_PITCH, L"Consolas");

    // 左侧导航
    for (int i = 0; i < P_COUNT; ++i) {
        g_hNav[i] = CreateWindowExW(0, L"BUTTON", kNavText[i], WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                    0, 0, 10, 10, h, (HMENU)(INT_PTR)(IDC_NAV0 + i),
                                    GetModuleHandleW(nullptr), nullptr);
        SendMessageW(g_hNav[i], WM_SETFONT, (WPARAM)g_fBold, TRUE);
    }
    g_hCloseBtn = CreateWindowExW(0, L"BUTTON", L"退出平台", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                  0, 0, 10, 10, h, (HMENU)IDC_CLOSE, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(g_hCloseBtn, WM_SETFONT, (WPARAM)g_fBold, TRUE);

    // ---- 测试页
    g_hProg = MakeCtl(P_TEST, L"STATIC", L"", WS_VISIBLE, 0, 3007, g_fSub);
    g_hOffline = MakeCtl(P_TEST, L"BUTTON", L"离线模式（不外连）",
                         WS_VISIBLE | BS_AUTOCHECKBOX, 0, IDC_OFFLINE, g_fSub);
    Button_SetCheck(g_hOffline, g_offline ? BST_CHECKED : BST_UNCHECKED);
    g_hList = MakeCtl(P_TEST, WC_LISTVIEWW, L"",
                      WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                      WS_EX_CLIENTEDGE, IDC_LIST, g_fUi);
    ListView_SetExtendedListViewStyle(g_hList,
        LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_CHECKBOXES | LVS_EX_DOUBLEBUFFER);
    ListView_SetBkColor(g_hList, RGB(255, 255, 255));
    ListView_SetTextBkColor(g_hList, RGB(255, 255, 255));
    ListView_SetTextColor(g_hList, C_TEXT);
    BuildListColumns(g_hList);
    {
        const wchar_t* t[] = {L"运行勾选项", L"运行全部（含写测试）", L"保存报告", L"打开报告目录"};
        int ids[] = {IDC_RUNSEL, IDC_RUNALL, IDC_SAVE, IDC_OPEN};
        for (int i = 0; i < 4; ++i)
            MakeCtl(P_TEST, L"BUTTON", t[i], WS_VISIBLE | BS_PUSHBUTTON, 0, ids[i], g_fBold);
    }

    // ---- 构建页（只编本体：完整版 / T 精简版；平台自身不在此编译）
    g_hBuildFull = MakeCtl(P_BUILD, L"BUTTON", L"全量重编（完整版 -Full）",
                           WS_VISIBLE | BS_AUTOCHECKBOX, 0, IDC_BUILD_FULL, g_fSub);
    g_hBuildProd = MakeCtl(P_BUILD, L"BUTTON", L"编译完整版", WS_VISIBLE | BS_PUSHBUTTON, 0, IDC_BUILD_PROD, g_fBold);
    g_hBuildProdT = MakeCtl(P_BUILD, L"BUTTON", L"编译 T 精简版", WS_VISIBLE | BS_PUSHBUTTON, 0, IDC_BUILD_PROD_T, g_fBold);
    g_hBuildOpen = MakeCtl(P_BUILD, L"BUTTON", L"打开源码目录", WS_VISIBLE | BS_PUSHBUTTON, 0, IDC_BUILD_OPEN, g_fBold);
    g_hBuildOut = MakeCtl(P_BUILD, L"EDIT", L"",
                          WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                          WS_EX_CLIENTEDGE, IDC_BUILD_OUT, g_fMono);
    EditSet(g_hBuildOut, BuildEditionSummary());

    // ---- 日志页
    g_hLogGo = MakeCtl(P_LOG, L"BUTTON", L"刷新日志", WS_VISIBLE | BS_PUSHBUTTON, 0, IDC_LOG_GO, g_fBold);
    g_hLogOpen = MakeCtl(P_LOG, L"BUTTON", L"打开日志目录", WS_VISIBLE | BS_PUSHBUTTON, 0, IDC_LOG_OPEN, g_fBold);
    g_hLogOut = MakeCtl(P_LOG, L"EDIT", L"",
                        WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                        WS_EX_CLIENTEDGE, IDC_LOG_OUT, g_fMono);

    // ---- 数据页
    g_hDataGo = MakeCtl(P_DATA, L"BUTTON", L"刷新数据", WS_VISIBLE | BS_PUSHBUTTON, 0, IDC_DATA_GO, g_fBold);
    g_hDataOpen = MakeCtl(P_DATA, L"BUTTON", L"打开数据目录", WS_VISIBLE | BS_PUSHBUTTON, 0, IDC_DATA_OPEN, g_fBold);
    g_hDataOut = MakeCtl(P_DATA, L"EDIT", L"",
                         WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                         WS_EX_CLIENTEDGE, IDC_DATA_OUT, g_fMono);

    // ---- 报告页
    g_hRepGo = MakeCtl(P_REPORT, L"BUTTON", L"刷新", WS_VISIBLE | BS_PUSHBUTTON, 0, IDC_REP_GO, g_fBold);
    g_hRepOpen = MakeCtl(P_REPORT, L"BUTTON", L"打开所选报告", WS_VISIBLE | BS_PUSHBUTTON, 0, IDC_REP_OPEN, g_fBold);
    g_hRepDir = MakeCtl(P_REPORT, L"BUTTON", L"打开报告目录", WS_VISIBLE | BS_PUSHBUTTON, 0, IDC_REP_DIR, g_fBold);
    g_hRepList = MakeCtl(P_REPORT, WC_LISTVIEWW, L"",
                         WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                         WS_EX_CLIENTEDGE, IDC_REP_LIST, g_fUi);
    ListView_SetExtendedListViewStyle(g_hRepList, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER);
    {
        struct Col { const wchar_t* t; int w; };
        Col cols[] = {{L"报告文件", 300}, {L"时间", 160}, {L"大小", 100}};
        for (int i = 0; i < 3; ++i) {
            LVCOLUMNW c{};
            c.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
            c.pszText = (LPWSTR)cols[i].t;
            c.cx = cols[i].w;
            c.iSubItem = i;
            ListView_InsertColumn(g_hRepList, i, &c);
        }
    }

    // ---- 诊断页
    g_hDiagGo = MakeCtl(P_DIAG, L"BUTTON", L"重新体检", WS_VISIBLE | BS_PUSHBUTTON, 0, IDC_DIAG_GO, g_fBold);
    g_hDiagOut = MakeCtl(P_DIAG, L"EDIT", L"",
                         WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                         WS_EX_CLIENTEDGE, IDC_DIAG_OUT, g_fMono);

    g_hStatus = CreateWindowExW(0, L"STATIC", L"就绪 · 离线版：不发起任何外网请求 · 写测试会自动备份还原",
                                WS_CHILD | WS_VISIBLE | SS_ENDELLIPSIS, 0, 0, 10, 10, h,
                                (HMENU)3009, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(g_hStatus, WM_SETFONT, (WPARAM)g_fSub, TRUE);

    ShowPage(P_TEST);
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_CREATE: {
        g_hMain = h;
        CreatePages(h);
        LayoutChildren(h);
        return 0;
    }
    case WM_SIZE:
        LayoutChildren(h);
        return 0;
    case WM_GETMINMAXINFO: {
        // 拖太小会把按钮/状态栏挤没，给个下限
        MINMAXINFO* mm = (MINMAXINFO*)l;
        mm->ptMinTrackSize.x = 940;
        mm->ptMinTrackSize.y = 560;
        return 0;
    }
    case WM_ERASEBKGND: {
        RECT rc;
        GetClientRect(h, &rc);
        FillRect((HDC)w, &rc, g_brBg);
        return 1;
    }
    case WM_DRAWITEM: {
        LPDRAWITEMSTRUCT ds = (LPDRAWITEMSTRUCT)l;
        int id = (int)ds->CtlID;
        if (id >= IDC_NAV0 && id < IDC_NAV0 + P_COUNT) {
            int idx = id - IDC_NAV0;
            bool active = (idx == g_page);
            HBRUSH b = CreateSolidBrush(active ? C_CARD : C_BG);
            FillRect(ds->hDC, &ds->rcItem, b);
            DeleteObject(b);
            if (active) {
                RECT bar = ds->rcItem;
                bar.right = bar.left + 4;
                HBRUSH ab = CreateSolidBrush(C_ACCENT);
                FillRect(ds->hDC, &bar, ab);
                DeleteObject(ab);
            }
            SetBkMode(ds->hDC, TRANSPARENT);
            SetTextColor(ds->hDC, active ? C_ACCENT : C_MUTED);
            SelectObject(ds->hDC, g_fBold);
            RECT tr = ds->rcItem;
            tr.left += 18;
            DrawTextW(ds->hDC, kNavText[idx], -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            return TRUE;
        }
        break;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);

        RECT card = {24, 18, rc.right - 24, 88};
        HBRUSH cb = CreateSolidBrush(C_CARD);
        FillRect(dc, &card, cb);
        DeleteObject(cb);

        RECT bar = {24, 18, 30, 88};
        HBRUSH ab = CreateSolidBrush(C_ACCENT);
        FillRect(dc, &bar, ab);
        DeleteObject(ab);

        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, C_TEXT);
        SelectObject(dc, g_fTitle);
        RECT tr = {44, 26, rc.right - 24, 62};
        DrawTextW(dc, L"大橘 · 开发者平台", -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        SelectObject(dc, g_fSub);
        SetTextColor(dc, C_MUTED);
        RECT sr = {46, 62, rc.right - 320, 84};
        std::wstring sub = std::wstring(kTestVer) + L" · " + (g_offline ? L"离线版（不外连）" : L"联网版") +
                           L" · 测试/构建/日志/数据/报告/诊断 · 目标 " + g_root;
        DrawTextW(dc, sub.c_str(), -1, &sr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        std::wstring chip = g_dajuRunning ? Fmt(L"大橘运行中 PID %lu", (unsigned long)g_dajuPid)
                                          : std::wstring(L"大橘未运行");
        SelectObject(dc, g_fBold);
        SetTextColor(dc, g_dajuRunning ? RGB(200, 120, 30) : RGB(60, 140, 90));
        RECT cr = {rc.right - 300, 34, rc.right - 40, 72};
        DrawTextW(dc, chip.c_str(), -1, &cr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)w;
        HWND ctl = (HWND)l;
        wchar_t cls[32] = {};
        GetClassNameW(ctl, cls, 32);
        // 只读 EDIT 也会走 CTLCOLORSTATIC，这两类要给白底，否则文本框是灰的
        if (!wcscmp(cls, L"Edit") || !wcscmp(cls, L"RichEdit20W")) {
            SetBkMode(dc, OPAQUE);
            SetBkColor(dc, RGB(255, 255, 255));
            SetTextColor(dc, C_TEXT);
            return (LRESULT)g_brWhite;
        }
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, C_MUTED);
        return (LRESULT)g_brBg;
    }
    case WM_CTLCOLOREDIT: {
        HDC dc = (HDC)w;
        SetBkMode(dc, OPAQUE);
        SetBkColor(dc, RGB(255, 255, 255));
        SetTextColor(dc, C_TEXT);
        return (LRESULT)g_brWhite;
    }
    case WM_COMMAND: {
        int id = LOWORD(w);
        int code = HIWORD(w);
        if (id >= IDC_NAV0 && id < IDC_NAV0 + P_COUNT && code == BN_CLICKED) {
            ShowPage(id - IDC_NAV0);
            return 0;
        }
        if (id == IDC_RUNSEL || id == IDC_RUNALL) {
            std::vector<int> idxs;
            for (int i = 0; i < kCaseCount; ++i) {
                bool checked = ListView_GetCheckState(g_hList, i) ? true : false;
                if (id == IDC_RUNALL || checked) idxs.push_back(i);
            }
            if (idxs.empty()) {
                MessageBoxW(h, L"一条都没勾。先勾用例，或者点「运行全部」。", L"大橘开发者平台",
                            MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            if (id == IDC_RUNALL) {
                std::wstring ask =
                    L"「运行全部」会把写测试也跑一遍：\r\n\r\n"
                    L"· AI 配置写入/回读 → 改注册表 HKCU\\Software\\DajuPet\\AI 后还原\r\n"
                    L"· 浏览器开关/会话/收藏/保险箱 → 改 %LOCALAPPDATA%\\DajuPet 下文件后还原\r\n"
                    L"· 本体启动冒烟 → 真启动一次 Daju.exe 再关掉\r\n\r\n"
                    L"每条都会自动备份并还原，但过程中大橘配置会短暂变化。继续吗？";
                if (MessageBoxW(h, ask.c_str(), L"确认运行写测试", MB_YESNO | MB_ICONWARNING) != IDYES)
                    return 0;
            }
            EnableWindow(GetDlgItem(h, IDC_RUNSEL), FALSE);
            EnableWindow(GetDlgItem(h, IDC_RUNALL), FALSE);
            SetCursor(LoadCursorW(nullptr, IDC_WAIT));
            RunSet(idxs);
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            EnableWindow(GetDlgItem(h, IDC_RUNSEL), TRUE);
            EnableWindow(GetDlgItem(h, IDC_RUNALL), TRUE);
            return 0;
        }
        if (id == IDC_OFFLINE && code == BN_CLICKED) {
            g_offline = Button_GetCheck(g_hOffline) == BST_CHECKED;
            SetStatus(g_offline ? L"离线模式已开启：需要外网的用例会跳过"
                                : L"离线模式已关闭：联网用例（余额/真实对话/搜索）可以跑");
            InvalidateRect(h, nullptr, TRUE);
            return 0;
        }
        if (id == IDC_SAVE) {
            int pass, fail, skip, total;
            CountSummary(pass, fail, skip, total);
            if (total == 0) {
                MessageBoxW(h, L"还没跑过用例，没有报告可存。", L"大橘开发者平台", MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            std::wstring p = SaveReport();
            MessageBoxW(h, (L"已保存：\r\n" + p).c_str(), L"大橘开发者平台", MB_OK | MB_ICONINFORMATION);
            if (g_page == P_REPORT) RefreshReportList();
            return 0;
        }
        if (id == IDC_OPEN || id == IDC_REP_DIR) {
            if (!DirExists(g_reportDir)) CreateDirectoryW(g_reportDir.c_str(), nullptr);
            ShellExecuteW(h, L"open", g_reportDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return 0;
        }
        if (id == IDC_CLOSE) {
            DestroyWindow(h);
            return 0;
        }
        if (id == IDC_BUILD_PROD || id == IDC_BUILD_PROD_T) {
            bool full = Button_GetCheck(g_hBuildFull) == BST_CHECKED;
            DoBuild(id == IDC_BUILD_PROD_T ? TARGET_T : TARGET_FULL, full);
            return 0;
        }
        if (id == IDC_BUILD_OPEN) {
            ShellExecuteW(h, L"open", g_root.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return 0;
        }
        if (id == IDC_LOG_GO) { RefreshLogView(); return 0; }
        if (id == IDC_LOG_OPEN) {
            ShellExecuteW(h, L"open", g_dataDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return 0;
        }
        if (id == IDC_DATA_GO) { RefreshDataView(); return 0; }
        if (id == IDC_DATA_OPEN) {
            ShellExecuteW(h, L"open", g_dataDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return 0;
        }
        if (id == IDC_REP_GO) { RefreshReportList(); return 0; }
        if (id == IDC_REP_OPEN) {
            int sel = ListView_GetNextItem(g_hRepList, -1, LVNI_SELECTED);
            if (sel < 0) { SetStatus(L"先在列表里选一份报告"); return 0; }
            if (sel < (int)g_reportFiles.size())
                ShellExecuteW(h, L"open", g_reportFiles[sel].c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return 0;
        }
        if (id == IDC_DIAG_GO) { RefreshDiag(); return 0; }
        break;
    }
    case WM_NOTIFY: {
        LPNMHDR nh = (LPNMHDR)l;
        if (nh && nh->hwndFrom == g_hList && nh->code == NM_DBLCLK) {
            int sel = ListView_GetNextItem(g_hList, -1, LVNI_SELECTED);
            if (sel >= 0) {
                std::vector<int> one{sel};
                RunSet(one);
            }
        }
        if (nh && nh->hwndFrom == g_hRepList && nh->code == NM_DBLCLK) {
            int sel = ListView_GetNextItem(g_hRepList, -1, LVNI_SELECTED);
            if (sel >= 0 && sel < (int)g_reportFiles.size())
                ShellExecuteW(h, L"open", g_reportFiles[sel].c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        break;
    }
    case WM_DESTROY:
        if (g_browserCreated) DestroyBrowserSheet();
        if (g_http.Port() > 0) g_http.Stop();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// ---------------------------------------------------------------- 入口
static void InitPaths() {
    std::wstring exeDir = ExeDir();
    g_testDir = exeDir;
    g_root = (FileNameOf(exeDir) == L"test") ? ParentDir(exeDir) : L"C:\\DesktopPet";
    if (!DirExists(g_root + L"\\src")) g_root = L"C:\\DesktopPet";
    // T 精简版工程固定目录；不存在也不影响完整版编译，识别用例会标“未构建”
    g_tRoot = L"C:\\DesktopPetT";

    wchar_t lad[MAX_PATH] = {};
    if (SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, lad) == S_OK && lad[0]) {
        g_dataDir = std::wstring(lad) + L"\\DajuPet";
    } else {
        wchar_t tmp[MAX_PATH] = {};
        GetTempPathW(MAX_PATH, tmp);
        g_dataDir = std::wstring(tmp) + L"DajuPet";
    }
    g_reportDir = g_testDir + L"\\reports";
}

// 命令行参数：按 argv 逐个精确比对。
// 原来是对 GetCommandLineW() 做子串匹配，命令行里任何位置出现这几个字就算命中 ——
// 装上路径带 "--all"、或参数写成 --online-x 都会误判；实测出现过 `--cli --all`
// 只跑了 20 条（安全项）的情况，就是这类误判/漏判。
static std::vector<std::wstring> CmdArgs() {
    std::vector<std::wstring> a;
    int n = 0;
    LPWSTR* v = CommandLineToArgvW(GetCommandLineW(), &n);
    if (!v) return a;
    for (int i = 1; i < n; ++i) a.push_back(LowerW(v[i]));
    LocalFree(v);
    return a;
}

static bool HasArg(const wchar_t* a) {
    std::wstring want = LowerW(a);
    for (const std::wstring& s : CmdArgs()) if (s == want) return true;
    return false;
}

// --only=br-nav,br-hostport  只跑指定用例；--skip=pet-smoke 跳过指定用例
static std::vector<std::wstring> ArgList(const wchar_t* prefix) {
    std::vector<std::wstring> out;
    std::wstring p = LowerW(prefix);
    for (const std::wstring& s : CmdArgs()) {
        if (s.rfind(p, 0) != 0) continue;
        std::wstring rest = s.substr(p.size());
        std::wstring cur;
        for (wchar_t c : rest) {
            if (c == L',') { if (!cur.empty()) { out.push_back(cur); cur.clear(); } }
            else cur.push_back(c);
        }
        if (!cur.empty()) out.push_back(cur);
    }
    return out;
}

static bool InList(const std::vector<std::wstring>& v, const std::wstring& s) {
    for (const std::wstring& x : v) if (x == LowerW(s)) return true;
    return false;
}

// 孤儿内核清理：msedgewebview2 的父进程已经退出的话，它会攥着用户数据目录不放，
// 下一次起内核就卡在初始化（表现为 br-nav 20 秒超时、title 一直是"大橘浏览器"）。
// 只清父进程已死的，正常在用的浏览器内核不碰。
static int KillOrphanWebView2() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    std::vector<std::pair<DWORD, DWORD>> cand;   // (pid, ppid)
    if (Process32FirstW(snap, &pe)) {
        do {
            if (lstrcmpiW(pe.szExeFile, L"msedgewebview2.exe") != 0) continue;
            cand.push_back(std::make_pair(pe.th32ProcessID, pe.th32ParentProcessID));
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    int killed = 0;
    for (size_t i = 0; i < cand.size(); ++i) {
        DWORD pid = cand[i].first, ppid = cand[i].second;
        if (ppid == 0) continue;
        HANDLE hp = OpenProcess(SYNCHRONIZE, FALSE, ppid);
        bool parentAlive = (hp != nullptr && WaitForSingleObject(hp, 0) == WAIT_TIMEOUT);
        if (hp) CloseHandle(hp);
        if (parentAlive) continue;
        HANDLE ht = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
        if (ht) {
            if (TerminateProcess(ht, 0)) ++killed;
            CloseHandle(ht);
        }
    }
    return killed;
}


static void PrintUtf8(const std::wstring& s) {
    if (!g_gui) fputs(Narrow(s).c_str(), stdout);
}

static int RunCli(bool all) {
    std::vector<int> idxs;
    std::vector<std::wstring> only = ArgList(L"--only=");
    std::vector<std::wstring> skipIds = ArgList(L"--skip=");
    for (int i = 0; i < kCaseCount; ++i) {
        if (InList(skipIds, kCases[i].id)) continue;
        if (!only.empty() && !InList(only, kCases[i].id)) continue;
        if (all || only.size() > 0 || !kCases[i].risky) idxs.push_back(i);
    }
    // --only 只挑了几条浏览器用例时，把「面板创建」自动带上，否则内核没起、全是 SKIP
    bool hasBr = false;
    for (size_t n = 0; n < idxs.size(); ++n) if (kCases[idxs[n]].needsBrowser) hasBr = true;
    if (hasBr) {
        bool hasCreate = false;
        for (size_t n = 0; n < idxs.size(); ++n)
            if (lstrcmpW(kCases[idxs[n]].id, L"br-create") == 0) hasCreate = true;
        if (!hasCreate) {
            for (int i = 0; i < kCaseCount; ++i)
                if (lstrcmpW(kCases[i].id, L"br-create") == 0) { idxs.insert(idxs.begin(), i); break; }
            PrintUtf8(L"（已自动带上前置用例 br-create）\n");
        }
    }
    PrintUtf8(L"\n大橘 · 开发者平台（离线版）(CLI)\n");
    PrintUtf8(L"参数：--all 连写测试一起跑  --online 放开外网  --no-retry 关闭自动重跑\n"
              L"      --only=id1,id2 只跑指定用例  --skip=id1 跳过指定用例  --keep-wv2 不清理孤儿内核\n");
    PrintUtf8(Fmt(L"系统：%s\n工程：%s\n网络：%s\n\n", SysInfoLine().c_str(), g_root.c_str(),
                  g_offline ? L"离线（需要外网的用例一律跳过）" : L"联网（外网用例放开）"));
    RunSet(idxs);
    int pass, fail, skip, total;
    CountSummary(pass, fail, skip, total);
    std::wstring rp = SaveReport();
    PrintUtf8(Fmt(L"通过 %d · 失败 %d · 跳过 %d（共 %d）\n报告：%s\n", pass, fail, skip, total, rp.c_str()));
    for (int i = 0; i < kCaseCount; ++i) {
        if (!g_ran[i]) continue;
        PrintUtf8(Fmt(L"[%s] %s — %s\n", StatusWord(g_res[i].st).c_str(), kCases[i].name,
                      g_res[i].detail.c_str()));
    }
    fflush(stdout);
    return fail > 0 ? 1 : 0;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
    InitPaths();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    InitCommonControls();

    bool cli = HasArg(L"--cli") || HasArg(L"--console");
    bool all = HasArg(L"--all");
    g_offline = !HasArg(L"--online");   // 默认离线：不带 --online 就不外连
    g_retry = !HasArg(L"--no-retry");   // 默认 FAIL 自动重跑一次

    // 单实例：两个平台同时跑会抢同一个 %LOCALAPPDATA%\DajuPet\BrowserData，
    // 结果是内核起不来、br-nav 平白卡 20 秒（这个坑已经踩过一次）。
    HANDLE once = CreateMutexW(nullptr, FALSE, L"Local\\DajuTestPlatform_Singleton");
    bool already = (once != nullptr && GetLastError() == ERROR_ALREADY_EXISTS);
    if (already) {
        if (cli) {
            AttachConsole(ATTACH_PARENT_PROCESS);
            SetConsoleOutputCP(CP_UTF8);
            PrintUtf8(L"已经有一个 DajuTest 在运行，避免两个进程抢浏览器数据目录，本次退出。\n");
        } else {
            MessageBoxW(nullptr, L"大橘开发者平台已经开着另一个实例。\n"
                                L"两个实例会抢同一个浏览器数据目录（测试会莫名超时），请先关掉那个。",
                        L"已经在运行", MB_ICONINFORMATION | MB_OK);
        }
        if (once) CloseHandle(once);
        CoUninitialize();
        return 2;
    }

    if (cli) {
        g_gui = false;
        AttachConsole(ATTACH_PARENT_PROCESS);
        SetConsoleOutputCP(CP_UTF8);
        DetectDaju();
        int rc = RunCli(all);
        CoUninitialize();
        return rc;
    }

    g_gui = true;
    DetectDaju();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(100));
    wc.hIconSm = wc.hIcon;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"DajuTestWnd";
    RegisterClassExW(&wc);

    // 窗口尺寸要按"当前 DPI 下的工作区"算：这台机 125% 缩放，固定 1020x720 会超出屏幕，
    // 底部按钮被砍掉。GetSystemMetrics 给的是物理像素，窗口坐标是逻辑像素，必须先除缩放比。
    UINT sysDpi = 96;
    {
        typedef UINT(WINAPI * PFN_GetDpiForSystem)();
        HMODULE u32 = GetModuleHandleW(L"user32.dll");
        PFN_GetDpiForSystem fn = u32 ? (PFN_GetDpiForSystem)GetProcAddress(u32, "GetDpiForSystem") : nullptr;
        if (fn) sysDpi = fn();
    }
    double scale = sysDpi > 0 ? (double)sysDpi / 96.0 : 1.0;
    RECT wa = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int availW = (int)((wa.right - wa.left) / scale);
    int availH = (int)((wa.bottom - wa.top) / scale);
    int W = 1100, H = 740;
    if (W > availW - 30) W = availW - 30;
    if (H > availH - 30) H = availH - 30;
    if (W < 900) W = 900;
    if (H < 500) H = 500;
    int px = wa.left + (int)((availW - W) / 2 * scale);
    int py = wa.top + (int)((availH - H) / 2 * scale);
    g_hMain = CreateWindowExW(0, L"DajuTestWnd", L"大橘 · 开发者平台（离线版） v2.0",
                              WS_OVERLAPPEDWINDOW, px, py,   // 允许最大化/最小化
                              W, H, nullptr, nullptr, hInst, nullptr);
    if (!g_hMain) return 1;
    ShowWindow(g_hMain, SW_SHOW);
    UpdateWindow(g_hMain);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    CoUninitialize();
    return 0;
}
