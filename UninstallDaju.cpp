// UninstallDaju.cpp — 大橘桌面宠物一键卸载器 v2
// 设计目标：在「设置 → 应用」里点一次「卸载」即完成，不再弹二次确认。
//   用法：UninstallDaju.exe           正常一键卸载（静默执行，结束即退出）
//         UninstallDaju.exe --dry-run 只打印将要做的事，不动任何文件
//         UninstallDaju.exe --keepdata 保留 %LOCALAPPDATA%\DajuPet 里的用户数据（笔记/日历/待办/AI Key）
// 安全策略：若 C:\DesktopPet 是开发树（存在 src/ 或 toolchain/），只清运行时产物（dist/build/obj），
//           绝不删除 src、assets、tools、toolchain、installer、_archive，避免一键卸载把源码删掉。
#include <windows.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdarg.h>
#include <string>
#include <vector>

static const wchar_t* kRoot = L"C:\\DesktopPet";
static const wchar_t* kAppId = L"DajuPet";

static bool g_dry = false;
static bool g_keepData = false;
static std::wstring g_logPath;
static std::vector<std::wstring> g_done;

static void Log(const wchar_t* fmt, ...) {
    wchar_t buf[1024];
    va_list ap; va_start(ap, fmt); _vsnwprintf(buf, 1024, fmt, ap); va_end(ap);
    g_done.push_back(buf);
    if (g_logPath.empty()) return;
    FILE* f = _wfopen(g_logPath.c_str(), L"a, ccs=UTF-8");
    if (f) { fwprintf(f, L"%ls\r\n", buf); fclose(f); }
}

static bool Exists(const std::wstring& p) {
    return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}

static void KillProc(const wchar_t* exe, const wchar_t* wndClass) {
    if (wndClass) {
        HWND h = FindWindowW(wndClass, nullptr);
        if (h) { PostMessageW(h, WM_CLOSE, 0, 0); Sleep(700); }
    }
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe; pe.dwSize = sizeof(pe);
        if (Process32FirstW(snap, &pe)) do {
            if (_wcsicmp(pe.szExeFile, exe) == 0) {
                HANDLE pr = OpenProcess(PROCESS_TERMINATE, FALSE, pe.th32ProcessID);
                if (pr) { TerminateProcess(pr, 0); CloseHandle(pr); Log(L"[进程] 结束 %ls (pid=%lu)", exe, pe.th32ProcessID); }
            }
        } while (Process32NextW(snap, &pe));
        CloseHandle(snap);
    }
}

static void DeleteTree(const std::wstring& dir) {
    if (!Exists(dir)) return;
    if (g_dry) { Log(L"[目录] 将删除 %ls", dir.c_str()); return; }
    SHFILEOPSTRUCTW fo = {};
    fo.wFunc = FO_DELETE;
    std::wstring from = dir; from.push_back(0);
    fo.pFrom = from.c_str();
    fo.fFlags = FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI | FOF_NOCONFIRMMKDIR;
    int r = SHFileOperationW(&fo);
    Log(L"[目录] 删除 %ls -> %ls", dir.c_str(), (r == 0 && !fo.fAnyOperationsAborted) ? L"完成" : L"失败/占用");
}

static void DeleteFileSafe(const std::wstring& f) {
    if (!Exists(f)) return;
    if (g_dry) { Log(L"[文件] 将删除 %ls", f.c_str()); return; }
    SetFileAttributesW(f.c_str(), FILE_ATTRIBUTE_NORMAL);
    Log(L"[文件] 删除 %ls -> %ls", f.c_str(), DeleteFileW(f.c_str()) ? L"完成" : L"失败");
}

static void DeleteRegTree(HKEY root, const std::wstring& sub) {
    if (g_dry) { Log(L"[注册表] 将删除 HKEY 0x%p \\ %ls", (void*)root, sub.c_str()); return; }
    LONG r = RegDeleteTreeW(root, sub.c_str());
    Log(L"[注册表] 删除 %ls -> %ld", sub.c_str(), r);
}

static void DeleteValue(HKEY root, const std::wstring& sub, const std::wstring& name) {
    if (g_dry) { Log(L"[注册表] 将删除值 %ls \\ %ls", sub.c_str(), name.c_str()); return; }
    LONG r = RegDeleteKeyValueW(root, sub.c_str(), name.c_str());
    Log(L"[注册表] 删除值 %ls\\%ls -> %ld", sub.c_str(), name.c_str(), r);
}

