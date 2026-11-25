// UninstallDaju.cpp — 大橘桌面宠物卸载器
// 用法：双击（弹确认）或 UninstallDaju.exe --silent（静默卸载）
// 内部：--deldir 模式由临时副本执行，删除 C:\DesktopPet 后延迟删除自身
#include <windows.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <shellapi.h>
#include <stdio.h>

static const wchar_t* kRoot = L"C:\\DesktopPet";
static const wchar_t* kAppId = L"DajuPet";

static void KillDaju() {
    // 先发 WM_CLOSE 让大橘优雅退出
    HWND h = FindWindowW(L"DajuDesktopPetWnd", NULL);
    if (h) { PostMessageW(h, WM_CLOSE, 0, 0); Sleep(600); }
    // 兜底：强杀进程
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe; pe.dwSize = sizeof(pe);
        if (Process32FirstW(snap, &pe)) {
            do {
                if (_wcsicmp(pe.szExeFile, L"Daju.exe") == 0) {
                    HANDLE proc = OpenProcess(PROCESS_TERMINATE, FALSE, pe.th32ProcessID);
                    if (proc) { TerminateProcess(proc, 0); CloseHandle(proc); }
                }
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
    }
}

static void DeleteRegKeys() {
    // 已安装程序条目（HKLM + HKCU）
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\DajuPet");
    RegDeleteTreeW(HKEY_CURRENT_USER,  L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\DajuPet");
    // 设置与开机自启
    RegDeleteTreeW(HKEY_CURRENT_USER,  L"Software\\DajuPet");
    RegDeleteKeyW(HKEY_CURRENT_USER,   L"Software\\Microsoft\\Windows\\CurrentVersion\\Run\\DajuPet");
    // 右键菜单"投喂给大橘"
    RegDeleteTreeW(HKEY_CLASSES_ROOT,  L"*\\shell\\DajuFeed");
    // 卸载器自身注册（本程序所在键）
    wchar_t selfKey[256];
    wchar_t selfPath[MAX_PATH]; GetModuleFileNameW(NULL, selfPath, MAX_PATH);
    swprintf(selfKey, 256, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\%ls", kAppId);
    RegDeleteTreeW(HKEY_CURRENT_USER, selfKey);
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, selfKey);
}

static void DeleteShortcuts() {
    // 开始菜单快捷方式（系统 + 用户两个位置）
    wchar_t dir[MAX_PATH];
    if (SHGetFolderPathW(NULL, CSIDL_COMMON_PROGRAMS, NULL, 0, dir) == S_OK) {
        wchar_t p[MAX_PATH]; swprintf(p, MAX_PATH, L"%ls\\大橘桌面宠物.lnk", dir);
        DeleteFileW(p);
    }
    if (SHGetFolderPathW(NULL, CSIDL_PROGRAMS, NULL, 0, dir) == S_OK) {
        wchar_t p[MAX_PATH]; swprintf(p, MAX_PATH, L"%ls\\大橘桌面宠物.lnk", dir);
        DeleteFileW(p);
    }
}

static void DeleteProgramDir() {
    SHFILEOPSTRUCTW fo = {};
    fo.wFunc = FO_DELETE;
    wchar_t p[MAX_PATH]; swprintf(p, MAX_PATH, L"%ls", kRoot);
    fo.pFrom = p;   // 双 null 结尾
    fo.fFlags = FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    SHFileOperationW(&fo);
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR cmd, int) {
    bool silent = wcsstr(cmd, L"--silent") != NULL || wcsstr(cmd, L"/S") != NULL;
    bool deldir = wcsstr(cmd, L"--deldir") != NULL;

    if (deldir) {
        // 临时副本模式：删除程序目录，并延迟删除自身
        DeleteProgramDir();
        wchar_t self[MAX_PATH]; GetModuleFileNameW(NULL, self, MAX_PATH);
        MoveFileExW(self, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
        return 0;
    }

    if (!silent) {
        int r = MessageBoxW(NULL,
            L"确定要卸载【大橘桌面宠物】吗？\n\n"
            L"将关闭大橘并删除 C:\\DesktopPet 整个目录，\n"
            L"包括：笔记本、日历记录、待办数据、壁纸与全部素材。\n"
            L"（已删除的内容无法恢复）",
            L"卸载 大橘桌面宠物", MB_YESNO | MB_ICONQUESTION);
        if (r != IDYES) return 0;
    }

    KillDaju();
    DeleteRegKeys();
    DeleteShortcuts();

    // 复制自身到 %TEMP% 后执行目录删除（当前 exe 在待删目录内）
    wchar_t tmp[MAX_PATH], self[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    GetModuleFileNameW(NULL, self, MAX_PATH);
    wchar_t tmpSelf[MAX_PATH]; swprintf(tmpSelf, MAX_PATH, L"%lsDajuUninstallTmp.exe", tmp);
    if (CopyFileW(self, tmpSelf, FALSE)) {
        ShellExecuteW(NULL, L"open", tmpSelf, L"--silent --deldir", NULL, SW_HIDE);
    }
    return 0;
}