static void DeleteShortcuts() {
    wchar_t dir[MAX_PATH];
    std::vector<std::wstring> names = { L"大橘桌面宠物.lnk", L"大橘菜单.lnk" };
    for (int csidl : { CSIDL_DESKTOPDIRECTORY, CSIDL_COMMON_DESKTOPDIRECTORY, CSIDL_PROGRAMS, CSIDL_COMMON_PROGRAMS }) {
        if (SHGetFolderPathW(nullptr, csidl, nullptr, 0, dir) == S_OK) {
            for (auto& n : names) DeleteFileSafe(std::wstring(dir) + L"\\" + n);
        }
    }
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR cmd, int) {
    g_dry = wcsstr(cmd, L"--dry-run") != nullptr;
    g_keepData = wcsstr(cmd, L"--keepdata") != nullptr;

    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t logName[128];
    _snwprintf(logName, 128, L"DajuUninstall_%04d%02d%02d_%02d%02d%02d.log",
               st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    g_logPath = std::wstring(tmp) + logName;
    Log(L"==== 大橘一键卸载 开始 %04d-%02d-%02d %02d:%02d:%02d%s ====",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, g_dry ? L" (dry-run)" : L"");

    // 1. 关掉正在运行的大橘
    KillProc(L"Daju.exe", L"DajuDesktopPetWnd");
    KillProc(L"DajuT.exe", nullptr);          // T 版若在同一机器运行，也顺带结束（不影响 T 版目录）
    Sleep(300);

    // 2. 快捷方式
    DeleteShortcuts();

    // 3. 注册表：应用条目 / 设置 / 自启 / 右键投喂
    DeleteRegTree(HKEY_LOCAL_MACHINE, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\DajuPet");
    DeleteRegTree(HKEY_CURRENT_USER,  L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\DajuPet");
    DeleteRegTree(HKEY_CURRENT_USER,  L"Software\\DajuPet");
    DeleteValue(HKEY_CURRENT_USER,    L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", L"DajuPet");
    DeleteRegTree(HKEY_CLASSES_ROOT,  L"*\\shell\\DajuFeed");

    // 4. 用户数据
    wchar_t lad[MAX_PATH];
    if (SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, lad) == S_OK) {
        std::wstring data = std::wstring(lad) + L"\\DajuPet";
        if (g_keepData) Log(L"[数据] 按 --keepdata 保留 %ls", data.c_str());
        else DeleteTree(data);
    }
    wchar_t appd[MAX_PATH];
    if (SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appd) == S_OK)
        DeleteTree(std::wstring(appd) + L"\\DajuPet");

    // 5. 程序目录：开发树只清运行时产物，纯安装目录才整体删
    std::wstring root = kRoot;
    bool devTree = Exists(root + L"\\src") || Exists(root + L"\\toolchain") || Exists(root + L"\\installer");
    if (devTree) {
        Log(L"[目录] 检测到开发树（src/toolchain/installer），保留源码，只清运行时产物");
        for (auto& sub : { L"\\dist", L"\\build", L"\\obj" }) DeleteTree(root + sub);
    } else {
        // 安装副本：先把自己复制到 TEMP，再由副本删整目录
        wchar_t self[MAX_PATH]; GetModuleFileNameW(nullptr, self, MAX_PATH);
        std::wstring tmpSelf = std::wstring(tmp) + L"DajuUninstallTmp.exe";
        if (!g_dry && CopyFileW(self, tmpSelf.c_str(), FALSE)) {
            Log(L"[自身] 复制到 %ls，交给副本删目录", tmpSelf.c_str());
            ShellExecuteW(nullptr, L"open", tmpSelf.c_str(), L"--deldir --keepdata", nullptr, SW_HIDE);
            return 0;
        }
        if (g_dry) Log(L"[目录] 将删除安装目录 %ls（并延迟删除自身）", root.c_str());
        else DeleteTree(root);
    }

    // 6. 卸载条目最后删（删完 Settings 里就消失）
    //    注意：开发树模式下 exe 就在根目录，自身保留，方便重装/复用
    if (wcsstr(cmd, L"--deldir")) {
        DeleteTree(kRoot);
        wchar_t self[MAX_PATH]; GetModuleFileNameW(nullptr, self, MAX_PATH);
        MoveFileExW(self, nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    }

    Log(L"==== 结束：共 %d 步，日志 %ls ====", (int)g_done.size(), g_logPath.c_str());
    if (g_dry) {
        std::wstring all;
        for (auto& s : g_done) all += s + L"\n";
        MessageBoxW(nullptr, all.c_str(), L"大橘一键卸载 · 预演（未做任何修改）", MB_OK | MB_ICONINFORMATION);
    }
    return 0;
}
