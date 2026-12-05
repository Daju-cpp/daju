// ============================================================
//  大橘 桌面宠物 Daju_1 · Build 30 (C++ / Win32 + GDI+)
//  【版本口径】对外只显示 "Daju_1"（面板左下角、菜单、备份包、安装包）；Build 号
//  （Build 30 · 261203-1）不对外露面，只写在 kBuildTag、boot.log 与仓库里可查。
//  改动来源以 _archive\builds 里的备份和《大橘更新史》为准，
//  代码注释只写"为什么这样写"，不再逐条标注首次出现在哪一版。
//  - 透明、置顶、无边框窗口；任务栏不显示图标（桌宠本体）
//  - 待机(坐下+眨眼+微动) / 走路循环(左右+上下随机、到边掉头、镜像)
//  - 左键点击：实体"喵"声 + 转头面向用户，保持走动
//  - 右键：坐下动画（真实中间帧序列：站立->半蹲->蹲->侧坐->正面坐）
//  - 右键菜单精简：开始/停止走动、大橘的家、退出
//  - 大橘的家(设置面板)：大小+行为模式+闹钟+清理C盘(后台扫描,仅查看)
//  - 行为模式切换：只在任务栏走动时平滑飘移到任务栏
//  - 闹钟：今日 / 每周几 / 工作日·非工作日
//  - 面板：自绘真液态毛玻璃（捕获背景+高斯模糊+亮白高光+自绘控件）
// 编译：见 build.ps1（MinGW g++ + windres, -lwinmm -lgdiplus -lshell32）
// ============================================================
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <windowsx.h>
#include <psapi.h>      // K32GetProcessMemoryInfo 采样自身工作集
#include <mmsystem.h>
#include <wtypes.h>
#include <objidl.h>
#include <propidl.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <shlobj.h>
#include <commctrl.h>
#include <wininet.h>
#include <wtsapi32.h>   // 锁屏/解锁感知（WM_WTSSESSION_CHANGE）
#include <setupapi.h>
#include <uiautomation.h>
#include <oleauto.h>
#include <wbemidl.h>
#include <iphlpapi.h>
#include <commdlg.h>
#include <zlib.h>
#include <dpapi.h>      // 剪贴板历史加密落盘（CryptProtectData）
#include <wincrypt.h>   // 在线更新：下载 exe 后做 SHA256 校验（CryptCreateHash，advapi32 默认已链）
#include <imm.h>        // 速记窗输入法组字（ImmGetCompositionStringW）
#include <cwctype>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <ctime>
#include <cwchar>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>
#include <map>
#include <algorithm>

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "shell32.lib")

#include "resource.h"
#include "ai_engine.h"
#include "browser.h"    // 大橘浏览器模块（browser.cpp），本体只负责外壳与外观

using namespace Gdiplus;

// ---------- 常量 ----------
#define CANVAS        512
#define TIMER_ID      1
#define TIMER_MS      30
#define TIMER_TOUCH   3   // 触摸长按计时（弹右键菜单）
#define TIMER_MEM     12  // 内存水位巡检（30 秒一次）
#define TIMER_FOCUS   13  // 专注模式全屏检测（2 秒一次）
#define TIMER_TRAY    14  // 托盘图标重试（原先复用 1，撞了 TIMER_ID 把动画定时器杀掉）
#define GLASS_TIMER   3
#define GLASS_MS      250

#define SIZE_SMALL   140
#define SIZE_MEDIUM  190
#define SIZE_LARGE   270

// ---------- 全局状态 ----------
static HINSTANCE g_hInst = NULL;
static ULONG_PTR g_gdiplusToken = 0;

enum class Mode { IDLE, WALK, HAPPY };
enum class Behavior { FREE_RANDOM, TASKBAR_ONLY };

static Bitmap* g_idle0 = NULL;
static Bitmap* g_idle1 = NULL;
static Bitmap* g_happy = NULL;
static Bitmap* g_pet0  = NULL;                   // 抚摸眯眼享受帧
static Bitmap* g_pet1  = NULL;                   // 呼噜埋头帧
static Bitmap* g_pet2  = NULL;                   // 拖拽悬挂帧
static Bitmap* g_walk[4] = {NULL,NULL,NULL,NULL};
static Bitmap* g_squat[3] = {NULL,NULL,NULL};    // 坐下动画中间帧
static Bitmap* g_brIcon = NULL;                  // 浏览器标签条左侧的独立图标（猫头 + 地球）

static Mode     g_mode       = Mode::WALK;
static Behavior g_behavior   = Behavior::FREE_RANDOM;
static double   g_x          = 300.0;
static double   g_y          = 300.0;
static double   g_speed      = 1.9;
static int      g_dir        = 1;
static int      g_dirY       = 0;
static int      g_dirYT      = 0;
static int      g_frame      = 0;
static int      g_frameT     = 0;
static int      g_curSize    = SIZE_MEDIUM;
static double   g_animSize   = SIZE_MEDIUM;   // 动画过渡中的实际显示大小
static int      g_sizeTarget = SIZE_MEDIUM;   // 大小切换目标（平滑过渡用）
static int      g_bob        = 0;
static bool     g_userStopped = false;   // 用户左键/右键主动停下：保持停止，不自动再走
static int      g_bobT       = 0;
static int      g_blink      = 0;
static int      g_blinkCD    = 0;
static int      g_happyT     = 0;
static int      g_feedT      = 0;        // 投喂吃东西动画剩余帧
static bool     g_feedMove   = false;    // 投喂时走向目标
static double   g_feedTx = 0, g_feedTy = 0;   // 目标图标屏幕坐标
static std::wstring g_feedPath;          // 待吃掉的路径
static int      g_feedHintT  = 0;        // 开关未开时的提示气泡帧
static int      g_feedTimeout = 0;       // 投喂走向目标超时计数（防永久卡走）
// 从大面板点「投喂食物」时先关面板播吃饭动画，动画结束再自动把面板放回来。
// 这样既满足「点选项不要丢面板」，又不至于让吃饭动画被贴满工作区的大面板挡住。
static bool     g_homeReopenAfterFeed = false;
static POINT    g_rightClickPos = {0, 0};   // 菜单弹出事件记录的用户最近一次右键位置（即被投喂文件图标位置）
static HWINEVENTHOOK g_menuEvtHook = NULL; // 只监听"弹出菜单出现"的 WinEvent，不再用全局鼠标钩子
static int      g_randT      = 20 + (rand() % 120);
static int      g_sitT       = 0;
static int      g_faceUserT  = 0;
static int      g_sitAnim    = 4;      // 坐下动画: 0=站立 1..3=squat 4=已坐定(idle)
static int      g_sitTick    = 0;
static bool     g_moveToTaskbar = false;
static bool     g_dragging   = false;
static bool     g_dragMoved  = false;
static POINT    g_dragPt;
static double   g_winAtDown[2];
// ---------- 3.2 抚摸反应（build29.3）----------
// 抚摸 = 鼠标在猫身上"滑动"（累计真实位移），和左键拖拽完全分开：
// 拖拽走 g_dragging 分支，这里只在 !g_dragging 时统计，互相不干扰。
static int       g_petRegion     = -1;      // 当前抚摸区域：0=头 1=背 2=尾/臀
static ULONGLONG g_petUntil      = 0;       // 单次反应结束时刻（ms）
static ULONGLONG g_petJitUntil   = 0;       // 尾巴区域的甩动结束时刻（ms）
static ULONGLONG g_petLastStroke = 0;       // 上一次抚摸时刻（算连摸间隔）
static int       g_petCount      = 0;       // 连续抚摸次数（3 次进呼噜）
static double    g_petStrokeAcc  = 0;       // 本次抚摸已累计的位移（px）
static POINT     g_petLastScr    = {-99999, -99999};   // 上一帧的屏幕鼠标坐标
static bool      g_purrOn        = false;   // 呼噜态
static ULONGLONG g_purrUntil     = 0;       // 呼噜态结束时刻
static ULONGLONG g_purrLastPlay  = 0;       // 上次呼噜循环播放时刻
static BYTE*     g_purr          = NULL;    // 呼噜音效（WAV）
static DWORD     g_purrSize      = 0;
// ---------- 3.3 拖拽物理感（build29.3）----------
// 阈值与惯性参数集中在这里，调手感只改这一块：
static const double DRAG_VX_MAX   = 1300.0;   // 甩出时水平初速度上限 px/s
static const double DRAG_VY_MAX   = 700.0;    // 甩出时垂直初速度上限 px/s
static const double PHYS_GRAVITY  = 780.0;    // 重力加速度 px/s²
static const double PHYS_AIR_DRAG = 0.985;    // 每帧（30ms）空气阻尼
static const double PHYS_WALL_BNC = 0.18;     // 撞左右墙反弹系数
static const double PHYS_FLOOR_K  = 0.90;     // 落地后每帧摩擦
static const double PHYS_FLOOR_STOP = 90.0;   // 水平速度低于此值就停住 px/s
static const int    PHYS_HANG_EDGE = 40;      // 松手位置距屏幕左右边缘 ≤40px 进入挂边
static const int    SQUASH_FRAMES  = 12;      // 落地压扁回弹帧数（30ms/帧 ≈ 0.36 秒）

static bool      g_physOn    = false;   // 惯性/下落中
static double    g_velX      = 0.0;     // 当前速度 px/s
static double    g_velY      = 0.0;
static ULONGLONG g_physLastT = 0;       // 上一物理帧时刻
static double    g_dragVX    = 0.0;     // 拖动速度估计（EMA）
static double    g_dragVY    = 0.0;
static POINT     g_velPt     = {0, 0};  // 上一鼠标屏幕位置（算速度用）
static ULONGLONG g_velT      = 0;
static bool      g_hangOn    = false;   // 挂边悬挂中
static int       g_hangSide  = 0;       // -1=左边缘 1=右边缘
static int       g_squashT   = 0;       // 落地压扁剩余帧
static bool     g_touchDown  = false;   // 触摸长按检测：触点按下
static POINT    g_touchPt;              // 触摸起点（移动超阈值取消长按）
static bool     g_autoMeow   = true;    // 自动猫叫开关（行走时随机喵叫）
static int      g_autoMeowT  = 0;       // 自动喵叫倒计时（帧，行走状态才递减）
static HWND     g_hwnd = NULL;

static BYTE*    g_meow     = NULL;
static DWORD    g_meowSize = 0;
// 音量：4 档（0=静音 1=小声 2=中等 3=大声），喵叫与呼噜共用同一档，档位存 HKCU 的 VolLevel。
// 实现方式是在内存里把 16bit PCM 采样按比例缩放出一份副本再交给 PlaySound，
// 不依赖系统音量。g_silent 只是「档位 0」的派生值，各处 Play* 的门控不用另改。
static int      g_meowVol     = 100;
static BYTE*    g_meowVolData = NULL;    // 缩放后的 WAV（音量=100 时为 NULL，直接播原数据）
static DWORD    g_meowVolSize = 0;
static bool     g_memWarnOn   = true;    // 内存告警气泡开关（关掉只是不弹气泡，降速保护照旧生效）
static bool     g_quietOn     = false;   // 夜间免打扰：开启后安静时段内不自动喵叫（主动点击/投喂照常出声）
static int      g_volLevel    = 2;       // 默认中等（满档 100% 太吵，尤其呼噜）
static BYTE*    g_purrVolData = NULL;    // 呼噜音量缩放副本（100% 时为 NULL，直接播原声）
static DWORD    g_purrVolSize = 0;
static int      g_quietFrom   = 23;      // 安静时段起点（小时，含）
static int      g_quietTo     = 7;       // 安静时段终点（小时，不含）
// 当前是否处于安静时段（起点 → 次日终点，跨零点）
static bool InQuietHours() {
    if (!g_quietOn) return false;
    SYSTEMTIME st; GetLocalTime(&st);
    int h = st.wHour;
    if (g_quietFrom == g_quietTo) return false;
    if (g_quietFrom < g_quietTo) return (h >= g_quietFrom && h < g_quietTo);
    return (h >= g_quietFrom || h < g_quietTo);
}

static struct { bool enabled=false; int hour=8, minute=0, mode=0, weekmask=0x1F; bool workday=true; int lastDate=0; int lastKey=0; } g_alarm;

static HWND g_homeWnd  = NULL;
static HWND g_alarmWnd = NULL;
static HWND g_calWnd   = NULL;
static HWND g_noteWnd  = NULL;
static HWND g_menuWnd  = NULL;
static HWND g_focusWnd = NULL;    // 专注模式设置面板
static HWND g_browserWnd = NULL;  // 大橘浏览器面板（外壳由本体画，内容区交给 browser.cpp）
static HWND g_brAddrEdit = NULL;  // 浏览器外壳地址栏真输入框（EDIT 子控件）
static WNDPROC g_brAddrOrig = nullptr; // 地址栏 EDIT 原窗口过程（子类化用）
static HWND g_brSearchEdit = NULL;      // 顶部工具栏右半：搜索引擎输入框
static WNDPROC g_brSearchOrig = nullptr;
static UINT g_brDpi = 96;         // 浏览器面板当前 DPI（PerMonitor，几何按此放大到物理像素）
static bool g_brCanBack = false;   // 后退可达性缓存（定时器用来判断是否需要重绘箭头）
static int  g_brWinHover = -1;     // 浏览器右上角三钮的悬停序号（0 关闭 / 1 最大化 / 2 最小化，-1 无）
static bool g_brLoading = false;   // 加载中缓存（刷新钮 ↔ 停止 × 切换时重绘）
static bool g_brCanFwd  = false;   // 前进可达性缓存
static DWORD g_brLastGo = 0;       // 上一次“地址栏打开”的时间（去抖用）
static DWORD g_brUserEdit = 0;     // 用户最近一次手动敲地址框的时间（800ms 回显不能覆盖刚打的字）
static bool g_browserMax = false;          // 浏览器面板是否最大化
static RECT g_browserPrevRect = {0,0,0,0}; // 最大化前的窗口矩形

// ---- 标签模型（单 controller：标签记录 url/标题/休眠态，切换时按记录导航）----
struct PetTab {
    std::wstring title = L"新建标签页";
    std::wstring url;          // 真实网址；空 = 新标签首页
    bool incognito = false;    // 无痕标签：起始页不显示最近访问，本标签的浏览不写历史
    bool sleeping = false;
    std::wstring sleepUrl;     // 休眠前保存的地址（唤醒时恢复）
    std::wstring sleepTitle;   // 休眠前保存的标题
};
static std::vector<PetTab> g_tabs;
static int g_curTab = -1;
static RECT BrToolBtn(int w, int idx);     // 工具条按钮矩形（前向声明）
static RECT BrWinBtnRect(int w, int idx);  // 右上角三个窗口钮矩形（前向声明）
static RECT BrNavBtnRect(int w, int idx);  // 地址栏左侧导航钮矩形（前向声明）
static RECT BrUrlRect(int w);              // 网址框（左半）
static RECT BrSearchRect(int w);           // 搜索框（右半）
static RECT BrStarRect(int w);             // 网址框左侧星标钮（收藏夹）
static RECT BrMoreBtn(int w);              // 最右「…」钮
static bool BrSceneBare();                 // 情景模式：是否为「无装饰」档（定义在浏览器几何段）
static int g_tabBarW;                      // 标签条可用宽度（渲染/命中共用，定义在后面）
static const int TAB_MAX = 20;             // 标签上限，防止无限开标签把内存和标签条拖垮
static bool g_favBarShown = false;         // 书签栏当前是否占位（决定网页区上边界）
static int  BrFavH();                      // 书签栏高度（0 = 不显示）；定义在后面
static RECT BrFavPillRect(int idx);        // 书签栏第 idx 个站点矩形；定义在后面
static HWND g_resWnd   = NULL;
static int g_hoverId = 0;        // 当前鼠标悬停的控件
enum class SheetKind { NONE, HOME, ALARM, CALENDAR, NOTEBOOK, MENU, RESOURCE, WEATHER, TODO, ANNIVERSARY, CLIPBOARD, STICKYHIST, AI, AIMODE, FOCUS, TOMATO, POCKET, OVERVIEW, BROWSER, SKIN, SKINNAME, SKNMENU, VOL, VOICE, MAIL, QUICKNOTE, MAILLIST, MAILVIEW };
static HFONT g_uiFont = NULL;

static std::map<HWND, Bitmap*>* g_panelBgMap = NULL;   // 每个面板存自己的毛玻璃静态背景
static Bitmap* GetPanelBg(HWND hw) {
    if (!g_panelBgMap) return NULL;
    auto it = g_panelBgMap->find(hw);
    return (it == g_panelBgMap->end()) ? NULL : it->second;
}
static void SetPanelBg(HWND hw, Bitmap* b) {
    if (!g_panelBgMap) g_panelBgMap = new std::map<HWND, Bitmap*>();
    Bitmap*& slot = (*g_panelBgMap)[hw];
    if (slot && slot != b) { delete slot; slot = NULL; }
    slot = b;
}
static void FreePanelBg(HWND hw) {
    if (!g_panelBgMap) return;
    auto it = g_panelBgMap->find(hw);
    if (it != g_panelBgMap->end()) { delete it->second; g_panelBgMap->erase(it); }
}
static int g_calYear = 0, g_calMonth = 0;   // 日历当前显示的年月（0 表示尚未初始化）
static int g_selDay = 0;                // 日历当前选中的日期（0=未选）
static std::wstring g_calNoteEdit;      // 日历选中日备注的编辑内容
static std::wstring g_noteText;         // 笔记本内容
static bool g_noteFocus = false;        // 笔记本文本区是否聚焦
static bool g_noteMax = false;          // 笔记本是否最大化
static RECT g_noteNormal = {0,0,0,0};   // 笔记本原始窗口尺寸（还原用）
static int  g_noteMaxW = 900, g_noteMaxH = 700;   // 最大化尺寸（工作区）

// ---------- 通用提醒气泡 ----------
static void LogEvent(const std::wstring& what);   // 锁屏期间提醒攒着要记日志（定义在托盘区）
static bool g_sessionLocked = false;              // 锁屏 / 挂起中（原定义移到此处，气泡要先判它）
// 非界面线程的提醒气泡：wParam=new std::wstring*，lParam=帧数。
// 定义位置放在气泡这边而不是 WM_APP 那一片（那边的 #define 在 500 行后，ShowBubble 在前，用不到）。
#define WM_APP_BUBBLE     (WM_APP + 26)
static std::wstring g_bubbleText;
static int g_bubbleT = 0;               // 气泡剩余显示帧（30ms/帧）
static int g_bubbleScale = 100;         // 气泡停留倍率（60=短 / 100=标准 / 150=长），启动时从注册表读
static void ShowBubble(const std::wstring& t, int frames) {
    // 停留时长三档统一在这里换算，调用处各处的"帧数"保持原义
    if (frames > 0 && g_bubbleScale != 100) {
        frames = (int)((long long)frames * g_bubbleScale / 100);
        if (frames < 1) frames = 1;
    }
    // 2026-12-02 稳定性加固：g_bubbleText 原本是个"谁都能写、界面线程在读"的裸 std::wstring。
    // TempThread / Translate / MailJob / MailTrans / UpdDl 这五条工作线程都直接调 ShowBubble，
    // 而赋值会先释放旧缓冲、再申请新缓冲；界面线程若正在 DrawBubble 里拿 c_str() 排版，
    // 读到的就是已释放的内存 —— 概率性 0xC0000005，或者堆块被踩坏后几十分钟才崩，极难定位。
    // 全库没有 mutex / atomic 护着它（只有 21 处 Interlocked 管 LONG 标志）。
    // 所以改成：非界面线程只投递，字符串在界面线程里落地。168 个调用点不用动。
    DWORD uiTid = (g_hwnd && IsWindow(g_hwnd)) ? GetWindowThreadProcessId(g_hwnd, NULL) : 0;
    if (!uiTid || GetCurrentThreadId() == uiTid) {      // 界面线程（或窗口还没建）：就地写
        g_bubbleText = t; g_bubbleT = frames;
        return;
    }
    std::wstring* heap = new std::wstring(t);
    if (!PostMessageW(g_hwnd, WM_APP_BUBBLE, (WPARAM)heap, (LPARAM)frames)) {
        // 投不过去（窗口正在销毁）：此时不会再有绘制线程读它，直接写也算安全
        delete heap;
        g_bubbleText = t; g_bubbleT = frames;
    }
}

// 面板内的「检查更新」状态（2026-12-01）。
// 起因：检查结果原来只走 ShowBubble，而气泡画在桌宠那块 160px 见方的小窗上；
// 「大橘的家」是独立的 WS_EX_TOPMOST 窗口，贴满工作区时整块压在桌宠窗上面，
// 于是面板里点「检查更新」的所有反馈（正在查 / 已是最新 / 连不上）一条都看不见，
// 现象就是「点了没反应」。所以状态先写在这，由面板自己画出来，气泡只当桌面上的补充。
static std::wstring g_updStatus;                       // 空 = 没查过，无可说
// 面板控件表是按「尺寸+最大化态」缓存的（HomeControls），只改状态字符串不会触发重建，
// 会停在开工那一刻的旧文案（实测：检查跑完、event.log 有记录，面板上的字却没变）。
// 所以状态一改就把这个版本号 +1，让缓存作废、控件重排一次。
static int g_updStatusRev = 0;
static void UpdSetStatus(const std::wstring& s);       // 定义在更新模块里（要能顺带重画面板）

// 重要提醒的系统级兜底。自绘气泡只在桌宠可见时有用（专注模式收缩、桌面被遮挡、
// 或大橘被隐藏时看不到），所以关键提醒再走一条托盘气泡（NIF_INFO），实现在托盘区（TrayAdd 之后）。
static void BalloonNotify(const std::wstring& title, const std::wstring& text);
// 锁屏 / 挂起期间到点的提醒，用户根本看不见。
// 这里不丢掉，先攒进 g_heldReminders，解锁时统一补一条汇总气泡 + 一条托盘通知。
static std::vector<std::wstring> g_heldReminders;
// 全屏跑游戏 / 看视频 / 放 PPT 时，自绘气泡被盖住、
// 托盘横幅也被全屏窗口遮住，提醒等于没响。判据：前台窗口矩形覆盖所在显示器 95% 以上，
// 且不是桌面/任务栏这类本来就满屏的窗口。全屏时同样攒进 g_heldReminders，退出全屏后补发。
static bool IsFullscreenForeground() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    wchar_t cls[64] = { 0 };
    GetClassNameW(fg, cls, 64);
    if (!lstrcmpiW(cls, L"Progman") || !lstrcmpiW(cls, L"WorkerW") ||
        !lstrcmpiW(cls, L"Shell_TrayWnd")) return false;
    if (GetWindowLongW(fg, GWL_STYLE) & WS_CHILD) return false;
    RECT wr; if (!GetWindowRect(fg, &wr)) return false;
    HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi; mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) return false;
    const RECT& m = mi.rcMonitor;
    long long w = (long long)wr.right - wr.left, h = (long long)wr.bottom - wr.top;
    long long mw = (long long)m.right - m.left, mh = (long long)m.bottom - m.top;
    if (mw <= 0 || mh <= 0) return false;
    return w * 100 >= mw * 95 && h * 100 >= mh * 95;
}
static void ShowBubbleImportant(const std::wstring& t, int frames, const std::wstring& title) {
    if (g_sessionLocked || IsFullscreenForeground()) {
        if (g_heldReminders.size() < 20) g_heldReminders.push_back(title + L"：" + t);
        LogEvent(std::wstring(L"hold: 锁屏/全屏期间提醒先攒着 ") + title);
        return;
    }
    ShowBubble(t, frames);
    BalloonNotify(title, t);
}
// 解锁 / 唤醒后调用：把攒下的提醒合成一条
static void FlushHeldReminders() {
    if (g_heldReminders.empty()) return;
    std::wstring all;
    for (size_t i = 0; i < g_heldReminders.size(); i++) { if (i) all += L" ｜ "; all += g_heldReminders[i]; }
    g_heldReminders.clear();
    if (all.size() > 300) all = all.substr(0, 300) + L"…";
    ShowBubble(all, 300);
    BalloonNotify(L"大橘补提醒", all);
    LogEvent(L"hold: 解锁后补发提醒");
}

// ---------- 每日问候 / 心情 / 告警 / 节日祝福 ----------
static bool     g_greetDone = false;    // 启动问候只做一次
static int      g_moodT = 2000;         // 随机心情气泡倒计时（帧）
static int      g_warnCpuT = 0;         // CPU 高温告警冷却（秒）
static int      g_warnMemT = 0;         // 内存告警冷却（秒）
static int      g_battCheckT = 0;       // 低电量检查节流（秒）
static int      g_battWarnT = 0;        // 低电量提示冷却（秒）
static int      g_festivalDelay = 0;    // 节日祝福延迟帧（避开问候气泡）
static std::wstring g_festivalMsg;      // 待显示的节日祝福
static int GetFeedCount();              // 前向声明（好感度计数，实现在设置区）
static void FeedGained();               // 投喂成功：好感+1 + 概率爱心气泡
static const wchar_t* AffectionLevel(int n);   // 好感度关系档文字
static int AffectionTier(int n);               // 关系档序号（0..5），用于判断"晋升"
static std::wstring AffectionText();    // 大橘菜单「好感度」格的文字
static void ShowAffection();            // 点「好感度」：气泡给出数值与关系档
static int AffUnlockCount();            // 按 20 点一档算已解锁条数
static void AffectionUnlockCheck(int n);// 跨阈值时一次性提示 + 写日志
static ULONGLONG g_lastFeedTick = 0;    // 上次加分投喂的时刻（投喂冷却）
#define FEED_COOL_MS 30000ULL           // 两次加分投喂至少间隔 30 秒，防连点刷满好感
static bool     g_silent = false;       // 全局静音（所有喵声/播报静音，气泡照常）
static bool     g_sitRemind = false;    // 久坐提醒开关（默认关）
static int      g_sitRemindT = 0;       // 久坐提醒秒计数
static bool     g_waterRemind = false;  // 喝水提醒开关（默认开）
static int      g_waterRemindT = 0;     // 喝水提醒秒计数
// 休眠 / 锁屏感知。合盖休眠或锁屏时人不在电脑前，久坐与喝水不该继续累加，
// 否则一觉醒来就立刻弹「坐太久啦」「该喝水啦」。由 WM_POWERBROADCAST 与 WM_WTSSESSION_CHANGE 维护。
// （g_sessionLocked 本身因气泡函数要先判它，定义已上移到「通用提醒气泡」之前）
static ULONGLONG g_lastWakeTick = 0;    // 最近一次唤醒/解锁时刻（GetTickCount64），用于气泡文案
// ---------- 人不在电脑前判定（GetLastInputInfo） ----------
// 缺口表第 6 行。原状：不管你在不在，久坐/喝水到点就对空气喵；关机或休眠错过了闹钟时刻，
// 开机后那分钟早过了，等于永久丢掉。现在补两件事——人不在就把提醒攒着、回来补一句；
// 闹钟错过就补响一次并标明「补」，不连环响。
static DWORD g_idleMinute = 0;          // 最近一次算出的空闲分钟数
static bool  g_away = false;            // 当前判定为「人不在电脑前」
static bool  g_missedSit = false;       // 人不在期间到点的久坐提醒，攒着等回来补
static bool  g_missedWater = false;
static bool  g_alarmCatchUpChecked = false;   // 每次启动只做一次闹钟补响判定
static DWORD UserIdleMinutes() {
    LASTINPUTINFO li = {};
    li.cbSize = sizeof(LASTINPUTINFO);
    if (!GetLastInputInfo(&li)) return 0;
    DWORD ms = GetTickCount() - li.dwTime;   // 无符号相减，49.7 天回绕也成立
    return ms / 60000;
}

// ---------- 资源看护：采样状态 ----------
static int      g_resTick = 0;          // 秒计数（30ms 定时器）
static double   g_cpuPct = 0;
static double   g_memPct = 0;
static double   g_cFreePct = 100;
static bool     g_hotKeyOn = true;     // 全局热键开关（Ctrl+Alt+D 呼出菜单 / Ctrl+Alt+Space 停止走动）
static double   g_cFreeGB = 0;
static double   g_totalGB = 0;
static ULONGLONG g_cWarnLast = 0;       // C盘提醒上次时间（毫秒）
static FILETIME g_prevIdle = {0}, g_prevKernel = {0}, g_prevUser = {0};
static bool     g_cpuInit = false;
static std::wstring g_npuName;          // 检测到的 NPU 名称（空=未检测到）
// 启动参数与「延后到消息循环之后再做」的一次性动作
static std::wstring g_bootFeedPath;
static bool g_bootCrashTest = false;
static bool g_bootGuide = false;           // 首启引导：wWinMain 里算好，延期段再弹
static bool g_selfHomeTest = false;        // --home-test：开大面板停留几秒后自动退出
static bool g_selfUpdUi = false;           // --upd-ui：配合 --home-test，让程序自己走一遍「检查更新」
static bool g_selfLeakTest = false;        // --leak-test：反复开关大面板 50 次，采样 WS/GDI/USER/句柄
static volatile LONG g_leakSteps = 0;      // 已完成的开关次数（线程等界面线程做完再下一步）
static std::wstring g_leakOut;             // 曲线文本，跑完一次性落盘
static bool g_bootBrowse = false;      // --browse 首次启动直接开浏览器面板
static int  g_bootScene = -1;          // --scene N 首次启动即进入该情景模式（-1=按注册表记忆）
static bool g_bootDeferDone = false;
// GPU：按适配器（LUID）分别统计，每块显卡一行
// 修正（2026-11-10）：本机 DXGI 会把同一块 Intel 核显枚举出多个 LUID（面板上出现 3 行
// 一模一样的「Intel 核显」）。同名适配器合并成一行，多个 LUID 的占用率累加进这一行。
struct GpuRow { unsigned long long luidKey; std::wstring name; double pct; std::vector<unsigned long long> luids; };
static std::vector<GpuRow> g_gpuRows;
// PDH 动态加载（GPU Engine 实例 = pid_xxxx_luid_H_L_phys_N_eng_M_engtype_X）
static HMODULE  g_pdh = NULL;
static HANDLE   g_pdhQuery = NULL;
struct PdhFmtVal { LONG CStatus; double doubleValue; };
static LONG (WINAPI *fnPdhOpenQuery)(LPCWSTR, DWORD_PTR, HANDLE*) = NULL;
static LONG (WINAPI *fnPdhAddEnglishCounter)(HANDLE, LPCWSTR, DWORD_PTR, HANDLE*) = NULL;
static LONG (WINAPI *fnPdhCollect)(HANDLE) = NULL;
static LONG (WINAPI *fnPdhGetFmt)(HANDLE, DWORD, LONG*, PdhFmtVal*) = NULL;
static LONG (WINAPI *fnPdhExpand)(LPCWSTR, LPCWSTR, LPWSTR, LPDWORD, DWORD) = NULL;   // PdhExpandWildCardPathW
// PdhExpandWildCardPathW 对 "\GPU Engine(*)" 在本机（Win10 19045）返回 0 个实例，
// 导致 GPU 占用恒 0%。改用 PdhEnumObjectItemsW 枚举实例名，再逐个挂计数器（实测 179 个实例）。
typedef LONG (WINAPI *PFN_PDH_ENUM_ITEMS)(LPCWSTR, LPCWSTR, LPCWSTR, LPWSTR, LPDWORD, LPWSTR, LPDWORD, DWORD, DWORD);
static PFN_PDH_ENUM_ITEMS fnPdhEnumItems = NULL;   // PdhEnumObjectItemsW
static LONG (WINAPI *fnPdhRemoveCounter)(HANDLE) = NULL;
static std::vector<HANDLE> g_gpuCounters;             // 每个引擎实例一个计数器
static std::vector<unsigned long long> g_gpuCounterLuid;  // 与计数器一一对应的 LUID
static std::vector<std::wstring> g_gpuInstCache;      // 上次重建时的实例名快照
static bool   g_gpuJustRebuilt = false;               // 本帧刚重建 → 跳过输出，避免闪 0%
static bool   g_gpuReady = false;

// ---------- 天气预报 ----------
#define WM_APP_WEATHER (WM_APP + 1)
// 天气后台线程 → 主线程的数据包。
// 原实现里 WeatherThreadProc / WeatherBarThreadProc 直接给 g_wthDesc / g_barTemp 这类
// 全局 std::wstring 赋值，而 UI 线程同一时刻正在 DrawString 读它们。wstring 赋值要
// 释放旧缓冲再分配新缓冲，两个线程撞上就会把堆块踩坏——随后在任意内存操作处爆发，
// 历史崩溃日志里 ntdll.dll RVA 0x649E6 / RtlWaitOnAddress 的写越界就是这么来的。
// 现在线程只构造数据包、由 PostMessage 交给主线程，全局量只由 UI 线程写。
struct WthPack {
    std::wstring desc, temp, feels, hum, wind, windLv, rain, uv, pres, sunR, sunS, moon, time;
    std::wstring summary;   // 气泡文本
};
struct BarPack {
    // 小条这次请求同时把面板要的全部字段带回来。
    // 病因不是「两边数据源不同」那么简单——改成同一个 URL 之后仍然会差 1℃：
    // open-meteo 的 current 是按「请求时刻」插值算出来的，两次请求相隔几分钟就会差一点。
    // 所以真正要统一的是「一次请求、一份快照」，两个界面都渲染这份快照。
    std::wstring temp, hum, uv, desc;
    std::wstring panelTemp, uvPanel;   // 面板用的带符号/带等级写法，同样出自这一次响应
    std::wstring feels, wind, windLv, rain, pres, sunR, sunS, moon, time, summary;
    // 24 小时温度折线。times 存 "yyyy-mm-ddThh:mm" 的整点小时序列，temps 与之等长；
    // null 值用 INT_MIN 标记，绘制时跳过。
    std::vector<int> hourOfDay, temps;
};
#define WM_APP_WTHPACK   (WM_APP + 8)   // lParam = new WthPack*
#define WM_APP_BARPACK   (WM_APP + 9)   // lParam = new BarPack*
static std::wstring g_weatherText;      // 最近一次获取的今日天气（气泡文本）
static std::wstring g_wthDesc, g_wthTemp, g_wthFeels, g_wthHum, g_wthWind, g_wthWindLv,
                   g_wthRain, g_wthUV, g_wthPres, g_wthSunR, g_wthSunS, g_wthMoon, g_wthTime;  // 天气面板字段
static HWND g_weatherWnd = NULL;        // 天气面板窗口
static volatile LONG g_wthFetching = 0;     // 天气抓取线程防重入
static ULONG_PTR g_wthFailAt = 0;           // 上次失败时刻（60 秒后自动重取）
static bool g_wthFailNotified = false;      // 失败提示只弹一次，不反复打扰
static int g_weatherLastHour = -1;      // 上次播报的小时（-1=首次立即播报）

// ---------- 常驻天气小条（Open-Meteo，右下角） ----------
#define WM_APP_WEATHERBAR (WM_APP + 2)
#define WM_APP_TRANSLATE  (WM_APP + 3)   // 笔记本翻译完成（lParam=new std::wstring）
#define WM_APP_MENU       (WM_APP + 4)   // 已有实例收到后弹出大橘右键菜单（--menu 快捷方式）
#define WM_APP_TRAY       (WM_APP + 5)   // 托盘图标回调（lParam = 鼠标消息，如 WM_RBUTTONUP）
#define WM_APP_QUIT       (WM_APP + 6)   // 面板里点"退出"→ 交给主窗口统一收尾，保证彻底停止
#define WM_APP_CLIP       (WM_APP + 7)   // 已有实例收到后弹出剪贴板历史（--clip 快捷方式）
#define WM_APP_SUMMARY    (WM_APP + 14)  // 已有实例收到后直接生成今日小结（--summary）
#define WM_APP_POCKET     (WM_APP + 15)  // 已有实例收到后打开大橘口袋（--pocket）
#define WM_APP_OVERVIEW   (WM_APP + 16)  // 已有实例收到后打开今日总览（--overview）
#define WM_APP_BROWSE     (WM_APP + 17)  // 已有实例收到后打开大橘浏览器（--browse）
#define WM_APP_NPU        (WM_APP + 11)  // NPU 探测线程结果（lParam=new std::wstring）
#define WM_APP_BOOTDEFER  (WM_APP + 12)  // 消息循环起来之后再做的启动项
#define WM_APP_VISHEAL    (WM_APP + 13)  // 主窗被面板 SW_HIDE 后无人恢复时，由自检兜底显示
#define WM_APP_MAILJOB    (WM_APP + 20)  // 邮件后台任务完成（lParam = new MailJob*，界面线程回收）
#define WM_APP_MAILTRANS  (WM_APP + 21)  // 邮件翻译完成（wParam=1 成功 / 0 失败，lParam=new std::wstring）
#define WM_APP_LEAK       (WM_APP + 27)  // 自检：开关一次大面板并采样资源（--leak-test）
#define WM_APP_UPDATE     (WM_APP + 22)  // 在线更新：检查结果回到界面线程（lParam: 0=自动 1=手动触发）
#define WM_APP_UPDDONE    (WM_APP + 23)  // 在线更新：exe 下载+校验完成（wParam: 1=成功 0=失败）
#define WM_APP_GUIDE      (WM_APP + 24)  // 首启引导：等主窗起来后再弹卡片
#define WM_APP_UPDUI      (WM_APP + 25)  // 自检用：面板开好后由程序自己点一次「检查更新」（--upd-ui）
static HWND g_weatherBar = NULL;        // 天气小条窗口
static std::wstring g_barTemp, g_barHum, g_barUV, g_barDesc;   // 小条数据
static std::vector<int> g_barHours, g_barTemps;                // 24 小时折线（整点小时 + 温度）
static unsigned long long g_barLast = 0;   // 上次拉取时刻（2026-11-10 由 DWORD 改 64 位：DWORD 在 uptime 49.7 天后回绕，会误判成"该刷新了"）
static volatile LONG g_barFetching = 0;    // 在飞标记：全程序只允许一条天气请求同时存在（面板与小条共用这一条）
static bool g_weatherBarOn = true;      // 开关（默认开）

// ---------- 桌面便签（可编辑，右下角） ----------
static HWND g_stickyWnd = NULL;         // 便签窗口
static std::wstring g_stickyText;       // 便签文本（自绘，完全程序管理）
static int  g_stickyFontPx = 14;        // 便签字号（Ctrl+滚轮调节，12~24）
static bool g_memGuardLow = false;      // 内存吃紧时已切到低帧率省电模式
static int  g_memLogT = 0;              // 自身资源采样计数（每 300 秒落一行 data\mem.log）
static ULONGLONG g_memGuardLast = 0;    // 上次内存告警时间（限流）

static bool g_stickyOn = true;          // 开关（默认开）
static bool g_stickyHover = false;      // 鼠标是否悬停叉号（hover 变红反馈）
static int  g_stickyX = -1, g_stickyY = -1;  // 位置（-1=默认右下）
static bool g_stickyFocus = false;      // 便签是否有焦点（绘制光标）

// ---------- 番茄钟 ----------
static bool g_pomoActive = false;
static ULONGLONG g_pomoEnd = 0;          // 单位改为「绝对秒」（time(NULL)），合盖休眠不丢
static void SaveTomatoState();   // 持久化到 data\tomato.dat（实现在 ReadUtf8File 之后）
static void LoadTomatoState();
// 番茄钟升级：档位、绑定的待办、今日累计
static int  g_pomoMinutes = 25;          // 档位：25 / 45 / 60
static ULONGLONG g_pomoStart = 0;        // 本轮开始时刻（算实际专注分钟）
static std::wstring g_pomoBind;          // 绑定的待办正文（空=不绑定）；存正文不存下标，列表变化也不会指错
static int  g_pomoTodayMin = 0;          // 今日累计专注分钟
static int  g_pomoTodayDate = 0;         // 累计归属日期 yyyymmdd（跨天自动清零）
static HWND g_pomoWnd = NULL;
static HWND g_overviewWnd = NULL;        // 今日总览面板
static const wchar_t* kAppVerStr = L"Daju_1";   // 面板左下角/菜单/备份包共用。对外只显示这个，
                                                 // Build 号一律不露（Build 30 只在代码库与本文件里查）
static const wchar_t* kBuildTag = L"build30 · 261204-2";  // 内部 build 代号（2026-12-03 当天第 1 次改版，小更新只加 seq 不升 build），
                                                          // 只写进日志/备份清单，界面不显示
// 在线更新用：build 是整数大版本号（与 kBuildTag 的 30 对应，升版时两处一起改），
// seq 是当天第几次改版。比较版本只比这两个，绝不用 exe 哈希——MinGW 链接写时间戳，
// 同源码重编哈希就变，用哈希判断会天天提示更新（2026-11-29 已踩过一次）。
static const int kAppBuild = 30;
static const wchar_t* kAppSeq = L"261204-2";
static ULONGLONG g_pomoLastSec = (ULONGLONG)-1;   // 面板倒计时按秒重绘的节流标记
static void SavePomoCfg();
static void LoadPomoCfg();

// ---------- CPU 温度（WMI ACPI 热区，0.1K） ----------
// 改为独立线程采样。原因见 TempThreadProc 上方注释。
static volatile LONG g_cpuTempC = -1;        // -1 = 未读到（跨线程读写，用 LONG 保证原子）
static HANDLE g_tempThread = NULL;
static HANDLE g_tempQuit   = NULL;
static DWORD WINAPI TempThreadProc(LPVOID);

// ---------- 网速（GetIfTable 字节计数差分） ----------
static double   g_netDownKB = 0, g_netUpKB = 0;
static ULONGLONG g_netLastIn = 0, g_netLastOut = 0, g_netLastTick = 0;
static void SampleNet();

// ---------- 待办与日程提醒 ----------
static std::vector<std::wstring> g_todoItems;    // 原始行：yyyyMMddHHmm|周期|内容
static int g_todoHour = 9, g_todoMin = 0;
static std::wstring g_todoText;                  // 正在编辑的新待办内容
static int g_todoRepeat = 0;                     // 0=一次性 1=每日 2=每周 3=工作日
static int g_todoSel = -1;                       // 列表选中的索引
static int g_todoPage = 0;                       // 待办列表当前页（每页 7 行）
static const int TODO_PAGE_ROWS = 6;   // 列表区高 108px，18px 行高只放得下 6 行
static HWND g_todoWnd = NULL;
static bool g_todoMiniOn = false;   // 待办迷你浮窗开关
static void LoadTodo();
static void SaveTodo();
static void TodoMiniRefresh();
static void CrashSetInt(const wchar_t* name, int value);
static int  CrashGetInt(const wchar_t* name, int def);
static void CheckTodo();
static bool SpeakSay(const std::wstring& text, bool force);   // 人声播报（定义在 TTS 模块）
static void SaveStickyText();
static void CreateQuickNoteSheet();
// 邮件列表窗 / 读信窗 / 网页跳转设置
static void CreateMailListSheet();
static void CreateMailViewSheet();
static void MailListRefresh(bool manual);
static void MailBodyLoad(int idx);
static bool MailSpamJudge(const std::wstring& from, const std::wstring& subj, const std::wstring& body);
static std::wstring MailAccLabel(int acc);
static std::wstring MailAccBackupLabel();
static bool MailAccRestore();
static void MailAccBackup(int acc);
static void MailLoad();
static void OpenWebUrl(const std::wstring& url);
static void CreateBrowserSheetPanel();

// ---------- 生日/纪念日提醒 ----------
static std::vector<std::wstring> g_annivItems;    // 原始行：名称|MMDD
static std::wstring g_annivMMDD;                  // 正在编辑的日期（MMDD）
static std::wstring g_annivText;                  // 正在编辑的名称
static int g_annivSel = -1;                       // 列表选中索引
static int g_annivPage = 0;                       // 纪念日列表当前页（每页 8 行）
static const int ANNIV_PAGE_ROWS = 8;
static int g_lastAnnivCheck = -1;                 // 上次检查的日期（YYYYMMDD，防同天重复）
static HWND g_annivWnd = NULL;

// ---------- 剪贴板历史 ----------
#define CLIP_MAX 20
#define CLIP_LINE_MAX 4096   // 单条剪贴板文本长度上限（字符），超长截断防止超大文本占用内存/渲染卡顿
#define CLIP_KEEP_DAYS 3     // 历史按天过期，只留最近 3 天（收藏不删）
static std::wstring g_clip[CLIP_MAX];
static std::wstring g_clipDay[CLIP_MAX];   // 每条入库日期 yyyymmdd（旁路文件 clip_day.dat）
static int g_clipCount = 0;
static int g_clipSkipCnt = 0;              // 今天被敏感规则拦下的条数（面板上给个可见痕迹）
static int g_clipSel = -1;
static HWND g_clipWnd = NULL;
static int g_clipCopiedRow = -1;              // 刚点过的小条（显示「已复制」，存的是真实历史下标）
static DWORD g_clipCopiedTick = 0;
static int g_clipPage = 0;                    // 当前页（0 基，每页 IDC_CLIP_ROWMAX 条）
// 剪贴板升级：收藏（存储用 \x01 前缀，旧数据无前缀按普通处理）+ 关键词搜索 + 粘贴回前台窗口
static std::wstring g_clipSearch;             // 搜索关键词（空=不过滤）
static int g_clipLastSel = -1;                // 最近点过的真实下标（收藏/粘贴作用于它）
static int g_clipRowIdx = -1;                 // 双击判定用（上一次点的是哪条、什么时候）
static DWORD g_clipRowTick = 0;
static HWND g_clipPrevWnd = NULL;             // 打开面板前的前台窗口（粘贴目标）
static HWND g_stickyHistWnd = NULL;

// ---------- 剪贴板图片（build29.4） ----------
// 关键决策：clip.dat / clip_day.dat 的格式一行不改，图片走独立索引 + 独立文件，
// 这样既没有迁移风险，也不需要给旧数据补字段。
#define CLIP_IMG_MAX       20
#define CLIP_IMG_BYTES_MAX 12582912LL      // 单张 12 MB
#define CLIP_IMG_PIX_MAX   80000000LL      // 单张 8000 万像素
#define CLIP_IMG_TOTAL     31457280LL      // 原图 + 缩略图总占用 30 MB
#define CLIP_THUMB         96              // 缩略图长边（px）
struct ClipImgRec {
    bool fav = false;              // 收藏（存储 1/0）
    std::wstring day;              // yyyymmdd
    std::wstring file;             // 只存文件名，路径由 ClipImgDir() 拼
    int w = 0, h = 0;
    long long bytes = 0;           // 原图字节数（面板上标注体积）
    std::wstring src;              // 来源程序名
};
static std::vector<ClipImgRec> g_clipImg;
static int g_clipImgSkip = 0;      // 今天被体积/像素上限拦下的张大数（面板可见）
static int g_clipImgSel = -1;      // 图片页最近点过的下标
static int g_clipImgCopiedRow = -1;
static DWORD g_clipImgCopiedTick = 0;
static DWORD g_clipSelfUntil = 0;   // 面板自己写剪贴板的抑制窗口（防止把自己的记录又记一遍）
static int g_clipTab = 0;          // 0=文字 1=图片
static bool g_clipImgOn = true;    // 「记图片」开关（HKCU\Software\DajuPet ClipImgOn）
static std::map<std::wstring, Gdiplus::Bitmap*> g_thumbCache;   // 文件名 → 缩略图（只读小图，不解码原图）
static void LoadClipImg();

// ---------- AI 对话（build17） ----------
static AiConfig   g_aiCfg;                 // 当前配置（打开面板时从注册表载入，可编辑）
static HWND       g_aiWnd = NULL;          // AI 面板窗口
static HWND       g_aiModeWnd = NULL;      // AI 通道选择小面板（云端 / 本地）
static std::wstring g_aiInput;             // 对话输入框内容
static std::wstring g_aiReply;             // 对话记录（含多行回复，直接绘制）
static bool       g_aiBusy = false;        // 后台请求进行中（防重复发送）
static std::wstring g_aiStatus;            // 本地 AI 探测状态提示（面板顶部显示）
static bool       g_aiStatusOk = false;    // 探测成功为 true（绿），失败为 false（橙）
static bool       g_aiDetecting = false;   // 探测进行中
// 云端账户余额不足时不再把请求发出去 —— DeepSeek 欠费一律回 402，
// 发出去只会多一条注定失败的报错，不如在本地就拦下并说清原因。
static bool       g_aiBalBlocked = false;  // 余额查询结果：账户不可用（欠费）
static std::wstring g_aiBalMsg;            // 服务端给出的原因原话（已截断）
static ULONGLONG  g_aiBalCheckedAt = 0;    // 上次核对余额的 tick，点发送时按它节流重查
static bool AiRecheckBalanceSoon();        // 前置声明：被拦下时顺手再核一次余额（返回是否真的发起了查询）
// 点「大橘 AI」先选通道。-1 未指定（沿用配置判断）；0 本地；1 云端。
static int        g_aiForceMode = -1;
static bool AiModeIsCloud() {
    return g_aiForceMode >= 0 ? (g_aiForceMode == 1) : BrowserAiIsCloud();
}
// 发送按钮是不是该置灰 —— 云端接口、Key 已填，但余额查下来不可用
static bool AiSendDisabled() {
    return AiModeIsCloud() && g_aiBalBlocked && !g_aiCfg.apiKey.empty();
}
static bool       g_aiReady = false;       // 本地AI配置已就绪（true=打开直达对话页）
static int        g_aiState = 0;           // 0=配置页  1=对话页
static std::vector<std::wstring> g_aiAttach;   // 对话页已选附件路径（图片/Word/Excel/文字）
#define AI_MSG_WM  WM_APP + 101            // AI 后台线程完成通知

// ---------- 农历 / 节气 / 节假日 ----------
static void SolarToLunar(int sy, int sm, int sd, int& ly, int& lm, int& ld, bool& leap);
static int  SolarTermDay(int year, int idx);    // idx 0..23，返回当月日期
static int  LunarDayLabel(int ld, wchar_t* out, int cap);   // 农历日中文（初一…三十）

// ---------- 加固：飞行记录仪（崩溃前最后在跑什么） ----------
// 现状证据：crash_20261107_103023 那份日志里只有异常码/模块/偏移，20 层调用栈一行都没写出来
// （CaptureStackBackTrace 在异常上下文返回 0），minidump 又是 0 字节 —— 崩溃后没有任何可用证据。
// 这里加一个零分配、零锁的环形缓冲：只有一次 InterlockedIncrement + 一次数组写，
// 任何线程都能安全调用；崩溃时把最近 32 个相位号写进文本日志，至少能圈定是
// 绘制 / 天气 / WMI / 剪贴板 / AI 哪一路把堆踩坏的。
enum TracePhaseId {
    PH_BOOT = 1, PH_TICK, PH_REDRAW, PH_SHEET_PAINT, PH_BAR_PAINT, PH_WMI,
    PH_HTTP, PH_WTH_APPLY, PH_BAR_APPLY, PH_CLIP, PH_AI_THREAD, PH_AI_APPLY,
    PH_TRANSLATE, PH_BACKUP, PH_CRASH, PH_SOUND, PH_MENU, PH_FOCUS, PH_STICKY
}

;
static volatile LONG g_phaseRing[32] = {0};
static volatile LONG g_phaseSeq = 0;
static void TracePhase(LONG ph) {
    LONG i = InterlockedIncrement(&g_phaseSeq);
    g_phaseRing[i & 31] = ph;
}
static const wchar_t* PhaseName(LONG ph) {
    switch (ph) {
        case PH_BOOT: return L"boot";
        case PH_TICK: return L"tick";
        case PH_REDRAW: return L"redraw";
        case PH_SHEET_PAINT: return L"sheet_paint";
        case PH_BAR_PAINT: return L"bar_paint";
        case PH_WMI: return L"wmi_temp";
        case PH_HTTP: return L"http";
        case PH_WTH_APPLY: return L"weather_apply";
        case PH_BAR_APPLY: return L"bar_apply";
        case PH_CLIP: return L"clipboard";
        case PH_AI_THREAD: return L"ai_thread";
        case PH_AI_APPLY: return L"ai_apply";
        case PH_TRANSLATE: return L"translate";
        case PH_BACKUP: return L"backup";
        case PH_CRASH: return L"crash";
        case PH_SOUND: return L"sound";
        case PH_MENU: return L"menu";
        case PH_FOCUS: return L"focus";
        case PH_STICKY: return L"sticky";
        default: return L"-";
    }
}

// ---------- 资源加载 ----------
static Bitmap* LoadPngResource(int id) {
    HRSRC hr = FindResource(NULL, MAKEINTRESOURCE(id), RT_RCDATA);
    if (!hr) return NULL;
    HGLOBAL hg = LoadResource(NULL, hr);
    if (!hg) return NULL;
    void* data = LockResource(hg);
    DWORD size = SizeofResource(NULL, hr);
    if (!data || !size) return NULL;
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!mem) return NULL;
    void* pmem = GlobalLock(mem);
    if (!pmem) { GlobalFree(mem); return NULL; }
    memcpy(pmem, data, size);
    GlobalUnlock(mem);
    // 修复（长期崩溃的根因之一）：原来用 CreateStreamOnHGlobal(mem, TRUE)+Release 之后
    // 又 GlobalFree(mem)，等于每张素材释放两次（启动 11 次连调 = 堆从第一秒就被写脏）。
    // 再修正：GDI+ 的 FromStream 是懒解码，Bitmap 会保留对 IStream 的引用，
    // 所以"Release 流 + 立刻 GlobalFree"必然 use-after-free。正确做法是让流接管这块内存
    // （TRUE），先 Clone 成一份独立位图（像素已经落到新对象里），再删原图、最后 Release 流
    // 让 COM 释放那块 HGLOBAL —— 全程只释放一次，且不再有悬空引用。
    IStream* st = NULL;
    if (CreateStreamOnHGlobal(mem, TRUE, &st) != S_OK) { GlobalFree(mem); return NULL; }   // TRUE：流接管
    Bitmap* bmp = Bitmap::FromStream(st);
    if (!bmp) { st->Release(); return NULL; }        // Release 会顺手释放 mem
    Bitmap* flat = bmp->Clone(0, 0, (int)bmp->GetWidth(), (int)bmp->GetHeight(), PixelFormat32bppPARGB);
    delete bmp;
    st->Release();
    return flat;
}

static bool LoadAllAssets() {
    g_idle0  = LoadPngResource(IDR_IDLE0);
    g_idle1  = LoadPngResource(IDR_IDLE1);
    g_happy  = LoadPngResource(IDR_HAPPY);
    g_walk[0]= LoadPngResource(IDR_WALK0);
    g_walk[1]= LoadPngResource(IDR_WALK1);
    g_walk[2]= LoadPngResource(IDR_WALK2);
    g_walk[3]= LoadPngResource(IDR_WALK3);
    g_squat[0]= LoadPngResource(IDR_SQUAT0);
    g_squat[1]= LoadPngResource(IDR_SQUAT1);
    g_squat[2]= LoadPngResource(IDR_SQUAT2);
    g_pet0   = LoadPngResource(IDR_PET0);      // 抚摸反应帧，缺失也不阻塞启动
    g_pet1   = LoadPngResource(IDR_PET1);
    g_pet2   = LoadPngResource(IDR_PET2);      // 拖拽悬挂帧
    return g_idle0 && g_idle1 && g_happy
        && g_walk[0] && g_walk[1] && g_walk[2] && g_walk[3]
        && g_squat[0] && g_squat[1] && g_squat[2];
}

static bool LoadMeow() {
    HRSRC hr = FindResource(NULL, MAKEINTRESOURCE(IDR_MEOW), RT_RCDATA);
    if (!hr) return false;
    HGLOBAL hg = LoadResource(NULL, hr);
    if (!hg) return false;
    void* data = LockResource(hg);
    DWORD size = SizeofResource(NULL, hr);
    g_meow = new BYTE[size];
    memcpy(g_meow, data, size);
    g_meowSize = size;
    return true;
}

// 呼噜音效（3.2 抚摸反应用）。和喵叫一样走内存播放，不改音量副本——
// 呼噜音量本身在合成时已经压得比较轻，再缩放会直接听不见。
static bool LoadPurr() {
    HRSRC hr = FindResource(NULL, MAKEINTRESOURCE(IDR_PURR), RT_RCDATA);
    if (!hr) return false;
    HGLOBAL hg = LoadResource(NULL, hr);
    if (!hg) return false;
    void* data = LockResource(hg);
    DWORD size = SizeofResource(NULL, hr);
    if (!data || !size) return false;
    g_purr = new BYTE[size];
    memcpy(g_purr, data, size);
    g_purrSize = size;
    return true;
}

// ============================================================
// 大橘皮肤（皮肤包）
//  · 一个皮肤 = data\skins\<名字>\ 目录：skin.ini（可选，name=显示名作者）
//      必需帧 idle0/idle1/happy/walk0..3/squat0..2（缺 pet0..2 用内建兜底）
//      可选 meow.wav / purr.wav（整包替换叫声音效）
//  · 分发形态是 xxx.daju-skin（其实就是 ZIP 改个扩展名），导入时用系统自带 tar.exe 解开
//  · 当前皮肤记在 HKCU\Software\DajuPet\Skin，空串 = 内建大橘
// ============================================================
static void BuildMeowVolume();       // 定义在后面，这里先声明（换皮肤要重建音量副本）
static void BuildPurrVolume();       // 呼噜音量副本，换皮肤/换档都要重建
static void ResetScaledFrameCache(); // 同上：换皮肤必须清缩放缓存
static void BootMark(const wchar_t* tag);   // 启动/调试时间轴（定义在后面）
static std::wstring g_skinName;      // 当前皮肤目录名（空 = 内建）
static std::vector<std::wstring> g_skinsList;   // 皮肤面板打开时刷新的已装皮肤列表
static HWND g_skinWnd = NULL;                   // 皮肤面板窗口
// Daju_1 改版：皮肤面板支持最大化 + 磁贴视图。布局随尺寸/视图/页码重算，和「大橘的家」同一套做法。
static int  g_skinW = 460, g_skinH = 400;       // 面板当前客户区尺寸
static bool g_skinMax = false;                  // true = 贴满工作区
static bool g_skinTile = false;                 // true = 磁贴（缩略图方块）视图
static int  g_skinPage = 0;                     // 装太多皮肤时的翻页号
static float g_skinScale = 1.10f;               // 最大化时字号/控件等比放大一点点
static RECT g_skinPrevRect = {0,0,0,0};         // 最大化前的矩形（还原用）
static void PrepFullBg(HWND hwnd);              // 皮肤面板最大化要用（定义在后）
static void SheetRepaintNow(HWND hwnd);
static void ApplySkinLayout();
static HWND g_volWnd = NULL;                    // 音量小窗（选档位）
// 皮肤改名小窗（右键任一套皮肤弹出）：名称默认取 skin.ini 的 name=，改过之后只认用户的名字
static HWND g_sknWnd = NULL;
static std::wstring g_sknDir;                   // 正在改名的那套皮肤目录
static std::wstring g_sknText;                  // 输入格里的内容
static bool g_sknDirty = false;                 // 用户动过输入格没有（没动过就别把预填的文件名存成自定义名）
static HWND g_sknMenuWnd = NULL;                // 皮肤右键小菜单
static std::wstring g_sknMenuDir;               // 小菜单针对的那套皮肤目录
static bool g_sknDelArm = false;                // 删除要按两次：第二次才真删
static HWND g_ttsWnd = NULL;                    // 人声播报小窗（音色/音调/语速）
static std::wstring SkinRoot();   // 定义在 g_dataDir 之后（约 2075 行）
static std::wstring SkinGetSaved() {
    HKEY k; std::wstring s;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        wchar_t b[128] = {0}; DWORD sz = sizeof(b) - 2, type = REG_SZ;
        if (RegQueryValueExW(k, L"Skin", NULL, &type, (BYTE*)b, &sz) == ERROR_SUCCESS && type == REG_SZ) s = b;
        RegCloseKey(k);
    }
    return s;
}
static void SkinSetSaved(const std::wstring& name) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, REG_OPTION_NON_VOLATILE,
                        KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        if (name.empty()) RegDeleteValueW(k, L"Skin");
        else RegSetValueExW(k, L"Skin", 0, REG_SZ, (const BYTE*)name.c_str(),
                            (DWORD)((name.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(k);
    }
}

// 从目录里挑 PNG/WAV：优先 <base>.png，找不到再试 <base>_0.png 这类带序号的写法
static std::wstring SkinPicPath(const std::wstring& dir, const wchar_t* base) {
    std::vector<std::wstring> cand;
    cand.push_back(dir + base + L".png");
    cand.push_back(dir + L"frame_" + base + L".png");
    for (auto& c : cand) if (GetFileAttributesW(c.c_str()) != INVALID_FILE_ATTRIBUTES) return c;
    return L"";
}
static Bitmap* LoadPngFile(const std::wstring& path) {
    if (path.empty() || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return NULL;
    // 修复：FromFile 同样懒解码，Bitmap 会一直攥着文件句柄和文件内容；
    // 这里立刻深拷贝独立位图并销毁原对象，皮肤帧不再依赖磁盘文件，换皮肤 delete 时才安全。
    Bitmap* bmp = Bitmap::FromFile(path.c_str());
    if (!bmp) return NULL;
    Bitmap* flat = bmp->Clone(0, 0, (int)bmp->GetWidth(), (int)bmp->GetHeight(), PixelFormat32bppPARGB);
    delete bmp;
    return flat;
}
static bool LoadWavFile(const std::wstring& path, BYTE** out, DWORD* outSize) {
    if (path.empty() || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD sz = GetFileSize(f, NULL);
    if (sz < 44 || sz > 8 * 1024 * 1024) { CloseHandle(f); return false; }
    BYTE* buf = new BYTE[sz];
    DWORD got = 0;
    bool ok = ReadFile(f, buf, sz, &got, NULL) && got == sz;
    CloseHandle(f);
    if (!ok) { delete[] buf; return false; }
    *out = buf; *outSize = sz;
    return true;
}

static void FreePetAssets() {
    if (g_idle0) { delete g_idle0; g_idle0 = NULL; }
    if (g_idle1) { delete g_idle1; g_idle1 = NULL; }
    if (g_happy) { delete g_happy; g_happy = NULL; }
    for (int i = 0; i < 4; ++i) if (g_walk[i]) { delete g_walk[i]; g_walk[i] = NULL; }
    for (int i = 0; i < 3; ++i) if (g_squat[i]) { delete g_squat[i]; g_squat[i] = NULL; }
    if (g_pet0) { delete g_pet0; g_pet0 = NULL; }
    if (g_pet1) { delete g_pet1; g_pet1 = NULL; }
    if (g_pet2) { delete g_pet2; g_pet2 = NULL; }
    ResetScaledFrameCache();     // 换皮肤必须清缩放缓存，否则可能命中旧图的缓存
}

// 换皮肤/换音效前把旧音频缓冲清掉，避免每换一次泄漏一份
static void FreeSoundBuffers() {
    if (g_meowVolData) { delete[] g_meowVolData; g_meowVolData = NULL; g_meowVolSize = 0; }
    if (g_purrVolData) { delete[] g_purrVolData; g_purrVolData = NULL; g_purrVolSize = 0; }
    if (g_meow) { delete[] g_meow; g_meow = NULL; g_meowSize = 0; }
    if (g_purr) { delete[] g_purr; g_purr = NULL; g_purrSize = 0; }
}

// 按目录加载一套皮肤：先全部读进局部变量，全齐了再替换，避免读一半失败留下半套图
static bool ApplySkin(const std::wstring& name, std::wstring& err) {
    err.clear();
    if (name.empty()) {                       // 回内建
        FreePetAssets();
        bool ok = LoadAllAssets();
        if (!ok) { err = L"内建素材加载失败"; return false; }
        FreeSoundBuffers();
        LoadMeow(); LoadPurr();
        BuildMeowVolume();
        BuildPurrVolume();
        g_skinName.clear(); SkinSetSaved(L"");
        return true;
    }
    std::wstring dir = SkinRoot() + name + L"\\";
    BootMark(L"skin_A");
    std::vector<Bitmap*> n;                   // 0..2 idle0,idle1,happy  3..6 walk  7..9 squat
    const wchar_t* bases[] = { L"idle0", L"idle1", L"happy",
                               L"walk0", L"walk1", L"walk2", L"walk3",
                               L"squat0", L"squat1", L"squat2" };
    // 修复（夜色蓝猫切皮肤必崩 0xC0000005 的真凶）：
    // 这里原来是 for (i < 11)，但 bases 只有 10 项。i 走到 10 时 bases[10] 越界，
    // 读到的是 .rdata 后面一段随机内存，被当成 wchar_t* 拼进路径 → GDI+ 收到野指针路径，
    // 崩点随机落在 ucrtbase 的 free 里（read 0x0 / 0xCF），日志里甚至还出现过
    // 「皮肤缺帧：Software\DajuPet.png」这种把注册表路径当文件名的怪串。
    // 改成按数组真实长度循环，越界自然消失。
    const int kBases = (int)(sizeof(bases) / sizeof(bases[0]));
    for (int i = 0; i < kBases; ++i) {
        Bitmap* b = LoadPngFile(SkinPicPath(dir, bases[i]));
        if (!b) {
            for (auto* p : n) delete p;
            err = std::wstring(L"皮肤缺帧：") + bases[i] + L".png";
            return false;
        }
        n.push_back(b);
    }
    BootMark(L"skin_B");
    FreePetAssets();
    BootMark(L"skin_C");
    g_idle0 = n[0]; g_idle1 = n[1]; g_happy = n[2];
    for (int i = 0; i < 4; ++i) g_walk[i] = n[3 + i];
    for (int i = 0; i < 3; ++i) g_squat[i] = n[7 + i];
    // 抚摸/悬挂帧可以省，缺了就用内建那三张（肤色不一致但至少行为不丢）
    g_pet0 = LoadPngFile(SkinPicPath(dir, L"pet0")); if (!g_pet0) g_pet0 = LoadPngResource(IDR_PET0);
    g_pet1 = LoadPngFile(SkinPicPath(dir, L"pet1")); if (!g_pet1) g_pet1 = LoadPngResource(IDR_PET1);
    g_pet2 = LoadPngFile(SkinPicPath(dir, L"pet2")); if (!g_pet2) g_pet2 = LoadPngResource(IDR_PET2);
    BootMark(L"skin_D");
    // 音效：皮肤包给了就整套换掉，没给就继续用内建的（换之前先释放旧缓冲，避免泄漏）
    FreeSoundBuffers();
    BootMark(L"skin_E");
    if (LoadWavFile(dir + L"meow.wav", &g_meow, &g_meowSize)) { /* 用皮肤的喵叫 */ }
    else LoadMeow();
    BuildMeowVolume();
    BootMark(L"skin_F");
    if (!LoadWavFile(dir + L"purr.wav", &g_purr, &g_purrSize)) LoadPurr();
    BuildPurrVolume();            // 换皮肤后按当前音量档重建呼噜副本
    g_skinName = name;
    SkinSetSaved(name);
    return true;
}

static void SkinList(std::vector<std::wstring>& out) {
    out.clear();
    std::wstring root = SkinRoot();
    CreateDirectoryW(root.c_str(), NULL);
    WIN32_FIND_DATAW fd;
    HANDLE hf = FindFirstFileW((root + L"*").c_str(), &fd);
    if (hf == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (fd.cFileName[0] == L'.') continue;
            out.push_back(fd.cFileName);
        }
    } while (FindNextFileW(hf, &fd));
    FindClose(hf);
}

// 皮肤自定义名：用户改过的名字存注册表 Software\DajuPet\SkinNames\<皮肤目录名>。
// 有自定义名就以它为准，不再读 skin.ini 里的 name=（删掉即恢复文件设定名）。
static std::wstring SkinCustomName(const std::wstring& dirName) {
    if (dirName.empty()) return L"";
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet\\SkinNames", 0, KEY_READ, &k) != ERROR_SUCCESS) return L"";
    wchar_t buf[128] = {0};
    DWORD sz = sizeof(buf) - sizeof(wchar_t), type = 0;
    std::wstring out;
    if (RegQueryValueExW(k, dirName.c_str(), NULL, &type, (BYTE*)buf, &sz) == ERROR_SUCCESS && buf[0]) out = buf;
    RegCloseKey(k);
    return out;
}
static void SkinSetCustomName(const std::wstring& dirName, const std::wstring& name) {
    if (dirName.empty()) return;
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet\\SkinNames", 0, NULL, 0,
                        KEY_SET_VALUE | KEY_QUERY_VALUE, NULL, &k, NULL) != ERROR_SUCCESS) return;
    if (name.empty()) RegDeleteValueW(k, dirName.c_str());
    else RegSetValueExW(k, dirName.c_str(), 0, REG_SZ, (const BYTE*)name.c_str(),
                        (DWORD)((name.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
}

// 改名前把「原始文件设定名」存一份，方便「默认名」按钮原样恢复（改完 ini 里的旧名就没了）
static std::wstring SkinNameDefault(const std::wstring& dirName);   // 定义在下面
static void SkinSaveDefName(const std::wstring& dirName) {
    if (dirName.empty()) return;
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet\\SkinNames", 0, NULL, 0,
                        KEY_SET_VALUE | KEY_QUERY_VALUE, NULL, &k, NULL) != ERROR_SUCCESS) return;
    std::wstring key = L"def_" + dirName;
    wchar_t cur[256] = {0}; DWORD sz = sizeof(cur) - 2, type = REG_SZ;
    bool have = RegQueryValueExW(k, key.c_str(), NULL, &type, (BYTE*)cur, &sz) == ERROR_SUCCESS && cur[0];
    if (!have) {
        std::wstring d = SkinNameDefault(dirName);
        RegSetValueExW(k, key.c_str(), 0, REG_SZ, (const BYTE*)d.c_str(), (DWORD)((d.size() + 1) * sizeof(wchar_t)));
    }
    RegCloseKey(k);
}
static std::wstring SkinLoadDefName(const std::wstring& dirName) {
    HKEY k; std::wstring out;
    if (dirName.empty()) return out;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet\\SkinNames", 0, KEY_READ, &k) != ERROR_SUCCESS) return out;
    wchar_t buf[256] = {0}; DWORD sz = sizeof(buf) - 2, type = REG_SZ;
    if (RegQueryValueExW(k, (L"def_" + dirName).c_str(), NULL, &type, (BYTE*)buf, &sz) == ERROR_SUCCESS && buf[0]) out = buf;
    RegCloseKey(k);
    return out;
}

// 皮肤目录里 skin.ini 的 name= 优先，其次用目录名（这是「文件设定名」，改名窗的默认值就用它）
static std::wstring SkinNameDefault(const std::wstring& dirName) {
    std::wstring ini = SkinRoot() + dirName + L"\\skin.ini";
    HANDLE f = CreateFileW(ini.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        char buf[512] = {0};
        DWORD got = 0;
        ReadFile(f, buf, sizeof(buf) - 1, &got, NULL);
        CloseHandle(f);
        std::string s(buf);
        size_t p = s.find("name=");
        if (p != std::string::npos) {
            size_t e = s.find_first_of("\r\n", p);
            std::string v = s.substr(p + 5, (e == std::string::npos) ? std::string::npos : e - p - 5);
            if (!v.empty()) {
                std::wstring w;
                MultiByteToWideChar(CP_UTF8, 0, v.c_str(), -1, NULL, 0);
                int n = (int)v.size() + 1; wchar_t* t = new wchar_t[n];
                MultiByteToWideChar(CP_UTF8, 0, v.c_str(), -1, t, n);
                w = t; delete[] t;
                return w;
            }
        }
    }
    return dirName;
}
// 面板/菜单里显示的名字：用户改过就用改的，否则用文件设定名
static std::wstring SkinDisplayName(const std::wstring& dirName) {
    std::wstring custom = SkinCustomName(dirName);
    if (!custom.empty()) return custom;
    return SkinNameDefault(dirName);
}

// 真正把新名字写回皮肤目录里的 skin.ini（name= 那一行），这样导出/别的程序读到也是新名字
static void SkinWriteIniName(const std::wstring& dirName, const std::wstring& name) {
    if (dirName.empty()) return;
    std::wstring ini = SkinRoot() + dirName + L"\\skin.ini";
    std::string utf8;
    if (!name.empty()) {
        int n = WideCharToMultiByte(CP_UTF8, 0, name.c_str(), -1, NULL, 0, NULL, NULL);
        if (n > 0) { utf8.resize(n - 1); WideCharToMultiByte(CP_UTF8, 0, name.c_str(), -1, &utf8[0], n, NULL, NULL); }
    }
    std::string all;
    HANDLE f = CreateFileW(ini.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        char buf[1024] = {0}; DWORD got = 0;
        ReadFile(f, buf, sizeof(buf) - 1, &got, NULL); CloseHandle(f);
        all.assign(buf, got);
    }
    // 逐行改写 name= ；没有这行就在最前面补一行
    std::string out, line;
    bool done = false;
    size_t pos = 0;
    while (pos <= all.size()) {
        size_t e = all.find('\n', pos);
        line = all.substr(pos, (e == std::string::npos) ? std::string::npos : e - pos);
        if (line.find("name=") == 0) { out += "name=" + utf8 + "\n"; done = true; }
        else if (!line.empty()) out += line + (e == std::string::npos ? "" : "\n");
        else if (e != std::string::npos) out += "\n";
        if (e == std::string::npos) break;
        pos = e + 1;
    }
    if (!done) out = "name=" + utf8 + "\n" + out;
    HANDLE w = CreateFileW(ini.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (w != INVALID_HANDLE_VALUE) {
        DWORD wr = 0; WriteFile(w, out.c_str(), (DWORD)out.size(), &wr, NULL); CloseHandle(w);
    }
}

static void FreeSkinThumbs();   // 定义在缩略图那一段，这里先声明

// 改名落地：写进皮肤目录的 skin.ini（真改文件），同时存一份注册表覆盖值让界面立刻跟着变。
// 传空字符串 = 恢复成改名前文件里那个名字。
static void SkinCommitName(const std::wstring& dir, const std::wstring& t) {
    if (dir.empty()) return;
    if (t.empty()) {
        std::wstring def = SkinLoadDefName(dir);
        if (!def.empty()) SkinWriteIniName(dir, def);
        SkinSetCustomName(dir, L"");
    } else {
        SkinSaveDefName(dir);
        SkinWriteIniName(dir, t);
        SkinSetCustomName(dir, t);
    }
    FreeSkinThumbs();
}

// 导入 .daju-skin（ZIP）：解到临时目录，找到真正的皮肤根后再搬进 data\skins\<包名>\
// 修复：原来直接把 zip 解到 data\skins\<包名>\，包内若带一层文件夹
// （打包工具默认行为），就会解成 skins\<包名>\<内层>\*.png，程序按 skins\<包名>\idle0.png
// 找不到帧，用户看到的是「皮肤缺帧」，包明明导入成功却选不了。现在先在 .import_tmp 里解，
// 剥掉多余层级、校验必需帧、同名皮肤问一句是否覆盖，再把干净的目录落到 skins\<包名>\。
static void RemoveDirTree(const std::wstring& dir) {
    WIN32_FIND_DATAW fd;
    HANDLE hf = FindFirstFileW((dir + L"*").c_str(), &fd);
    if (hf != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            std::wstring p = dir + fd.cFileName;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                RemoveDirTree(p + L"\\");
            } else {
                SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(p.c_str());
            }
        } while (FindNextFileW(hf, &fd));
        FindClose(hf);
    }
    SetFileAttributesW(dir.c_str(), FILE_ATTRIBUTE_NORMAL);
    RemoveDirectoryW(dir.c_str());
}

// 在解包结果里定位真正的皮肤根：自己就是根 → 返回；唯一子目录 → 递归下钻；多个子目录 → 找含 idle0.png 的那个
static std::wstring FindSkinRootIn(const std::wstring& root, int depth) {
    if (depth > 6) return L"";
    if (GetFileAttributesW((root + L"idle0.png").c_str()) != INVALID_FILE_ATTRIBUTES) return root;
    std::vector<std::wstring> subs;
    WIN32_FIND_DATAW fd;
    HANDLE hf = FindFirstFileW((root + L"*").c_str(), &fd);
    if (hf == INVALID_HANDLE_VALUE) return L"";
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        // 跳过 macOS 打包残留，否则会被当成唯一子目录带偏
        if (wcscmp(fd.cFileName, L"__MACOSX") == 0) continue;
        subs.push_back(root + fd.cFileName + L"\\");
    } while (FindNextFileW(hf, &fd));
    FindClose(hf);
    if (subs.empty()) return L"";
    if (subs.size() == 1) return FindSkinRootIn(subs[0], depth + 1);
    for (auto& s2 : subs) {
        std::wstring r = FindSkinRootIn(s2, depth + 1);
        if (!r.empty()) return r;
    }
    return L"";
}

// 把皮肤根里的顶层文件（png/wav/ini）复制到目标目录
static int CopySkinFiles(const std::wstring& src, const std::wstring& dest) {
    int n = 0;
    WIN32_FIND_DATAW fd;
    HANDLE hf = FindFirstFileW((src + L"*").c_str(), &fd);
    if (hf == INVALID_HANDLE_VALUE) return 0;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring low = fd.cFileName;
        for (auto& ch : low) { if (ch >= L'A' && ch <= L'Z') ch = (wchar_t)(ch - L'A' + L'a'); }
        bool keep = false;
        size_t dl = low.size();
        if (dl >= 4 && low.substr(dl - 4) == L".png") keep = true;
        if (dl >= 4 && low.substr(dl - 4) == L".wav") keep = true;
        if (dl >= 4 && low.substr(dl - 4) == L".ini") keep = true;
        if (!keep) continue;
        if (CopyFileW((src + fd.cFileName).c_str(), (dest + fd.cFileName).c_str(), FALSE)) ++n;
    } while (FindNextFileW(hf, &fd));
    FindClose(hf);
    return n;
}

// 命令行/自检用的静默导入——不弹任何框，只写事件日志
static void SkinMsg(HWND owner, bool quiet, const wchar_t* text, UINT flags) {
    if (quiet) { LogEvent(std::wstring(L"皮肤导入提示：") + text); return; }
    MessageBoxW(owner, text, L"大橘皮肤", flags);
}

// 导入实现（对话框与命令行共用）
// 解到临时目录 -> 自动剥掉包内多余文件夹层级 -> 校验十帧必需图 -> 同名问覆盖 -> 干净目录落到 skins 下的 包名 目录
static bool ImportSkinPackFile(HWND owner, const std::wstring& p, bool quiet) {
    std::wstring file = p.substr(p.find_last_of(L"\\/") + 1);
    size_t dot = file.find_last_of(L'.');
    std::wstring name = (dot == std::wstring::npos) ? file : file.substr(0, dot);
    if (name.empty()) name = L"skin";

    std::wstring skins = SkinRoot();
    CreateDirectoryW(skins.c_str(), NULL);
    std::wstring tmp = skins + L".import_tmp\\";
    RemoveDirTree(tmp);                      // 上一次失败的残留先清掉
    CreateDirectoryW(tmp.c_str(), NULL);

    // 注意：-C 后面的路径不能带尾部反斜杠，否则引号会被反斜杠吃掉（cmd 解析规则），tar 会当成没有目录参数而报错
    std::wstring tmpArg = tmp;
    if (!tmpArg.empty() && (tmpArg.back() == L'\\' || tmpArg.back() == L'/')) tmpArg.pop_back();
    std::wstring cmd = L"tar.exe -xf \"" + p + L"\" -C \"" + tmpArg + L"\"";
    STARTUPINFOW si; ZeroMemory(&si, sizeof(si)); si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi; ZeroMemory(&pi, sizeof(pi));
    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end()); cmdBuf.push_back(L'\0');
    if (!CreateProcessW(NULL, cmdBuf.data(), NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        RemoveDirTree(tmp);
        SkinMsg(owner, quiet, L"调用系统解压失败。可以手动把皮肤包的 zip 解开，复制到 data\\skins 目录里。",
                    MB_OK | MB_ICONWARNING);
        return false;
    }
    WaitForSingleObject(pi.hProcess, 30000);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    if (code != 0) {
        RemoveDirTree(tmp);
        SkinMsg(owner, quiet, L"皮肤包解压失败（可能不是有效的 daju-skin 包）。", MB_OK | MB_ICONWARNING);
        return false;
    }

    std::wstring srcRoot = FindSkinRootIn(tmp, 0);
    if (srcRoot.empty()) {
        RemoveDirTree(tmp);
        SkinMsg(owner, quiet, L"这个包里找不到 idle0.png，不像是一套皮肤。\n\n一套皮肤至少要含 idle0/idle1/happy/walk0..3/squat0..2 十张帧图。",
                    MB_OK | MB_ICONWARNING);
        return false;
    }

    const wchar_t* need[] = { L"idle0", L"idle1", L"happy", L"walk0", L"walk1", L"walk2", L"walk3",
                              L"squat0", L"squat1", L"squat2" };
    for (auto b : need) {
        if (SkinPicPath(srcRoot, b).empty()) {
            std::wstring m = std::wstring(L"皮肤缺帧：") + b + L".png\n\n包已解开，这套皮肤不完整，没有导入。";
            RemoveDirTree(tmp);
            SkinMsg(owner, quiet, m.c_str(), MB_OK | MB_ICONWARNING);
            return false;
        }
    }

    std::wstring dest = skins + name + L"\\";
    std::wstring destClean = dest.substr(0, dest.size() - 1);   // 删/建目录用不带尾部反斜杠的写法
    if (GetFileAttributesW(destClean.c_str()) != INVALID_FILE_ATTRIBUTES) {
        std::wstring q = std::wstring(L"已经有一套叫「") + name + L"」的皮肤了，覆盖它吗？\n\n覆盖后旧的那套图会被替换掉。";
        if (!quiet && MessageBoxW(owner, q.c_str(), L"大橘皮肤", MB_YESNO | MB_ICONQUESTION) != IDYES) {
            RemoveDirTree(tmp);             // 用户选了不覆盖：清临时目录后退出（别提前删，临时目录里还有待复制的图）
            return false;
        }
        RemoveDirTree(destClean);
    }
    CreateDirectoryW(destClean.c_str(), NULL);
    int copied = CopySkinFiles(srcRoot, dest);
    LogEvent(std::wstring(L"皮肤导入：src=") + srcRoot + L" dest=" + destClean + L" copied=" + std::to_wstring(copied));
    RemoveDirTree(tmp);
    if (copied == 0) {
        SkinMsg(owner, quiet, L"皮肤文件复制失败，可能是磁盘只读或权限不足。", MB_OK | MB_ICONWARNING);
        return false;
    }
    LogEvent(std::wstring(L"皮肤：导入 ") + name);
    std::wstring okMsg = std::wstring(L"皮肤「") + name + L"」已放进大橘的皮肤目录，\n在皮肤面板点它的名字就能换上。";
    SkinMsg(owner, quiet, okMsg.c_str(), MB_OK | MB_ICONINFORMATION);
    return true;
}

static bool ImportSkinPack(HWND owner) {
    wchar_t path[MAX_PATH] = {0};
    OPENFILENAMEW o; ZeroMemory(&o, sizeof(o));
    o.lStructSize = sizeof(o); o.hwndOwner = owner;
    o.lpstrFilter = L"大橘皮肤包 (*.daju-skin;*.zip)\0*.daju-skin;*.zip\0所有文件 (*.*)\0*.*\0";
    o.lpstrFile = path; o.nMaxFile = MAX_PATH;
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    o.lpstrTitle = L"选择皮肤包";
    if (!GetOpenFileNameW(&o)) return false;
    return ImportSkinPackFile(owner, std::wstring(path), false);
}

static void PlayPurr() {
    TracePhase(PH_SOUND);
    if (g_silent) return;                       // 只受全局静音约束（抚摸是用户主动交互，不受自动猫叫/免打扰门控）
    if (!g_purr || !g_purrSize) return;
    // 缩放副本没做出来（音源不是 16bit PCM）时，除最大档外宁可不响，也不拿满电平原声轰人
    if (!g_purrVolData && g_volLevel < 3) return;
    PlaySoundW((LPCWSTR)(g_purrVolData ? g_purrVolData : g_purr), NULL, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
    g_purrLastPlay = GetTickCount64();
}

// 把 16bit PCM WAV 按百分比缩放（喵叫与呼噜共用）
// 只处理最常见的 PCM 16bit；别的编码直接放弃缩放（播原声），绝不猜格式硬改数据头。
static BYTE* ScaleWavPcm(const BYTE* src, DWORD srcSize, int percent, DWORD* outSize) {
    *outSize = 0;
    if (!src || srcSize < 44 || percent >= 100 || percent <= 0) return NULL;
    if (memcmp(src, "RIFF", 4) != 0 || memcmp(src + 8, "WAVE", 4) != 0) return NULL;

    DWORD dataOff = 0, dataLen = 0;
    WORD fmtTag = 0, bits = 0;
    DWORD p = 12;
    while (p + 8 <= srcSize) {
        const BYTE* cid = src + p;
        DWORD csz = *(const DWORD*)(src + p + 4);
        if (memcmp(cid, "fmt ", 4) == 0 && p + 8 + 16 <= srcSize) {
            fmtTag = *(const WORD*)(src + p + 8);
            bits   = *(const WORD*)(src + p + 8 + 14);
        } else if (memcmp(cid, "data", 4) == 0) {
            dataOff = p + 8; dataLen = csz;
            if (dataOff + dataLen > srcSize) dataLen = srcSize - dataOff;
            break;
        }
        p += 8 + csz + (csz & 1);        // WAV chunk 按偶数字节对齐
    }
    if (fmtTag != 1 || bits != 16 || !dataOff || !dataLen) return NULL;

    BYTE* out = new BYTE[srcSize];
    memcpy(out, src, srcSize);
    short* s = (short*)(out + dataOff);
    DWORD n = dataLen / 2;
    for (DWORD i = 0; i < n; ++i) {
        int v = ((int)s[i] * percent) / 100;
        if (v > 32767) v = 32767; else if (v < -32768) v = -32768;
        s[i] = (short)v;
    }
    *outSize = srcSize;
    return out;
}

static void BuildMeowVolume() {
    if (g_meowVolData) { delete[] g_meowVolData; g_meowVolData = NULL; }
    g_meowVolSize = 0;
    g_meowVolData = ScaleWavPcm(g_meow, g_meowSize, g_meowVol, &g_meowVolSize);
}

// 呼噜电平单独标定：两段音源本身差很多（purr 峰值 -13.0 / RMS -30.6 dBFS，
// meow 峰值 -27.8 / RMS -42.7 dBFS），同一档百分比对呼噜会偏响十几 dB，
// 所以在喵叫档位基础上再压到 30%，满档峰值约 -23 dBFS，听感才和喵叫接近。
static const int PURR_GAIN_PCT = 30;
static void BuildPurrVolume() {
    if (g_purrVolData) { delete[] g_purrVolData; g_purrVolData = NULL; }
    g_purrVolSize = 0;
    int pct = g_meowVol * PURR_GAIN_PCT / 100;
    if (pct <= 0) return;                          // 静音档不生成副本（PlayPurr 另有 g_silent 门控）
    g_purrVolData = ScaleWavPcm(g_purr, g_purrSize, pct, &g_purrVolSize);
}

static void PlayMeow(bool autoM = false) {
    TracePhase(PH_SOUND);
    if (g_silent) return;              // 全局静音
    if (autoM && !g_autoMeow) return;   // 关闭"自动猫叫"后，所有系统自动触发的喵叫静音（保留点击/投喂等主动交互）
    if (autoM && InQuietHours()) return;   // 夜间免打扰——安静时段内系统自动触发一律不叫
    if (g_meow && g_meowSize)
        PlaySoundW((LPCWSTR)(g_meowVolData ? g_meowVolData : g_meow), NULL, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}

// 喵叫播报改为「节奏区分场景」（不朗读文字）——闹钟急促三连、久坐中速两声、
// 喝水单声、番茄结束舒缓两声。同一段喵声靠次数与间隔区分，闭着眼也能听出是哪类提醒。
enum MeowKind { MEOW_ALARM = 0, MEOW_SIT, MEOW_WATER, MEOW_POMO };
static void PlayMeowPattern(int kind) {
    if (g_silent || !g_autoMeow || InQuietHours()) return;   // 与 PlayMeow(true) 同一套门控
    if (!g_meow || !g_meowSize) return;
    int times = 1, gap = 0;
    switch (kind) {
        case MEOW_ALARM: times = 3; gap = 90;  break;   // 急促三连
        case MEOW_SIT:   times = 2; gap = 220; break;   // 中速两声
        case MEOW_POMO:  times = 2; gap = 450; break;   // 舒缓两声
        default:         times = 1; gap = 0;   break;   // 喝水：单声
    }
    LPCWSTR src = (LPCWSTR)(g_meowVolData ? g_meowVolData : g_meow);
    if (times <= 1) { PlaySoundW(src, NULL, SND_MEMORY | SND_ASYNC | SND_NODEFAULT); return; }
    // 多声必须串行等待，交给后台线程，避免 Sleep 卡住主消息循环
    int* arg = new int[2]; arg[0] = times; arg[1] = gap;
    HANDLE h = CreateThread(NULL, 0, [](LPVOID p) -> DWORD {
        int* a = (int*)p;
        int t = a[0], gp = a[1];
        delete[] a;
        for (int i = 0; i < t; i++) {
            PlaySoundW((LPCWSTR)(g_meowVolData ? g_meowVolData : g_meow), NULL, SND_MEMORY | SND_SYNC | SND_NODEFAULT);
            if (i + 1 < t && gp > 0) Sleep(gp);
        }
        return 0;
    }, arg, 0, NULL);
    if (h) CloseHandle(h);
    else delete[] arg;   // 线程没起来就自己回收参数，避免小泄漏
}

// ============================================================
// 音量 4 档（0 静音 / 1 小声 / 2 中等 / 3 大声）
//  用户原话："你这调音量的也不算数、没有调整音量的按钮，目前只有一个静音或不静音选项，
//  需要改成可以选择的"。所以这里把档位做成菜单里一排可选按钮，喵叫/呼噜/播报统一走它。
// ============================================================
static int VolPercent(int lv) { return lv <= 0 ? 0 : (lv == 1 ? 40 : (lv == 2 ? 70 : 100)); }
static int VolLevelFromPercent(int pct) { return pct <= 0 ? 0 : (pct <= 40 ? 1 : (pct <= 70 ? 2 : 3)); }

static int GetVolLevelReg() {
    HKEY k; DWORD v = 2, sz = sizeof(v), type = 0;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        RegQueryValueExW(k, L"VolLevel", NULL, &type, (BYTE*)&v, &sz);
        RegCloseKey(k);
    }
    if (type != REG_DWORD || v > 3) {
        // 老用户没有 VolLevel：退回按旧的静音/喵叫音量推断，保证升级后听感不变
        HKEY k2;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k2) == ERROR_SUCCESS) {
            DWORD mv = 100, msz = sizeof(mv);
            RegQueryValueExW(k2, L"MeowVolume", NULL, NULL, (BYTE*)&mv, &msz);
            RegCloseKey(k2);
            v = (DWORD)VolLevelFromPercent((int)mv);
        }
    }
    return (int)(v > 3 ? 2 : v);
}
static void SetVolLevelReg(int lv) {
    if (lv < 0 || lv > 3) lv = 2;
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        DWORD d = (DWORD)lv;
        RegSetValueExW(k, L"VolLevel", 0, REG_DWORD, (BYTE*)&d, sizeof(d));
        // 老键 Silent 继续同步，免得旧版本/外部工具读到过期状态
        const wchar_t* s = (lv == 0) ? L"1" : L"0";
        RegSetValueExW(k, L"Silent", 0, REG_SZ, (const BYTE*)s, (DWORD)((wcslen(s) + 1) * sizeof(wchar_t)));
        // 喵叫音量旧键也同步，保留兼容
        DWORD mv = (DWORD)VolPercent(lv);
        RegSetValueExW(k, L"MeowVolume", 0, REG_DWORD, (BYTE*)&mv, sizeof(mv));
        RegCloseKey(k);
    }
}
// 应用一档音量：preview=true 时播一声作为试听
static void ApplyVolLevel(int lv, bool preview) {
    if (lv < 0 || lv > 3) lv = 2;
    g_volLevel = lv;
    g_silent   = (lv == 0);
    g_meowVol  = VolPercent(lv);
    SetVolLevelReg(lv);
    PlaySoundW(NULL, NULL, 0);                 // 先掐断正在播的声音，避免旧缓冲边播边被释放
    if (lv == 0) { g_purrOn = false; g_purrUntil = 0; }
    BuildMeowVolume();
    BuildPurrVolume();
    if (preview && lv != 0) PlayMeow();
}
static const wchar_t* VolLevelName(int lv) {
    switch (lv) { case 0: return L"静音"; case 1: return L"小声"; case 2: return L"中等"; default: return L"大声"; }
}

// ============================================================
//  资源看护：CPU / GPU / 内存 / C盘 / NPU 采样
// ============================================================
static void Redraw(HWND hwnd);             // 前向声明（定义在 DrawBubble 之后）
static bool SpeakSay(const std::wstring& text, bool force = false);   // 人声播报（模块在注册表区之后）
static bool TtsEnsure();                                             // 同上：首次调用时枚举本机音色
// 语音小窗要在模块定义之前就用到这几个全局，因此提前声明（定义在注册表区之后）
static int  g_ttsVoiceIdx = 0;
static std::vector<std::wstring> g_ttsVoiceNames;
static std::vector<IDispatch*>   g_ttsVoiceTokens;
static void RenderGlassSheet(HWND hwnd, const RECT* forceRect = nullptr);   // forceRect：按指定矩形出图并一次性提交（分层窗单帧放大用）
static void CreateHomeSheet();             // 投喂动画结束后自动把大面板放回来
static void RenderGlassSheet(HWND hwnd, const RECT* forceRect);   // 前向声明（定义在面板绘制区）
static ULONGLONG FtToI64(const FILETIME& f) {
    return ((ULONGLONG)f.dwHighDateTime << 32) | (ULONGLONG)f.dwLowDateTime;
}
static void SampleCpu() {
    FILETIME idle, ker, usr;
    if (!GetSystemTimes(&idle, &ker, &usr)) return;
    if (g_cpuInit) {
        ULONGLONG i = FtToI64(idle), k = FtToI64(ker), u = FtToI64(usr);
        ULONGLONG pi = FtToI64(g_prevIdle), pk = FtToI64(g_prevKernel), pu = FtToI64(g_prevUser);
        // 修正（2026-11-10）：GetSystemTimes 的「内核时间」本身已包含空闲时间，
        // 原写法把空闲时间又加了一次进分母，导致占用率被系统性高估约 2 倍
        // （实测同窗口：正确 26.6% / 旧公式 57.7%）。总时间 = Δ内核 + Δ用户。
        ULONGLONG total = (k + u) - (pk + pu);
        ULONGLONG idleD = (i > pi) ? (i - pi) : 0;
        if (total > 0) {
            ULONGLONG busy = (idleD < total) ? (total - idleD) : 0;
            g_cpuPct = 100.0 * (double)busy / (double)total;
            if (g_cpuPct < 0) g_cpuPct = 0;
            if (g_cpuPct > 100) g_cpuPct = 100;
        }
    }
    g_prevIdle = idle; g_prevKernel = ker; g_prevUser = usr;
    g_cpuInit = true;
}
// 品牌 + 设备名（品牌以厂商 ID 权威判定，设备名由描述映射；名称读不到也有品牌兜底，保证品牌必显）
static std::wstring GpuDisplayName(UINT vid, const std::wstring& d) {
    std::wstring brand, dev;
    // 虚拟显示器厂商（vendor id 往往非标准，按描述特判）
    if (d.find(L"Oray") != std::wstring::npos) return L"向日葵 虚拟显示器";
    if (d.find(L"GameViewer") != std::wstring::npos) return L"GameViewer 虚拟显示器";
    // 主流 GPU 厂商（PCI vendor id）
    switch (vid) {
        case 0x8086: brand = L"Intel"; break;
        case 0x1002: brand = L"AMD"; break;
        case 0x10DE: brand = L"NVIDIA"; break;
        case 0x5143: brand = L"Qualcomm 骁龙"; break;
        case 0x1B03: brand = L"Colorful 七彩虹"; break;
        case 0x1A03: brand = L"其他"; break;
        default:     brand = L"其他"; break;
    }
    // 设备名（描述匹配 → 通用名；无描述 → 按厂商给通用名）
    if (d.find(L"UHD") != std::wstring::npos || d.find(L"HD Graphics") != std::wstring::npos) dev = L"核显";
    else if (d.find(L"GeForce") != std::wstring::npos || d.find(L"NVIDIA") != std::wstring::npos) dev = L"独立显卡";
    else if (d.find(L"Radeon") != std::wstring::npos || d.find(L"AMD") != std::wstring::npos) dev = L"独立显卡";
    else if (d.find(L"Snapdragon") != std::wstring::npos || d.find(L"骁龙") != std::wstring::npos) dev = L"GPU";
    else if (d.size() > 0) dev = d.size() > 16 ? d.substr(0, 16) + L"…" : d;
    else if (vid == 0x8086) dev = L"核显";
    else if (vid == 0x1002 || vid == 0x10DE) dev = L"独立显卡";
    else if (vid == 0x5143) dev = L"GPU";
    else if (vid == 0x1B03) dev = L"显卡";
    else dev = L"显示适配器";
    return brand + L" " + dev;
}
// DXGI 枚举所有显示适配器 → g_gpuRows（每块显卡的 LUID + 名称）。无 dxgi.h，手写 COM vtable 调用。
static void LoadAdapterNames() {
    g_gpuRows.clear();
    HMODULE hdx = LoadLibraryW(L"dxgi.dll");
    if (!hdx) return;
    HRESULT (WINAPI *fnCreate)(REFIID, void**) = (HRESULT(WINAPI*)(REFIID,void**))GetProcAddress(hdx, "CreateDXGIFactory1");
    if (!fnCreate) return;
    // 实测：本机 CreateDXGIFactory1 请求 IDXGIFactory1 IID 返回 E_NOINTERFACE（系统DXGI环境限制），
    // 但请求 IDXGIFactory IID 成功。EnumAdapters/GetDesc 在 IDXGIFactory 上即够用。
    IID iid = {0x7b7166ec,0x21c7,0x44ae,{0xb2,0x1a,0xc9,0xae,0x32,0x1a,0xe3,0x69}};   // IDXGIFactory
    void* fac = NULL;
    if (fnCreate(iid, &fac) != S_OK || !fac) return;
    void*** fvt = (void***)fac;
    // IDXGIFactory vtable: 0QI 1AddRef 2Release 3..6IDXGIObject 7EnumAdapters 8..11其余
    for (UINT i = 0; ; i++) {
        void* ad = NULL;
        HRESULT hr = ((HRESULT(WINAPI*)(void*,UINT,void**))fvt[0][7])(fac, i, &ad);
        if (hr != S_OK || !ad) break;
        // IDXGIAdapter vtable: ... 8GetDesc 9CheckInterfaceSupport
        struct AdapterDesc { wchar_t Description[128]; UINT VendorId,DeviceId,SubSysId,Revision; SIZE_T DV,DSS,DSSM; DWORD luidLo; LONG luidHi; };
        AdapterDesc d;
        memset(&d, 0, sizeof(d));
        HRESULT hr2 = ((HRESULT(WINAPI*)(void*,AdapterDesc*))((void***)ad)[0][8])(ad, &d);
        if (hr2 == S_OK) {
            // 微软的 WARP 软件渲染器（Microsoft Basic Render Driver / Basic Display）
            // 不是真显卡，也没有 PDH 计数器，原来会占一行"其他 · Basic Render…"永远 0%，先剔掉。
            std::wstring rawDesc = d.Description;
            bool soft = (d.VendorId == 0x1414)
                        || rawDesc.find(L"Basic Render") != std::wstring::npos
                        || rawDesc.find(L"Basic Display") != std::wstring::npos
                        || rawDesc.find(L"WARP") != std::wstring::npos;
            if (!soft) {
            unsigned long long key = ((unsigned long long)(unsigned long)d.luidHi << 32) | (unsigned long long)(unsigned long)d.luidLo;
            std::wstring name = GpuDisplayName(d.VendorId, d.Description);
            // 同名适配器（本机 Intel 核显会被枚举出多个 LUID）合并为一行，LUID 记进同一行的别名表
            bool merged = false;
            for (auto& row : g_gpuRows) {
                if (row.name == name) { row.luids.push_back(key); merged = true; break; }
            }
            if (!merged) {
                GpuRow r; r.luidKey = key; r.name = name; r.pct = 0;
                r.luids.push_back(key);
                g_gpuRows.push_back(r);
            }
            }
        }
        ((void(WINAPI*)(void*))((void***)ad)[0][2])(ad);   // Release
    }
    ((void(WINAPI*)(void*))fvt[0][2])(fac);                 // Release
}
static void InitGpuPdh() {
    if (g_pdh) return;
    g_pdh = LoadLibraryW(L"pdh.dll");
    if (!g_pdh) return;
    fnPdhOpenQuery = (LONG(WINAPI*)(LPCWSTR, DWORD_PTR, HANDLE*))GetProcAddress(g_pdh, "PdhOpenQueryW");
    fnPdhAddEnglishCounter = (LONG(WINAPI*)(HANDLE, LPCWSTR, DWORD_PTR, HANDLE*))GetProcAddress(g_pdh, "PdhAddEnglishCounterW");
    fnPdhCollect = (LONG(WINAPI*)(HANDLE))GetProcAddress(g_pdh, "PdhCollectQueryData");
    fnPdhGetFmt = (LONG(WINAPI*)(HANDLE, DWORD, LONG*, PdhFmtVal*))GetProcAddress(g_pdh, "PdhGetFormattedCounterValue");
    fnPdhExpand = (LONG(WINAPI*)(LPCWSTR, LPCWSTR, LPWSTR, LPDWORD, DWORD))GetProcAddress(g_pdh, "PdhExpandWildCardPathW");
    fnPdhRemoveCounter = (LONG(WINAPI*)(HANDLE))GetProcAddress(g_pdh, "PdhRemoveCounter");
    fnPdhEnumItems = (PFN_PDH_ENUM_ITEMS)GetProcAddress(g_pdh, "PdhEnumObjectItemsW");
    if (!fnPdhOpenQuery || !fnPdhAddEnglishCounter || !fnPdhCollect || !fnPdhGetFmt || !fnPdhExpand || !fnPdhRemoveCounter) return;
    if (fnPdhOpenQuery(NULL, 0, &g_pdhQuery) != 0) return;
    g_gpuReady = true;
    LoadAdapterNames();
}
// 解析 GPU Engine 实例路径中的 luid_H_L → LUID key
static unsigned long long ParseLuidKey(const std::wstring& s) {
    size_t p = s.find(L"luid_0x");
    if (p == std::wstring::npos) return 0;
    unsigned long long hi = wcstoull(s.c_str() + p + 5, NULL, 16);       // 高32位
    size_t p2 = s.find(L"_0x", p + 5);
    if (p2 == std::wstring::npos) return 0;
    unsigned long long lo = wcstoull(s.c_str() + p2 + 1, NULL, 16);      // 低32位
    return (hi << 32) | lo;
}
// 展开通配符 → 为当前每个引擎实例重建计数器（进程启停会导致实例变化，每30秒重建一次）
static void RebuildGpuCounters() {
    if (!g_gpuReady) return;
    auto wipe = [&]() {   // 只有实例集合真的变了才真正重建，避免每 5 分钟一次的 Remove+Add 尖峰
        for (size_t i = 0; i < g_gpuCounters.size(); i++) fnPdhRemoveCounter(g_gpuCounters[i]);
        g_gpuCounters.clear(); g_gpuCounterLuid.clear();
    };
    // 先走 PdhEnumObjectItemsW 枚举实例（本机唯一可用路径）。
    // 原 PdhExpandWildCardPathW("\GPU Engine(*)\Utilization Percentage") 在本机恒定返回 0 条，
    // 计数器集合永远是空的 → 面板 GPU 行恒 0%（系统实测 8%~24%）。
    DWORD instSz = 0, ctrSz = 0;
    if (fnPdhEnumItems) {
        LONG erc = fnPdhEnumItems(NULL, NULL, L"GPU Engine", NULL, &ctrSz, NULL, &instSz, 0, 0);
        if ((erc == 0 || erc == (LONG)0x800007D2) && instSz > 0) {   // 0x800007D2 = PDH_MORE_DATA（实测本机首次枚举返回的正是这个值）
            std::vector<wchar_t> ibuf(instSz + 2, 0), cbuf(ctrSz ? ctrSz + 2 : 2, 0);
            DWORD s1 = ctrSz, s2 = instSz;
            if (fnPdhEnumItems(NULL, NULL, L"GPU Engine", cbuf.data(), &s1, ibuf.data(), &s2, 0, 0) == 0) {
                std::vector<std::wstring> insts;   // 先收集实例快照再决定要不要重建
                for (size_t i = 0; i + 1 < ibuf.size() && ibuf[i]; ) {
                    std::wstring ins(&ibuf[i]);
                    i += ins.size() + 1;
                    insts.push_back(ins);
                }
                if (!g_gpuCounters.empty() && insts == g_gpuInstCache) {
                    fnPdhCollect(g_pdhQuery);   // 实例没变：沿用现有计数器
                    return;
                }
                wipe();
                for (size_t i = 0; i < insts.size(); i++) {
                    std::wstring path = L"\\GPU Engine(" + insts[i] + L")\\Utilization Percentage";
                    HANDLE c = NULL;
                    if (fnPdhAddEnglishCounter(g_pdhQuery, path.c_str(), 0, &c) == 0 && c) {
                        g_gpuCounters.push_back(c);
                        g_gpuCounterLuid.push_back(ParseLuidKey(path));
                    }
                }
                g_gpuInstCache = insts;
                g_gpuJustRebuilt = true;
                fnPdhCollect(g_pdhQuery);   // 第一次采样建立基准
                return;
            }
        }
    }
    // 回落：老的通配符展开路径（在能正常展开的系统上仍然可用）
    DWORD sz = 0;
    if (fnPdhExpand(NULL, L"\\GPU Engine(*)\\Utilization Percentage", NULL, &sz, 0) != 0 || sz == 0) return;
    std::vector<wchar_t> buf(sz);
    if (fnPdhExpand(NULL, L"\\GPU Engine(*)\\Utilization Percentage", &buf[0], &sz, 0) != 0) return;
    wipe();
    g_gpuInstCache.clear();
    for (size_t i = 0; i < buf.size(); ) {
        if (buf[i] == 0) break;
        std::wstring path(&buf[i]);
        i += path.size() + 1;
        HANDLE c = NULL;
        if (fnPdhAddEnglishCounter(g_pdhQuery, path.c_str(), 0, &c) == 0 && c) {
            g_gpuCounters.push_back(c);
            g_gpuCounterLuid.push_back(ParseLuidKey(path));
        }
    }
    g_gpuJustRebuilt = true;
    fnPdhCollect(g_pdhQuery);   // 第一次采样建立基准
}
static void SampleGpu() {
    if (!g_gpuReady) { InitGpuPdh(); if (!g_gpuReady) return; }
    static int tick = 0;
    // 采样间隔约 10 秒，原来 %30 等于 5 分钟才核对一次实例集合，新启动的吃 GPU 程序迟迟不被计入；
    // 改成每 6 次（约 1 分钟）核对。build23n 之后集合不变只是枚举+比较，不重建，成本很低。
    if (++tick % 6 == 1) RebuildGpuCounters();
    if (g_gpuJustRebuilt) { g_gpuJustRebuilt = false; return; }   // 重建帧沿用上一轮数值，避免面板 GPU 行周期性闪 0%
    if (g_gpuCounters.empty() || g_gpuRows.empty()) return;
    if (fnPdhCollect(g_pdhQuery) != 0) return;
    for (auto& r : g_gpuRows) r.pct = 0;
    for (size_t i = 0; i < g_gpuCounters.size(); i++) {
        PdhFmtVal v; LONG st = 0;
        // PDH_FMT_DOUBLE(0x0200)|PDH_FMT_NOCAP100(0x8000)
        if (fnPdhGetFmt(g_gpuCounters[i], 0x8200, &st, &v) == 0 && v.CStatus == 0) {
            double c = v.doubleValue;
            if (c > 0.01) {
                unsigned long long k = g_gpuCounterLuid[i];
                for (auto& r : g_gpuRows) {
                    bool hit = false;
                    for (auto& lk : r.luids) if (lk == k) { hit = true; break; }
                    if (hit) { r.pct += c; break; }
                }
            }
        }
    }
    for (auto& r : g_gpuRows) if (r.pct > 100) r.pct = 100;
}
static void SampleMem() {
    MEMORYSTATUSEX m; m.dwLength = sizeof(m);
    if (GlobalMemoryStatusEx(&m)) {
        g_memPct = (double)m.dwMemoryLoad;
        g_totalGB = (double)m.ullTotalPhys / (1024.0 * 1024 * 1024);
    }
}
static void SampleCDisk() {
    ULARGE_INTEGER avail, total, freeb;
    if (GetDiskFreeSpaceExW(L"C:\\", &avail, &total, &freeb)) {
        g_cFreePct = 100.0 * (double)freeb.QuadPart / (double)total.QuadPart;
        g_cFreeGB = (double)freeb.QuadPart / (1024.0 * 1024 * 1024);
    }
}
// WMI 读 ACPI 热区温度：MSAcpi_ThermalZoneTemperature.CurrentTemperature（0.1 开尔文）
// ---------------------------------------------------------------------------
// 稳定性修复：
// 1) 原实现把 CoCreateInstance 写了两遍（第一行 hr、第二行又 hr），第一次拿到的
//    IWbemLocator 从未 Release —— 每次采样泄漏一个 COM 对象 + 一条 RPC 连接，
//    每 15 秒一次，跑两小时就是几百条，最终会让 COM/RPC 内部的同步对象失真
//    （崩溃点落在 ntdll!RtlWaitOnAddress 正是这类"锁/引用计数宿主已失效"的特征）。
// 2) 原实现整条链路（CoCreateInstance → ConnectServer → ExecQuery → Next(WBEM_INFINITE)）
//    都跑在 UI 线程的 WM_TIMER 里，是同步阻塞调用。UI 线程被卡住时，同线程上的
//    WH_MOUSE_LL 全局鼠标钩子也停摆 → 整机鼠标发涩、explorer 像"卡死"。
// 现在：单独一条线程，自己 CoInitializeEx(MTA)，长期复用一条 WMI 连接，
// UI 线程只读 g_cpuTempC。连接失效就丢弃重建，查询用 3 秒超时，永不无限等。
// ---------------------------------------------------------------------------
static int QueryTempOnce(IWbemLocator*& loc, IWbemServices*& svc) {
    TracePhase(PH_WMI);
    if (!loc) {
        if (FAILED(CoCreateInstance(CLSID_WbemLocator, NULL, CLSCTX_INPROC_SERVER,
                                    IID_IWbemLocator, (void**)&loc)) || !loc) { loc = NULL; return -1; }
    }
    if (!svc) {
        if (FAILED(loc->ConnectServer(L"ROOT\\WMI", NULL, NULL, NULL, 0, NULL, NULL, &svc)) || !svc) {
            loc->Release(); loc = NULL; svc = NULL;
            return -1;
        }
    }
    IEnumWbemClassObject* en = NULL;
    if (FAILED(svc->ExecQuery(L"WQL", L"SELECT CurrentTemperature FROM MSAcpi_ThermalZoneTemperature",
                              WBEM_FLAG_FORWARD_ONLY, NULL, &en)) || !en) {
        svc->Release(); svc = NULL;              // 连接可能已失效，下一轮重建
        return -1;
    }
    int best = -1;
    IWbemClassObject* obj = NULL; ULONG got = 0;
    // 3 秒超时：宁可这一轮读不到温度，也不能无限挂住采样线程
    while (en->Next(3000, 1, &obj, &got) == S_OK && got == 1) {
        VARIANT vt; VariantInit(&vt);
        if (SUCCEEDED(obj->Get(L"CurrentTemperature", 0, &vt, NULL, NULL)) && vt.vt == VT_I4 && vt.lVal > 0) {
            int c = (int)(vt.lVal / 10.0 - 273.15);
            if (c > best) best = c;
        }
        VariantClear(&vt);
        if (obj) { obj->Release(); obj = NULL; }
        got = 0;
    }
    en->Release();
    return best;
}

static DWORD WINAPI TempThreadProc(LPVOID) {
    // CoInitializeEx 的返回值必须判断。失败（如 RPC_E_CHANGED_MODE）时引用计数并没有
    // 增加，再无条件 CoUninitialize 就会把计数打错、提前卸载 COM —— 之后 WMI/RPC 调用会崩在
    // 系统同步原语里，正是 ntdll RtlWaitOnAddress 那类崩点。拿不到 COM 就整条线程不跑。
    HRESULT hrIn = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (hrIn != S_OK && hrIn != S_FALSE) return 0;
    IWbemLocator* loc = NULL;
    IWbemServices* svc = NULL;
    int failRun = 0;
    while (WaitForSingleObject(g_tempQuit, 0) == WAIT_TIMEOUT) {
        int c = QueryTempOnce(loc, svc);
        if (c >= -60 && c < 130) {                  // 合理性过滤（华氏/坏数据防护）
            InterlockedExchange(&g_cpuTempC, c);
            failRun = 0;
        } else if (c < 0) {
            if (++failRun >= 3) {                   // 连续失败：整条连接丢弃重建
                if (svc) { svc->Release(); svc = NULL; }
                if (loc) { loc->Release(); loc = NULL; }
                failRun = 0;
            }
        } else failRun = 0;
        // 15 秒一轮，分 250ms 片等待，退出时能立刻响应
        for (int i = 0; i < 60; i++) {
            if (WaitForSingleObject(g_tempQuit, 250) != WAIT_TIMEOUT) break;
        }
    }
    if (svc) svc->Release();
    if (loc) loc->Release();
    CoUninitialize();                               // 只在拿到 S_OK/S_FALSE 的路径上配对
    return 0;
}
// 网速：GetIfTable 两次字节计数差分（排除回环 24 与内部 53 类型）
static void SampleNet() {
    ULONG sz = 0;
    if (GetIfTable(NULL, &sz, FALSE) != ERROR_INSUFFICIENT_BUFFER || sz == 0) return;
    static std::vector<BYTE> buf;
    if (buf.size() < sz) buf.resize(sz);
    MIB_IFTABLE* t = (MIB_IFTABLE*)&buf[0];
    if (GetIfTable(t, &sz, FALSE) != NO_ERROR) return;
    ULONGLONG in = 0, out = 0;
    for (DWORD i = 0; i < t->dwNumEntries; i++) {
        MIB_IFROW& r = t->table[i];
        if (r.dwType == 24 || r.dwType == 53) continue;   // 回环/内部
        in += r.dwInOctets; out += r.dwOutOctets;
    }
    ULONGLONG tick = GetTickCount64();
    if (g_netLastTick > 0 && tick > g_netLastTick) {
        double dt = (double)(tick - g_netLastTick) / 1000.0;
        if (dt > 0.2 && dt < 6.0) {
            double dk = (double)(in - g_netLastIn) / dt / 1024.0;
            double uk = (double)(out - g_netLastOut) / dt / 1024.0;
            if (dk < 0) dk = 0; if (uk < 0) uk = 0;
            g_netDownKB = dk; g_netUpKB = uk;
        }
    }
    g_netLastIn = in; g_netLastOut = out; g_netLastTick = tick;
}
static void CheckCdiskWarn() {
    if (g_cFreePct < 10.0) {
        ULONGLONG now = GetTickCount64();
        if (now - g_cWarnLast > 30ULL * 60 * 1000) {   // 每 30 分钟最多提醒一次
            g_cWarnLast = now;
            wchar_t b[96];
            swprintf(b, 96, L"C盘不足10%%，请清理！剩 %.1f GB", g_cFreeGB);
            ShowBubble(b, 200);
        }
    }
}
static void SampleAll() {
    SampleCpu(); SampleGpu(); SampleMem(); SampleCDisk(); SampleNet();
    // 温度不再在这里调用。WMI 采样已搬到 TempThreadProc 独立线程，
    // UI 线程只负责读取 g_cpuTempC，任何情况下都不会被 COM/RPC 阻塞。
}
// 检测 NPU 设备（SetupAPI 枚举，名称含 NPU/Neural/VPU/AI 加速）
// SetupAPI 要遍历全部在册设备并逐个读属性，在设备多的机器上单次可达数秒——
// 它原来跑在消息循环之前，正是「启动头几十秒点托盘/热键没反应」的嫌疑主因之一。
// 改为纯函数 + 后台线程：线程只构造结果字符串，经 PostMessage 交回 UI 线程写 g_npuName。
static std::wstring DetectNpuName() {
    std::wstring out;
    HDEVINFO hdi = SetupDiGetClassDevsW(NULL, NULL, NULL, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    if (hdi == INVALID_HANDLE_VALUE) return out;
    for (DWORD i = 0; ; i++) {
        SP_DEVINFO_DATA dd; ZeroMemory(&dd, sizeof(dd)); dd.cbSize = sizeof(dd);
        if (!SetupDiEnumDeviceInfo(hdi, i, &dd)) break;
        wchar_t name[512] = {0};
        DWORD typ = 0, sz = 0;
        if (SetupDiGetDeviceRegistryPropertyW(hdi, &dd, SPDRP_FRIENDLYNAME, &typ, (PBYTE)name, sizeof(name), &sz)) {
            std::wstring n(name);
            if (n.find(L"NPU") != std::wstring::npos || n.find(L"Neural") != std::wstring::npos ||
                n.find(L"AI 加速") != std::wstring::npos || n.find(L"AI Accelerator") != std::wstring::npos ||
                n.find(L"VPU") != std::wstring::npos || n.find(L"神经") != std::wstring::npos) {
                wchar_t mfg[256] = {0}; DWORD t2 = 0, s2 = 0;
                // 读取制造商，识别 NPU 品牌（如 Intel/Qualcomm/AMD）
                if (SetupDiGetDeviceRegistryPropertyW(hdi, &dd, SPDRP_MFG, &t2, (PBYTE)mfg, sizeof(mfg), &s2) && mfg[0])
                    out = std::wstring(mfg) + L" " + n;
                else out = n;
                break;
            }
        }
    }
    SetupDiDestroyDeviceInfoList(hdi);
    return out;
}
static DWORD WINAPI NpuThreadProc(LPVOID) {
    TracePhase(PH_WMI);
    std::wstring* out = new std::wstring(DetectNpuName());
    if (!PostMessageW(g_hwnd, WM_APP_NPU, 0, (LPARAM)out)) delete out;
    return 0;
}

// ============================================================
//  天气预报：WinINet 拉取 wttr.in（兰州），后台线程不卡界面
// ============================================================
static std::wstring Utf8ToW(const std::string& u) {
    if (u.empty()) return L"";
    int wn = MultiByteToWideChar(CP_UTF8, 0, u.c_str(), (int)u.size(), NULL, 0);
    std::wstring w(wn > 0 ? wn : 0, L'\0');
    if (wn > 0) MultiByteToWideChar(CP_UTF8, 0, u.c_str(), (int)u.size(), &w[0], wn);
    return w;
}
// 解析 JSON 数字（pos 指向 ':' 之后，支持小数/负数；失败返回 -1）
static double ParseJsonNum(const std::wstring& s, size_t pos) {
    size_t i = pos; int sign = 1; double v = 0; bool has = false;
    while (i < s.size() && (s[i] == L' ' || s[i] == L'\t')) i++;
    if (i < s.size() && s[i] == L'-') { sign = -1; i++; }
    for (; i < s.size() && s[i] >= L'0' && s[i] <= L'9'; i++) { v = v * 10 + (s[i] - L'0'); has = true; }
    if (i < s.size() && s[i] == L'.') {
        i++; double f = 0.1;
        for (; i < s.size() && s[i] >= L'0' && s[i] <= L'9'; i++) { v += (s[i] - L'0') * f; f *= 0.1; has = true; }
    }
    return has ? sign * v : -1;
}
static std::wstring HttpGet(const wchar_t* url) {
    TracePhase(PH_HTTP);
    std::wstring out;
    HINTERNET hNet = InternetOpenW(L"大橘桌宠/1.0", INTERNET_OPEN_TYPE_DIRECT, NULL, NULL, 0);   // 直连，绕开系统代理干扰
    if (!hNet) return out;
    DWORD tmo = 8000;   // 接口限流/网络差时，别让后台线程无限挂着
    InternetSetOptionW(hNet, INTERNET_OPTION_CONNECT_TIMEOUT, &tmo, sizeof(tmo));
    InternetSetOptionW(hNet, INTERNET_OPTION_RECEIVE_TIMEOUT, &tmo, sizeof(tmo));
    HINTERNET hUrl = InternetOpenUrlW(hNet, url, NULL, 0, INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE, 0);
    if (hUrl) {
        InternetSetOptionW(hUrl, INTERNET_OPTION_RECEIVE_TIMEOUT, &tmo, sizeof(tmo));
        char buf[1024]; DWORD rd = 0; std::string acc;
        // 原来无限累积，接口异常或被劫持返回超大内容时会把内存吃满；2MB 足够装下天气/JSON 响应
        while (InternetReadFile(hUrl, buf, 1024, &rd) && rd > 0) {
            acc.append(buf, rd);
            if (acc.size() > 2u * 1024u * 1024u) break;
        }
        InternetCloseHandle(hUrl);
        out = Utf8ToW(acc);
    }
    InternetCloseHandle(hNet);
    return out;
}
// 首次请求常因限流/超时拿到空串（wttr.in 尤其明显），失败自动退避重试，别让用户手动点刷新
static std::wstring HttpGetRetry(const wchar_t* url, int attempts = 3, int baseMs = 2000) {
    for (int i = 0; i < attempts; i++) {
        std::wstring r = HttpGet(url);
        if (!r.empty()) return r;
        if (i + 1 < attempts) Sleep(baseMs * (i + 1));
    }
    return L"";
}
// URL 编码（宽字符 → UTF-8 字节 → %XX）
static std::wstring UrlEncodeW(const std::wstring& s) {
    std::wstring out;
    for (wchar_t wc : s) {
        char utf8[4] = {0,0,0,0};
        int n = WideCharToMultiByte(CP_UTF8, 0, &wc, 1, utf8, 4, NULL, NULL);
        for (int i = 0; i < n; i++) {
            unsigned char c = (unsigned char)utf8[i];
            if (isalnum(c) || c=='_' || c=='-' || c=='.' || c=='~') out += (wchar_t)c;
            else { wchar_t buf[8]; swprintf(buf, 8, L"%%%02X", (unsigned)c); out += buf; }
        }
    }
    return out;
}
// 从 JSON 提取 "key":"value"，解码 \uXXXX / 转义
static std::wstring ExtractJsonStr(const std::wstring& json, const wchar_t* key) {
    std::wstring pat = std::wstring(L"\"") + key + L"\":\"";
    size_t p = json.find(pat);
    if (p == std::wstring::npos) return L"";
    p += pat.size();
    std::wstring out;
    for (; p < json.size(); p++) {
        wchar_t c = json[p];
        if (c == L'"') break;
        if (c == L'\\' && p + 1 < json.size()) {
            wchar_t n = json[++p];
            if (n == L'n') out += L'\n';
            else if (n == L't') out += L'\t';
            else if (n == L'r') out += L'\r';
            else if (n == L'\\') out += L'\\';
            else if (n == L'"') out += L'"';
            else if (n == L'u' && p + 4 < json.size()) {
                wchar_t hex[5] = { json[p+1], json[p+2], json[p+3], json[p+4], 0 };
                long cp = std::wcstol(hex, NULL, 16);
                p += 4;
                out += (wchar_t)cp;
            }
            else out += n;
        } else out += c;
    }
    return out;
}
// 笔记本翻译线程：中→英（MyMemory 免费接口），完成后发 WM_APP_TRANSLATE 到主窗口
static DWORD WINAPI TranslateThreadProc(LPVOID lp) {
    TracePhase(PH_TRANSLATE);
    std::wstring* p = (std::wstring*)lp;
    std::wstring text = *p; delete p;
    if (text.empty()) return 0;
    std::wstring url = L"https://api.mymemory.translated.net/get?q=" + UrlEncodeW(text) + L"&langpair=zh-CN|en-GB";
    std::wstring raw = HttpGet(url.c_str());
    std::wstring trans = ExtractJsonStr(raw, L"translatedText");
    // 原来是 SendMessageW —— 后台线程同步驱动 UI 线程，UI 侧会在处理里重入绘制，
    // 而调用线程一直卡在等它返回；窗口正在销毁时更容易互相吊死。改为 PostMessage，
    // 结果指针的所有权交给 UI 线程，投递失败就自己释放，不与 UI 争。
    if (!trans.empty() && g_hwnd) {
        std::wstring* out = new std::wstring(trans);
        if (!PostMessageW(g_hwnd, WM_APP_TRANSLATE, 0, (LPARAM)out)) delete out;
    }
    return 0;
}
// 风速(km/h) → 蒲福风级
static int WindLevel(double kmh) {
    if (kmh < 1) return 0; if (kmh < 6) return 1; if (kmh < 12) return 2;
    if (kmh < 20) return 3; if (kmh < 29) return 4; if (kmh < 39) return 5;
    if (kmh < 50) return 6; if (kmh < 62) return 7; if (kmh < 75) return 8;
    if (kmh < 89) return 9; if (kmh < 103) return 10; if (kmh < 118) return 11;
    return 12;
}
static const wchar_t* UvLevel(int v) {
    if (v <= 2) return L"低"; if (v <= 5) return L"中等"; if (v <= 7) return L"高";
    if (v <= 10) return L"很高"; return L"极高";
}
// 温度字符串（如 "+8°C"）提取整数（含负号）
static int TempInt(const std::wstring& s) {
    size_t i = 0; int sign = 1, v = 0; bool has = false;
    while (i < s.size() && !(s[i]==L'-'||s[i]==L'+'||(s[i]>=L'0'&&s[i]<=L'9'))) i++;
    if (i < s.size() && s[i] == L'-') { sign = -1; i++; }
    else if (i < s.size() && s[i] == L'+') i++;
    for (; i < s.size() && s[i]>=L'0' && s[i]<=L'9'; i++) { v = v*10 + (s[i]-L'0'); has = true; }
    if (!has) return 0;
    return sign * v;
}
// 体感温度 → 冷热判断
static const wchar_t* FeelText(int c) {
    if (c <= 0) return L"严寒";
    if (c < 10) return L"冷";
    if (c < 18) return L"凉";
    if (c < 26) return L"舒适";
    if (c < 33) return L"热";
    return L"炎热";
}
// 月相 emoji → 中文
static const wchar_t* MoonText(const std::wstring& m) {
    static const std::pair<const wchar_t*, const wchar_t*> map[] = {
        {L"\U0001F311", L"新月"}, {L"\U0001F312", L"蛾眉月"}, {L"\U0001F313", L"上弦月"},
        {L"\U0001F314", L"盈凸月"}, {L"\U0001F315", L"满月"}, {L"\U0001F316", L"亏凸月"},
        {L"\U0001F317", L"下弦月"}, {L"\U0001F318", L"残月"}, {L"\U0001F319", L"蛾眉月"},
    };
    for (auto& mp : map) if (m.find(mp.first) != std::wstring::npos) return mp.second;
    return m.c_str();
}
static std::wstring TranslateWeather(const std::wstring& d) {
    std::wstring dl = d;
    for (auto& c : dl) c = towlower((wint_t)c);
    static const std::pair<const wchar_t*, const wchar_t*> map[] = {
        {L"sunny", L"晴"}, {L"sun", L"晴"}, {L"clear", L"晴"}, {L"cloudy", L"多云"},
        {L"partly cloudy", L"多云"}, {L"overcast", L"阴"}, {L"rain", L"雨"},
        {L"light rain", L"小雨"}, {L"moderate rain", L"中雨"}, {L"heavy rain", L"大雨"},
        {L"showers", L"阵雨"}, {L"drizzle", L"毛毛雨"}, {L"snow", L"雪"},
        {L"light snow", L"小雪"}, {L"thunderstorm", L"雷阵雨"}, {L"fog", L"雾"},
        {L"mist", L"雾"}, {L"haze", L"霾"}, {L"freezing rain", L"冻雨"},
    };
    for (auto& m : map) if (dl.find(m.first) != std::wstring::npos) return m.second;
    return d;
}
static void SendWthPack(std::wstring* summary, WthPack* pk) {
    if (summary) pk->summary = *summary;
    if (g_hwnd) { if (!PostMessageW(g_hwnd, WM_APP_WTHPACK, 0, (LPARAM)pk)) delete pk; }
    else delete pk;
}
// 面板与小条统一到同一个数据源。
// 原来面板走 wttr.in、小条走 open-meteo，同一时刻两边能差 3℃（面板 +12°C、小条 9°），
// 用户无从判断哪个是真值。现在两边共用下面这一个请求，温度/湿度/紫外线/描述完全一致。
#define WX_URL L"https://api.open-meteo.com/v1/forecast?latitude=36.06&longitude=103.83" \
    L"&current=temperature_2m,relative_humidity_2m,apparent_temperature,precipitation," \
    L"surface_pressure,pressure_msl,wind_speed_10m,wind_direction_10m,uv_index,weather_code" \
    L"&daily=sunrise,sunset&hourly=temperature_2m&forecast_days=2&timezone=Asia%2FShanghai"

// 严格版 JSON 数字解析：找不到 / 不是数字时返回 false（ParseJsonNum 用 -1 表示缺失，
// 会和真实的 -1℃ 混淆，这里不沿用）
static bool JNum(const std::wstring& s, const wchar_t* key, double& out) {
    std::wstring k = std::wstring(L"\"") + key + L"\"";
    size_t p = s.find(k);
    if (p == std::wstring::npos) return false;
    size_t i = s.find(L':', p);
    if (i == std::wstring::npos) return false;
    i++;
    while (i < s.size() && (s[i] == L' ' || s[i] == L'\t')) i++;
    bool neg = false;
    if (i < s.size() && s[i] == L'-') { neg = true; i++; }
    double v = 0; bool has = false;
    for (; i < s.size() && s[i] >= L'0' && s[i] <= L'9'; i++) { v = v * 10 + (s[i] - L'0'); has = true; }
    if (i < s.size() && s[i] == L'.') {
        i++; double f = 0.1;
        for (; i < s.size() && s[i] >= L'0' && s[i] <= L'9'; i++) { v += (s[i] - L'0') * f; f *= 0.1; has = true; }
    }
    if (!has) return false;
    out = neg ? -v : v;
    return true;
}
static std::wstring JStr(const std::wstring& s, const wchar_t* key) {
    std::wstring k = std::wstring(L"\"") + key + L"\"";
    size_t p = s.find(k);
    if (p == std::wstring::npos) return L"";
    size_t i = s.find(L':', p);
    if (i == std::wstring::npos) return L"";
    size_t q = s.find(L'"', i + 1);
    if (q == std::wstring::npos) return L"";
    size_t qe = s.find(L'"', q + 1);
    if (qe == std::wstring::npos) return L"";
    return s.substr(q + 1, qe - q - 1);
}
// 风向（气象角度，0=北、90=东）→ 八方位中文
static const wchar_t* WindDirText(double deg) {
    static const wchar_t* names[8] = { L"北", L"东北", L"东", L"东南", L"南", L"西南", L"西", L"西北" };
    int idx = (int)((deg + 22.5) / 45.0);
    idx %= 8; if (idx < 0) idx += 8;
    return names[idx];
}
// 月相：按儒略日 + 朔望月推算（换源后 wttr.in 的 emoji 没有了，本地算）
static double GregJD(int y, int m, int d, double hourUT) {
    if (m <= 2) { y -= 1; m += 12; }
    int A = y / 100, B = 2 - A + A / 4;
    return std::floor(365.25 * (y + 4716)) + std::floor(30.6001 * (m + 1)) + d + B - 1524.5 + hourUT / 24.0;
}
static const wchar_t* MoonPhaseToday() {
    SYSTEMTIME st; GetLocalTime(&st);
    // 兰州市固定 UTC+8（无夏令时），把本地时刻换算成 UT 再算儒略日
    double jd = GregJD(st.wYear, st.wMonth, st.wDay, (double)st.wHour - 8.0 + st.wMinute / 60.0);
    const double syn = 29.530588853;
    double age = std::fmod(jd - 2451550.1, syn);   // 2451550.1 = 2000-01-06 18:14 UT 新月
    if (age < 0) age += syn;
    static const wchar_t* ph[8] = { L"新月", L"蛾眉月", L"上弦月", L"盈凸月", L"满月", L"亏凸月", L"下弦月", L"残月" };
    int idx = (int)std::floor(age / syn * 8.0 + 0.5) % 8;
    return ph[idx];
}
// 面板不再自己发请求。原来面板一条线程、小条一条线程，两个请求各自插值，
// 同一时刻能差 1～3℃（面板 +7°C 湿度 26%、小条 8° 湿度 28%），用户没法判断哪个是真值。
// 现在只保留小条那一条请求，由它把面板要的全部字段一起带回来（见 BarPack / WeatherBarThreadProc）。
static void StartWeatherBar();      // 前置声明（实现在下方小条一节）
static void StartWeatherFetch() {
    // 面板刷新 / 整点播报 / 失败重试都走这里，但请求只有一个：20 秒内刚取过就直接用快照重绘，
    // 免得连点「刷新」把线程堆起来反复打同一个接口。
    unsigned long long now = GetTickCount64();
    if (g_barLast && now - g_barLast < 20000ULL) {
        if (g_weatherWnd && IsWindow(g_weatherWnd)) InvalidateRect(g_weatherWnd, NULL, TRUE);
        return;
    }
    // 已经有一条请求在飞：这条链路现在严格串行，点了刷新不能"看着没反应"又不说明原因
    if (g_barFetching) {
        static unsigned long long lastHint = 0;
        if (now - lastHint > 20000ULL) { lastHint = now; ShowBubble(L"天气正在更新…", 80); }
        return;
    }
    StartWeatherBar();
}
static void CheckHourlyWeather(HWND hwnd) {
    SYSTEMTIME st; GetLocalTime(&st);
    if (st.wHour != g_weatherLastHour) {   // 每小时整点播报一次今天天气
        g_weatherLastHour = st.wHour;
        PlayMeow(true);                        // 短喵一声提示
        StartWeatherFetch();
    }
}

// ============================================================
//  常驻天气小条（Open-Meteo，右下角 200×64）
// ============================================================
static void CreateWeatherSheet();   // 前置声明（天气面板在下方定义）
static std::wstring WmoCodeDesc(int code) {
    switch (code) {
        case 0: return L"晴";
        case 1: return L"大致晴朗"; case 2: return L"多云"; case 3: return L"阴";
        case 45: case 48: return L"雾";
        case 51: case 53: case 55: return L"毛毛雨";
        case 56: case 57: case 66: case 67: return L"冻雨";
        case 61: case 63: case 65: return L"雨";
        case 71: case 73: case 75: case 77: return L"雪";
        case 80: case 81: case 82: return L"阵雨";
        case 85: case 86: return L"阵雪";
        case 95: return L"雷暴";
        case 96: case 99: return L"雷暴冰雹";
        default: return L"多云";
    }
}
static DWORD WINAPI WeatherBarThreadProc(LPVOID) {
    std::wstring raw = HttpGetRetry(WX_URL, 3, 2000);   // 与小条/面板共用同一请求，两边数值必然一致
    BarPack* pk = new BarPack();
    pk->temp = L"--"; pk->hum = L"--"; pk->uv = L"--"; pk->desc = L"多云";
    if (!raw.empty()) {
        // 只在 "current" 对象内解析，避免命中 current_units 的字符串值
        size_t cur = raw.find(L"\"current\":");
        std::wstring c = (cur != std::wstring::npos) ? raw.substr(cur) : raw;
        // 哨兵从 -1 改为 -999（-1 是合法气温，缺字段时曾被当成 "-1°" 显示出来）
        size_t p = c.find(L"\"temperature_2m\"");  double t = (p != std::wstring::npos) ? ParseJsonNum(c, c.find(L':', p) + 1) : -999;
        p = c.find(L"\"relative_humidity_2m\"");   double h = (p != std::wstring::npos) ? ParseJsonNum(c, c.find(L':', p) + 1) : -1;
        p = c.find(L"\"uv_index\"");               double u = (p != std::wstring::npos) ? ParseJsonNum(c, c.find(L':', p) + 1) : -1;
        p = c.find(L"\"weather_code\"");           double wc = (p != std::wstring::npos) ? ParseJsonNum(c, c.find(L':', p) + 1) : -1;
        wchar_t b[32];
        // 负零归零。%.0f 把 -0.4 打成 "-0"，用户在天气面板/小条上直接看到 "-0°C"
        auto z0 = [](double v, double eps) { return (v > -eps && v < eps) ? 0.0 : v; };
        t = z0(t, 0.5); h = z0(h, 0.5); u = z0(u, 0.05);
        if (t >= -100) { swprintf(b, 32, L"%.0f°", t); pk->temp = b; } else pk->temp = L"--";
        if (h >= 0) { swprintf(b, 32, L"%.0f%%", h); pk->hum = b; } else pk->hum = L"--";
        if (u >= 0) { swprintf(b, 32, L"%.1f", u); pk->uv = b; } else pk->uv = L"--";
        pk->desc = (wc >= 0) ? WmoCodeDesc((int)wc) : L"多云";
        // ---- 面板卡片字段：全部从这一次响应里取，面板不再单独发请求 ----
        double f = 0, pc = 0, sp = 0, ws = 0, wd = 0;
        // 0 不带正号（否则显示 "+0°C"）
        if (t >= -100) { swprintf(b, 32, t == 0.0 ? L"0°C" : L"%+.0f°C", t); pk->panelTemp = b; } else pk->panelTemp = L"--";
        if (JNum(c, L"apparent_temperature", f)) { f = z0(f, 0.5); swprintf(b, 32, f == 0.0 ? L"0°C" : L"%+.0f°C", f); pk->feels = b; } else pk->feels = L"";
        if (JNum(c, L"wind_speed_10m", ws)) {
            ws = z0(ws, 0.5);
            JNum(c, L"wind_direction_10m", wd);
            swprintf(b, 32, L"%ls %.0fkm/h", WindDirText(wd), ws); pk->wind = b;
            swprintf(b, 32, L"%d级", WindLevel(ws)); pk->windLv = b;
        } else { pk->wind = L"--"; pk->windLv = L""; }
        if (JNum(c, L"precipitation", pc)) {
            if (pc <= 0) pk->rain = L"无雨";
            else { swprintf(b, 32, L"%.1fmm", pc); pk->rain = b; }
        } else pk->rain = L"无雨";
        if (u >= 0) { int u2 = (int)u; swprintf(b, 32, L"%ls（%d）", UvLevel(u2), u2); pk->uvPanel = b; } else pk->uvPanel = L"无数据";
        if (JNum(c, L"pressure_msl", sp) || JNum(c, L"surface_pressure", sp))
            { swprintf(b, 32, L"%.0fhPa", sp); pk->pres = b; }
        else pk->pres = L"--";
        // 日出日落只在 "daily" 对象里找：daily_units 里也有同名的 "sunrise":"iso8601"，
        // 直接在整段响应里搜会先命中单位字符串，结果被当成时间解析成 "--"。
        size_t d0 = raw.find(L"\"daily\":");
        std::wstring dz = (d0 != std::wstring::npos) ? raw.substr(d0) : raw;
        std::wstring sr = JStr(dz, L"sunrise"), ss = JStr(dz, L"sunset");
        size_t tp1 = sr.find(L'T'), tp2 = ss.find(L'T');
        pk->sunR = (tp1 != std::wstring::npos && sr.size() >= tp1 + 6) ? sr.substr(tp1 + 1, 5) : L"--";
        pk->sunS = (tp2 != std::wstring::npos && ss.size() >= tp2 + 6) ? ss.substr(tp2 + 1, 5) : L"--";
        pk->moon = MoonPhaseToday();
        std::wstring it = JStr(c, L"time");
        size_t tp = it.find(L'T');
        if (tp != std::wstring::npos && it.size() >= tp + 6) pk->time = it.substr(tp + 1, 5);
        else { SYSTEMTIME st; GetLocalTime(&st); swprintf(b, 32, L"%02d:%02d", st.wHour, st.wMinute); pk->time = b; }
        pk->summary = L"兰州今日：" + pk->desc + pk->panelTemp;
        // ---- 24 小时温度：只在 "hourly" 对象里解析，避免命中 current 的同名字段 ----
        size_t h0 = raw.find(L"\"hourly\":");
        if (h0 != std::wstring::npos) {
            std::wstring hz = raw.substr(h0);
            // 时间序列
            size_t tp = hz.find(L"\"time\":");
            if (tp != std::wstring::npos) {
                size_t q = hz.find(L'[', tp);
                size_t qe = (q != std::wstring::npos) ? hz.find(L']', q) : std::wstring::npos;
                if (q != std::wstring::npos && qe != std::wstring::npos) {
                    size_t i = q;
                    while (i < qe) {
                        size_t a = hz.find(L'\"', i);
                        if (a == std::wstring::npos || a > qe) break;
                        size_t b = hz.find(L'\"', a + 1);
                        if (b == std::wstring::npos || b > qe) break;
                        std::wstring ts = hz.substr(a + 1, b - a - 1);
                        int hh = 0;
                        size_t tt = ts.find(L'T');
                        if (tt != std::wstring::npos && ts.size() >= tt + 3) {
                            hh = (ts[tt + 1] - L'0') * 10 + (ts[tt + 2] - L'0');
                            if (hh >= 0 && hh <= 23) pk->hourOfDay.push_back(hh);
                        }
                        i = b + 1;
                    }
                }
            }
            // 温度序列
            size_t tp2 = hz.find(L"\"temperature_2m\":");
            if (tp2 != std::wstring::npos) {
                size_t q = hz.find(L'[', tp2);
                size_t qe = (q != std::wstring::npos) ? hz.find(L']', q) : std::wstring::npos;
                if (q != std::wstring::npos && qe != std::wstring::npos) {
                    size_t i = q + 1;
                    while (i < qe) {
                        while (i < qe && (hz[i] == L' ' || hz[i] == L',')) i++;
                        if (i >= qe) break;
                        if (hz.compare(i, 4, L"null") == 0) {
                            pk->temps.push_back(INT_MIN);
                            i += 4;
                            continue;
                        }
                        int sign = 1; int v = 0; bool any = false;
                        if (hz[i] == L'-') { sign = -1; i++; }
                        while (i < qe && hz[i] >= L'0' && hz[i] <= L'9') { v = v * 10 + (hz[i] - L'0'); i++; any = true; }
                        if (any) pk->temps.push_back(sign * v);
                        while (i < qe && hz[i] != L',') i++;
                        i++;
                    }
                }
            }
        }
    }
    if (g_hwnd) { if (!PostMessageW(g_hwnd, WM_APP_BARPACK, 0, (LPARAM)pk)) delete pk; } else delete pk;
    InterlockedExchange(&g_barFetching, 0);   // 请求结束，放行下一次
    return 0;
}
static void StartWeatherBar() {
    // 每次发起请求就重置 30 分钟计时。原来只有"超时后再拉"那条分支才写 g_barLast，
    // 而启动/点击刷新不走它 —— 开机 uptime 早超过 30 分钟，于是第一次定时器 tick 又立刻拉一遍，
    // 两个线程同时改同一组全局字符串，白跑一次请求还可能打架。
    //
    // 二次加固：整个程序只允许一条天气请求在飞。面板刷新、整点播报、30 分钟定时器、
    // 失败重试四个入口都会调到这里，之前没有在飞标记，连点刷新会同时起多条线程打同一个接口，
    // 谁后回包谁覆盖，面板和小条又会出现「同一时刻两个数」。现在用 g_barFetching 挡住。
    if (InterlockedCompareExchange(&g_barFetching, 1, 0) != 0) return;
    g_barLast = GetTickCount64();
    HANDLE h = CreateThread(NULL, 0, WeatherBarThreadProc, NULL, 0, NULL);
    if (h) CloseHandle(h);
    else InterlockedExchange(&g_barFetching, 0);
}
// 绘制小条（layered 逐像素 alpha，半透明圆角卡片）
static void PaintWeatherBar(HWND hwnd) {
    TracePhase(PH_BAR_PAINT);
    RECT rc; GetClientRect(hwnd, &rc); int w = rc.right, h = rc.bottom;
    using namespace Gdiplus;
    Bitmap bmp(w, h, PixelFormat32bppARGB);
    Graphics g(&bmp);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.Clear(Color(0, 0, 0, 0));
    // 半透明卡片
    LinearGradientBrush bg(RectF(0,0,(REAL)w,(REAL)h), Color(186, 28, 30, 42), Color(152, 18, 22, 32), 90.0f);
    GraphicsPath path;
    path.AddArc(0, 0, 20, 20, 180, 90); path.AddArc(w-20, 0, 20, 20, 270, 90);
    path.AddArc(w-20, h-20, 20, 20, 0, 90); path.AddArc(0, h-20, 20, 20, 90, 90); path.CloseFigure();
    g.FillPath(&bg, &path);

    SolidBrush wt(Color(255, 246, 246, 246));
    SolidBrush st(Color(220, 200, 210, 220));
    SolidBrush ts(Color(150, 150, 160, 172));
    Font fBig(L"Microsoft YaHei UI", 22, FontStyleRegular, UnitPixel);
    Font f1(L"Microsoft YaHei UI", 15, FontStyleRegular, UnitPixel);
    Font f2(L"Microsoft YaHei UI", 12, FontStyleRegular, UnitPixel);
    Font f3(L"Microsoft YaHei UI", 9, FontStyleRegular, UnitPixel);

    // 第一行：温度（大）+ 描述
    g.DrawString(g_barTemp.c_str(), -1, &fBig, PointF(14, 8), &wt);
    g.DrawString(g_barDesc.c_str(), -1, &f1, PointF(84, 16), &wt);
    std::wstring line2 = L"湿度 " + g_barHum + L"   紫外线 " + g_barUV;
    g.DrawString(line2.c_str(), -1, &f2, PointF(w - 132, 18), &st);

    // ---- 24 小时温度折线 ----
    const int PX = 16, PY = 56, PW = w - 32, PH = 38;
    int n = (int)g_barTemps.size();
    if (n >= 6) {
        // 从当前小时切 24 个点
        SYSTEMTIME now; GetLocalTime(&now);
        int start = 0;
        for (int i = 0; i < (int)g_barHours.size(); i++) {
            if (g_barHours[i] == (int)now.wHour) { start = i; break; }
        }
        if (start + 24 > n) start = (n > 24) ? n - 24 : 0;
        int cnt = (n - start > 24) ? 24 : n - start;
        // 温度范围，留 4 度余量避免折线贴边
        int mn = INT_MAX, mx = INT_MIN;
        for (int i = 0; i < cnt; i++) {
            int v = g_barTemps[start + i];
            if (v == INT_MIN) continue;
            if (v < mn) mn = v;
            if (v > mx) mx = v;
        }
        if (mn == INT_MAX) { mn = 0; mx = 1; }
        // 右下角「高 x° 低 x°」原来读的是下面补边后的 mn/mx ——
        // 温差小的时候（补到 6 度跨度）会把真实极值夸大，比如实际 6~8 显示成「高 10 低 4」。
        // 补边只该影响纵轴刻度，文字必须报真实值，所以先存一份真值。
        int realMn = mn, realMx = mx;
        if (mx - mn < 6) { int mid = (mn + mx) / 2; mn = mid - 3; mx = mid + 3; }
        REAL xs = (REAL)PX, xe = (REAL)(PX + PW);
        REAL step = (cnt > 1) ? (xe - xs) / (REAL)(cnt - 1) : 0;
        REAL ys = (REAL)PY, ye = (REAL)(PY + PH);
        auto yFor = [&](int v) -> REAL {
            REAL r = (REAL)(v - mn) / (REAL)(mx - mn);
            return ye - r * (ye - ys);
        };
        // 昼夜底色段 —— 6:00~18:00 暖色，其余冷色，铺在折线下面当背景
        for (int i = 0; i + 1 < cnt; i++) {
            int hh = g_barHours[start + i];
            if (hh == INT_MIN) continue;
            bool day = (hh >= 6 && hh < 18);
            SolidBrush sb(day ? Color(30, 255, 214, 140) : Color(28, 110, 145, 205));
            REAL x0 = xs + step * (REAL)i, x1 = xs + step * (REAL)(i + 1);
            g.FillRectangle(&sb, RectF(x0, ys, x1 - x0, ye - ys));
        }
        // 基线
        Pen base(Color(70, 200, 210, 220), 1.0f);
        g.DrawLine(&base, xs, ye + 1, xe, ye + 1);
        // 折线（分段画，跳过 null）
        Pen lp(Color(230, 255, 176, 92), 2.0f);
        lp.SetLineJoin(LineJoinRound);
        REAL lastX = 0, lastY = 0; bool hasLast = false;
        GraphicsPath filled;
        REAL firstX = 0, firstY = 0, prevX = 0, prevY = 0; bool hasFirst = false;
        for (int i = 0; i < cnt; i++) {
            int v = g_barTemps[start + i];
            if (v == INT_MIN) { hasLast = false; continue; }
            REAL x = xs + step * (REAL)i, y = yFor(v);
            if (hasLast) g.DrawLine(&lp, lastX, lastY, x, y);
            if (!hasFirst) { firstX = x; firstY = y; hasFirst = true; }
            prevX = x; prevY = y;
            lastX = x; lastY = y; hasLast = true;
        }
        // 折线下方柔光填充
        if (hasFirst) {
            filled.AddLine(firstX, ye, firstX, firstY);
            GraphicsPath inner;
            hasLast = false;
            REAL lx = 0, ly = 0;
            for (int i = 0; i < cnt; i++) {
                int v = g_barTemps[start + i];
                if (v == INT_MIN) { hasLast = false; continue; }
                REAL x = xs + step * (REAL)i, y = yFor(v);
                if (hasLast) filled.AddLine(lx, ly, x, y);
                lx = x; ly = y; hasLast = true;
            }
            filled.AddLine(prevX, prevY, prevX, ye);
            filled.CloseFigure();
            LinearGradientBrush fb(RectF(xs, ys, xe - xs, ye - ys), Color(56, 255, 176, 92), Color(6, 255, 176, 92), 90.0f);
            g.FillPath(&fb, &filled);
        }
        // 当前小时标记
        if (cnt > 0) {
            int cv = g_barTemps[start];
            if (cv != INT_MIN) {
                REAL cx = xs, cy = yFor(cv);
                SolidBrush dot(Color(255, 255, 196, 120));
                g.FillEllipse(&dot, cx - 3.5f, cy - 3.5f, 7.0f, 7.0f);
                SolidBrush halo(Color(90, 255, 176, 92));
                g.FillEllipse(&halo, cx - 7.0f, cy - 7.0f, 14.0f, 14.0f);
            }
        }
        // 时间刻度：现在 / +12 / +24
        // 原来画 0/6/12/18 四个刻度，最右侧那个和右下角"高 x° 低 x°"压在一起
        // （380px 宽的小条上两者只差几个像素），减到三个刻度，右侧留给温度提示。
        SolidBrush tick(Color(150, 160, 168, 180));
        for (int k = 0; k <= 2; k++) {
            int idx = k * 12;
            if (idx >= cnt) break;
            int hh = g_barHours[start + idx];
            wchar_t tb[16]; swprintf(tb, 16, L"%02d", hh);
            REAL rx = xs + step * (REAL)idx;
            REAL tw = 14;
            g.DrawString(tb, -1, &f3, PointF(rx - tw / 2, (REAL)(PY + PH + 3)), &tick);
        }
        // 右侧最高/最低提示
        wchar_t hi[24]; swprintf(hi, 24, L"高 %d° 低 %d°", realMx, realMn);
        g.DrawString(hi, -1, &f3, PointF((REAL)(w - 84), (REAL)(h - 15)), &tick);
    } else {
        g.DrawString(L"温度曲线加载中…", -1, &f3, PointF((REAL)PX, (REAL)(PY + 12)), &ts);
        g.DrawString(L"刷新", -1, &f3, PointF((REAL)(w - 34), (REAL)(h - 15)), &ts);
    }
    // 右上角关闭钮（用户反馈天气小条这条常驻的关不掉）


    HBITMAP hbmp = NULL;
    bmp.GetHBITMAP(Color(0,0,0,0), &hbmp);
    HDC mdc = CreateCompatibleDC(NULL);
    HBITMAP old = (HBITMAP)SelectObject(mdc, hbmp);
    SIZE sz = { w, h }; POINT spt = { 0, 0 };
    BLENDFUNCTION bf;
    bf.BlendOp = AC_SRC_OVER; bf.BlendFlags = 0; bf.SourceConstantAlpha = 255; bf.AlphaFormat = AC_SRC_ALPHA;
    UpdateLayeredWindow(hwnd, mdc, NULL, &sz, mdc, &spt, 0, &bf, ULW_ALPHA);
    SelectObject(mdc, old); DeleteDC(mdc); DeleteObject(hbmp);
}
static void SetWeatherBar(bool on);      // 提前声明：天气小条右上角 × 会用到
static void DestroyWeatherBar();
static LRESULT CALLBACK WeatherBarProc(HWND hwnd, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
        case WM_PAINT: { PAINTSTRUCT ps; BeginPaint(hwnd, &ps); EndPaint(hwnd, &ps); PaintWeatherBar(hwnd); return 0; }
        case WM_LBUTTONUP: { StartWeatherBar(); PaintWeatherBar(hwnd); return 0; }   // 点击刷新
        case WM_RBUTTONUP: if (g_hwnd) CreateWeatherSheet(); return 0;              // 右键开天气面板
        case WM_APP_WEATHERBAR: PaintWeatherBar(hwnd); return 0;
    }
    return DefWindowProcW(hwnd, m, wp, lp);
}
static void CreateWeatherBar() {
    if (g_weatherBar && IsWindow(g_weatherBar)) return;
    RECT wa; SystemParametersInfo(SPI_GETWORKAREA, 0, &wa, 0);
    int w = 380, h = 112;      // 加 24 小时温度折线，条子加宽加高
    HWND wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        L"DajuWeatherBarWnd", L"天气小条", WS_POPUP,
        wa.right - w - 8, wa.bottom - h - 8, w, h, NULL, NULL, g_hInst, NULL);
    if (wnd) { g_weatherBar = wnd; ShowWindow(wnd, SW_SHOW); PaintWeatherBar(wnd); StartWeatherBar(); }
}
static void DestroyWeatherBar() {
    if (g_weatherBar && IsWindow(g_weatherBar)) { DestroyWindow(g_weatherBar); }
    g_weatherBar = NULL;
}

// ============================================================
//  桌面便签（可编辑文本，右下角，位置记忆）
// ============================================================
static void WriteUtf8File(const std::wstring& path, const std::wstring& s);
static void AppendUtf8File(const std::wstring& path, const std::wstring& s);
static std::wstring ReadUtf8File(const std::wstring& path);

// ============================================================
// v7.0 数据目录基准改为 exe 所在目录
//  以前所有数据路径写死 C:\DesktopPet\data，换电脑或改名目录后
//  便签 / 剪贴板 / 番茄钟 / 待办 全部读不到也写不进，这里统一改为
//  <exe目录>\data\，并在首次启动时把旧位置的数据自动搬过来
// ============================================================
static std::wstring g_baseDir;    // exe 所在目录（含尾部反斜杠）
static std::wstring g_dataDir;    // <exe目录>\data 子目录
// 崩溃处理器专用的裸缓冲。异常上下文里堆可能已经被踩坏，那里再构造
// std::wstring 等于在废墟上搭房子，所以路径在正常启动阶段就算好存在静态数组里。
static wchar_t g_crashDir[MAX_PATH] = {0};
static volatile DWORD g_procStartTick = 0;   // 进程启动 tick，崩溃日志里算真实存活时长
static bool g_crashRecallShown = false;
static bool g_safeMode = false;      // 崩点自愈——安全模式
static bool g_safeManual = false;    // 安全模式是不是用户在家面板手动开的
static std::wstring g_crashRecall;
static int  g_crashHits = 0;
static DWORDLONG g_appStartTick = 0;
static bool g_crashHitsCleared = false;
static wchar_t g_crashExe[MAX_PATH] = {0};
static wchar_t g_crashLegacyLog[MAX_PATH] = {0};
static const std::wstring& SelfExe() {
    static std::wstring p;
    if (p.empty()) { wchar_t b[MAX_PATH] = {0}; GetModuleFileNameW(NULL, b, MAX_PATH); p = b; }
    return p;
}
static std::wstring DP(const std::wstring& name) { return g_dataDir + name; }
static std::wstring SkinRoot() { return g_dataDir + L"skins\\"; }   // 皮肤目录（g_dataDir 到位后才定义）
static std::wstring AP(const std::wstring& name) { return g_baseDir + name; }

// ---------- 自身资源曲线采样 ----------
// 常驻内存从 34MB 涨到 49MB，只看单次读数判断不了是稳态还是缓慢上涨。
// 每 5 分钟往 data\mem.log 追加一行（工作集 / GDI 对象 / USER 对象 / 句柄数），
// 文件超过 256KB 就清空重来，避免无限增长。
static void AppendMemLog() {
    CreateDirectoryW(g_dataDir.c_str(), NULL);
    PROCESS_MEMORY_COUNTERS pmc;
    ZeroMemory(&pmc, sizeof(pmc));
    pmc.cb = sizeof(pmc);
    if (!K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) return;
    DWORD gdi = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    DWORD usr = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
    DWORD hd = 0;
    GetProcessHandleCount(GetCurrentProcess(), &hd);
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t line[256];
    swprintf(line, 256, L"%04d-%02d-%02d %02d:%02d:%02d  WS=%luKB  GDI=%lu  USER=%lu  HANDLE=%lu\r\n",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
             (unsigned long)(pmc.WorkingSetSize / 1024), gdi, usr, hd);
    std::wstring path = DP(L"mem.log");
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa) && fa.nFileSizeLow > 256 * 1024)
        DeleteFileW(path.c_str());
    int uu = WideCharToMultiByte(CP_UTF8, 0, line, -1, NULL, 0, NULL, NULL);
    if (uu <= 1) return;
    std::string u((size_t)uu - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, line, -1, &u[0], uu - 1, NULL, NULL);
    HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, NULL,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD wr = 0;
        WriteFile(h, u.c_str(), (DWORD)u.size(), &wr, NULL);
        CloseHandle(h);
    }
}
// 启动先落一行基线（仅当文件不存在时），用来确认曲线通道本身是通的，
// 而不是等挂机 5 分钟再看有没有文件，白等。
static void AppendMemLogIfMissing() {
    std::wstring path = DP(L"mem.log");
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) AppendMemLog();
}
static void MigrateLegacyData() {
    const std::wstring legacy = L"C:\\DesktopPet\\data";
    if (g_dataDir == legacy + L"\\") return;                                     // 老位置就是当前位置，无需搬
    if (GetFileAttributesW(legacy.c_str()) == INVALID_FILE_ATTRIBUTES) return;   // 老位置不存在
    WIN32_FIND_DATAW fd; bool hasNew = false;
    HANDLE hf = FindFirstFileW((g_dataDir + L"*").c_str(), &fd);
    if (hf != INVALID_HANDLE_VALUE) {
        do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) { hasNew = true; break; } } while (FindNextFileW(hf, &fd));
        FindClose(hf);
    }
    if (hasNew) return;                                                          // 新位置已有数据，不覆盖
    hf = FindFirstFileW((legacy + L"\\*").c_str(), &fd);
    if (hf == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        CopyFileW((legacy + L"\\" + fd.cFileName).c_str(), (g_dataDir + fd.cFileName).c_str(), FALSE);
    } while (FindNextFileW(hf, &fd));
    FindClose(hf);
}
static void InitBasePath() {
    std::wstring full = SelfExe();
    size_t pos = full.find_last_of(L'\\');
    g_baseDir = (pos == std::wstring::npos) ? full : full.substr(0, pos + 1);
    g_dataDir = g_baseDir + L"data\\";
    CreateDirectoryW(g_dataDir.c_str(), NULL);
    // 崩溃目录与自身路径提前固化到裸缓冲（供异常处理器零分配使用）
    wcsncpy(g_crashExe, full.c_str(), MAX_PATH - 1);
    swprintf(g_crashDir, MAX_PATH - 1, L"%lsdata\\crash\\", g_baseDir.c_str());
    swprintf(g_crashLegacyLog, MAX_PATH - 1, L"%lsdata\\crash.log", g_baseDir.c_str());
    CreateDirectoryW(g_crashDir, NULL);
    MigrateLegacyData();
}

// ============================================================
//  在线更新（2026-11-30 起，Daju_N 口径）
//  设计口径（写在这里，避免以后又回到"让用户自己去 GitHub 找包"）：
//   1) 只信一份 version.json（扁平 JSON，由 build.ps1 每次编译后自动生成），
//      不再从 tag 字符串里猜版本；
//   2) 检查通道：GitHub raw → ghfast.top 镜像 raw；Gitee 常量留空则跳过
//      （码云单附件限 100MB，241MB 的完整包上不去，只能放元数据+小包）；
//   3) 版本比较只用 build 整数 + seq，绝不比 exe 哈希——MinGW 链接写时间戳，
//      同源码重编哈希就变，比哈希会天天提示更新（2026-11-29 已踩过一次）；
//   4) 增量更新只下 4MB 的 Daju.exe；依赖没变时不需要整包，
//      整包链接只作为"下不动/装不上"的兜底入口；
//   5) 下载在后台线程，SHA256 校验通过才落地；替换交给一条 .bat 在进程退出后做，
//      .bat 里带失败回滚（Daju.old.exe 改回来），不静默失败。
// ============================================================
static const wchar_t* kUpdGiteeRaw  = L"";   // 码云仓建好后填：https://gitee.com/<user>/<repo>/raw/master/version.json
static const wchar_t* kUpdGhRaw     = L"https://raw.githubusercontent.com/Daju-cpp/Daju-download/main/version.json";
static const wchar_t* kUpdGhFastRaw = L"https://ghfast.top/https://raw.githubusercontent.com/Daju-cpp/Daju-download/main/version.json";
static const wchar_t* kUpdGhFastExe = L"https://ghfast.top/https://github.com/Daju-cpp/Daju-download/releases/latest/download/Daju.exe";
static const wchar_t* kUpdGhExe     = L"https://github.com/Daju-cpp/Daju-download/releases/latest/download/Daju.exe";
static const wchar_t* kUpdPage      = L"https://github.com/Daju-cpp/Daju-download/releases/latest";

static volatile LONG g_updBusy = 0;      // 检查线程在飞
static volatile LONG g_updTestMode = 0;  // 自检模式：不往界面发更新消息（避免弹框卡住退出）
static volatile LONG g_updDlBusy = 0;    // 下载线程在飞（防止连点两次起两个线程写同一个文件）
static bool  g_updManual = false;        // 本次是用户手动点的
// 2026-12-02 稳定性加固（S3）：更新元数据不再让检查线程直接写全局串。
// 原来 UpdCheckProc 在后台线程里直接赋值 g_updRemoteName / g_updExeUrl 等 std::wstring，
// 而下载线程 UpdDlProc 会从同一批全局读 exe_url / exe_sha256 去下载和校验。
// std::wstring 赋值是“先释放旧缓冲、再换新缓冲”，一旦两边交叠，下载线程拿到的 c_str()
// 就指向已释放内存 —— 概率性 0xC0000005，或堆被踩坏很久之后才崩。
// 现在改成：检查线程只填一份堆上的快照（UpdMeta），随 WM_APP_UPDATE 的 lParam 交给
// 界面线程落地；下载线程开工前把自己的 url/sha 拷走，谁都不再共享可变全局串。
struct UpdMeta {
    int build = 0;
    std::wstring name, seq, exeUrl, exeSha, fullUrl, notes;
};
struct UpdDlTask { std::wstring url, sha; };
static int   g_updRemoteBuild = 0;       // 远端 build（0=没取到）——只由界面线程写
static std::wstring g_updRemoteName;     // 远端对外版本名，如 Daju_2
static std::wstring g_updRemoteSeq;      // 远端 seq，如 261130-1
static std::wstring g_updExeUrl, g_updExeSha, g_updFullUrl, g_updNotes;
static volatile LONG g_updPct = -1;      // 下载进度（-1=没在下）

// 扁平 JSON 取值：够用就行，不为一份 4 字段的配置文件引第三方库。
static std::wstring UpdJStr(const std::wstring& js, const wchar_t* key) {
    std::wstring k = L"\"" + std::wstring(key) + L"\"";
    size_t p = js.find(k);
    if (p == std::wstring::npos) return L"";
    p = js.find(L':', p + k.size());
    if (p == std::wstring::npos) return L"";
    p++;
    while (p < js.size() && (js[p] == L' ' || js[p] == L'\t' || js[p] == L'\r' || js[p] == L'\n')) p++;
    if (p >= js.size()) return L"";
    if (js[p] == L'"') {
        size_t q = js.find(L'"', p + 1);
        if (q == std::wstring::npos) return L"";
        std::wstring out = js.substr(p + 1, q - p - 1);
        std::wstring un;
        for (size_t i = 0; i < out.size(); i++) {
            if (out[i] == L'\\' && i + 1 < out.size()) {
                wchar_t c = out[++i];
                if (c == L'n') un += L'\n';
                else if (c == L't') un += L'\t';
                else un += c;
            } else un += out[i];
        }
        return un;
    }
    size_t e = p;
    while (e < js.size() && js[e] != L',' && js[e] != L'}' && js[e] != L'\r' && js[e] != L'\n') e++;
    std::wstring num = js.substr(p, e - p);
    while (!num.empty() && (num.back() == L' ' || num.back() == L'\t')) num.pop_back();
    return num;
}
static int UpdJInt(const std::wstring& js, const wchar_t* key) {
    std::wstring v = UpdJStr(js, key);
    if (v.empty()) return 0;
    return _wtoi(v.c_str());
}
// SHA256（CryptoAPI）。MinGW -mwindows 默认链 advapi32，不用改链接参数。
static std::wstring Sha256Hex(const std::wstring& path) {
    std::wstring out;
    HCRYPTPROV prov = 0;
    if (!CryptAcquireContextW(&prov, NULL, NULL, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) return out;
    HCRYPTHASH h = 0;
    if (!CryptCreateHash(prov, CALG_SHA_256, 0, 0, &h)) { CryptReleaseContext(prov, 0); return out; }
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        BYTE* buf = (BYTE*)malloc(64 * 1024);
        if (buf) {
            DWORD rd = 0;
            while (ReadFile(f, buf, 64 * 1024, &rd, NULL) && rd > 0) CryptHashData(h, buf, rd, 0);
            free(buf);
        }
        CloseHandle(f);
    }
    BYTE dg[32]; DWORD dgLen = sizeof(dg);
    if (CryptGetHashParam(h, HP_HASHVAL, dg, &dgLen, 0)) {
        wchar_t hex[65]; hex[64] = 0;
        for (int i = 0; i < 32; i++) swprintf(hex + i * 2, 3, L"%02X", dg[i]);
        out = hex;
    }
    CryptDestroyHash(h);
    CryptReleaseContext(prov, 0);
    return out;
}
// 流式下载（不用 HttpGet：那是个 2MB 上限的字符串接口，装不下 4MB 的 exe）
static bool UpdDownloadFile(const std::wstring& url, const std::wstring& path) {
    bool ok = false;
    HINTERNET net = InternetOpenW(L"大橘桌宠更新/1.0", INTERNET_OPEN_TYPE_DIRECT, NULL, NULL, 0);
    if (!net) return false;
    DWORD tmo = 15000;
    InternetSetOptionW(net, INTERNET_OPTION_CONNECT_TIMEOUT, &tmo, sizeof(tmo));
    InternetSetOptionW(net, INTERNET_OPTION_RECEIVE_TIMEOUT, &tmo, sizeof(tmo));
    HINTERNET u = InternetOpenUrlW(net, url.c_str(), NULL, 0,
                                   INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE, 0);
    if (u) {
        DWORD total = 0, tl = sizeof(total);
        HttpQueryInfoW(u, HTTP_QUERY_CONTENT_LENGTH | HTTP_QUERY_FLAG_NUMBER, &total, &tl, NULL);
        HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            char buf[64 * 1024]; DWORD rd = 0; unsigned long long got = 0; ok = true;
            while (InternetReadFile(u, buf, sizeof(buf), &rd) && rd > 0) {
                DWORD wr = 0;
                if (!WriteFile(f, buf, rd, &wr, NULL) || wr != rd) { ok = false; break; }
                got += rd;
                if (total > 0) InterlockedExchange(&g_updPct, (LONG)(got * 100 / total));
            }
            if (got < 100 * 1024) ok = false;      // 明显的错误页/空响应
            CloseHandle(f);
            if (!ok) DeleteFileW(path.c_str());
        }
        InternetCloseHandle(u);
    }
    InternetCloseHandle(net);
    return ok;
}
// 取元数据：先看 data\upd_override.json（自检用，存在就用它，不联网），再走三条通道。
static void UpdLoadMeta(std::wstring& js) {
    std::wstring ov = DP(L"upd_override.json");
    if (GetFileAttributesW(ov.c_str()) != INVALID_FILE_ATTRIBUTES) {
        js = ReadUtf8File(ov);
        if (!js.empty()) { LogEvent(L"update: 使用 upd_override.json（自检模式）"); return; }
    }
    // 顺序按「本机实际连通性」排：raw.githubusercontent.com 在这里常被重置，等它超时白耗 7 秒；
    // ghfast 镜像先试，拿不到再回原生地址，最后才是码云。三条都空才算检查失败。
    const wchar_t* urls[3] = { kUpdGhFastRaw, kUpdGhRaw, kUpdGiteeRaw };
    for (int i = 0; i < 3 && js.empty(); i++) {
        if (!urls[i] || !urls[i][0]) continue;
        js = HttpGet(urls[i]);
    }
}
static DWORD WINAPI UpdCheckProc(LPVOID p) {
    bool manual = (p != NULL);
    std::wstring js;
    UpdLoadMeta(js);
    UpdMeta* m = new UpdMeta();                  // 只填自己这份，不碰界面线程的全局串
    if (!js.empty()) {
        int b = UpdJInt(js, L"build");
        if (b > 0) {
            m->build   = b;
            m->name    = UpdJStr(js, L"name");
            m->seq     = UpdJStr(js, L"seq");
            m->exeUrl  = UpdJStr(js, L"exe_url");
            m->exeSha  = UpdJStr(js, L"exe_sha256");
            m->fullUrl = UpdJStr(js, L"full_url");
            m->notes   = UpdJStr(js, L"notes");
        }
    }
    HWND h = FindWindowW(L"DajuDesktopPetWnd", NULL);
    if (h) {
        if (!PostMessageW(h, WM_APP_UPDATE, manual ? 1 : 0, (LPARAM)m)) delete m;   // 投不过去自己收
    } else delete m;
    InterlockedExchange(&g_updBusy, 0);
    return 0;
}
static DWORD WINAPI UpdDlProc(LPVOID p) {
    std::wstring url, sha;
    if (p) {                                   // 正常路径：用界面线程拷给我的那份
        UpdDlTask* t = (UpdDlTask*)p;
        url = t->url; sha = t->sha;
        delete t;
    } else {                                   // 自检路径（--upd-dl-test）：调用方就是写方，读全局等价于读局部
        url = g_updExeUrl; sha = g_updExeSha;
    }
    std::wstring dir = DP(L"update\\");
    CreateDirectoryW(dir.c_str(), NULL);
    std::wstring tmp = dir + L"Daju_new.exe";
    bool ok = false;
    if (!url.empty()) ok = UpdDownloadFile(url, tmp);
    if (!ok && kUpdGhFastExe[0]) {          // 主源失败换镜像再试一次
        InterlockedExchange(&g_updPct, 0);
        ok = UpdDownloadFile(kUpdGhFastExe, tmp);
    }
    if (!ok && kUpdGhExe[0]) {
        InterlockedExchange(&g_updPct, 0);
        ok = UpdDownloadFile(kUpdGhExe, tmp);
    }
    // SHA 校验：主源下来但内容损坏（代理插广告、半截文件）时，原来直接判失败——
    // 明明镜像还能用，却让用户看到「更新失败」。现在换镜像各重下一次再验，两次都不对才认失败。
    auto shaMatch = [&]() -> bool {
        if (sha.empty()) return true;                 // 元数据没给 sha：只能信下载完成
        std::wstring got = Sha256Hex(tmp);
        return got.size() == sha.size() && _wcsicmp(got.c_str(), sha.c_str()) == 0;
    };
    if (ok && !shaMatch()) {
        LogEvent(L"update: SHA256 不一致，换镜像重下");
        DeleteFileW(tmp.c_str());
        InterlockedExchange(&g_updPct, 0);
        ok = false;
        if (kUpdGhFastExe[0]) ok = UpdDownloadFile(kUpdGhFastExe, tmp);
        if (!ok && kUpdGhExe[0]) { InterlockedExchange(&g_updPct, 0); ok = UpdDownloadFile(kUpdGhExe, tmp); }
        if (ok && !shaMatch()) {
            LogEvent(L"update: 镜像重下后 SHA256 仍不一致，丢弃下载");
            DeleteFileW(tmp.c_str());
            ok = false;
        }
    }
    InterlockedExchange(&g_updPct, ok ? 100 : -1);   // 和其它 4 处一致：进度只能走 Interlocked，界面线程在并发读
    HWND h = FindWindowW(L"DajuDesktopPetWnd", NULL);
    if (h && !g_updTestMode) PostMessageW(h, WM_APP_UPDDONE, ok ? 1 : 0, 0);
    InterlockedExchange(&g_updDlBusy, 0);
    return 0;
}

// 自动检查的节流：GitHub 匿名接口是 60 次/小时/IP，用户频繁开关大橘会把额度打光，
// 现象是「检查失败：连不上更新源」但网络其实是好的。所以记一个上次检查的绝对秒数，
// 一小时内自动检查直接跳过；手动点「检查更新」不受这个限制。
static const long long kUpdAutoMinGap = 60LL * 60LL;
static std::wstring UpdStateRead(const std::wstring& path);
static long long UpdLastSec();
static void UpdLastSave(long long s);
// 写状态 + 立刻重画：面板开着的时候，状态必须在面板里当场看得见，
// 不能等下一条 Tick 或下一次界面重绘（否则还是「点了没反应」）。
static void UpdSetStatus(const std::wstring& s) {
    g_updStatus = s;
    g_updStatusRev++;                                   // 让 HomeControls 的缓存失效，文案才换得掉
    if (g_homeWnd && IsWindow(g_homeWnd)) RenderGlassSheet(g_homeWnd);
    if (g_hwnd && IsWindow(g_hwnd)) Redraw(g_hwnd);
}
static void UpdStartCheck(bool manual) {
    if (InterlockedCompareExchange(&g_updBusy, 1, 0) != 0) {
        if (manual) { ShowBubble(L"正在检查更新，稍等一下喵", 160); UpdSetStatus(L"正在检查更新…"); }
        return;
    }
    g_updManual = manual;
    if (manual) { ShowBubble(L"正在检查更新…", 160); UpdSetStatus(L"正在检查更新…"); }
    UpdLastSave((long long)time(NULL));   // 记下这次检查时间，给自动检查做 1 小时节流用
    HANDLE th = CreateThread(NULL, 0, UpdCheckProc, manual ? (LPVOID)1 : NULL, 0, NULL);
    if (th) CloseHandle(th);
    else InterlockedExchange(&g_updBusy, 0);
}
static void UpdStartDownload() {
    InterlockedExchange(&g_updPct, 0);
    // 重入保护：下载中再点一次，会开第二个线程往同一个文件里写，最后两个线程互相踩。
    if (InterlockedCompareExchange(&g_updDlBusy, 1, 0) != 0) {
        ShowBubble(L"已经在下载了，等它下完喵", 160);
        return;
    }
    ShowBubble(L"开始下载新版本，别关电脑喵", 200);
    UpdDlTask* task = new UpdDlTask();         // 拷一份走：下载线程不再读全局串
    task->url = g_updExeUrl;
    task->sha = g_updExeSha;
    HANDLE th = CreateThread(NULL, 0, UpdDlProc, task, 0, NULL);
    if (th) CloseHandle(th);
    else { delete task; InterlockedExchange(&g_updDlBusy, 0); }
}
// 自动检查的入口：过了节流窗口才真去查。手动点「检查更新」走 UpdStartCheck(true)，不受节流影响。
static void UpdAutoCheckIfDue() {
    long long last = UpdLastSec();
    long long now = (long long)time(NULL);
    if (last > 0 && now >= last && now - last < kUpdAutoMinGap) {
        LogEvent(L"update: 距上次检查不足 1 小时，自动检查跳过");
        return;
    }
    UpdStartCheck(false);
}
// 启动后 40 秒再查一次。放这么晚是因为启动头 30 秒本身在忙（素材解码/皮肤/天气），
// 这时候再叠一条网络请求会拖慢启动，而用户前 40 秒也不可能去点检查更新。
static DWORD WINAPI UpdAutoProc(LPVOID) {
    Sleep(40000);
    if (g_updTestMode) return 0;   // 自检进程里不跑自动检查，免得和自检线程抢同一批全局变量
    // 替换成功后 .bat 会把旧版留成 Daju.old.exe 当回滚用；新版能跑到 40 秒说明没崩，
    // 这时候再把 4MB 的旧 exe 删掉，免得用户机器上一直躺一个残包。
    {
        std::wstring old = g_baseDir + L"Daju.old.exe";
        DWORD attr = GetFileAttributesW(old.c_str());
        if (attr != INVALID_FILE_ATTRIBUTES) {
            if (DeleteFileW(old.c_str())) LogEvent(L"update: 新版已稳定运行，删掉 Daju.old.exe");
        }
    }
    UpdAutoCheckIfDue();
    // 大橘常年挂机不关，只在启动时查一次的话，装完就永远看不到后面的热修。
    // 所以之后每隔一段时间再静默查一次（只打托盘气泡，不弹窗、不下载）。
    for (;;) {
        Sleep(1000u * 60u * 60u * 6u);   // 6 小时
        if (g_updTestMode) return 0;
        UpdAutoCheckIfDue();
    }
    return 0;
}
// 新旧判断的唯一口径：build 大即升；build 相等则 seq 字符串大（同格式 YYMMDD-N，字典序即时间序）即升。
// 检查结果和自检输出都走这里，免得两处判断不一致。
static bool UpdSeqNewer(int rb, const std::wstring& rs) {
    // 本地 seq 已经比远端新 → 本地就是更新的小版本（可能改了还没发），此时哪怕远端 build 更大
    // 也不能把用户往回拽。这是 build 31 桥值带来的真问题：所有 build 30 的新客户端都会
    // 被判定「有更新」，然后被拉回 seq 更旧的包。seq 倒挂一律判最新。
    if (!rs.empty() && wcscmp(rs.c_str(), kAppSeq) < 0) return false;
    if (rb > kAppBuild) return true;
    if (rb == kAppBuild && !rs.empty() && wcscmp(rs.c_str(), kAppSeq) > 0) return true;
    return false;
}
// 自检入口（--upd-test）：不弹任何窗，把取到的元数据落到 data\upd_test.txt 后退出。
// 用来在不点界面的情况下验证"三条通道能不能拿到 version.json、字段解析对不对"。
static DWORD WINAPI UpdTestProc(LPVOID) {
    std::wstring js;
    UpdLoadMeta(js);
    std::wstring out;
    if (js.empty()) {
        out = L"fetch=FAIL\r\n";
    } else {
        out = L"fetch=OK\r\n";
        out += L"name=" + UpdJStr(js, L"name") + L"\r\n";
        out += L"build=" + std::to_wstring(UpdJInt(js, L"build")) + L"\r\n";
        out += L"seq=" + UpdJStr(js, L"seq") + L"\r\n";
        out += L"exe_url=" + UpdJStr(js, L"exe_url") + L"\r\n";
        out += L"exe_sha256=" + UpdJStr(js, L"exe_sha256") + L"\r\n";
        out += L"local_build=" + std::to_wstring(kAppBuild) + L"\r\n";
        out += L"local_seq=" + std::wstring(kAppSeq) + L"\r\n";
        bool need = UpdSeqNewer(UpdJInt(js, L"build"), UpdJStr(js, L"seq"));
        // 自检也要走和界面同一套「sha 与自己相同就算最新」的判断，否则自检说 yes、
        // 界面上却不弹框，容易被当成 bug（本轮就被这种口径不一致误导过一次）。
        bool isSelf = false;
        std::wstring rs = UpdJStr(js, L"exe_sha256");
        if (need && !rs.empty()) {
            std::wstring self = Sha256Hex(SelfExe());
            isSelf = (self.size() == rs.size() && _wcsicmp(self.c_str(), rs.c_str()) == 0);
            if (isSelf) need = false;
        }
        out += std::wstring(L"remote_sha_is_self=") + (isSelf ? L"yes" : L"no") + L"\r\n";
        out += std::wstring(L"need_update=") + (need ? L"yes" : L"no") + L"\r\n";
    }
    WriteUtf8File(DP(L"upd_test.txt"), out);
    // 必须发给自己这个进程的窗口：桌面可能还跑着另一只大橘，FindWindowW 会拿到别人的窗口，
    // 一发 WM_APP_QUIT 就把用户正在用的大橘关掉，而自检进程自己永远不退出（实测踩过）。
    HWND h = g_hwnd ? g_hwnd : FindWindowW(L"DajuDesktopPetWnd", NULL);
    if (h) PostMessageW(h, WM_APP_QUIT, 0, 0);
    return 0;
}
// 下载自检（--upd-dl-test）：按元数据里的 exe_url 真下一遍并校验 SHA256，
// 结果写 upd_dl_test.txt，不做替换、不弹窗（自检模式下 UpdDlProc 也不发界面消息）。
static DWORD WINAPI UpdDlTestProc(LPVOID) {
    std::wstring js;
    UpdLoadMeta(js);
    std::wstring out;
    if (js.empty()) {
        out = L"fetch=FAIL\r\n";
    } else {
        std::wstring url = UpdJStr(js, L"exe_url");          // 自检也不写全局：自己拿一份
        std::wstring expectSha = UpdJStr(js, L"exe_sha256");
        UpdDlTask* task = new UpdDlTask(); task->url = url; task->sha = expectSha;
        UpdDlProc(task);
        std::wstring p = DP(L"update\\") + L"Daju_new.exe";
        WIN32_FILE_ATTRIBUTE_DATA fa; ZeroMemory(&fa, sizeof(fa));
        bool has = GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fa) != FALSE;
        std::wstring gotSha = has ? Sha256Hex(p) : L"";
        out = L"url=" + url + L"\r\n";
        out += L"expect_sha=" + expectSha + L"\r\n";
        out += L"got_sha=" + gotSha + L"\r\n";
        out += L"size=" + std::to_wstring(has ? fa.nFileSizeLow : 0) + L"\r\n";
        out += std::wstring(L"sha_match=") +
               ((!gotSha.empty() && !expectSha.empty() && _wcsicmp(gotSha.c_str(), expectSha.c_str()) == 0) ? L"yes" : L"no")
               + L"\r\n";
    }
    WriteUtf8File(DP(L"upd_dl_test.txt"), out);
    HWND h = g_hwnd ? g_hwnd : FindWindowW(L"DajuDesktopPetWnd", NULL);   // 同 upd_test：只关自己
    if (h) PostMessageW(h, WM_APP_QUIT, 0, 0);
    return 0;
}

// 用一条 .bat 做替换：进程退出后 3 秒，改名→放新→启动；任何一步失败都把旧 exe 改回来。
// 写成 ANSI（CP_ACP）而不是 UTF-8：cmd 解析 .bat 按当前代码页，UTF-8 遇到中文路径会崩行。
static void WriteAnsiFile(const std::wstring& path, const std::wstring& text) {
    int n = WideCharToMultiByte(CP_ACP, 0, text.c_str(), -1, NULL, 0, NULL, NULL);
    if (n <= 1) return;
    std::string a((size_t)n - 1, '\0');
    WideCharToMultiByte(CP_ACP, 0, text.c_str(), -1, &a[0], n - 1, NULL, NULL);
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD wr = 0;
    WriteFile(f, a.c_str(), (DWORD)a.size(), &wr, NULL);
    CloseHandle(f);
}
// 更新流程留在盘上的状态都是「一行纯 ASCII」：读走就删，不参与 backup / 迁移，
// 也不用 UTF-8（内容只有版本名和数字，用 ACP 写入，读的时候逐字节搬成宽字符即可）。
static std::wstring UpdStateRead(const std::wstring& path) {
    std::string a;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return std::wstring();
    char buf[256];
    DWORD r = 0;
    if (ReadFile(f, buf, sizeof(buf) - 1, &r, NULL) && r > 0) a.assign(buf, r);
    CloseHandle(f);
    std::wstring w;
    w.reserve(a.size());
    for (char c : a) w.push_back((wchar_t)c);
    return w;
}
// 自动检查的节流：GitHub 匿名接口是 60 次/小时/IP，用户频繁开关大橘会把额度打光，
// 现象是「检查失败：连不上更新源」但网络其实是好的。所以记一个上次检查的绝对秒数，
// 一小时内自动检查直接跳过；手动点「检查更新」不受这个限制。
static long long UpdLastSec() {
    std::wstring t = UpdStateRead(DP(L"update\\upd_last.txt"));
    if (t.empty()) return 0;
    return wcstoll(t.c_str(), NULL, 10);
}
static void UpdLastSave(long long s) {
    WriteAnsiFile(DP(L"update\\upd_last.txt"), std::to_wstring(s) + L"\r\n");
}
static void UpdApplyAndRestart() {
    std::wstring exe = SelfExe();
    std::wstring old = g_baseDir + L"Daju.old.exe";
    std::wstring neu = DP(L"update\\") + L"Daju_new.exe";
    std::wstring bat = DP(L"update\\") + L"apply_update.bat";
    std::wstring t;
    t += L"@echo off\r\n";
    t += L"ping -n 4 127.0.0.1 >nul\r\n";
    t += L"if exist \"" + old + L"\" del /f /q \"" + old + L"\"\r\n";
    t += L"if exist \"" + exe + L"\" move /y \"" + exe + L"\" \"" + old + L"\" >nul 2>&1\r\n";
    t += L"if exist \"" + neu + L"\" move /y \"" + neu + L"\" \"" + exe + L"\" >nul 2>&1\r\n";
    t += L"if exist \"" + exe + L"\" goto run\r\n";
    t += L"if exist \"" + old + L"\" move /y \"" + old + L"\" \"" + exe + L"\" >nul 2>&1\r\n";
    // 替换和回滚都没成（比如目录无写权限 / 杀软锁文件）：留个失败标记，下次启动让大橘自己说出来，
    // 否则 .bat 是隐藏窗口跑的，用户只会发现「点了更新没反应」。
    std::wstring failMark = DP(L"update\\apply_fail.txt");
    t += L"if not exist \"" + exe + L"\" echo %date% %time%>>\"" + failMark + L"\"\r\n";
    t += L":run\r\n";
    t += L"if exist \"" + exe + L"\" start \"\" \"" + exe + L"\"\r\n";
    t += L"del /f /q \"%~f0\"\r\n";
    // 替换成功后新版本第一次启动要能「自报家门」：把即将变成的版本号留在盘上，
    // 新进程起来读一次、删掉、弹一条气泡。否则用户点完更新重启，界面上没有任何
    // 「我升到哪了」的证据，只能自己去翻 event.log 猜到底成没成。
    {
        std::wstring nm = g_updRemoteName.empty() ? std::wstring(kAppVerStr) : g_updRemoteName;
        WriteAnsiFile(DP(L"update\\pending_ver.txt"), nm + L"|" + g_updRemoteSeq + L"\r\n");
    }
    WriteAnsiFile(bat, t);
    std::wstring cmd = L"cmd.exe /c \"" + bat + L"\"";
    STARTUPINFOW si; ZeroMemory(&si, sizeof(si)); si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi; ZeroMemory(&pi, sizeof(pi));
    if (CreateProcessW(NULL, (LPWSTR)cmd.c_str(), NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        LogEvent(L"update: 已排入替换脚本，准备退出重启");
        PostMessageW(g_hwnd, WM_APP_QUIT, 0, 0);
    } else {
        MessageBoxW(NULL, L"更新脚本启动失败，请手动下载新版本覆盖安装。", L"大橘更新", MB_OK | MB_ICONWARNING);
    }
}

// 检查结果回到界面线程。自动检查只打托盘气泡，绝不弹窗；手动点才问要不要下载。
static void UpdOnResult(bool manual) {
    if (g_updRemoteBuild <= 0) {
        LogEvent(L"update: 检查失败（三个更新源都没拿到 version.json）");
        if (manual) {
            ShowBubble(L"检查失败：连不上更新源，过会儿再点一次", 220);
            UpdSetStatus(L"检查失败：连不上更新源");
        }
        return;
    }
    // build 是内部大版本号，seq 是同日小更新号（YYMMDD-N）。以前只比 build，
    // 导致同 build 的新 seq（小更新/热修）永远检不出来——这就是个真 bug。
    // 现在两边都比：build 大就升；build 相等则 seq 字符串大（同格式，字典序即时间序）就升。
    bool newer = UpdSeqNewer(g_updRemoteBuild, g_updRemoteSeq);
    // 兜底：远端声明的 sha 跟「当前正在运行的这个 exe」完全一致，说明远端那份包就是我自己。
    // 这条主要用于「搭桥」——为了能拉动只比 build 的老客户端，会把 version.json 的 build 临时抬高；
    // 新客户端看到 build 变大、但 sha 相同，必须自己判成已最新，否则会反复下同一份包、重启回来还是它。
    if (newer && !g_updExeSha.empty()) {
        std::wstring self = Sha256Hex(SelfExe());
        if (self.size() == g_updExeSha.size() && _wcsicmp(self.c_str(), g_updExeSha.c_str()) == 0) {
            LogEvent(L"update: 远端包与本地 exe 完全相同，按已是最新处理");
            newer = false;
        }
    }
    if (!newer) {
        LogEvent(L"update: 已是最新");
        // 口径按用户定的：没更新就直说「未发现任何新版本」，同时把当前版本带上，
        // 免得用户不知道刚比的是哪一版。
        if (manual) {
            UpdSetStatus(L"未发现任何新版本");
            ShowBubble(std::wstring(L"未发现任何新版本（已是 ") + kAppVerStr + L" · " + kAppSeq + L"）", 200);
        }
        return;
    }
    std::wstring nm = g_updRemoteName.empty() ? L"新版本" : g_updRemoteName;
    LogEvent(L"update: 发现新版本 " + nm + L" build " + std::to_wstring(g_updRemoteBuild));
    if (manual) UpdSetStatus(std::wstring(L"发现新版本 ") + nm);   // 弹框之前先落状态：面板上的字不会因为弹窗挡住而丢
    if (!manual) {
        ShowBubbleImportant(std::wstring(L"发现新版本 ") + nm + L"，在「大橘的家 → 系统与安全 → 检查更新」里装喵", 220, L"大橘有新版本");
        return;
    }
    std::wstring body = L"发现新版本：" + nm + L"（" + g_updRemoteSeq + L"）\n";
    if (!g_updNotes.empty()) body += L"\n更新内容：\n" + g_updNotes + L"\n";
    // 有增量才写「只下 4MB」；只有整包时照实说，别让用户以为点一下就装完了
    if (g_updExeUrl.empty() && g_updExeSha.empty())
        body += L"\n现在去下载页手动更新吗？这次只有整包，文件比较大。";
    else
        body += L"\n现在下载并更新吗？只下 4MB 左右的新程序，数据都会保留。";
    if (MessageBoxW(g_hwnd, body.c_str(), L"大橘更新", MB_YESNO | MB_ICONQUESTION) == IDYES) {
        if (g_updExeUrl.empty() && g_updExeSha.empty()) {
            if (MessageBoxW(g_hwnd, L"这次更新需要整包安装，改去下载页手动更新吗？", L"大橘更新",
                            MB_YESNO | MB_ICONQUESTION) == IDYES)
                ShellExecuteW(NULL, L"open", g_updFullUrl.empty() ? kUpdPage : g_updFullUrl.c_str(), NULL, NULL, SW_SHOWNORMAL);
            return;
        }
        std::wstring neu = DP(L"update\\") + L"Daju_new.exe";
        if (!g_updExeSha.empty() && GetFileAttributesW(neu.c_str()) != INVALID_FILE_ATTRIBUTES
            && _wcsicmp(Sha256Hex(neu).c_str(), g_updExeSha.c_str()) == 0) {
            // 上次下好但没装（用户点了「否」）：别浪费，直接问装不装
            if (MessageBoxW(g_hwnd, L"新版本已经下载好、也校验过了，现在就替换并重启吗？",
                            L"大橘更新", MB_YESNO | MB_ICONQUESTION) == IDYES)
                UpdApplyAndRestart();
            return;
        }
        UpdStartDownload();
    }
}
static void UpdOnDownloaded(bool ok) {
    if (!ok) {
        ShowBubble(L"下载没成功或校验没过，先别更新，过会儿再试", 240);
        UpdSetStatus(L"下载失败：校验没过或断了，再试一次");
        BalloonNotify(L"大橘更新失败", L"下载中断或文件校验不一致");
        return;
    }
    UpdSetStatus(L"新版本已下载好，等替换重启");
    std::wstring nm = g_updRemoteName.empty() ? std::wstring(L"新版本") : g_updRemoteName;
    if (MessageBoxW(g_hwnd, (L"新版本已下载并校验通过：" + nm +
                    L"\n\n点「是」大橘会保存现场后退出，替换程序并自动重启（约 5 秒）。\n点「否」下次再装。").c_str(),
                    L"大橘更新", MB_YESNO | MB_ICONINFORMATION) == IDYES) {
        UpdApplyAndRestart();
    } else {
        ShowBubble(L"新版本已放好，下次点「检查更新」可以直接装", 200);
    }
}

// ---------- 启动阶段时间轴（data\boot.log） ----------
// 起因：用户报「启动头 20~40 秒点托盘/热键没反应」。要修就得先知道时间花在哪一段，
// 所以每个启动步骤打一条「距进程启动多少毫秒」，循环起来之后再补一条 ls_pump，
// 另在首次收到托盘消息/热键时各补一条，专门证明这段黑洞是否被堵上。
static void BootMark(const wchar_t* tag) {
    if (g_dataDir.empty()) return;
    std::wstring p = g_dataDir + L"boot.log";
    wchar_t line[160];
    swprintf(line, 160, L"[%6u ms] %ls\r\n", (unsigned)(GetTickCount() - (DWORD)g_procStartTick), tag);
    HANDLE h = CreateFileW(p.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, NULL,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD wr = 0;
    WriteFile(h, line, (DWORD)(wcslen(line) * sizeof(wchar_t)), &wr, NULL);
    CloseHandle(h);
    // 每次启动在文件开头打一条分隔，久了也不会糊成一片；超过 64KB 直接清空重来
    LARGE_INTEGER sz; sz.QuadPart = 0;
    HANDLE hs = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hs != INVALID_HANDLE_VALUE) { GetFileSizeEx(hs, &sz); CloseHandle(hs); }
    if (sz.QuadPart > 64 * 1024) DeleteFileW(p.c_str());
}
// ---------- 每日首启把 data 快照到 data\backup\YYYYMMDD\，只留最近 3 份 ----------
// 目的不是防崩溃，而是防"意外断电/异常退避导致数据文件被写坏"——有历史快照就能回退。
static void DailyBackup() {
    TracePhase(PH_BACKUP);
    std::wstring bdir = g_dataDir + L"backup";
    CreateDirectoryW(bdir.c_str(), NULL);
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t tag[32]; swprintf(tag, 32, L"%04d%02d%02d", st.wYear, st.wMonth, st.wDay);
    std::wstring today = bdir + L"\\" + tag;
    if (GetFileAttributesW(today.c_str()) != INVALID_FILE_ATTRIBUTES) return;   // 今天已备份
    CreateDirectoryW(today.c_str(), NULL);
    WIN32_FIND_DATAW fd; HANDLE hf = FindFirstFileW((g_dataDir + L"*").c_str(), &fd);
    if (hf != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            CopyFileW((g_dataDir + fd.cFileName).c_str(), (today + L"\\" + fd.cFileName).c_str(), FALSE);
        } while (FindNextFileW(hf, &fd));
        FindClose(hf);
    }
    std::vector<std::wstring> dirs;      // 目录名即日期，字典序等于时间序
    hf = FindFirstFileW((bdir + L"\\*").c_str(), &fd);
    if (hf != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (fd.cFileName[0] == L'.') continue;
            dirs.push_back(fd.cFileName);
        } while (FindNextFileW(hf, &fd));
        FindClose(hf);
    }
    for (size_t i = 1; i < dirs.size(); i++) {          // 插入排序（不引入 <algorithm>）
        std::wstring key = dirs[i]; size_t j = i;
        while (j > 0 && dirs[j - 1] > key) { dirs[j] = dirs[j - 1]; j--; }
        dirs[j] = key;
    }
    while (dirs.size() > 3) {                            // 超过 3 份，删最旧
        std::wstring victim = bdir + L"\\" + dirs.front();
        WIN32_FIND_DATAW vfd; HANDLE vh = FindFirstFileW((victim + L"\\*").c_str(), &vfd);
        if (vh != INVALID_HANDLE_VALUE) {
            do { if (!(vfd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) DeleteFileW((victim + L"\\" + vfd.cFileName).c_str()); } while (FindNextFileW(vh, &vfd));
            FindClose(vh);
        }
        RemoveDirectoryW(victim.c_str());
        dirs.erase(dirs.begin());
    }
}
// ---------- 真备份 / 导出 ----------
static void LogEvent(const std::wstring& what);   // 定义在托盘区，导出结果要记日志
// 原来的 DailyBackup 只是把 data\ 复制到 data\backup\：同一块盘、同一台机器，
// 只能防"误删"，防不了硬盘坏、系统重装。这里补一条真备份：把 data\ 打成 zip，
// 优先丢到非系统盘（机器/系统出问题还在），只有 C 盘时退到「文档\大橘备份」并明确提示。
static unsigned ZipCrc32(const unsigned char* p, size_t n) {
    static unsigned tbl[256]; static bool init = false;
    if (!init) {
        for (unsigned i = 0; i < 256; i++) {
            unsigned c = i;
            for (int k = 0; k < 8; k++) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            tbl[i] = c;
        }
        init = true;
    }
    unsigned c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) c = tbl[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}
static bool EnsureDirPath(const std::wstring& p) {
    if (p.empty()) return false;
    if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    size_t slash = p.find_last_of(L'\\');
    if (slash != std::wstring::npos && slash > 2) EnsureDirPath(p.substr(0, slash));
    CreateDirectoryW(p.c_str(), NULL);
    return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}
static std::string WideToUtf8(const std::wstring& s) {
    std::string out;
    if (s.empty()) return out;
    int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0, NULL, NULL);
    if (n <= 0) return out;
    out.resize((size_t)n);
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), &out[0], n, NULL, NULL);
    return out;
}
// 只写不压缩（store）的 zip：不引第三方库，任何解压工具都能打开
static bool WriteStoreZip(const std::wstring& zipPath,
                          const std::vector<std::pair<std::wstring, std::vector<unsigned char>>>& items) {
    FILE* f = _wfopen(zipPath.c_str(), L"wb");
    if (!f) return false;
    SYSTEMTIME st; GetLocalTime(&st);
    unsigned dosTime = (unsigned)((st.wHour << 11) | (st.wMinute << 5) | (st.wSecond / 2));
    unsigned dosDate = (unsigned)(((st.wYear - 1980) << 9) | (st.wMonth << 5) | st.wDay);
    std::vector<unsigned char> cd;
    unsigned long long off = 0;
    auto put16 = [](std::vector<unsigned char>& b, unsigned v) {
        b.push_back((unsigned char)(v & 0xFF)); b.push_back((unsigned char)((v >> 8) & 0xFF));
    };
    auto put32 = [](std::vector<unsigned char>& b, unsigned long long v) {
        b.push_back((unsigned char)(v & 0xFF)); b.push_back((unsigned char)((v >> 8) & 0xFF));
        b.push_back((unsigned char)((v >> 16) & 0xFF)); b.push_back((unsigned char)((v >> 24) & 0xFF));
    };
    for (auto& it : items) {
        std::string name = WideToUtf8(it.first);
        if (name.empty()) continue;
        unsigned crc = ZipCrc32(it.second.empty() ? (const unsigned char*)" " : it.second.data(),
                                it.second.size());
        // local file header
        std::vector<unsigned char> h;
        put32(h, 0x04034b50); put16(h, 20); put16(h, 0x0800); put16(h, 0);
        put16(h, dosTime); put16(h, dosDate);
        put32(h, crc); put32(h, it.second.size()); put32(h, it.second.size());
        put16(h, name.size()); put16(h, 0);
        h.insert(h.end(), name.begin(), name.end());
        if (fwrite(h.data(), 1, h.size(), f) != h.size()) { fclose(f); return false; }
        if (!it.second.empty() && fwrite(it.second.data(), 1, it.second.size(), f) != it.second.size()) { fclose(f); return false; }
        // central directory record
        put32(cd, 0x02014b50); put16(cd, 20); put16(cd, 20); put16(cd, 0x0800); put16(cd, 0);
        put16(cd, dosTime); put16(cd, dosDate);
        put32(cd, crc); put32(cd, it.second.size()); put32(cd, it.second.size());
        put16(cd, name.size()); put16(cd, 0); put16(cd, 0); put16(cd, 0); put16(cd, 0);
        put32(cd, 0); put32(cd, off);
        cd.insert(cd.end(), name.begin(), name.end());
        off += h.size() + it.second.size();
    }
    long long cdOff = (long long)off;
    if (fwrite(cd.data(), 1, cd.size(), f) != cd.size()) { fclose(f); return false; }
    std::vector<unsigned char> e;
    put32(e, 0x06054b50); put16(e, 0); put16(e, 0);
    put16(e, (unsigned)items.size()); put16(e, (unsigned)items.size());
    put32(e, cd.size()); put32(e, (unsigned long long)cdOff); put16(e, 0);
    if (fwrite(e.data(), 1, e.size(), f) != e.size()) { fclose(f); return false; }
    fclose(f);
    return true;
}
static std::wstring PickBackupRoot(bool& otherDrive) {
    otherDrive = false;
    for (wchar_t d = L'D'; d <= L'Z'; d++) {          // 先找非系统盘：盘坏/重装系统时数据还在
        std::wstring root = std::wstring(1, d) + L":\\";
        if (GetDriveTypeW(root.c_str()) != DRIVE_FIXED) continue;
        std::wstring dir = root + L"大橘备份";
        if (EnsureDirPath(dir)) { otherDrive = true; return dir; }
    }
    wchar_t docs[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_PERSONAL, NULL, 0, docs))) {
        std::wstring dir = std::wstring(docs) + L"\\大橘备份";
        if (EnsureDirPath(dir)) return dir;
    }
    return L"";
}
static void ExportBackup() {
    bool otherDrive = false;
    std::wstring root = PickBackupRoot(otherDrive);
    if (root.empty()) { ShowBubble(L"没找到能写的地方，备份没做成喵", 160); return; }
    // 收集 data\ 下所有文件（只收一层，避免把 backup 快照套娃）
    std::vector<std::pair<std::wstring, std::vector<unsigned char>>> items;
    WIN32_FIND_DATAW fd; HANDLE hf = FindFirstFileW((g_dataDir + L"*").c_str(), &fd);
    if (hf != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            HANDLE fh = CreateFileW((g_dataDir + fd.cFileName).c_str(), GENERIC_READ, FILE_SHARE_READ, NULL,
                                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
            if (fh == INVALID_HANDLE_VALUE) continue;
            std::vector<unsigned char> data;
            LARGE_INTEGER sz; sz.QuadPart = 0;
            if (GetFileSizeEx(fh, &sz) && sz.QuadPart > 0 && sz.QuadPart < 40 * 1024 * 1024) {
                data.resize((size_t)sz.QuadPart);
                DWORD got = 0;
                if (!ReadFile(fh, data.data(), (DWORD)data.size(), &got, NULL) || got != data.size()) data.clear();
            }
            CloseHandle(fh);
            if (!data.empty()) items.push_back({fd.cFileName, data});
        } while (FindNextFileW(hf, &fd));
        FindClose(hf);
    }
    if (items.empty()) { ShowBubble(L"data 里没有可备份的文件喵", 160); return; }
    SYSTEMTIME st; GetLocalTime(&st);
    // 包内加一份说明（版本号就在这里），导入侧靠它校验，缺了就不认这个包
    {
        char mani[512];
        snprintf(mani, 512,
                 "app=DajuDesktopPet\nver=%s\nbuild=%s\nexport=%04d%02d%02d_%02d%02d\nfiles=%d\n",
                 WideToUtf8(std::wstring(kAppVerStr)).c_str(), WideToUtf8(std::wstring(kBuildTag)).c_str(),
                 st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, (int)items.size());
        std::vector<unsigned char> mv((const unsigned char*)mani, (const unsigned char*)mani + strlen(mani));
        items.insert(items.begin(), {L"_manifest.txt", mv});
    }
    wchar_t name[80];
    swprintf(name, 80, L"\\大橘备份_%04d%02d%02d_%02d%02d.zip",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
    std::wstring zipPath = root + name;
    bool ok = WriteStoreZip(zipPath, items);
    if (!ok) { ShowBubble(L"备份包写失败了喵，看看那个目录能不能写", 180); LogEvent(L"export: write fail"); return; }
    LogEvent(std::wstring(L"export ok · ") + zipPath);
    std::wstring msg = otherDrive ? L"备份已导出到 " : L"备份已导出到文档目录（这台只有 C 盘，建议拷到 U 盘更稳）：";
    ShowBubbleImportant(msg + zipPath, 320, L"大橘备份");
}

// ---------- 数据导入（缺口表 ③） ----------
// 导出侧同一套 store zip；导入侧要求包内带 _manifest.txt（版本号就靠它校验）。
static unsigned ZipRd16(const std::vector<unsigned char>& b, size_t p) {
    return (p + 1 < b.size()) ? (unsigned)(b[p] | (b[p + 1] << 8)) : 0u;
}
static unsigned ZipRd32(const std::vector<unsigned char>& b, size_t p) {
    if (p + 3 >= b.size()) return 0u;
    return (unsigned)(b[p] | (b[p + 1] << 8) | (b[p + 2] << 16) | ((unsigned)b[p + 3] << 24));
}
static std::wstring ZipNameToW(const std::string& s) {
    int wn = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0);
    if (wn <= 0) return std::wstring();
    std::wstring w((size_t)wn, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], wn);
    return w;
}
// 只支持 store（不压缩）的包 —— 大橘自己导出的就是这种；别的压缩包会明确报错，不静默失败
static bool ReadStoreZip(const std::wstring& zipPath,
                         std::vector<std::pair<std::wstring, std::vector<unsigned char>>>& out,
                         std::wstring& err) {
    out.clear(); err.clear();
    FILE* f = _wfopen(zipPath.c_str(), L"rb");
    if (!f) { err = L"打不开这个文件（可能被占用）"; return false; }
    _fseeki64(f, 0, SEEK_END);
    __int64 fsz = _ftelli64(f);
    if (fsz <= 0 || fsz > 200LL * 1024 * 1024) { fclose(f); err = L"文件大小不对劲"; return false; }
    _fseeki64(f, 0, SEEK_SET);
    std::vector<unsigned char> b((size_t)fsz);
    if (fread(b.data(), 1, b.size(), f) != b.size()) { fclose(f); err = L"读文件到一半失败了"; return false; }
    fclose(f);
    if (b.size() < 22) { err = L"不是有效的 zip"; return false; }
    long long eocd = -1;
    for (long long i = (long long)b.size() - 22; i >= 0; i--) {
        if (ZipRd32(b, (size_t)i) == 0x06054b50UL) { eocd = i; break; }
    }
    if (eocd < 0) { err = L"不是有效的 zip（找不到目录尾）"; return false; }
    unsigned n = ZipRd16(b, (size_t)eocd + 10);
    unsigned cdOff = ZipRd32(b, (size_t)eocd + 16);
    if (n == 0 || n > 5000) { err = L"包里条目数量不对劲"; return false; }
    size_t p = cdOff;
    for (unsigned k = 0; k < n; k++) {
        if (ZipRd32(b, p) != 0x02014b50UL) { err = L"包目录坏了"; return false; }
        unsigned method = ZipRd16(b, p + 10);
        unsigned crc    = ZipRd32(b, p + 16);
        unsigned csize  = ZipRd32(b, p + 20);
        unsigned usize  = ZipRd32(b, p + 24);
        unsigned nlen   = ZipRd16(b, p + 28);
        unsigned elen   = ZipRd16(b, p + 30);
        unsigned clen   = ZipRd16(b, p + 32);
        unsigned lho    = ZipRd32(b, p + 42);
        if (method != 0) { err = L"这个包是压缩过的（不是大橘导出的那种），解不了"; return false; }
        if (usize > 40u * 1024u * 1024u) { err = L"包里有个文件太大了"; return false; }
        std::string nm;
        if (p + 46 + nlen <= b.size()) nm.assign((const char*)&b[p + 46], nlen);
        std::wstring wname = ZipNameToW(nm);
        if (wname.empty()) { p += 46 + nlen + elen + clen; continue; }
        size_t lnameLen = ZipRd16(b, (size_t)lho + 26);
        size_t lextLen  = ZipRd16(b, (size_t)lho + 28);
        size_t dataOff  = (size_t)lho + 30 + lnameLen + lextLen;
        if (dataOff + csize > b.size()) { err = L"包里数据越界（可能已损坏）"; return false; }
        std::vector<unsigned char> data;
        if (csize > 0) data.assign(b.begin() + dataOff, b.begin() + dataOff + csize);
        if (ZipCrc32(data.empty() ? (const unsigned char*)" " : data.data(), data.size()) != crc) {
            err = std::wstring(L"校验不过：") + wname; return false;
        }
        out.push_back({wname, data});
        p += 46 + nlen + elen + clen;
    }
    return !out.empty();
}
// 把 data\ 当前文件整体复制到 data\_preimport_<时间>\，导入失败拿它还原
static bool SnapshotDataDir(std::wstring& snapDir, int& fileCnt) {
    snapDir.clear(); fileCnt = 0;
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t nm[64];
    swprintf(nm, 64, L"_preimport_%04d%02d%02d_%02d%02d%02d\\",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    std::wstring dir = g_dataDir + nm;
    CreateDirectoryW(dir.c_str(), NULL);
    WIN32_FIND_DATAW fd; HANDLE hf = FindFirstFileW((g_dataDir + L"*").c_str(), &fd);
    if (hf == INVALID_HANDLE_VALUE) return true;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (!CopyFileW((g_dataDir + fd.cFileName).c_str(), (dir + fd.cFileName).c_str(), FALSE)) return false;
        fileCnt++;
    } while (FindNextFileW(hf, &fd));
    FindClose(hf);
    snapDir = dir;
    return true;
}
// 导入快照会每次留一整份 data 副本，不清理会一直涨。只留最近 keep 份，其余移入回收站。
static void PruneImportSnapshots(int keep) {
    WIN32_FIND_DATAW fd; std::vector<std::wstring> dirs;
    HANDLE hf = FindFirstFileW((g_dataDir + L"_preimport_*").c_str(), &fd);
    if (hf == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        std::wstring n = fd.cFileName;
        if (n == L"." || n == L"..") continue;
        dirs.push_back(n);
    } while (FindNextFileW(hf, &fd));
    FindClose(hf);
    if ((int)dirs.size() <= keep) return;
    std::sort(dirs.begin(), dirs.end());                // 目录名就是时间戳，字典序即时间序
    int drop = (int)dirs.size() - keep;
    for (int i = 0; i < drop; i++) {
        std::wstring p = g_dataDir + dirs[i];
        WIN32_FIND_DATAW f2; HANDLE h2 = FindFirstFileW((p + L"\\*").c_str(), &f2);
        if (h2 != INVALID_HANDLE_VALUE) {
            do {
                if (f2.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                std::wstring fp = p + L"\\" + f2.cFileName;
                SetFileAttributesW(fp.c_str(), FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(fp.c_str());
            } while (FindNextFileW(h2, &f2));
            FindClose(h2);
        }
        RemoveDirectoryW(p.c_str());
        LogEvent(L"import: 清掉过旧的快照 " + dirs[i]);
    }
}
static int RestoreFromSnapshot(const std::wstring& snapDir) {
    int ok = 0;
    WIN32_FIND_DATAW fd; HANDLE hf = FindFirstFileW((snapDir + L"*").c_str(), &fd);
    if (hf == INVALID_HANDLE_VALUE) return 0;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring dst = g_dataDir + fd.cFileName;
        SetFileAttributesW(dst.c_str(), FILE_ATTRIBUTE_NORMAL);
        if (CopyFileW((snapDir + fd.cFileName).c_str(), dst.c_str(), FALSE)) ok++;
    } while (FindNextFileW(hf, &fd));
    FindClose(hf);
    return ok;
}
static bool ImportCore(const std::wstring& zipPath, bool interactive);
// 导入后要立刻重载内存里的数据（这两个 Load 原来没有前置声明）
static void LoadAnniv();
static void LoadClip();
static void DoImportBackup() {
    bool otherDrive = false;
    std::wstring initDir = PickBackupRoot(otherDrive);
    wchar_t path[MAX_PATH] = {};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter = L"大橘备份包 (*.zip)\0*.zip\0所有文件 (*.*)\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"选要导入的大橘备份包";
    ofn.lpstrInitialDir = initDir.empty() ? NULL : initDir.c_str();
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return;              // 用户取消
    ImportCore(path, true);
}
// 实际导入：读包 → 校验清单/版本 → 快照 data → 覆盖 → 失败回滚。interactive=false 时不弹窗（命令行自检用）
static bool ImportCore(const std::wstring& zipPath, bool interactive) {
    auto warn = [&](const std::wstring& m) {
        if (interactive) MessageBoxW(g_hwnd, m.c_str(), L"大橘导入", MB_OK | MB_ICONWARNING);
        LogEvent(L"import: " + m);
        if (!interactive) ShowBubble(m, 200);
    };

    std::vector<std::pair<std::wstring, std::vector<unsigned char>>> items;
    std::wstring err;
    if (!ReadStoreZip(zipPath, items, err)) {
        warn(L"这个包读不了：" + err);
        return false;
    }
    // 版本校验：必须是大橘的包，且说清来自哪个版本
    const std::vector<unsigned char>* mani = NULL;
    for (auto& it : items) if (it.first == L"_manifest.txt") mani = &it.second;
    if (!mani) {
        warn(L"这不是大橘的备份包（包里没有说明文件），没敢动你的数据。");
        return false;
    }
    std::string ms((const char*)mani->data(), mani->size());
    auto pickLine = [&ms](const char* key) -> std::string {
        std::string k = std::string(key) + "=";
        size_t p = ms.find(k);
        if (p == std::string::npos) return "";
        size_t e = ms.find('\n', p);
        return ms.substr(p + k.size(), (e == std::string::npos ? ms.size() : e) - p - k.size());
    };
    std::string app = pickLine("app");
    std::wstring ver = ZipNameToW(pickLine("ver"));
    if (app != "DajuDesktopPet") {
        warn(L"这个包不是大橘导出的，没敢动你的数据。");
        return false;
    }
    std::wstring ask = L"这个包来自「" + (ver.empty() ? std::wstring(L"未知版本") : ver) +
                       L"」，当前是「" + std::wstring(kAppVerStr) + L"」。\n\n"
                       L"导入会用包里的数据覆盖现在 data 目录的内容（覆盖前会先整目录备份一份，写失败自动还原）。确定导入吗？";
    if (interactive && MessageBoxW(g_hwnd, ask.c_str(), L"大橘导入", MB_YESNO | MB_ICONQUESTION) != IDYES) return false;

    // 先备份当前数据目录
    std::wstring snapDir; int snapCnt = 0;
    if (!SnapshotDataDir(snapDir, snapCnt)) {
        warn(L"当前数据备份没做成（复制失败），为了不丢东西这次不导入了。");
        return false;
    }
    // 过滤危险条目名（带路径分隔符 / 盘符 / .. 的包一律不认，防写到 data 目录之外）
    for (auto& it : items) {
        if (it.first == L"_manifest.txt") continue;
        if (it.first.find(L'\\') != std::wstring::npos || it.first.find(L'/') != std::wstring::npos ||
            it.first.find(L':') != std::wstring::npos || it.first.find(L"..") != std::wstring::npos) {
            warn(L"包里有个文件名不对劲（「" + it.first + L"」），这次没导入。");
            return false;
        }
    }
    // 覆盖写入
    int written = 0; int skippedLog = 0; std::wstring failName;
    for (auto& it : items) {
        if (it.first == L"_manifest.txt") continue;
        // 日志类不覆盖：包里的旧 boot.log/event.log 盖掉本机当前日志，排障线索就没了
        {
            std::wstring n = it.first;
            bool isLog = (n.size() > 4 && n.compare(n.size() - 4, 4, L".log") == 0) || n == L"overview.txt";
            if (isLog) { skippedLog++; continue; }
        }
        std::wstring dst = g_dataDir + it.first;
        SetFileAttributesW(dst.c_str(), FILE_ATTRIBUTE_NORMAL);   // 只读文件也允许程序覆盖自己的数据
        HANDLE fh = CreateFileW(dst.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (fh == INVALID_HANDLE_VALUE) { failName = it.first; break; }
        DWORD wrote = 0;
        bool ok = true;
        if (!it.second.empty())
            ok = WriteFile(fh, it.second.data(), (DWORD)it.second.size(), &wrote, NULL) && wrote == it.second.size();
        CloseHandle(fh);
        if (!ok) { failName = it.first; break; }
        written++;
    }
    if (!failName.empty()) {
        int back = RestoreFromSnapshot(snapDir);
        std::wstring msg = L"写「" + failName + L"」的时候失败了，已经用刚才的备份还原了 " +
                           std::to_wstring(back) + L" 个文件，你的原数据没丢。";
        warn(msg);
        return false;
    }
    LogEvent(L"import ok · " + std::to_wstring(written) + L" files · skip-log " + std::to_wstring(skippedLog) +
             L" · from " + (ver.empty() ? L"?" : ver) + L" · snapshot " + snapDir);
    PruneImportSnapshots(3);      // 只留最近 3 份导入快照，其余清掉（否则 data 目录越导越大）
    // 原来导入只覆盖文件，进程里 g_todoItems / g_clipItems / g_annivItems
    // 还是旧数据。提示让用户「重启后生效」，但只要在重启前动一下（勾个待办、加个收藏），
    // 保存动作就会用旧内存把刚导入的文件盖回去 —— 导入等于白做。这里导入完立刻重载。
    LoadTodo();
    LoadAnniv();
    LoadClip();
    LoadPomoCfg();
    {
        std::wstring s = ReadUtf8File(DP(L"sticky.txt"));
        g_stickyText = s;                    // 便签正文
    }
    if (g_todoWnd && IsWindow(g_todoWnd)) RenderGlassSheet(g_todoWnd);
    if (g_clipWnd && IsWindow(g_clipWnd)) RenderGlassSheet(g_clipWnd);
    if (g_stickyWnd && IsWindow(g_stickyWnd)) InvalidateRect(g_stickyWnd, NULL, TRUE);
    TodoMiniRefresh();
    LogEvent(L"import: 内存已重载，无需重启");
    if (interactive) {
        std::wstring done = L"导入完成：" + std::to_wstring(written) + L" 个文件已覆盖"
                            + (skippedLog ? (L"（" + std::to_wstring(skippedLog) + L" 个日志类文件按本机的保留，没覆盖）") : L"")
                            + L"。\n\n原数据备份在：" + snapDir + L"\n已立即生效，不用重启。";
        MessageBoxW(g_hwnd, done.c_str(), L"大橘导入", MB_OK | MB_ICONINFORMATION);
    }
    return true;
}

// ---------- 启动时清理崩溃转储，只留最近 5 份 ----------
// 同时纳入 .dmp（每份 dump 几 MB，不清理会越堆越大）
static void PruneCrashDumps() {
    std::wstring cdir = g_dataDir + L"crash\\";
    CreateDirectoryW(cdir.c_str(), NULL);
    std::vector<std::wstring> files;
    WIN32_FIND_DATAW fd; HANDLE hf = FindFirstFileW((cdir + L"crash_*.*").c_str(), &fd);
    if (hf == INVALID_HANDLE_VALUE) return;
    do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) files.push_back(fd.cFileName); } while (FindNextFileW(hf, &fd));
    FindClose(hf);
    for (size_t i = 1; i < files.size(); i++) {
        std::wstring key = files[i]; size_t j = i;
        while (j > 0 && files[j - 1] > key) { files[j] = files[j - 1]; j--; }
        files[j] = key;
    }
    while (files.size() > 5) { DeleteFileW((cdir + files.front()).c_str()); files.erase(files.begin()); }
}
// ---------- AI 入口开关（默认隐藏；AI 相关源码全部保留，换新机器时把注册表
//  HKCU\Software\DajuPet\AI 的 Entry 置 1 即可恢复菜单项，无需改代码） ----------
// ---------- AI 入口解封（原来默认隐藏，注册表 Entry 缺省为 0）
//  现在缺省为「开」：不写 Entry 或写 1 都显示；只有明确写 0 才隐藏 ----------
static bool IsAIEntryEnabled() {
    HKEY k; DWORD v = 1, sz = sizeof(v);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet\\AI", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        if (RegQueryValueExW(k, L"Entry", NULL, NULL, (LPBYTE)&v, &sz) != ERROR_SUCCESS) v = 1;
        RegCloseKey(k);
    }
    return v != 0;
}
static bool IsSticky() {
    HKEY k; DWORD v = 1, sz = sizeof(v);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        if (RegQueryValueExW(k, L"Sticky", NULL, NULL, (LPBYTE)&v, &sz) != ERROR_SUCCESS) v = 1;
        RegCloseKey(k);
    }
    return v != 0;
}
static void SetSticky(bool on) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) == ERROR_SUCCESS) {
        DWORD v = on ? 1 : 0; RegSetValueExW(k, L"Sticky", 0, REG_DWORD, (LPBYTE)&v, sizeof(v)); RegCloseKey(k);
    }
}
static bool IsHotKey() {
    HKEY k; DWORD v = 1, sz = sizeof(v);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        if (RegQueryValueExW(k, L"HotKey", NULL, NULL, (LPBYTE)&v, &sz) != ERROR_SUCCESS) v = 1;
        RegCloseKey(k);
    }
    return v != 0;
}
static void SetHotKey(bool on) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) == ERROR_SUCCESS) {
        DWORD v = on ? 1 : 0; RegSetValueExW(k, L"HotKey", 0, REG_DWORD, (LPBYTE)&v, sizeof(v)); RegCloseKey(k);
    }
}
static void SaveStickyPos() {
    if (g_stickyX < 0 || g_stickyY < 0) return;
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) == ERROR_SUCCESS) {
        DWORD x = g_stickyX, y = g_stickyY;
        RegSetValueExW(k, L"StickyX", 0, REG_DWORD, (LPBYTE)&x, sizeof(x));
        RegSetValueExW(k, L"StickyY", 0, REG_DWORD, (LPBYTE)&y, sizeof(y));
        RegCloseKey(k);
    }
}
static void LoadStickyPos() {
    HKEY k; DWORD x, y, sz = sizeof(DWORD);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        if (RegQueryValueExW(k, L"StickyX", NULL, NULL, (LPBYTE)&x, &sz) == ERROR_SUCCESS) g_stickyX = (int)x;
        if (RegQueryValueExW(k, L"StickyY", NULL, NULL, (LPBYTE)&y, &sz) == ERROR_SUCCESS) g_stickyY = (int)y;
        RegCloseKey(k);
    }
}
// 便签字号持久化（Ctrl+滚轮 12~24px）
static void SaveStickyFont() {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) == ERROR_SUCCESS) {
        DWORD v = (DWORD)g_stickyFontPx;
        RegSetValueExW(k, L"StickyFont", 0, REG_DWORD, (LPBYTE)&v, sizeof(v)); RegCloseKey(k);
    }
}
static void LoadStickyFont() {
    HKEY k; DWORD v = 14, sz = sizeof(DWORD);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        if (RegQueryValueExW(k, L"StickyFont", NULL, NULL, (LPBYTE)&v, &sz) == ERROR_SUCCESS) g_stickyFontPx = (int)v;
        RegCloseKey(k);
    }
    if (g_stickyFontPx < 12) g_stickyFontPx = 12;
    if (g_stickyFontPx > 24) g_stickyFontPx = 24;
}
static void SaveStickyText() {
    WriteUtf8File(DP(L"sticky.txt"), g_stickyText);
}
// 追加便签历史：非空内容带时间戳写入 sticky_history.txt；与最后一条内容相同则跳过，杜绝重复刷屏
static void SaveStickyHistory() {
    std::wstring trimmed = g_stickyText;
    // 修正（2026-11-10）：便签里只敲了回车/空格（纯空白）时也会进历史，历史面板上出现
    // 只有时间戳、内容空白的条目。这里先去掉首尾空白再判空，纯空白直接不记。
    size_t b = trimmed.find_first_not_of(L" \t\r\n");
    if (b == std::wstring::npos) return;
    size_t e2 = trimmed.find_last_not_of(L" \t\r\n");
    trimmed = trimmed.substr(b, e2 - b + 1);
    if (trimmed.size() > 80) trimmed = trimmed.substr(0, 80);
    for (auto& c : trimmed) if (c == L'\n' || c == L'\r') c = L' ';
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t ts[40];
    swprintf(ts, 40, L"%04d-%02d-%02d %02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
    std::wstring entry = std::wstring(ts) + L"  " + trimmed;
    // 读最后一条历史，内容与本次相同则跳过（避免关窗/失焦等多次触发造成重复）
    std::wstring hist = ReadUtf8File(DP(L"sticky_history.txt"));
    std::wstring last;
    if (!hist.empty()) {
        size_t e = hist.find_last_not_of(L"\r\n");
        if (e != std::wstring::npos) {
            size_t b = hist.find_last_of(L'\n', e);
            last = (b == std::wstring::npos) ? hist.substr(0, e + 1) : hist.substr(b + 1, e - b);
        }
    }
    std::wstring lastContent = last;
    size_t sp = last.find(L"  ");
    if (sp != std::wstring::npos) lastContent = last.substr(sp + 2);
    if (lastContent == trimmed) return;   // 内容一致 → 不重复追加
    AppendUtf8File(DP(L"sticky_history.txt"), entry + L"\n");
}
// 便签命中坐标是物理像素（WM_NCHITTEST/WM_LBUTTONDOWN），叉号/文本区矩形是逻辑 GDI 坐标，
// 在 >100% DPI 下必须做归一化，否则叉号永远点不到。
static void StickyToLogical(HWND hwnd, POINT& pt) {
    UINT dpi = GetDpiForWindow(hwnd);
    if (dpi == 0) dpi = 96;
    float s = (float)dpi / 96.0f;
    if (s != 1.0f) { pt.x = (int)((float)pt.x / s); pt.y = (int)((float)pt.y / s); }
}
static void StickyPaintText(HDC dc, RECT* rc, bool caret) {
    SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(60,45,10));
    HFONT f = CreateFontW(-g_stickyFontPx,0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Microsoft YaHei");
    HFONT of = (HFONT)SelectObject(dc, f);
    RECT tr = {12,30,rc->right-10,rc->bottom-6};
    DrawTextW(dc, g_stickyText.c_str(), -1, &tr, DT_LEFT|DT_TOP|DT_WORD_ELLIPSIS);
    if (caret) {   // 文本末尾竖线光标
        RECT fr; CopyRect(&fr, &tr);
        DrawTextW(dc, g_stickyText.c_str(), -1, &fr, DT_LEFT|DT_TOP|DT_WORD_ELLIPSIS|DT_CALCRECT);
        int cy = fr.bottom + 2; if (cy > tr.bottom) cy = tr.bottom;
        RECT caretRect = { tr.left, cy - 3, tr.left + 2, cy + 3 };
        HBRUSH cb = CreateSolidBrush(RGB(60,45,10)); FillRect(dc, &caretRect, cb); DeleteObject(cb);
    }
    SelectObject(dc, of); DeleteObject(f);
}
static LRESULT CALLBACK StickyProc(HWND hwnd, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
        case WM_DPICHANGED:   // 系统缩放比例动态变更 → 按新 DPI 重绘便签（命中已由 StickyToLogical 归一化）
            InvalidateRect(hwnd, NULL, TRUE);
            return 0;
        case WM_NCHITTEST: {
            POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) }; ScreenToClient(hwnd, &pt);
            // 叉号区(230,4)-(254,26) 必须先判为 HTCLIENT，否则被 HTCAPTION 当作标题拖动，点不到
            if (pt.x >= 226 && pt.x <= 256 && pt.y >= 2 && pt.y <= 26) return HTCLIENT;
            if (pt.x >= 10 && pt.x < 250 && pt.y >= 26 && pt.y < 190) return HTCLIENT;
            return HTCAPTION;   // 标题栏/边缘空白可拖动
        }
        case WM_MOUSEMOVE: {
            POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            bool hov = (pt.x >= 226 && pt.x <= 256 && pt.y >= 2 && pt.y <= 26);
            if (hov != g_stickyHover) { g_stickyHover = hov; InvalidateRect(hwnd, NULL, TRUE); }
            TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd, 0 }; TrackMouseEvent(&tme);
            return 0;
        }
        case WM_MOUSELEAVE: { if (g_stickyHover) { g_stickyHover = false; InvalidateRect(hwnd, NULL, TRUE); } return 0; }
        case WM_LBUTTONDOWN: {
            POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            if (pt.x >= 226 && pt.x <= 256 && pt.y >= 2 && pt.y <= 26) {
                // 便签右上角 ✕ 只关窗、不改开关，导致「桌面便签」还勾着但窗口已经没了，
                // 再想打开只能去大橘的家把开关关掉再打开。这里关窗时同步把开关与注册表一起关掉。
                SaveStickyText(); SaveStickyHistory();
                g_stickyOn = false; SetSticky(false);
                DestroyWindow(hwnd); return 0;
            }
            SetFocus(hwnd);
            return 0;
        }
        case WM_MOUSEWHEEL: {   // Ctrl+滚轮调节便签字号 12~24px，实时持久化
            if (GetKeyState(VK_CONTROL) & 0x8000) {
                int delta = GET_WHEEL_DELTA_WPARAM(wp);
                g_stickyFontPx += (delta > 0 ? 1 : -1);
                if (g_stickyFontPx < 12) g_stickyFontPx = 12;
                if (g_stickyFontPx > 24) g_stickyFontPx = 24;
                SaveStickyFont();
                InvalidateRect(hwnd, NULL, TRUE);
                return 0;
            }
            break;
        }
        case WM_SETFOCUS: { g_stickyFocus = true; InvalidateRect(hwnd, NULL, TRUE); return 0; }
        case WM_KILLFOCUS: { g_stickyFocus = false; SaveStickyText(); InvalidateRect(hwnd, NULL, TRUE); return 0; }
        case WM_KEYDOWN: {
            if (wp == VK_BACK) { if (!g_stickyText.empty()) { g_stickyText.pop_back(); InvalidateRect(hwnd,NULL,TRUE); } return 0; }
            if (wp == VK_RETURN) { g_stickyText += L'\n'; InvalidateRect(hwnd,NULL,TRUE); return 0; }
            if (wp == VK_ESCAPE) { SaveStickyText(); SetFocus(NULL); return 0; }
            // 原来 Esc 只 SetFocus(NULL)，指望失焦消息来落盘。实测热键打开的便签
            // 按 Esc 后 sticky.txt 依旧为空（内容全丢），所以这里直接先存一次再交还焦点。
            break;
        }
        case WM_CHAR: {
            if (wp == '\r' || wp == '\n') return 0;   // 回车已由 KEYDOWN 处理
            if (wp >= 0x20 && wp != 0x7F) { g_stickyText += (wchar_t)wp; InvalidateRect(hwnd,NULL,TRUE); }
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps; HDC dc = BeginPaint(hwnd, &ps);
            RECT rc; GetClientRect(hwnd, &rc);
            HBRUSH bg = CreateSolidBrush(RGB(252,244,206)); FillRect(dc, &rc, bg); DeleteObject(bg);
            RECT hr = {0,0,rc.right,24}; HBRUSH hb = CreateSolidBrush(RGB(250,214,80)); FillRect(dc, &hr, hb); DeleteObject(hb);
            SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(90,70,20));
            HFONT f = CreateFontW(-14,0,0,0,FW_BOLD,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Microsoft YaHei");
            HFONT of = (HFONT)SelectObject(dc, f);
            RECT tr = {8,3,210,22}; DrawTextW(dc, L"大橘便签", -1, &tr, DT_LEFT|DT_VCENTER|DT_SINGLELINE);
            RECT cr = {230,4,254,26};
            SetTextColor(dc, g_stickyHover ? RGB(230,60,50) : RGB(90,70,20));   // hover 变红
            DrawTextW(dc, L"×", -1, &cr, DT_CENTER|DT_VCENTER|DT_SINGLELINE);
            SelectObject(dc, of); DeleteObject(f);
            StickyPaintText(dc, &rc, g_stickyFocus);
            EndPaint(hwnd, &ps); return 0;
        }
        case WM_MOVE: {
            // 拖动过程中只更新内存值。原来每移动一像素就 RegSetValueEx 一次，纯属浪费。
            RECT rc; GetWindowRect(hwnd, &rc); g_stickyX = rc.left; g_stickyY = rc.top;
            return 0;
        }
        case WM_EXITSIZEMOVE: {
            // 松手时钳进工作区再落盘，屏外坐标不会被记住
            RECT rc, wa; GetWindowRect(hwnd, &rc); SystemParametersInfo(SPI_GETWORKAREA, 0, &wa, 0);
            int w = rc.right - rc.left, h = rc.bottom - rc.top;
            int nx = rc.left, ny = rc.top;
            if (nx + w > wa.right - 4) nx = wa.right - w - 12;
            if (nx < wa.left + 4) nx = wa.left + 8;
            if (ny + h > wa.bottom - 4) ny = wa.bottom - h - 8;
            if (ny < wa.top + 4) ny = wa.top + 8;
            if (nx != rc.left || ny != rc.top)
                SetWindowPos(hwnd, HWND_TOPMOST, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
            g_stickyX = nx; g_stickyY = ny; SaveStickyPos();
            return 0;
        }
        case WM_DESTROY: { SaveStickyText(); SaveStickyPos(); g_stickyWnd = NULL; return 0; }
    }
    return DefWindowProcW(hwnd, m, wp, lp);
}
static void CreateSticky() {
    if (g_stickyWnd && IsWindow(g_stickyWnd)) { ShowWindow(g_stickyWnd, SW_SHOW); SetForegroundWindow(g_stickyWnd); return; }
    RECT wa; SystemParametersInfo(SPI_GETWORKAREA, 0, &wa, 0);
    int w = 260, h = 220;
    int x = g_stickyX, y = g_stickyY;
    if (x < 0 || y < 0) { x = wa.right - w - 12; y = wa.bottom - h - 260; }
    // 记忆位置钳制进工作区。换分辨率后便签会停在屏外，用户只会以为便签丢了。
    if (x + w > wa.right - 4) x = wa.right - w - 12;
    if (y + h > wa.bottom - 4) y = wa.bottom - h - 8;
    if (x < wa.left + 4) x = wa.left + 8;
    if (y < wa.top + 4) y = wa.top + 8;
    HWND wnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        L"DajuStickyWnd", L"大橘便签", WS_POPUP | WS_VISIBLE, x, y, w, h, NULL, NULL, g_hInst, NULL);
    if (!wnd) return;
    g_stickyWnd = wnd;
    g_stickyText = ReadUtf8File(DP(L"sticky.txt"));
    LoadStickyFont();
    ShowWindow(wnd, SW_SHOW); SetForegroundWindow(wnd);
    // 只 SetForegroundWindow 不给焦点时，便签虽然在前台，但键盘焦点
    // 不在它身上 —— 热键打开后直接打字，字符一个都进不来（实测 sticky.txt 始终为空）。
    SetFocus(wnd);
    g_stickyFocus = true;
}
static void DestroySticky() {
    if (g_stickyWnd && IsWindow(g_stickyWnd)) { SaveStickyText(); SaveStickyHistory(); DestroyWindow(g_stickyWnd); }
    g_stickyWnd = NULL;
}

// ============================================================
//  番茄钟：25 / 45 / 60 分钟专注计时（build25 升级）
//  新增：三档可选、可绑定一条待办（结束时自动打勾）、今日累计专注时长
// ============================================================
static bool TodoDone(const std::wstring& l);
static std::wstring TodoBody(const std::wstring& l);
static void TodoSetDone(std::wstring& l, bool done);

static void PomoTodayReset() {
    SYSTEMTIME st; GetLocalTime(&st);
    int d = st.wYear * 10000 + st.wMonth * 100 + st.wDay;
    if (g_pomoTodayDate != d) { g_pomoTodayDate = d; g_pomoTodayMin = 0; }
}
static void PomoAddMinutes(int m) {
    PomoTodayReset();
    if (m > 0) { g_pomoTodayMin += m; SavePomoCfg(); }
}
// 番茄钟改用绝对时间（秒）计时。原来用 GetTickCount64，合盖休眠期间它基本不前进，
// 于是「合盖一小时再打开」番茄还显示在继续、实际早该结束（缺口表 ① 休眠那条）。
static long long PomoNowSec() { return (long long)time(NULL); }
static std::wstring TomatoText() {
    if (!g_pomoActive) {
        wchar_t b[64];
        swprintf(b, 64, L"番茄钟 %d 分钟", g_pomoMinutes);
        return b;
    }
    long long now = PomoNowSec();
    long long rem = (now < (long long)g_pomoEnd) ? ((long long)g_pomoEnd - now) : 0;
    wchar_t b[64];
    swprintf(b, 64, L"番茄钟 剩余 %02lld:%02lld", rem / 60, rem % 60);
    return b;
}
static void ToggleTomato() {
    if (g_pomoActive) {
        long long used = PomoNowSec() - (long long)g_pomoStart;
        if (used < 0) used = 0;
        int mins = (int)(used / 60);
        g_pomoActive = false;
        PomoAddMinutes(mins);          // 取消也计已专注的整分
        ShowBubble(L"番茄钟已取消", 100);
    } else {
        if (g_pomoMinutes != 25 && g_pomoMinutes != 45 && g_pomoMinutes != 60) g_pomoMinutes = 25;
        g_pomoActive = true;
        g_pomoStart = (ULONGLONG)PomoNowSec();
        g_pomoEnd = g_pomoStart + (ULONGLONG)g_pomoMinutes * 60ULL;
        std::wstring msg = L"番茄钟开始！" + std::to_wstring(g_pomoMinutes) + L" 分钟专注";
        ShowBubble(msg, 150);
        PlayMeow(true);
    }
    SaveTomatoState();
    PomoTodayReset();
    if (g_pomoWnd && IsWindow(g_pomoWnd)) RenderGlassSheet(g_pomoWnd);
}
static void CheckTomato() {
    // 计时中面板开着：秒数变化才重绘，别让 30ms 定时器把面板重画 33 次/秒
    if (g_pomoActive && g_pomoWnd && IsWindow(g_pomoWnd)) {
        long long now = PomoNowSec();
        ULONGLONG sec = (now < (long long)g_pomoEnd) ? (ULONGLONG)((long long)g_pomoEnd - now) : 0ULL;
        if (sec != g_pomoLastSec) { g_pomoLastSec = sec; RenderGlassSheet(g_pomoWnd); }
    }
    if (g_pomoActive && PomoNowSec() >= (long long)g_pomoEnd) {
        g_pomoActive = false;
        PomoAddMinutes(g_pomoMinutes);           // 自然结束按整档计入今日累计
        // 绑定了待办就自动打勾（只改完成位，不重拼整行，时间与周期不能丢）
        bool doneBound = false;
        if (!g_pomoBind.empty()) {
            for (auto& l : g_todoItems) {
                if (TodoDone(l)) continue;
                if (TodoBody(l) == g_pomoBind) { TodoSetDone(l, true); doneBound = true; break; }
            }
            if (doneBound) { SaveTodo(); TodoMiniRefresh(); }
        }
        ShowBubbleImportant(doneBound ? L"番茄钟结束，绑定待办已打勾" : L"番茄钟结束，休息一下吧！", 250, L"番茄钟");
        // 番茄结束用「舒缓两声」的喵叫节奏，与闹钟三连、久坐两声快节奏区分
        PlayMeowPattern(MEOW_POMO);
        SpeakSay(doneBound ? L"番茄钟结束，绑定的待办已经打勾了" : L"番茄钟结束啦，起来活动一下吧");
        if (g_hwnd) { g_mode = Mode::HAPPY; g_happyT = 40; Redraw(g_hwnd); }
        SaveTomatoState();
        if (g_pomoWnd && IsWindow(g_pomoWnd)) RenderGlassSheet(g_pomoWnd);
    }
}

// ============================================================
//  农历 / 节气 / 节假日（查表法 1900-2100，确定性零依赖）
// ============================================================
// 每 4 字节编码一年：bit15..bit4=正月..十二月大小(1=30天)，bit16=闰月大小，低4位=闰月月份
static const int lunarInfo[201] = {
    0x04bd8,0x04ae0,0x0a570,0x054d5,0x0d260,0x0d950,0x16554,0x056a0,0x09ad0,0x055d2,
    0x04ae0,0x0a5b6,0x0a4d0,0x0d250,0x1d255,0x0b540,0x0d6a0,0x0ada2,0x095b0,0x14977,
    0x04970,0x0a4b0,0x0b4b5,0x06a50,0x06d40,0x1ab54,0x02b60,0x09570,0x052f2,0x04970,
    0x06566,0x0d4a0,0x0ea50,0x06e95,0x05ad0,0x02b60,0x186e3,0x092e0,0x1c8d7,0x0c950,
    0x0d4a0,0x1d8a6,0x0b550,0x056a0,0x1a5b4,0x025d0,0x092d0,0x0d2b2,0x0a950,0x0b557,
    0x06ca0,0x0b550,0x15355,0x04da0,0x0a5b0,0x14573,0x052b0,0x0a9a8,0x0e950,0x06aa0,
    0x0aea6,0x0ab50,0x04b60,0x0aae4,0x0a570,0x05260,0x0f263,0x0d950,0x05b57,0x056a0,
    0x096d0,0x04dd5,0x04ad0,0x0a4d0,0x0d4d4,0x0d250,0x0d558,0x0b540,0x0b6a0,0x195a6,
    0x095b0,0x049b0,0x0a974,0x0a4b0,0x0b27a,0x06a50,0x06d40,0x0af46,0x0ab60,0x09570,
    0x04af5,0x04970,0x064b0,0x074a3,0x0ea50,0x06b58,0x055c0,0x0ab60,0x096d5,0x092e0,
    0x0c960,0x0d954,0x0d4a0,0x0da50,0x07552,0x056a0,0x0abb7,0x025d0,0x092d0,0x0cab5,
    0x0a950,0x0b4a0,0x0baa4,0x0ad50,0x055d9,0x04ba0,0x0a5b0,0x15176,0x052b0,0x0a930,
    0x07954,0x06aa0,0x0ad50,0x05b52,0x04b60,0x0a6e6,0x0a4e0,0x0d260,0x0ea65,0x0d530,
    0x05aa0,0x076a3,0x096d0,0x04afb,0x04ad0,0x0a4d0,0x1d0b6,0x0d250,0x0d520,0x0dd45,
    0x0b5a0,0x056d0,0x055b2,0x049b0,0x0a577,0x0a4b0,0x0aa50,0x1b255,0x06d20,0x0ada0,
    0x14b63,0x09370,0x049f8,0x04970,0x064b0,0x168a6,0x0ea50,0x06b20,0x1a6c4,0x0aae0,
    0x092e0,0x0d2e3,0x0c960,0x0d557,0x0d4a0,0x0da50,0x05d55,0x056a0,0x0a6d0,0x055d4,
    0x052d0,0x0a9b8,0x0a950,0x0b4a0,0x0b6a6,0x0ad50,0x055a0,0x0aba4,0x0a5b0,0x052b0,
    0x0b273,0x06930,0x07337,0x06aa0,0x0ad50,0x14b55,0x04b60,0x0a570,0x054e4,0x0d160,
    0x0e968,0x0d520,0x0daa0,0x16aa6,0x056d0,0x04ae0,0x0a9d4,0x0a2d0,0x0d150,0x0f252,
    0x0d520
};
static int LunarLeapMonth(int y) { return lunarInfo[y - 1900] & 0xf; }
static int LunarLeapDays(int y)  { return LunarLeapMonth(y) ? ((lunarInfo[y-1900] & 0x10000) ? 30 : 29) : 0; }
static int LunarMonthDays(int y, int m) { return (lunarInfo[y-1900] & (0x10000 >> m)) ? 30 : 29; }
static int LunarYearDays(int y) {
    int sum = 348;
    for (int i = 0x8000; i > 0x8; i >>= 1) sum += (lunarInfo[y-1900] & i) ? 1 : 0;
    return sum + LunarLeapDays(y);
}
// 公历日期距 1900-01-31 的天数（农历基准日）
static int DateOffset(int y, int m, int d) {
    static const int md[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    int days = d;
    for (int i = 1; i < m; i++) { days += md[i-1]; if (i == 2 && ((y%4==0&&y%100!=0)||y%400==0)) days++; }
    for (int i = 1900; i < y; i++) days += 365 + (((i%4==0&&i%100!=0)||i%400==0) ? 1 : 0);
    return days - 31;
}
static void SolarToLunar(int sy, int sm, int sd, int& ly, int& lm, int& ld, bool& leap) {
    int offset = DateOffset(sy, sm, sd);
    int i = 1900, temp = 0;
    for (; i < 2100 && temp + LunarYearDays(i) <= offset; i++) temp += LunarYearDays(i);
    ly = i; leap = false; lm = 1;
    for (; lm < 13 && temp + LunarMonthDays(ly, lm) <= offset; lm++) temp += LunarMonthDays(ly, lm);
    int lpm = LunarLeapMonth(ly);
    if (lpm > 0 && lm == lpm + 1 && temp + LunarLeapDays(ly) <= offset) { leap = true; temp += LunarLeapDays(ly); }
    else if (lpm > 0 && lm > lpm) lm--;
    ld = offset - temp + 1;
}
static int LunarDayLabel(int ld, wchar_t* out, int cap) {
    if (ld == 10) swprintf(out, cap, L"初十");
    else if (ld == 20) swprintf(out, cap, L"二十");
    else if (ld == 30) swprintf(out, cap, L"三十");
    else if (ld < 10) swprintf(out, cap, L"初%d", ld);
    else if (ld < 20) swprintf(out, cap, L"十%d", ld - 10);
    else swprintf(out, cap, L"廿%d", ld - 20);
    return 0;
}
// 节气：简化黄经公式 D = int(Year*0.2422 + C) - int((Year-1)/4)，C 分 20/21 世纪两组
static const wchar_t* g_solarTermNames[24] = {
    L"小寒",L"大寒",L"立春",L"雨水",L"惊蛰",L"春分",L"清明",L"谷雨",
    L"立夏",L"小满",L"芒种",L"夏至",L"小暑",L"大暑",L"立秋",L"处暑",
    L"白露",L"秋分",L"寒露",L"霜降",L"立冬",L"小雪",L"大雪",L"冬至"
};
static const double s_termC21[24] = {
    5.4055,20.12,3.87,18.73,5.63,20.646,4.81,20.1,5.52,21.04,5.678,21.37,
    7.108,22.83,7.646,23.13,7.646,23.042,8.318,23.438,7.438,22.36,7.18,21.94
};
static const double s_termC20[24] = {
    6.11,20.84,4.6295,19.4599,6.3826,21.4155,5.59,20.888,6.318,21.86,6.5,22.2,
    7.928,23.65,8.35,23.95,8.44,23.822,9.098,24.218,8.218,23.08,7.9,22.6
};
static int SolarTermDay(int year, int idx) {
    int y = year % 100;
    const double* c = (year >= 2001) ? s_termC21 : s_termC20;
    return (int)(y * 0.2422 + c[idx]) - (int)((y - 1) / 4);
}
// 节日：公历固定节日 + 农历节日（春节/端午/中秋）
static std::wstring GetFestival(int y, int m, int d) {
    if (m == 1 && d == 1) return L"元旦";
    if (m == 5 && d == 1) return L"劳动节";
    if ((m == 10 && d >= 1 && d <= 3)) return L"国庆节";
    int ly, lm, ld; bool leap;
    SolarToLunar(y, m, d, ly, lm, ld, leap);
    if (!leap) {
        if (lm == 1 && ld == 1) return L"春节";
        if (lm == 5 && ld == 5) return L"端午节";
        if (lm == 8 && ld == 15) return L"中秋节";
    }
    return L"";
}

// 启动每日问候：按时段问候 + 当日节日祝福（避开问候气泡，延迟 7 秒后显示）
static void DoDailyGreeting() {
    if (g_greetDone) return;
    g_greetDone = true;
    SYSTEMTIME st; GetLocalTime(&st);
    const wchar_t* greet;
    if (st.wHour >= 5 && st.wHour < 11)      greet = L"早上好喵！新的一天开始啦";
    else if (st.wHour >= 11 && st.wHour < 13) greet = L"中午好喵，记得吃午饭";
    else if (st.wHour >= 13 && st.wHour < 18) greet = L"下午好喵，工作加油";
    else if (st.wHour >= 18 && st.wHour < 23) greet = L"晚上好喵，该休息啦";
    else greet = L"夜深了喵，早点睡";
    ShowBubble(greet, 220);
    PlayMeow();          // 问候始终保留喵声，不受"自动猫叫"开关影响
    std::wstring f = GetFestival(st.wYear, st.wMonth, st.wDay);
    if (!f.empty()) {
        wchar_t bb[128]; swprintf(bb, 128, L"%ls快乐喵！", f.c_str());
        g_festivalMsg = bb;
        g_festivalDelay = 240;                       // 约 7.2 秒后显示
        if (g_hwnd) { g_mode = Mode::HAPPY; g_happyT = 90; Redraw(g_hwnd); }
    }
}

// ============================================================
//  待办与日程提醒：C:\DesktopPet\data\todo.dat
//  行格式：yyyyMMddHHmm|周期|内容（周期 0=一次性 1=每日 2=每周 3=工作日）
// ============================================================
static std::wstring ReadUtf8File(const std::wstring& path);
static void WriteUtf8File(const std::wstring& path, const std::wstring& s);
// 待办行格式：可选前缀 "0|"(未完成) / "1|"(已完成) + yyyyMMddHHmm|周期|内容
static bool TodoDone(const std::wstring& l) { return l.size() >= 2 && l[0] == L'1' && l[1] == L'|'; }
static std::wstring TodoBody(const std::wstring& l) {
    if (l.size() >= 2 && (l[0] == L'0' || l[0] == L'1') && l[1] == L'|') return l.substr(2);
    return l;                                  // 旧格式行（无前缀）原样视为未完成
}
// 只改第一位「完成」标记，绝不能 L"1|" + TodoBody() 重拼 ——
// 那会把 "完成|yyyyMMddHHmm|周期|正文" 里的时间和周期整段丢掉，
// 勾一下之后这条待办就没了提醒时间、也不再有周期。待办浮窗和面板里都有这个坑。
static void TodoSetDone(std::wstring& l, bool done) {
    wchar_t flag = done ? L'1' : L'0';
    if (l.size() >= 2 && (l[0] == L'0' || l[0] == L'1') && l[1] == L'|') l[0] = flag;
    else l = std::wstring(1, flag) + L"|" + l;   // 旧格式行先补前缀
}
// ---------- 今日小结 ----------
// 待办完成数 / 专注时长 / 喝水·久坐次数 / 剪贴板条数 → 气泡 + 存一条便签
static int RegGetStrInt(const wchar_t* name, int def);      // 定义在注册表辅助区，这里前置
static void RegSetStrInt(const wchar_t* name, int v);
static int g_todayWaterCnt = 0;            // 今日喝水提醒已响次数
static int g_todaySitCnt = 0;              // 今日久坐提醒已响次数
static int g_todayStatDate = 0;            // 计数所属日期（yyyymmdd），跨天清零
static void SaveSummaryStat() {
    RegSetStrInt(L"StatDate", g_todayStatDate);
    RegSetStrInt(L"WaterCnt", g_todayWaterCnt);
    RegSetStrInt(L"SitCnt", g_todaySitCnt);
}
static void TodayStatReset() {
    SYSTEMTIME st; GetLocalTime(&st);
    int d = st.wYear * 10000 + st.wMonth * 100 + st.wDay;
    if (g_todayStatDate != d) { g_todayStatDate = d; g_todayWaterCnt = 0; g_todaySitCnt = 0; SaveSummaryStat(); }
}
static void LoadSummaryStat() {
    g_todayStatDate = RegGetStrInt(L"StatDate", 0);
    g_todayWaterCnt = RegGetStrInt(L"WaterCnt", 0);
    g_todaySitCnt = RegGetStrInt(L"SitCnt", 0);
    TodayStatReset();                       // 跨天自动清零
}
static std::wstring BuildTodaySummary(bool longForm) {
    TodayStatReset();
    SYSTEMTIME st; GetLocalTime(&st);
    int total = 0, done = 0;
    for (auto& l : g_todoItems) { if (TodoBody(l).empty()) continue; total++; if (TodoDone(l)) done++; }
    wchar_t b[256];
    if (longForm)
        swprintf(b, 256, L"%d月%d日 · 待办完成 %d/%d 条 · 专注 %d 分钟 · 喝水 %d 次 · 久坐提醒 %d 次 · 剪贴板 %d 条",
                 st.wMonth, st.wDay, done, total, g_pomoTodayMin, g_todayWaterCnt, g_todaySitCnt, g_clipCount);
    else
        swprintf(b, 256, L"今日小结：待办 %d/%d · 专注 %d 分", done, total, g_pomoTodayMin);
    return b;
}
static void ShowTodaySummary() {
    TodayStatReset();
    std::wstring full = BuildTodaySummary(true);
    // 存一条便签（写进便签历史，便签面板里能看到）
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t ts[40];
    swprintf(ts, 40, L"%04d-%02d-%02d %02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
    AppendUtf8File(DP(L"sticky_history.txt"), std::wstring(ts) + L"  " + full + L"\n");
    ShowBubbleImportant(BuildTodaySummary(false), 260, L"今日小结");
    if (g_hwnd) { g_mode = Mode::HAPPY; g_happyT = 40; Redraw(g_hwnd); }
    PlayMeow();
}
static void LoadTodo() {
    g_todoItems.clear();
    std::wstring s = ReadUtf8File(DP(L"todo.dat"));
    size_t p = 0;
    while (p < s.size()) {
        size_t e = s.find(L'\n', p);
        if (e == std::wstring::npos) e = s.size();
        std::wstring line = s.substr(p, e - p);
        while (!line.empty() && (line.back() == L'\r' || line.back() == L'\n')) line.pop_back();
        if (!line.empty()) {
            if (line.size() >= 2 && (line[0] == L'0' || line[0] == L'1') && line[1] == L'|')
                g_todoItems.push_back(line);
            else g_todoItems.push_back(L"0|" + line);   // 旧数据迁移为未完成
        }
        p = e + 1;
    }
}
static void SaveTodo() {
    CreateDirectoryW(g_dataDir.c_str(), NULL);    std::wstring s;
    for (auto& l : g_todoItems) { s += l; s += L'\n'; }
    WriteUtf8File(DP(L"todo.dat"), s);
}
static void CheckTodo() {
    if (g_todoItems.empty()) return;
    SYSTEMTIME st; GetLocalTime(&st);
    long long now = (long long)st.wYear * 100000000LL + st.wMonth * 1000000LL +
                    st.wDay * 10000LL + st.wHour * 100LL + st.wMinute;
    bool changed = false;
    std::vector<std::wstring> dues;   // 本轮到期的待办先收拢，最后只响一次、弹一条汇总
    std::vector<std::wstring> keep;
    for (auto& line : g_todoItems) {
        if (TodoDone(line)) { keep.push_back(line); continue; }   // 已完成：不再提醒，但要留在列表里（原实现会把它从列表里抹掉）
        std::wstring body = TodoBody(line);
        // 修正（2026-11-10）：格式不合法的行原来直接 continue 丢掉，一旦别的待办到了点、
        // 触发保存，这些行就被顺手删掉（静默数据丢失）。改成原样保留。
        if (body.size() < 15) { keep.push_back(line); continue; }
        long long ts = 0; int pos = 0;
        // 行体格式：yyyyMMddHHmm(12 位) + '|' + 周期 + '|' + 内容
        for (; pos < 12; pos++) { wchar_t c = body[pos]; if (c < L'0' || c > L'9') break; ts = ts * 10 + (c - L'0'); }
        if (pos < 12 || body[12] != L'|') { keep.push_back(line); continue; }
        int repeat = (body.size() > 13 && body[13] >= L'0' && body[13] <= L'3') ? (body[13] - L'0') : 0;
        std::wstring content = (body.size() > 15) ? body.substr(15) : L"";
        if (ts > now) { keep.push_back(line); continue; }
        // 到期：先记进 dues，喵叫/气泡统一在循环外用一条汇总出（原来每条各响一声，
        // 关机一晚回来三条同时到期就变连环提示）
        dues.push_back(content);
        changed = true;
        if (repeat == 0) {
            // 一次性待办响完就被移除；用户可能正锁屏/专注/离开，没看见这一声，
            // 移除等于内容永久丢失。归档一条到便签历史，事后还能在大橘便签里找回来。
            SYSTEMTIME st2; GetLocalTime(&st2);
            wchar_t ts2[40];
            swprintf(ts2, 40, L"%04d-%02d-%02d %02d:%02d", st2.wYear, st2.wMonth, st2.wDay, st2.wHour, st2.wMinute);
            AppendUtf8File(DP(L"sticky_history.txt"), std::wstring(ts2) + L"  [已到期待办] " + content + L"\n");
            LogEvent(L"todo: 一次性待办到期归档 " + content);
            continue;                                     // 一次性：从列表移除（内容已归档）
        }
        // 周期项：重排到下一次触发时间
        // 修正（2026-11-10）：原来用「本次触发的当前时刻」当下次的时分，一条 08:00 的每日
        // 待办如果在 13:47 因补响触发，就会永久漂成 13:47。改成沿用原始时/分（ts 后 4 位）。
        int oh = (int)((ts / 100) % 100), om = (int)(ts % 100);
        struct tm tt = {};
        tt.tm_year = st.wYear - 1900; tt.tm_mon = st.wMonth - 1; tt.tm_mday = st.wDay;
        tt.tm_hour = oh; tt.tm_min = om; tt.tm_isdst = -1;
        if (repeat == 1) tt.tm_mday += 1;                 // 每日 → 明天同一时刻
        else if (repeat == 2) tt.tm_mday += 7;            // 每周 → 下周同一时刻
        else if (repeat == 3) {                           // 工作日 → 下一个工作日
            // 修正（2026-11-10）：改成从今天起加（不再是"明天"再加）：周五+3、周六+2、其余+1。
            if (st.wDayOfWeek == 5) tt.tm_mday += 3;      // 周五→下周一
            else if (st.wDayOfWeek == 6) tt.tm_mday += 2; // 周六→下周一
            else tt.tm_mday += 1;
        }
        time_t t2 = mktime(&tt);
        // 修正（2026-11-10）：关机/休眠几天后再开，补响一次只把时间往后推一天，
        // 新时间仍然 <= 现在，于是下一个 30 秒 tick 又响一次、再推一天……变成连环几十声。
        // 这里直接推进到「第一个晚于现在」的时刻，补响只响一次。
        long long nv = 0;
        for (int guard = 0; guard < 2000; guard++) {
            struct tm* r2 = localtime(&t2);
            nv = (long long)(r2->tm_year + 1900) * 100000000LL + (r2->tm_mon + 1) * 1000000LL +
                 r2->tm_mday * 10000LL + r2->tm_hour * 100LL + r2->tm_min;
            if (nv > now) break;
            if (repeat == 2) t2 += 7 * 86400;              // 每周
            else {                                          // 每日 / 工作日
                t2 += 86400;
                if (repeat == 3) {                          // 工作日：跳过周六周日
                    struct tm* w = localtime(&t2);
                    while (w->tm_wday == 0 || w->tm_wday == 6) { t2 += 86400; w = localtime(&t2); }
                }
            }
        }
        struct tm* r3 = localtime(&t2);
        wchar_t nb[32];
        swprintf(nb, 32, L"%04d%02d%02d%02d%02d", r3->tm_year + 1900, r3->tm_mon + 1, r3->tm_mday, r3->tm_hour, r3->tm_min);
        std::wstring nl = L"0|";                           // 重排后仍为未完成
        nl += nb;
        nl += L'|'; nl += (wchar_t)(L'0' + repeat); nl += L'|'; nl += content;
        keep.push_back(nl);
    }

    // 到期提醒汇总成一条（缺口①「补一条汇总气泡」的待办侧）。多条只喵一次。
    if (!dues.empty()) {
        PlayMeow(true);
        std::wstring bmsg;
        if (dues.size() == 1) {
            bmsg = L"待办：" + dues[0];
        } else {
            bmsg = std::to_wstring((long long)dues.size()) + L" 条待办到期：";
            for (size_t di = 0; di < dues.size(); di++) { if (di) bmsg += L" / "; bmsg += dues[di]; }
        }
        // 内容过长由 LayoutBubbleBox 按行数上限补省略号，不再定长截断
        ShowBubbleImportant(bmsg, 250, L"大橘待办");
        // 到点也念一遍（受人声播报总开关与夜间免打扰约束，force=false）
        {
            std::wstring say = (dues.size() == 1) ? (L"待办时间到了：" + dues[0])
                                                  : (std::to_wstring((long long)dues.size()) + L"条待办时间到了，第一件：" + dues[0]);
            SpeakSay(say, false);
        }
        LogEvent(std::wstring(L"todo: 到期汇总 ") + std::to_wstring((long long)dues.size()) + L" 条");
        if (g_hwnd) { g_mode = Mode::HAPPY; g_happyT = 40; Redraw(g_hwnd); }
    }

    if (changed) {
        g_todoItems = keep;
        SaveTodo();
        if (g_todoWnd && IsWindow(g_todoWnd)) RenderGlassSheet(g_todoWnd);
        TodoMiniRefresh();   // 到期删除/重排后同步浮窗
    }
}

// ============================================================
// 待办迷你浮窗（380×92 常驻小卡，与天气小条同宽，只显示最近两条，点一下打勾）
//  左侧标题行可拖动，条目行点击即完成，右键开待办面板
// ============================================================
static HWND g_todoMiniWnd = NULL;
static bool g_todoMiniDrag = false;
static int  g_todoMiniOffX = 0, g_todoMiniOffY = 0;
static int  g_todoMiniIdx[2] = { -1, -1 };
static std::wstring g_todoMiniLine[2];
static int  g_todoMiniLeft = 0;
static int  g_todoMiniX = -1, g_todoMiniY = -1;
static void CreateTodoSheet();
// 新增：把「添加提醒」按钮里那段逻辑抽出来，回车提交也要用它（否则 Enter 只退出编辑、内容白打）
static void TodoAddFromInput();
static void PaintTodoMini(HWND hwnd);
static void RemindRefreshNow();      // 待办/闹钟一变就同步刷新提醒框（定义见下方）

static bool IsTodoMini() {
    HKEY k; DWORD v = 1, sz = sizeof(DWORD);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        if (RegQueryValueExW(k, L"TodoMini", NULL, NULL, (LPBYTE)&v, &sz) != ERROR_SUCCESS) v = 1;
        RegCloseKey(k);
    }
    return v != 0;
}
static void SetTodoMini(bool on) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) == ERROR_SUCCESS) {
        DWORD v = on ? 1u : 0u;
        RegSetValueExW(k, L"TodoMini", 0, REG_DWORD, (LPBYTE)&v, sizeof(v));
        RegCloseKey(k);
    }
}
static void LoadTodoMiniPos() {
    HKEY k; DWORD x, y, sz = sizeof(DWORD);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        sz = sizeof(DWORD);
        if (RegQueryValueExW(k, L"TodoMiniX", NULL, NULL, (LPBYTE)&x, &sz) == ERROR_SUCCESS) g_todoMiniX = (int)x;
        sz = sizeof(DWORD);
        if (RegQueryValueExW(k, L"TodoMiniY", NULL, NULL, (LPBYTE)&y, &sz) == ERROR_SUCCESS) g_todoMiniY = (int)y;
        RegCloseKey(k);
    }
}
static void SaveTodoMiniPos() {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) == ERROR_SUCCESS) {
        DWORD x = (DWORD)g_todoMiniX, y = (DWORD)g_todoMiniY;
        RegSetValueExW(k, L"TodoMiniX", 0, REG_DWORD, (LPBYTE)&x, sizeof(x));
        RegSetValueExW(k, L"TodoMiniY", 0, REG_DWORD, (LPBYTE)&y, sizeof(y));
        RegCloseKey(k);
    }
}
// 取最近两条未完成待办（按时间升序），格式化成 “11-07 09:00  内容”
static void TodoMiniRefresh() {
    g_todoMiniLeft = 0;
    for (int i = 0; i < 2; i++) { g_todoMiniIdx[i] = -1; g_todoMiniLine[i].clear(); }
    for (size_t i = 0; i < g_todoItems.size(); i++)
        if (!TodoDone(g_todoItems[i])) g_todoMiniLeft++;
    int taken[2] = { -1, -1 };
    for (int slot = 0; slot < 2; slot++) {
        int best = -1; std::wstring bk;
        for (size_t i = 0; i < g_todoItems.size(); i++) {
            if (TodoDone(g_todoItems[i])) continue;
            if ((int)i == taken[0]) continue;
            std::wstring body = TodoBody(g_todoItems[i]);
            std::wstring key = body.substr(0, body.size() >= 12 ? 12 : body.size());
            if (best < 0 || key < bk) { best = (int)i; bk = key; }
        }
        if (best < 0) break;
        taken[slot] = best;
        g_todoMiniIdx[slot] = best;
        std::wstring body = TodoBody(g_todoItems[best]);
        std::wstring tm;
        if (body.size() >= 14) {
            tm = body.substr(4, 2) + L"-" + body.substr(6, 2) + L" " + body.substr(8, 2) + L":" + body.substr(10, 2);
        }
        std::wstring content = (body.size() >= 15) ? body.substr(15) : body;   // 15 = 12 位时间 + '|' + 周期 + '|'
        if (content.size() > 21) content = content.substr(0, 20) + L"…";   // 加宽后一行能放约 20 字
        g_todoMiniLine[slot] = tm + L"  " + content;
    }
    if (g_todoMiniWnd && IsWindow(g_todoMiniWnd)) PaintTodoMini(g_todoMiniWnd);
    RemindRefreshNow();
}
static void PaintTodoMini(HWND hwnd) {
    TracePhase(PH_BAR_PAINT);
    RECT rc; GetClientRect(hwnd, &rc); int w = rc.right, h = rc.bottom;
    using namespace Gdiplus;
    Bitmap bmp(w, h, PixelFormat32bppARGB);
    Graphics g(&bmp);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.Clear(Color(0, 0, 0, 0));
    LinearGradientBrush bg(RectF(0, 0, (REAL)w, (REAL)h), Color(194, 30, 32, 42), Color(162, 18, 20, 28), 90.0f);
    GraphicsPath path;
    const int R = 18;
    path.AddArc(0, 0, R, R, 180, 90); path.AddArc(w - R, 0, R, R, 270, 90);
    path.AddArc(w - R, h - R, R, R, 0, 90); path.AddArc(0, h - R, R, R, 90, 90); path.CloseFigure();
    g.FillPath(&bg, &path);

    SolidBrush wt(Color(255, 246, 246, 246));
    SolidBrush st(Color(214, 200, 210, 222));
    SolidBrush dim(Color(140, 178, 188, 200));
    Font ft(L"Microsoft YaHei UI", 14, FontStyleRegular, UnitPixel);
    Font fs(L"Microsoft YaHei UI", 11, FontStyleRegular, UnitPixel);
    Font f3(L"Microsoft YaHei UI", 9, FontStyleRegular, UnitPixel);

    g.DrawString(L"待办", -1, &ft, PointF(14, 6), &wt);
    wchar_t cnt[32]; swprintf(cnt, 32, L"剩 %d 条", g_todoMiniLeft);
    g.DrawString(cnt, -1, &fs, PointF((REAL)(w - 64), 9), &st);
    Pen sep(Color(66, 222, 222, 226), 1.0f);
    g.DrawLine(&sep, 14, 28, w - 14, 28);

    Pen bp(Color(190, 188, 198, 210), 1.0f);
    for (int i = 0; i < 2; i++) {
        REAL y = (REAL)(37 + i * 27);
        g.DrawRectangle(&bp, 14, (int)y, 12, 12);
        if (g_todoMiniIdx[i] >= 0) {
            g.DrawString(g_todoMiniLine[i].c_str(), -1, &fs, PointF(34, y - 2), &wt);
        } else if (i == 0) {
            g.DrawString(L"暂无待办", -1, &fs, PointF(34, y - 1), &dim);
        }
    }
    g.DrawString(L"点一下打勾", -1, &f3, PointF((REAL)(w - 66), (REAL)(h - 13)), &dim);

    HBITMAP hbmp = NULL;
    bmp.GetHBITMAP(Color(0, 0, 0, 0), &hbmp);
    HDC mdc = CreateCompatibleDC(NULL);
    HBITMAP old = (HBITMAP)SelectObject(mdc, hbmp);
    SIZE sz = { w, h }; POINT spt = { 0, 0 };
    BLENDFUNCTION bf;
    bf.BlendOp = AC_SRC_OVER; bf.BlendFlags = 0; bf.SourceConstantAlpha = 255; bf.AlphaFormat = AC_SRC_ALPHA;
    UpdateLayeredWindow(hwnd, mdc, NULL, &sz, mdc, &spt, 0, &bf, ULW_ALPHA);
    SelectObject(mdc, old); DeleteDC(mdc); DeleteObject(hbmp);
}
static LRESULT CALLBACK TodoMiniProc(HWND hwnd, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
        case WM_LBUTTONDOWN: {
            int y = GET_Y_LPARAM(lp);
            if (y < 28) {                       // 标题行：拖动
                g_todoMiniDrag = true; SetCapture(hwnd);
                POINT p; GetCursorPos(&p);
                RECT r; GetWindowRect(hwnd, &r);
                g_todoMiniOffX = p.x - r.left; g_todoMiniOffY = p.y - r.top;
            }
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (g_todoMiniDrag) {
                POINT p; GetCursorPos(&p);
                SetWindowPos(hwnd, HWND_TOPMOST, p.x - g_todoMiniOffX, p.y - g_todoMiniOffY, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            if (g_todoMiniDrag) {
                g_todoMiniDrag = false; ReleaseCapture();
                RECT r; GetWindowRect(hwnd, &r);
                // 拖动松手时先钳进工作区，别把屏外坐标写进注册表（写进去下次启动就得靠加载时兜底）
                RECT wa; SystemParametersInfo(SPI_GETWORKAREA, 0, &wa, 0);
                int w = r.right - r.left, h = r.bottom - r.top;
                int nx = r.left, ny = r.top;
                if (nx + w > wa.right - 4) nx = wa.right - w - 8;
                if (nx < wa.left + 4) nx = wa.left + 8;
                if (ny + h > wa.bottom - 4) ny = wa.bottom - h - 8;
                if (ny < wa.top + 4) ny = wa.top + 8;
                if (nx != r.left || ny != r.top)
                    SetWindowPos(hwnd, HWND_TOPMOST, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
                g_todoMiniX = nx; g_todoMiniY = ny;
                SaveTodoMiniPos();
                return 0;
            }
            int y = GET_Y_LPARAM(lp);
            int slot = (y >= 30 && y < 57) ? 0 : ((y >= 57 && y < 84) ? 1 : -1);
            if (slot >= 0) {
                int idx = g_todoMiniIdx[slot];
                if (idx >= 0 && idx < (int)g_todoItems.size()) {
                    TodoSetDone(g_todoItems[idx], true);   // 只改完成标记，保住时间和周期
                    SaveTodo();
                    TodoMiniRefresh();
                    if (g_todoWnd && IsWindow(g_todoWnd)) RenderGlassSheet(g_todoWnd);
                    if (g_hwnd) { g_mode = Mode::HAPPY; g_happyT = 24; Redraw(g_hwnd); }
                }
            }
            return 0;
        }
        case WM_RBUTTONUP: CreateTodoSheet(); return 0;
        case WM_PAINT: { PAINTSTRUCT ps; BeginPaint(hwnd, &ps); EndPaint(hwnd, &ps); PaintTodoMini(hwnd); return 0; }
        case WM_DESTROY: { g_todoMiniWnd = NULL; return 0; }
    }
    return DefWindowProcW(hwnd, m, wp, lp);
}
static bool CreateTodoMini() {
    if (g_todoMiniWnd && IsWindow(g_todoMiniWnd)) return true;
    WNDCLASSEXW wc = {0};
    wc.cbSize = sizeof(wc); wc.lpfnWndProc = TodoMiniProc; wc.hInstance = g_hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW); wc.lpszClassName = L"DajuTodoMiniWnd";
    RegisterClassExW(&wc);
    RECT wa; SystemParametersInfo(SPI_GETWORKAREA, 0, &wa, 0);
    const int w = 380, h = 92;      // 与天气小条同宽（380），右边界对齐成一条
    int x = (g_todoMiniX >= 0) ? g_todoMiniX : (wa.right - w - 8);
    // 待办浮窗整体下移到底部（有天气小条就贴在它上面），把上方让给新的「提醒」浮框
    int y = (g_todoMiniY >= 0) ? g_todoMiniY
            : (g_weatherBarOn ? (wa.bottom - 112 - 8 - h - 8) : (wa.bottom - h - 8));
    if (x + w > wa.right - 4) x = wa.right - w - 8;   // 记忆位置越界（加宽后）回拉到右对齐
    // y 也要钳制。原来只查右边越界，换分辨率或从别的机器带记忆值过来时浮窗会跑到工作区外，
    // 用户看不到浮窗，只会以为「待办浮窗没了」。
    if (y + h > wa.bottom - 4) y = wa.bottom - h - 8;
    if (y < wa.top + 4) y = wa.top + 8;
    HWND wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        L"DajuTodoMiniWnd", L"待办浮窗", WS_POPUP, x, y, w, h, NULL, NULL, g_hInst, NULL);
    if (!wnd) return false;
    g_todoMiniWnd = wnd;
    LoadTodo();          // 浮窗启动时自己读一次 todo.dat
    TodoMiniRefresh();
    ShowWindow(wnd, SW_SHOWNOACTIVATE);
    PaintTodoMini(wnd);
    return true;
}
static void DestroyTodoMini() {
    if (g_todoMiniWnd && IsWindow(g_todoMiniWnd)) DestroyWindow(g_todoMiniWnd);
    g_todoMiniWnd = NULL;
}

// ============================================================
// 右下角「提醒」浮框 —— 只显示一条，取闹钟 / 待办里最早到来的那个，带剩余时间
//  用户口径：内容是「最近的闹钟/待办倒计时」，不是喝水/久坐那种滚动文字
// ============================================================
static HWND g_remindWnd = NULL;
static int  g_remindX = -1, g_remindY = -1;
static bool g_remindDrag = false;
static int  g_remindOffX = 0, g_remindOffY = 0;
static int  g_remindKind = 0;            // 0 无 / 1 闹钟 / 2 待办
static std::wstring g_remindHead;        // 例：闹钟 08:00
static std::wstring g_remindBody = L"暂无提醒";
static std::wstring g_remindLeft;        // 例：剩 47 分钟
static void SetRemind(bool on);          // 定义在注册表开关那一节（IsRemind / SetRemind）

static void CreateTodoSheet();
static void CreateAlarmSheet();
static HWND CreateOverviewSheet();
static int  AlarmDayBit(int wDayOfWeek);

static bool IsLeapX(int y) { return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0); }
static int DaysInMonthX(int y, int m) {
    static const int d[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
    return (m == 2 && IsLeapX(y)) ? 29 : d[m - 1];
}
// 绝对分钟数（自公元 1 年起），只用来做差值比较
static long long AbsMinX(int y, int m, int d, int hh, int mm) {
    long long days = 0;
    for (int yy = 1; yy < y; yy++) days += IsLeapX(yy) ? 366 : 365;
    for (int mm2 = 1; mm2 < m; mm2++) days += DaysInMonthX(y, mm2);
    days += (d - 1);
    return days * 1440LL + hh * 60 + mm;
}
static void RemindCompute() {
    g_remindKind = 0; g_remindHead.clear(); g_remindLeft.clear();
    g_remindBody = L"暂无提醒";
    SYSTEMTIME now; GetLocalTime(&now);
    long long nowAbs = AbsMinX(now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute);
    long long best = -1; int kind = 0;
    std::wstring head, body;

    // 1) 闹钟：按 mode 找下一次会响的时间（一次性 / 按星期 / 工作日）
    if (g_alarm.enabled) {
        for (int d = 0; d <= 8; d++) {
            int y = now.wYear, mo = now.wMonth, da = now.wDay + d;
            while (true) { int dim = DaysInMonthX(y, mo); if (da <= dim) break; da -= dim; if (++mo > 12) { mo = 1; y++; } }
            int wd = (now.wDayOfWeek + d) % 7;
            if (g_alarm.mode == 1 && (g_alarm.weekmask & (1 << AlarmDayBit(wd))) == 0) continue;
            if (g_alarm.mode == 2 && (((wd >= 1 && wd <= 5) == g_alarm.workday) == false)) continue;
            long long abs2 = AbsMinX(y, mo, da, g_alarm.hour, g_alarm.minute);
            if (abs2 <= nowAbs) continue;
            if (best < 0 || abs2 < best) {
                best = abs2; kind = 1;
                wchar_t hb2[32]; swprintf(hb2, 32, L"闹钟 %02d:%02d", g_alarm.hour, g_alarm.minute);
                head = hb2; body = L"该办正事了";
            }
            break;
        }
    }
    // 2) 待办：未完成且时间在未来，取最早的一条
    for (size_t i = 0; i < g_todoItems.size(); i++) {
        if (TodoDone(g_todoItems[i])) continue;
        std::wstring b = TodoBody(g_todoItems[i]);
        if (b.size() < 12) continue;
        int ty = 0, tm2 = 0, td = 0, th = 0, tmi = 0, okn = 1;
        const wchar_t* p = b.c_str();
        for (int k = 0; k < 12; k++) if (p[k] < L'0' || p[k] > L'9') { okn = 0; break; }
        if (!okn) continue;
        ty = (p[0]-L'0')*1000 + (p[1]-L'0')*100 + (p[2]-L'0')*10 + (p[3]-L'0');
        tm2 = (p[4]-L'0')*10 + (p[5]-L'0'); td = (p[6]-L'0')*10 + (p[7]-L'0');
        th  = (p[8]-L'0')*10 + (p[9]-L'0'); tmi = (p[10]-L'0')*10 + (p[11]-L'0');
        if (tm2 < 1 || tm2 > 12 || td < 1 || td > 31 || th > 23 || tmi > 59) continue;
        long long abs2 = AbsMinX(ty, tm2, td, th, tmi);
        if (abs2 <= nowAbs) continue;                       // 已经过点的交给到期提醒，不在框里显示
        if (best >= 0 && abs2 >= best) continue;
        best = abs2; kind = 2;
        wchar_t tb[32]; swprintf(tb, 32, L"待办 %02d-%02d %02d:%02d", tm2, td, th, tmi);
        head = tb;
        std::wstring content = (b.size() >= 15) ? b.substr(15) : b;
        if (content.size() > 14) content = content.substr(0, 13) + L"…";
        body = content.empty() ? L"待办" : content;
    }
    if (kind == 0) return;

    long long diffMin = best - nowAbs;
    wchar_t lb[48];
    if (diffMin < 60) swprintf(lb, 48, L"剩 %lld 分钟", (long long)diffMin);
    else if (diffMin < 1440) swprintf(lb, 48, L"剩 %lld 小时 %lld 分", (long long)(diffMin / 60), (long long)(diffMin % 60));
    else swprintf(lb, 48, L"剩 %lld 天 %lld 小时", (long long)(diffMin / 1440), (long long)((diffMin % 1440) / 60));
    g_remindKind = kind; g_remindHead = head; g_remindBody = body; g_remindLeft = lb;
    // 内容换了一条就念一遍（同一内容每 30 秒重算不重复念；启动首次不念，避免一开就说话）
    static std::wstring s_spoken;
    static bool s_spokenInit = false;
    std::wstring sig = head + L"|" + body;
    if (!s_spokenInit) { s_spokenInit = true; s_spoken = sig; }
    else if (sig != s_spoken) { s_spoken = sig; SpeakSay(head + L"，" + body); }
}
static void PaintRemind(HWND hwnd) {
    RECT rc; GetClientRect(hwnd, &rc); int w = rc.right, h = rc.bottom;
    using namespace Gdiplus;
    Bitmap bmp(w, h, PixelFormat32bppARGB);
    Graphics g(&bmp);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.Clear(Color(0, 0, 0, 0));
    LinearGradientBrush bg(RectF(0, 0, (REAL)w, (REAL)h), Color(206, 44, 34, 30), Color(178, 26, 22, 26), 90.0f);
    GraphicsPath path;
    const int R = 16;
    path.AddArc(0, 0, R, R, 180, 90); path.AddArc(w - R, 0, R, R, 270, 90);
    path.AddArc(w - R, h - R, R, R, 0, 90); path.AddArc(0, h - R, R, R, 90, 90); path.CloseFigure();
    g.FillPath(&bg, &path);
    Pen edge(Color(120, 255, 200, 150), 1.0f);
    g.DrawPath(&edge, &path);

    SolidBrush wt(Color(255, 248, 246, 244));
    SolidBrush st(Color(220, 236, 226, 210));
    SolidBrush dim(Color(150, 200, 196, 190));
    SolidBrush warn(Color(255, 255, 196, 120));
    Font ft(L"Microsoft YaHei UI", 13, FontStyleBold, UnitPixel);
    Font fs(L"Microsoft YaHei UI", 12, FontStyleRegular, UnitPixel);
    Font f3(L"Microsoft YaHei UI", 10, FontStyleRegular, UnitPixel);

    g.DrawString(L"提醒", -1, &ft, PointF(14, 6), &warn);
    // 右上角关闭钮（用户反馈"提醒框关不掉"）
    if (!g_remindHead.empty()) {
        StringFormat sf; sf.SetAlignment(StringAlignmentFar);
        RectF hr(0, 7, (REAL)(w - 14), 20);
        g.DrawString(g_remindHead.c_str(), -1, &f3, hr, &sf, &st);
    }
    Pen sep(Color(72, 255, 214, 178), 1.0f);
    g.DrawLine(&sep, 14, 26, w - 14, 26);
    g.DrawString(g_remindBody.c_str(), -1, &fs, PointF(14, 34), &wt);
    if (!g_remindLeft.empty()) {
        StringFormat sf; sf.SetAlignment(StringAlignmentFar);
        RectF lr(0, 36, (REAL)(w - 14), 20);
        g.DrawString(g_remindLeft.c_str(), -1, &f3, lr, &sf, &warn);
    }

    HBITMAP hbmp = NULL;
    bmp.GetHBITMAP(Color(0, 0, 0, 0), &hbmp);
    HDC mdc = CreateCompatibleDC(NULL);
    HBITMAP old = (HBITMAP)SelectObject(mdc, hbmp);
    SIZE sz = { w, h }; POINT spt = { 0, 0 };
    BLENDFUNCTION bf;
    bf.BlendOp = AC_SRC_OVER; bf.BlendFlags = 0; bf.SourceConstantAlpha = 255; bf.AlphaFormat = AC_SRC_ALPHA;
    UpdateLayeredWindow(hwnd, mdc, NULL, &sz, mdc, &spt, 0, &bf, ULW_ALPHA);
    SelectObject(mdc, old); DeleteDC(mdc); DeleteObject(hbmp);
}
static void SaveRemindPos() {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) == ERROR_SUCCESS) {
        DWORD x = (DWORD)g_remindX, y = (DWORD)g_remindY;
        RegSetValueExW(k, L"RemindX", 0, REG_DWORD, (LPBYTE)&x, sizeof(x));
        RegSetValueExW(k, L"RemindY", 0, REG_DWORD, (LPBYTE)&y, sizeof(y));
        RegCloseKey(k);
    }
}
static void LoadRemindPos() {
    HKEY k; DWORD x, y, sz = sizeof(DWORD);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        sz = sizeof(DWORD);
        if (RegQueryValueExW(k, L"RemindX", NULL, NULL, (LPBYTE)&x, &sz) == ERROR_SUCCESS) g_remindX = (int)x;
        sz = sizeof(DWORD);
        if (RegQueryValueExW(k, L"RemindY", NULL, NULL, (LPBYTE)&y, &sz) == ERROR_SUCCESS) g_remindY = (int)y;
        RegCloseKey(k);
    }
}
static LRESULT CALLBACK RemindProc(HWND hwnd, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
        case WM_LBUTTONDOWN: {
            int y = GET_Y_LPARAM(lp);
            if (y < 26) {                     // 标题行：拖动
                g_remindDrag = true; SetCapture(hwnd);
                POINT p; GetCursorPos(&p); RECT r; GetWindowRect(hwnd, &r);
                g_remindOffX = p.x - r.left; g_remindOffY = p.y - r.top;
            }
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (g_remindDrag) {
                POINT p; GetCursorPos(&p);
                SetWindowPos(hwnd, HWND_TOPMOST, p.x - g_remindOffX, p.y - g_remindOffY, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
            }
            return 0;
        }
        case WM_LBUTTONUP: {

            if (g_remindDrag) {
                g_remindDrag = false; ReleaseCapture();
                RECT r; GetWindowRect(hwnd, &r);
                RECT wa; SystemParametersInfo(SPI_GETWORKAREA, 0, &wa, 0);
                int w = r.right - r.left, h = r.bottom - r.top, nx = r.left, ny = r.top;
                if (nx + w > wa.right - 4) nx = wa.right - w - 8;
                if (nx < wa.left + 4) nx = wa.left + 8;
                if (ny + h > wa.bottom - 4) ny = wa.bottom - h - 8;
                if (ny < wa.top + 4) ny = wa.top + 8;
                if (nx != r.left || ny != r.top) SetWindowPos(hwnd, HWND_TOPMOST, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
                g_remindX = nx; g_remindY = ny; SaveRemindPos();
                return 0;
            }
            // 点一下 → 打开对应面板（闹钟 / 待办），没内容就开今日总览
            if (g_remindKind == 1) CreateAlarmSheet();
            else if (g_remindKind == 2) CreateTodoSheet();
            else CreateOverviewSheet();
            return 0;
        }
        case WM_RBUTTONUP: {                  // 右键直接刷新一次（闹钟/待办刚改过时不用等 30 秒）
            RemindCompute(); PaintRemind(hwnd); return 0;
        }
        case WM_TIMER: RemindCompute(); PaintRemind(hwnd); return 0;
        case WM_PAINT: { PAINTSTRUCT ps; BeginPaint(hwnd, &ps); EndPaint(hwnd, &ps); PaintRemind(hwnd); return 0; }
        case WM_DESTROY: { g_remindWnd = NULL; return 0; }
    }
    return DefWindowProcW(hwnd, m, wp, lp);
}
static bool CreateRemind() {
    if (g_remindWnd && IsWindow(g_remindWnd)) return true;
    WNDCLASSEXW wc = {0};
    wc.cbSize = sizeof(wc); wc.lpfnWndProc = RemindProc; wc.hInstance = g_hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW); wc.lpszClassName = L"DajuRemindWnd";
    RegisterClassExW(&wc);
    RECT wa; SystemParametersInfo(SPI_GETWORKAREA, 0, &wa, 0);
    const int w = 380, h = 64;                       // 与待办浮窗同宽，右边界对齐成一条
    int gap = 8;
    int defY;
    if (g_todoMiniWnd && IsWindow(g_todoMiniWnd)) {  // 默认叠在待办浮窗正上方
        RECT tr; GetWindowRect(g_todoMiniWnd, &tr);
        defY = tr.top - h - gap;
    } else if (g_weatherBarOn) {
        defY = wa.bottom - 112 - gap - h - gap;
    } else {
        defY = wa.bottom - h - gap;
    }
    int x = (g_remindX >= 0) ? g_remindX : (wa.right - w - gap);
    int y = (g_remindY >= 0) ? g_remindY : defY;
    if (x + w > wa.right - 4) x = wa.right - w - gap;
    if (y + h > wa.bottom - 4) y = wa.bottom - h - gap;
    if (y < wa.top + 4) y = wa.top + gap;
    HWND wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        L"DajuRemindWnd", L"提醒浮框", WS_POPUP, x, y, w, h, NULL, NULL, g_hInst, NULL);
    if (!wnd) return false;
    g_remindWnd = wnd;
    RemindCompute();
    ShowWindow(wnd, SW_SHOWNOACTIVATE);
    PaintRemind(wnd);
    SetTimer(wnd, 1, 30000, NULL);                   // 每 30 秒刷一次倒计时
    return true;
}
static void DestroyRemind() {
    if (g_remindWnd && IsWindow(g_remindWnd)) DestroyWindow(g_remindWnd);
    g_remindWnd = NULL;
}
static void RemindRefreshNow() {
    if (g_remindWnd && IsWindow(g_remindWnd)) { RemindCompute(); PaintRemind(g_remindWnd); }
}

// ---------- 生日/纪念日：data\dates.dat（名称|MMDD），每日检查今天/明天 ----------
static void LoadAnniv() {
    g_annivItems.clear();
    std::wstring s = ReadUtf8File(DP(L"dates.dat"));
    size_t p = 0;
    while (p < s.size()) {
        size_t e = s.find(L'\n', p);
        if (e == std::wstring::npos) e = s.size();
        std::wstring line = s.substr(p, e - p);
        while (!line.empty() && (line.back() == L'\r' || line.back() == L'\n')) line.pop_back();
        if (!line.empty()) g_annivItems.push_back(line);
        p = e + 1;
    }
}
static void SaveAnniv() {
    CreateDirectoryW(g_dataDir.c_str(), NULL);
    std::wstring s;
    for (auto& l : g_annivItems) { s += l; s += L'\n'; }
    WriteUtf8File(DP(L"dates.dat"), s);
}
// ---------- 剪贴板历史数据 ----------
// 收藏用 \x01 前缀标记（正文里不会出现这个控制字符）；旧数据无前缀一律按普通记录
static bool g_clipPaused = false;      // 手动暂停记录（面板上的「暂停记录」切换，落注册表）
static long long g_clipPauseUntil = 0; // 「暂停 30 分钟」的到期时刻（绝对秒，0=非限时暂停）
static void LogEvent(const std::wstring& what);   // 定义在托盘区，这里前置（敏感/排除项要记日志）
static void ClipSetPaused(bool v) { g_clipPaused = v; RegSetStrInt(L"ClipPaused", v ? 1 : 0); }
// 敏感内容识别：宁可漏存也不要把密码/密钥留在明文文件里。
// 只对短文本（<=200 字）判定，避免把整段代码/日志误判成敏感。
// 旧的 build25 判定已并入 ClipLooksSensitive，这里不再保留第二套规则
static bool ClipFav(const std::wstring& s) { return !s.empty() && s[0] == L'\x01'; }
static std::wstring ClipBody(const std::wstring& s) { return ClipFav(s) ? s.substr(1) : s; }
static wchar_t ClipLc(wchar_t c) { return (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c; }

// ---------- 剪贴板隐私防线（缺口表 ②） ----------
static int ClipDayKey() { SYSTEMTIME st; GetLocalTime(&st); return st.wYear * 10000 + st.wMonth * 100 + st.wDay; }
static long long ClipDayNum(int ymd) {           // yyyymmdd → 天数序号，用来算隔了几天
    if (ymd <= 0) return 0;
    struct tm t = {};
    t.tm_year = ymd / 10000 - 1900; t.tm_mon = (ymd / 100) % 100 - 1; t.tm_mday = ymd % 100;
    t.tm_isdst = -1;
    return (long long)(mktime(&t) / 86400);
}
// 来源进程黑名单：密码管理器、远程桌面客户端。
// 边界说清楚：Windows 没有"这条剪贴板来自浏览器无痕窗口"的公开接口，按无痕状态判定做不到；
// 浏览器正常复制也不该一律拦掉，所以浏览器只在内容层规则命中时才跳过。
static bool ClipProcBlacklisted(const std::wstring& name) {
    if (name.empty()) return false;
    std::wstring lc = name;
    for (auto& c : lc) c = ClipLc(c);
    static const wchar_t* kProc[] = {
        L"keepass", L"1password", L"bitwarden", L"lastpass", L"dashlane", L"enpass",
        L"roboform", L"keeper", L"mstsc", L"anydesk", L"teamviewer", L"rustdesk",
        L"parsec", L"splashtop", L"winvnc", L"vncviewer"
    };
    for (auto k : kProc) if (lc.find(k) != std::wstring::npos) return true;
    return false;
}
static std::wstring ClipOwnerProc() {   // 剪贴板所有者的进程名；拿不到就返回空串（不误拦）
    HWND ow = GetClipboardOwner();
    if (!ow) return L"";
    DWORD pid = 0;
    GetWindowThreadProcessId(ow, &pid);
    if (!pid) return L"";
    HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hp) return L"";
    wchar_t path[MAX_PATH] = {};
    DWORD sz = MAX_PATH;
    std::wstring base;
    if (QueryFullProcessImageNameW(hp, 0, path, &sz)) {
        std::wstring p = path;
        size_t bar = p.find_last_of(L'\\');
        base = (bar == std::wstring::npos) ? p : p.substr(bar + 1);
    }
    CloseHandle(hp);
    return base;
}
static void ClipSkipReset() {           // 跨天归零（载荷存在注册表，重启也不丢）
    int today = ClipDayKey();
    if (RegGetStrInt(L"ClipSkipDate", 0) != today) {
        g_clipSkipCnt = 0;
        RegSetStrInt(L"ClipSkipDate", today);
        RegSetStrInt(L"ClipSkipCnt", 0);
    } else {
        g_clipSkipCnt = RegGetStrInt(L"ClipSkipCnt", 0);
    }
}
static void ClipNoteSkip(const std::wstring& why) {   // 拦一次记一次，面板上给个可见痕迹
    int today = ClipDayKey();
    if (RegGetStrInt(L"ClipSkipDate", 0) != today) g_clipSkipCnt = 0;
    RegSetStrInt(L"ClipSkipDate", today);
    g_clipSkipCnt++;
    RegSetStrInt(L"ClipSkipCnt", g_clipSkipCnt);
    LogEvent(L"clip: skip (" + why + L")");
    if (g_clipWnd && IsWindow(g_clipWnd)) RenderGlassSheet(g_clipWnd);
}
// 「暂停 30 分钟」到期自动恢复。主定时器 30ms 一次，这里只在跨过到期点时动一次。
static void ClipPauseTick() {
    if (g_clipPauseUntil <= 0) return;
    if ((long long)time(NULL) < g_clipPauseUntil) return;
    g_clipPauseUntil = 0;
    ClipSetPaused(false);
    ShowBubble(L"剪贴板记录已恢复喵", 150);
    LogEvent(L"clip: pause30 expired, resumed");
    if (g_clipWnd && IsWindow(g_clipWnd)) RenderGlassSheet(g_clipWnd);
}
static bool ClipMatch(int i) {                 // 关键词过滤（空关键词=全通过）    if (i < 0 || i >= g_clipCount) return false;
    if (g_clipSearch.empty()) return true;
    std::wstring body = ClipBody(g_clip[i]), q = g_clipSearch;
    for (auto& c : body) c = ClipLc(c);
    for (auto& c : q) c = ClipLc(c);
    return body.find(q) != std::wstring::npos;
}
static int ClipVisCount() {
    int n = 0;
    for (int i = 0; i < g_clipCount; i++) if (ClipMatch(i)) n++;
    return n;
}
static int ClipVisAt(int k) {                  // 第 k 个可见项 → 真实下标（收藏置顶，同类保持原顺序）
    if (k < 0) return -1;
    for (int fav = 1; fav >= 0; fav--)
        for (int i = 0; i < g_clipCount; i++) {
            if (!ClipMatch(i)) continue;
            if ((ClipFav(g_clip[i]) ? 1 : 0) != fav) continue;
            if (k == 0) return i;
            k--;
        }
    return -1;
}
// ---------- 剪贴板历史隐私加固 ----------
// 两个问题一起修：
//   ① clip.dat 原来是明文 UTF-8，用户复制的密码/验证码/卡号全在里面，被任何程序读到就是明文泄露；
//   ② 这类凭证本来就不该进历史。
// 现在：疑似凭证不再入历史；clip.dat 改成 DPAPI 密文（绑定当前 Windows 账号 + 本机，拷到别的机器解不开）。
// 兼容：旧明文文件照常能读，第一次读完立刻重写成密文，不需要用户手动迁移。
static const char kClipEncMagic[] = "DJENC1\n";
static const int  kClipEncMagicLen = 7;

static std::string ClipUtf8FromWide(const std::wstring& s) {
    int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0, NULL, NULL);
    std::string u(n > 0 ? n : 0, '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), &u[0], n, NULL, NULL);
    return u;
}
static std::wstring ClipWideFromUtf8(const std::string& u) {
    int n = MultiByteToWideChar(CP_UTF8, 0, u.c_str(), (int)u.size(), NULL, 0);
    std::wstring s(n > 0 ? n : 0, L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, u.c_str(), (int)u.size(), &s[0], n);
    return s;
}
static std::string ClipDpapiProtect(const std::string& plain) {
    DATA_BLOB in = { (DWORD)plain.size(), (BYTE*)plain.data() };
    DATA_BLOB out = { 0, NULL };
    if (!CryptProtectData(&in, L"大橘剪贴板历史", NULL, NULL, NULL,
                          CRYPTPROTECT_UI_FORBIDDEN, &out)) return std::string();
    std::string r((const char*)out.pbData, out.cbData);
    LocalFree(out.pbData);
    return r;
}
static bool ClipDpapiUnprotect(const std::string& blob, std::string& plain) {
    if (blob.empty()) return false;
    DATA_BLOB in = { (DWORD)blob.size(), (BYTE*)blob.data() };
    DATA_BLOB out = { 0, NULL };
    if (!CryptUnprotectData(&in, NULL, NULL, NULL, NULL,
                            CRYPTPROTECT_UI_FORBIDDEN, &out)) return false;
    plain.assign((const char*)out.pbData, out.cbData);
    LocalFree(out.pbData);
    return true;
}
static std::string ReadBlobFile(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return std::string();
    DWORD sz = GetFileSize(h, NULL);
    std::string b(sz > 0 ? (size_t)sz : 0, '\0');
    if (sz > 0) { DWORD rd = 0; ReadFile(h, &b[0], sz, &rd, NULL); b.resize(rd); }
    CloseHandle(h);
    return b;
}
static void WriteBlobFile(const std::wstring& path, const std::string& data) {
    // 与 WriteUtf8File 同样的原子写：先 .tmp + Flush，再 rename，断电不留半截文件
    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, NULL,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD wr = 0;
    if (!data.empty()) WriteFile(h, data.c_str(), (DWORD)data.size(), &wr, NULL);
    FlushFileBuffers(h);
    CloseHandle(h);
    MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}
// 疑似凭证判定：靠上下文认，不靠数字长度认。
// 说明：验证码/口令往往带「验证码」「动态码」「OTP」等字样，这类整条拦掉；
// 纯数字只有 15 位以上（卡号/证件号）和 18 位末位 X（身份证）才拦，
// 手机号、订单号、取件码、金额照常进历史 —— 数字长度不能当证据，乱拦会毁掉剪贴板最常用的场景。
// 整条就是一个 .com / .cn 网址的，不进剪贴板历史（用户口径）
// 只判「整条只有一个 token」，句子里夹带链接照常记录，避免把正常文本一起丢掉。
static bool ClipIsComCnUrl(const std::wstring& t) {
    std::wstring s;
    s.reserve(t.size());
    for (wchar_t c : t) s.push_back((wchar_t)towlower((int)c));
    // 去首尾空白；中间只要有空格就不是「整条一个链接」
    size_t b = s.find_first_not_of(L" \t\r\n");
    if (b == std::wstring::npos) return false;
    size_t e = s.find_last_not_of(L" \t\r\n");
    s = s.substr(b, e - b + 1);
    if (s.find_first_of(L" \t\r\n") != std::wstring::npos) return false;
    // 去掉包裹的引号、括号和句末标点（聊天里常见）
    static const wchar_t* trimFront = L"\"'`“”‘’()（）<>《》【】[]「」『』";
    static const wchar_t* trimBack  = L"\"'`“”‘’()（）<>《》【】[]「」『』.,;:!?。，、；：！？…";
    size_t f = s.find_first_not_of(trimFront);
    if (f == std::wstring::npos) return false;
    size_t r = s.find_last_not_of(trimBack);
    if (r == std::wstring::npos || r < f) return false;
    s = s.substr(f, r - f + 1);

    std::wstring host;
    size_t scheme = s.find(L"://");
    if (scheme != std::wstring::npos) host = s.substr(scheme + 3);
    else host = s;
    size_t cut = host.find_first_of(L"/?#");
    if (cut != std::wstring::npos) host = host.substr(0, cut);
    size_t colon = host.find(L':');                 // 去掉端口
    if (colon != std::wstring::npos) host = host.substr(0, colon);

    if (host.empty() || host.find(L'.') == std::wstring::npos) return false;
    for (wchar_t c : host) {                        // 域名只允许字母、数字、点、短横
        if (c == L'.' || c == L'-') continue;
        if (c >= L'a' && c <= L'z') continue;
        if (c >= L'0' && c <= L'9') continue;
        return false;
    }
    if (host.size() >= 5 && host.compare(host.size() - 4, 4, L".com") == 0) return true;   // 含 .com.cn 的会先落在 .com 上
    if (host.size() >= 4 && host.compare(host.size() - 3, 3, L".cn") == 0) return true;
    return false;
}
static bool ClipLooksSensitive(const std::wstring& t) {
    if (ClipIsComCnUrl(t)) return true;
    std::wstring s;
    s.reserve(t.size());
    for (wchar_t c : t) s.push_back((wchar_t)towlower((int)c));

    static const wchar_t* kw[] = {
        L"密码", L"口令", L"验证码", L"校验码", L"动态码", L"身份证", L"银行卡", L"卡号", L"安全码", L"私钥",
        L"password", L"passwd", L"pwd", L"verification code", L"verify code", L"security code",
        L"captcha", L"one-time password", L"otp", L"api key", L"apikey", L"api_key",
        L"access token", L"access_token", L"private key", L"cvv", L"secret key", L"-----begin"
    };
    for (size_t i = 0; i < sizeof(kw) / sizeof(kw[0]); i++)
        if (s.find(kw[i]) != std::wstring::npos) return true;

    if (s.rfind(L"sk-", 0) == 0 || s.rfind(L"ghp_", 0) == 0 || s.rfind(L"gho_", 0) == 0 ||
        s.rfind(L"akia", 0) == 0 || s.rfind(L"xoxb-", 0) == 0 || s.rfind(L"bearer ", 0) == 0)
        return true;

    int digits = 0;
    bool onlyDigits = true;
    for (wchar_t c : t) {
        if (c == L' ' || c == L'-' || c == L'\t') continue;
        if (c >= L'0' && c <= L'9') digits++;
        else { onlyDigits = false; break; }
    }
    // 只拦超长纯数字（卡号/证件号）。手机号 11 位、订单号、取件码、金额一律放行，交给关键词规则判断
    if (onlyDigits && digits >= 15) return true;
    if (t.size() == 18) {                        // 身份证末位 X
        int d = 0;
        for (int i = 0; i < 17; i++) if (t[i] >= L'0' && t[i] <= L'9') d++;
        if (d == 17 && (t[17] == L'x' || t[17] == L'X')) return true;
    }
    // 32 位以上、整串只有字母和数字（无空格无标点）：哈希 / token 一类
    if (t.size() >= 32) {
        bool alnumOnly = true, hasA = false, hasD = false;
        for (wchar_t c : t) {
            if (c >= L'0' && c <= L'9') hasD = true;
            else if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z')) hasA = true;
            else { alnumOnly = false; break; }
        }
        if (alnumOnly && hasA && hasD) return true;
    }
    return false;
}

static void SaveClip();   // LoadClip 里的按天清理要落盘
static void LoadClip() {
    g_clipCount = 0;
    // clip.dat 现在是 DPAPI 密文；旧明文文件照常读，并标记稍后重写迁移
    std::wstring s;
    bool legacyPlain = false;
    {
        std::string raw = ReadBlobFile(DP(L"clip.dat"));
        if (!raw.empty()) {
            if ((int)raw.size() > kClipEncMagicLen && raw.compare(0, kClipEncMagicLen, kClipEncMagic) == 0) {
                std::string plain;
                if (ClipDpapiUnprotect(raw.substr(kClipEncMagicLen), plain))
                    s = ClipWideFromUtf8(plain);
                else LogEvent(L"clip: decrypt failed (other account or corrupted)");
            } else {
                legacyPlain = true;
                s = ClipWideFromUtf8(raw);      // 旧版本留下的明文文件
            }
        }
    }
    size_t p = 0;
    while (p < s.size() && g_clipCount < CLIP_MAX) {
        size_t e = s.find(L'\n', p);
        if (e == std::wstring::npos) e = s.size();
        std::wstring line = s.substr(p, e - p);
        while (!line.empty() && (line.back() == L'\r' || line.back() == L'\n')) line.pop_back();
        if (!line.empty()) g_clip[g_clipCount++] = line;
        p = e + 1;
    }
    g_clipPaused = RegGetStrInt(L"ClipPaused", 0) != 0;   // 恢复上次的暂停记录状态
    // 读旁路日期文件，行数与历史条数对得上才启用「按天过期」；对不上（旧数据）一律按今天算，不删任何东西
    int today = ClipDayKey();
    int dc = 0;
    std::wstring ds = ReadUtf8File(DP(L"clip_day.dat"));
    size_t dp = 0;
    while (dp < ds.size() && dc < CLIP_MAX) {
        size_t e = ds.find(L'\n', dp);
        if (e == std::wstring::npos) e = ds.size();
        std::wstring line = ds.substr(dp, e - dp);
        while (!line.empty() && (line.back() == L'\r' || line.back() == L'\n')) line.pop_back();
        int v = 0;
        bool ok = line.size() == 8;
        if (ok) for (wchar_t c : line) { if (c < L'0' || c > L'9') { ok = false; break; } v = v * 10 + (c - L'0'); }
        g_clipDay[dc++] = ok ? (std::to_wstring(v)) : std::to_wstring(today);
        dp = e + 1;
    }
    for (int i = dc; i < CLIP_MAX; i++) g_clipDay[i].clear();
    ClipSkipReset();
    bool purged = false;
    if (dc == g_clipCount && g_clipCount > 0) {
        long long nowDay = ClipDayNum(today);
        int i = g_clipCount - 1;                 // 从最旧一条往前扫
        while (i >= 0) {
            int ymd = _wtoi(g_clipDay[i].c_str());
            bool old = (ymd > 0) && (nowDay - ClipDayNum(ymd) > CLIP_KEEP_DAYS);
            if (old && !ClipFav(g_clip[i])) {     // 收藏的永不按天清
                for (int k = i; k < g_clipCount - 1; k++) { g_clip[k] = g_clip[k + 1]; g_clipDay[k] = g_clipDay[k + 1]; }
                g_clipCount--;
                purged = true;
            }
            i--;
        }
    }
    if (purged) { SaveClip(); LogEvent(L"clip: purge (keep " + std::to_wstring(CLIP_KEEP_DAYS) + L" days)"); }
    LoadClipImg();   // 图片索引与文字分开存，各读各的，互不迁移
    if (legacyPlain) { SaveClip(); LogEvent(L"clip: plain file migrated to dpapi"); }
}
static void SaveClip() {
    CreateDirectoryW(g_dataDir.c_str(), NULL);
    std::wstring s, d;
    int today = ClipDayKey();
    for (int i = 0; i < g_clipCount; i++) {
        s += g_clip[i]; s += L'\n';
        if (g_clipDay[i].size() == 8) d += g_clipDay[i];
        else d += std::to_wstring(today);
        d += L'\n';
    }
    // 正文改成 DPAPI 密文落盘（密文前加 "DJENC1\n" 标识，便于区分旧明文文件）
    std::string plain = ClipUtf8FromWide(s);
    std::string enc = ClipDpapiProtect(plain);
    if (!enc.empty()) WriteBlobFile(DP(L"clip.dat"), std::string(kClipEncMagic, kClipEncMagicLen) + enc);
    else WriteUtf8File(DP(L"clip.dat"), s);   // 兜底：DPAPI 不可用时不至于把历史写丢
    WriteUtf8File(DP(L"clip_day.dat"), d);        // 日期与历史一一对应，按天过期靠它
}
static void AddClip(const std::wstring& txt) {
    std::wstring t = txt;
    while (!t.empty() && (t.back() == L'\r' || t.back() == L'\n')) t.pop_back();
    for (size_t i = 0; i < t.size(); i++) if (t[i] == L'\n') t[i] = L' ';
    if (t.empty()) return;
    if (ClipLooksSensitive(t)) { LogEvent(L"clip: sensitive item skipped"); return; }   // 凭证类内容不入历史
    if (t.size() > CLIP_LINE_MAX) t = t.substr(0, CLIP_LINE_MAX);   // 单条超长截断
    for (int i = 0; i < g_clipCount; i++) if (ClipBody(g_clip[i]) == t) return;   // 去重（按正文比，收藏/非收藏同一条只留一份）
    // 修正（2026-11-10）：列表满 CLIP_MAX 条时，原写法 for (i = count-1; i >= 0 && i < CLIP_MAX-1; i--)
    // 首轮 i 就等于 CLIP_MAX-1，条件直接不成立、整条循环一句不执行 —— 新记录会直接覆盖掉
    // 上一条最新记录，历史顺序也跟着乱掉。这里改成从「能安全往后挪的最后一格」开始。
    int start = (g_clipCount < CLIP_MAX) ? (g_clipCount - 1) : (CLIP_MAX - 2);
    for (int i = start; i >= 0; i--) { g_clip[i + 1] = g_clip[i]; g_clipDay[i + 1] = g_clipDay[i]; }
    g_clip[0] = t;
    g_clipDay[0] = std::to_wstring(ClipDayKey());
    if (g_clipCount < CLIP_MAX) g_clipCount++;
    g_clipPage = 0;   // 新记录插在最前，翻页位置回到第 1 页
    SaveClip();
}

// ============================================================================
//  剪贴板图片（build29.4）
//  索引 data\clip_img.dat（制表符分隔）；原图 data\clipimg\*.png；缩略图 data\clipimg\thumb\*_96.png
//  绘制只读 96px 小图，绝不在面板里解码 4K 原图 —— 否则翻一页解八张，4GB 机器直接顶红线。
// ============================================================================
static std::wstring ClipImgDir() { return DP(L"clipimg\\"); }
static std::wstring ClipThumbDir() { return DP(L"clipimg\\thumb\\"); }
static std::wstring ClipThumbPath(const std::wstring& file) {
    std::wstring t = file;
    size_t dot = t.rfind(L".png");
    if (dot != std::wstring::npos) t = t.substr(0, dot) + L"_96.png";
    return ClipThumbDir() + t;
}
static std::wstring ClipSizeText(long long b) {
    wchar_t buf[48];
    if (b >= 1048576) swprintf(buf, 48, L"%.1fMB", b / 1048576.0);
    else if (b >= 1024) swprintf(buf, 48, L"%.0fKB", b / 1024.0);
    else swprintf(buf, 48, L"%lldB", b);
    return buf;
}
static int ClipEncoderClsid(const wchar_t* mime, CLSID* clsid) {
    UINT num = 0, size = 0;
    GetImageEncodersSize(&num, &size);
    if (!size) return -1;
    ImageCodecInfo* p = (ImageCodecInfo*)malloc(size);
    if (!p) return -1;
    GetImageEncoders(num, size, p);
    int r = -1;
    for (UINT i = 0; i < num; i++) if (!wcscmp(p[i].MimeType, mime)) { *clsid = p[i].Clsid; r = 0; break; }
    free(p);
    return r;
}
static bool ClipSavePng(Bitmap* bmp, const std::wstring& path) {
    CLSID c;
    if (ClipEncoderClsid(L"image/png", &c) != 0) return false;
    return bmp->Save(path.c_str(), &c, NULL) == Ok;
}
// CF_DIB → GDI+ 位图。24/32 位统一走手工拷贝：BI_RGB 的 32 位 alpha 常常是 0（无意义），
// 直接给 GDI+ 会让整张图变成全透明；BI_BITFIELDS（截图工具带 alpha）按 mask 逐通道取。
static Bitmap* ClipDibToBitmap(HGLOBAL hDib, int& outW, int& outH) {
    outW = outH = 0;
    if (!hDib) return NULL;
    const BYTE* base = (const BYTE*)GlobalLock(hDib);
    if (!base) return NULL;
    const BITMAPINFOHEADER* bih = (const BITMAPINFOHEADER*)base;
    int w = (int)bih->biWidth;
    int hraw = (int)bih->biHeight;
    int h = hraw < 0 ? -hraw : hraw;
    bool bottomUp = hraw > 0;
    WORD bpp = bih->biBitCount;
    if (w <= 0 || h <= 0 || (bpp != 24 && bpp != 32)) { GlobalUnlock(hDib); return NULL; }
    DWORD hdr = bih->biSize < 40 ? 40 : bih->biSize;
    DWORD maskR = 0x00FF0000, maskG = 0x0000FF00, maskB = 0x000000FF, maskA = 0;
    if (bih->biCompression == BI_BITFIELDS) {
        const DWORD* mk = (const DWORD*)(base + 40);
        maskR = mk[0]; maskG = mk[1]; maskB = mk[2];
        if (bih->biSize == 40) hdr += 12;
        if (bih->biSize >= 108) maskA = ((const BITMAPV4HEADER*)base)->bV4AlphaMask;
    }
    const BYTE* pix = base + hdr + (bpp <= 8 ? (1 << bpp) * 4 : 0);
    DWORD stride = (((DWORD)w * bpp + 31) / 32) * 4;
    bool anyAlpha = false;
    if (bpp == 32) {
        for (int y = 0; y < h && !anyAlpha; y++) {
            const BYTE* row = pix + (size_t)y * stride;
            for (int x = 0; x < w; x++) {
                DWORD v = ((const DWORD*)row)[x];
                DWORD a = maskA ? (v & maskA) : (v >> 24);
                if (a) { anyAlpha = true; break; }
            }
        }
    }
    Bitmap* bmp = new Bitmap(w, h, PixelFormat32bppARGB);
    if (!bmp) { GlobalUnlock(hDib); return NULL; }
    Rect rect(0, 0, w, h);
    BitmapData bd;
    if (bmp->LockBits(&rect, ImageLockModeWrite, PixelFormat32bppARGB, &bd) != Ok) {
        delete bmp; GlobalUnlock(hDib); return NULL;
    }
    auto chan = [](DWORD v, DWORD m) -> BYTE {
        if (!m) return 0;
        int sh = 0;
        while (!(m & 1)) { m >>= 1; ++sh; }
        return (BYTE)((v >> sh) & 0xFF);
    };
    long long dstride = bd.Stride;
    BYTE* dbase = (BYTE*)bd.Scan0;
    if (dstride < 0) { dbase += (long long)(h - 1) * dstride; dstride = -dstride; }
    for (int y = 0; y < h; y++) {
        const BYTE* srow = pix + (size_t)(bottomUp ? (h - 1 - y) : y) * stride;
        BYTE* drow = dbase + (size_t)y * (size_t)dstride;
        for (int x = 0; x < w; x++) {
            if (bpp == 24) {
                const BYTE* s = srow + x * 3;
                drow[x * 4 + 0] = s[0]; drow[x * 4 + 1] = s[1]; drow[x * 4 + 2] = s[2]; drow[x * 4 + 3] = 255;
            } else {
                DWORD v = ((const DWORD*)srow)[x];
                drow[x * 4 + 0] = chan(v, maskB);
                drow[x * 4 + 1] = chan(v, maskG);
                drow[x * 4 + 2] = chan(v, maskR);
                drow[x * 4 + 3] = anyAlpha ? (maskA ? chan(v, maskA) : (BYTE)(v >> 24)) : 255;
            }
        }
    }
    bmp->UnlockBits(&bd);
    GlobalUnlock(hDib);
    outW = w; outH = h;
    return bmp;
}
static bool ClipMakeThumb(const std::wstring& src, const std::wstring& dst) {
    Bitmap* b = Bitmap::FromFile(src.c_str());
    if (!b) return false;
    if (b->GetLastStatus() != Ok) { delete b; return false; }
    int w = (int)b->GetWidth(), h = (int)b->GetHeight();
    if (w <= 0 || h <= 0) { delete b; return false; }
    double s = (double)CLIP_THUMB / (double)(w > h ? w : h);
    if (s > 1.0) s = 1.0;
    int tw = (int)(w * s); if (tw < 1) tw = 1;
    int th = (int)(h * s); if (th < 1) th = 1;
    Bitmap tb(tw, th, PixelFormat32bppARGB);
    Graphics g(&tb);
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    g.DrawImage(b, 0, 0, tw, th);
    bool ok = ClipSavePng(&tb, dst);
    delete b;
    return ok;
}
static void ClipImgDropFiles(const ClipImgRec& r) {
    // 先销毁缓存里的缩略图对象，再去删文件：GDI+ 的 Bitmap 只要还活着就会把 PNG 句柄占住，
    // 顺序反了 DeleteFile 会静默失败，缩略图目录就会攒下一堆孤儿文件。
    auto it = g_thumbCache.find(r.file);
    if (it != g_thumbCache.end()) { delete it->second; g_thumbCache.erase(it); }
    DeleteFileW(ClipThumbPath(r.file).c_str());
    DeleteFileW((ClipImgDir() + r.file).c_str());
}
static void ClipImgFreeCache() {
    for (auto& kv : g_thumbCache) delete kv.second;
    g_thumbCache.clear();
}
static void SaveClipImg() {
    CreateDirectoryW(ClipImgDir().c_str(), NULL);
    CreateDirectoryW(ClipThumbDir().c_str(), NULL);
    std::wstring s;
    for (const auto& r : g_clipImg) {
        std::wstring src = r.src;
        for (auto& c : src) if (c == L'\t' || c == L'\r' || c == L'\n') c = L' ';
        s += (r.fav ? L"1" : L"0"); s += L'\t';
        s += (r.day.size() == 8 ? r.day : std::to_wstring(ClipDayKey())); s += L'\t';
        s += r.file; s += L'\t';
        s += std::to_wstring(r.w); s += L'\t';
        s += std::to_wstring(r.h); s += L'\t';
        s += std::to_wstring(r.bytes); s += L'\t';
        s += src; s += L'\n';
    }
    WriteUtf8File(DP(L"clip_img.dat"), s);
}
static void LoadClipImg() {
    g_clipImg.clear();
    ClipImgFreeCache();
    g_clipImgOn = RegGetStrInt(L"ClipImgOn", 1) != 0;
    g_clipTab = RegGetStrInt(L"ClipTab", 0) == 1 ? 1 : 0;       // 记住上次停在哪个页签
    int skipDay = RegGetStrInt(L"ClipImgSkipDate", 0);        // 跨天清零，和文字那边同口径
    if (skipDay != ClipDayKey()) {
        g_clipImgSkip = 0;
        RegSetStrInt(L"ClipImgSkipDate", ClipDayKey());
        RegSetStrInt(L"ClipImgSkipCnt", 0);
    } else {
        g_clipImgSkip = RegGetStrInt(L"ClipImgSkipCnt", 0);
    }
    std::wstring s = ReadUtf8File(DP(L"clip_img.dat"));
    size_t p = 0;
    while (p < s.size() && (int)g_clipImg.size() < CLIP_IMG_MAX) {
        size_t e = s.find(L'\n', p);
        if (e == std::wstring::npos) e = s.size();
        std::wstring line = s.substr(p, e - p);
        while (!line.empty() && line.back() == L'\r') line.pop_back();
        p = e + 1;
        if (line.empty()) continue;
        std::vector<std::wstring> f;
        size_t q = 0;
        while (true) {
            size_t t = line.find(L'\t', q);
            f.push_back(line.substr(q, t == std::wstring::npos ? std::wstring::npos : t - q));
            if (t == std::wstring::npos) break;
            q = t + 1;
        }
        if (f.size() < 6 || f[2].empty()) continue;
        ClipImgRec r;
        r.fav = (f[0] == L"1");
        r.day = f[1]; r.file = f[2];
        r.w = _wtoi(f[3].c_str()); r.h = _wtoi(f[4].c_str());
        r.bytes = _wtoi64(f[5].c_str());
        if (f.size() >= 7) r.src = f[6];
        if (GetFileAttributesW((ClipImgDir() + r.file).c_str()) == INVALID_FILE_ATTRIBUTES) continue;   // 图被外部删了，索引不留死引用
        g_clipImg.push_back(r);
    }
    int today = ClipDayKey();
    long long nowDay = ClipDayNum(today);
    bool purged = false;
    for (int i = (int)g_clipImg.size() - 1; i >= 0; --i) {          // 按天过期，收藏不删
        int ymd = _wtoi(g_clipImg[i].day.c_str());
        bool old = (ymd > 0) && (nowDay - ClipDayNum(ymd) > CLIP_KEEP_DAYS);
        if (old && !g_clipImg[i].fav) {
            ClipImgDropFiles(g_clipImg[i]);
            g_clipImg.erase(g_clipImg.begin() + i);
            purged = true;
        }
    }
    if (purged) { SaveClipImg(); LogEvent(L"clip: purge images (keep 3 days)"); }
    // 顺手清一次缩略图目录里的孤儿文件（旧版本删除顺序不对时留下的，不占多少空间但会一直攒）
    {
        WIN32_FIND_DATAW fd;
        HANDLE hf = FindFirstFileW((ClipThumbDir() + L"*.png").c_str(), &fd);
        if (hf != INVALID_HANDLE_VALUE) {
            do {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                std::wstring nm = fd.cFileName;
                std::wstring orig = nm;
                size_t p96 = orig.rfind(L"_96.png");
                if (p96 == std::wstring::npos) { DeleteFileW((ClipThumbDir() + nm).c_str()); continue; }
                orig = orig.substr(0, p96) + L".png";
                bool keep = false;
                for (const auto& r : g_clipImg) if (r.file == orig) { keep = true; break; }
                if (!keep) DeleteFileW((ClipThumbDir() + nm).c_str());
            } while (FindNextFileW(hf, &fd));
            FindClose(hf);
        }
    }
}
static long long ClipImgTotalBytes() {
    long long t = 0;
    for (const auto& r : g_clipImg) t += r.bytes;
    return t;
}
static void ClipImgPurge() {
    while ((int)g_clipImg.size() > CLIP_IMG_MAX) {                  // 条数上限：删最旧的未收藏
        int victim = -1;
        for (int i = (int)g_clipImg.size() - 1; i >= 0; --i) if (!g_clipImg[i].fav) { victim = i; break; }
        if (victim < 0) break;
        ClipImgDropFiles(g_clipImg[victim]);
        g_clipImg.erase(g_clipImg.begin() + victim);
    }
    while (ClipImgTotalBytes() > CLIP_IMG_TOTAL) {                  // 总占用上限
        int victim = -1;
        for (int i = (int)g_clipImg.size() - 1; i >= 0; --i) if (!g_clipImg[i].fav) { victim = i; break; }
        if (victim < 0) break;
        ClipImgDropFiles(g_clipImg[victim]);
        g_clipImg.erase(g_clipImg.begin() + victim);
    }
}
static std::wstring ClipImgNewName() {
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t b[128];
    swprintf(b, 128, L"%04d%02d%02d_%02d%02d%02d_%03d.png", st.wYear, st.wMonth, st.wDay,
             st.wHour, st.wMinute, st.wSecond, (int)(GetTickCount() % 1000));
    return b;
}
// 入库：体积/像素超限不进（跳过计数 +1，面板可见）；超限判断放在解码之前，避免白解码一张 8K 图
static bool ClipImgAddDib(HGLOBAL hDib, const std::wstring& srcName) {
    if (!hDib) return false;
    int w = 0, hh = 0, bpp = 0;
    {
        const BITMAPINFOHEADER* bih = (const BITMAPINFOHEADER*)GlobalLock(hDib);
        if (!bih) return false;
        w = (int)bih->biWidth; hh = bih->biHeight < 0 ? -bih->biHeight : bih->biHeight; bpp = bih->biBitCount;
        GlobalUnlock(hDib);
    }
    if (w <= 0 || hh <= 0) return false;
    if ((long long)w * hh > CLIP_IMG_PIX_MAX || (long long)GlobalSize(hDib) > CLIP_IMG_BYTES_MAX) {
        g_clipImgSkip++;
        RegSetStrInt(L"ClipImgSkipCnt", g_clipImgSkip);
        ClipNoteSkip(L"img-too-big");
        return false;
    }
    Bitmap* bmp = ClipDibToBitmap(hDib, w, hh);
    if (!bmp) { ClipNoteSkip(L"img-decode"); return false; }
    CreateDirectoryW(ClipImgDir().c_str(), NULL);
    CreateDirectoryW(ClipThumbDir().c_str(), NULL);
    ClipImgRec r;
    r.file = ClipImgNewName();
    r.w = w; r.h = hh;
    r.day = std::to_wstring(ClipDayKey());
    r.src = srcName;
    std::wstring path = ClipImgDir() + r.file;
    bool ok = ClipSavePng(bmp, path);
    delete bmp;
    if (!ok) { DeleteFileW(path.c_str()); ClipNoteSkip(L"img-write"); return false; }
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad))
        r.bytes = ((long long)fad.nFileSizeHigh << 32) | (long long)fad.nFileSizeLow;
    ClipMakeThumb(path, ClipThumbPath(r.file));
    for (const auto& x : g_clipImg) {                              // 同尺寸同字节数视为同一张，不重复记
        if (x.w == r.w && x.h == r.h && x.bytes == r.bytes) {
            DeleteFileW(path.c_str()); DeleteFileW(ClipThumbPath(r.file).c_str());
            return false;
        }
    }
    g_clipImg.insert(g_clipImg.begin(), r);
    ClipImgPurge();
    g_clipPage = 0;
    SaveClipImg();
    LogEvent(L"clip: image add " + std::to_wstring(r.w) + L"x" + std::to_wstring(r.h) +
             L" " + ClipSizeText(r.bytes));
    return true;
}
static bool CopyClipImage(const std::wstring& file, bool* hasAlpha = NULL) {
    if (hasAlpha) *hasAlpha = false;
    Bitmap* bmp = Bitmap::FromFile((ClipImgDir() + file).c_str());
    if (!bmp) return false;
    if (bmp->GetLastStatus() != Ok) { delete bmp; return false; }
    int w = (int)bmp->GetWidth(), h = (int)bmp->GetHeight();
    Rect rect(0, 0, w, h);
    BitmapData bd;
    if (bmp->LockBits(&rect, ImageLockModeRead, PixelFormat32bppARGB, &bd) != Ok) { delete bmp; return false; }
    // GDI+ 解出来的图常常是负 stride（自下而上）：Scan0 指向最后一行，加 (h-1)*stride 回到首行再按正 stride 走
    long long stride = bd.Stride;
    const BYTE* base = (const BYTE*)bd.Scan0;
    if (stride < 0) { base += (long long)(h - 1) * stride; stride = -stride; }
    bool alpha = false;
    for (int y = 0; y < h && !alpha; y++) {
        const BYTE* row = base + (size_t)y * (size_t)stride;
        for (int x = 0; x < w; x++) if (row[x * 4 + 3] != 255) { alpha = true; break; }
    }
    size_t stride4 = (((size_t)w * 4 + 3) / 4) * 4;
    size_t pixBytes = stride4 * (size_t)h;
    std::vector<BYTE> pix(pixBytes, 0);
    for (int y = 0; y < h; y++) {
        const BYTE* srow = base + (size_t)y * (size_t)stride;
        memcpy(&pix[(size_t)(h - 1 - y) * stride4], srow, (size_t)w * 4);   // DIB 自下而上
    }
    bmp->UnlockBits(&bd);
    delete bmp;
    HGLOBAL hdib = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + pixBytes);
    HGLOBAL h5 = NULL;
    if (!hdib) return false;
    {
        BYTE* p = (BYTE*)GlobalLock(hdib);
        BITMAPINFOHEADER* bih = (BITMAPINFOHEADER*)p;
        ZeroMemory(bih, sizeof(BITMAPINFOHEADER));
        bih->biSize = sizeof(BITMAPINFOHEADER);
        bih->biWidth = w; bih->biHeight = h; bih->biPlanes = 1; bih->biBitCount = 32;
        bih->biCompression = BI_RGB; bih->biSizeImage = (DWORD)pixBytes;
        memcpy(p + sizeof(BITMAPINFOHEADER), pix.data(), pixBytes);
        GlobalUnlock(hdib);
    }
    if (alpha) {                                     // 带透明的另设 DIBV5，目标程序不支持 alpha 时也不会变黑边
        h5 = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPV5HEADER) + pixBytes);
        if (h5) {
            BYTE* q = (BYTE*)GlobalLock(h5);
            BITMAPV5HEADER* v5 = (BITMAPV5HEADER*)q;
            ZeroMemory(v5, sizeof(BITMAPV5HEADER));
            v5->bV5Size = sizeof(BITMAPV5HEADER);
            v5->bV5Width = w; v5->bV5Height = h; v5->bV5Planes = 1; v5->bV5BitCount = 32;
            v5->bV5Compression = BI_BITFIELDS; v5->bV5SizeImage = (DWORD)pixBytes;
            v5->bV5RedMask = 0x00FF0000; v5->bV5GreenMask = 0x0000FF00;
            v5->bV5BlueMask = 0x000000FF; v5->bV5AlphaMask = 0xFF000000;
            v5->bV5CSType = LCS_WINDOWS_COLOR_SPACE; v5->bV5Intent = LCS_GM_IMAGES;
            memcpy(q + sizeof(BITMAPV5HEADER), pix.data(), pixBytes);
            GlobalUnlock(h5);
        }
    }
    bool okSet = false;
    for (int tryN = 0; tryN < 5; tryN++) {
        if (OpenClipboard(NULL)) {
            EmptyClipboard();
            bool ok1 = SetClipboardData(CF_DIB, hdib) != NULL;
            if (ok1) hdib = NULL;
            if (h5 && SetClipboardData(CF_DIBV5, h5)) h5 = NULL;
            DWORD e1 = ok1 ? 0 : GetLastError();
            CloseClipboard();
            okSet = ok1;
            LogEvent(L"clip:img copy " + file + L" " + std::to_wstring(w) + L"x" + std::to_wstring(h) +
                     (alpha ? L" alpha" : L" opaque") + (ok1 ? L" ok" : L" fail err=" + std::to_wstring(e1)));
            break;
        }
        Sleep(20);
    }
    if (okSet) g_clipSelfUntil = GetTickCount() + 400;   // 自己刚写进去的那次更新不要再记一遍
    if (!okSet) LogEvent(L"clip:img copy open clipboard failed");
    if (hdib) GlobalFree(hdib);
    if (h5) GlobalFree(h5);
    if (hasAlpha) *hasAlpha = alpha;
    return okSet;
}
static std::wstring ClipImgRowLabel(int idx) {
    if (idx < 0 || idx >= (int)g_clipImg.size()) return L"";
    const ClipImgRec& r = g_clipImg[idx];
    std::wstring s;
    if (r.fav) s += L"★ ";
    if (idx == g_clipImgCopiedRow && (GetTickCount() - g_clipImgCopiedTick) < 2500) s += L"✓ 已复制 · ";
    s += L"图片 " + std::to_wstring(r.w) + L"×" + std::to_wstring(r.h) + L" · " + ClipSizeText(r.bytes);
    if (!r.src.empty()) {
        std::wstring src = r.src;
        if (src.size() > 12) src = src.substr(0, 12) + L"…";
        s += L" · " + src;
    }
    return s;
}
static int ClipImgVisCount() { return (int)g_clipImg.size(); }
static int ClipImgVisAt(int k) {                       // 收藏置顶，同类保持原顺序
    if (k < 0) return -1;
    for (int fav = 1; fav >= 0; fav--)
        for (int i = 0; i < (int)g_clipImg.size(); i++) {
            if ((g_clipImg[i].fav ? 1 : 0) != fav) continue;
            if (k == 0) return i;
            k--;
        }
    return -1;
}
static int ClipImgPageCount() {
    int n = (int)g_clipImg.size();
    int p = (n + IDC_CLIP_ROWMAX - 1) / IDC_CLIP_ROWMAX;
    return p < 1 ? 1 : p;
}
static void ClipPasteToPrevImage(const std::wstring& file) {
    if (!CopyClipImage(file)) { ShowBubble(L"复制图片失败，剪贴板可能被占用", 100); return; }
    HWND tgt = g_clipPrevWnd;
    if (!tgt || !IsWindow(tgt)) { ShowBubble(L"没有可粘贴的上一个窗口，图片已复制", 120); return; }
    SetForegroundWindow(tgt);
    Sleep(160);
    keybd_event(VK_CONTROL, 0, 0, 0);
    keybd_event(L'V', 0, 0, 0);
    keybd_event(L'V', 0, KEYEVENTF_KEYUP, 0);
    keybd_event(VK_CONTROL, 0, 0, 0);
    keybd_event(VK_CONTROL, 0, KEYEVENTF_KEYUP, 0);
    ShowBubble(L"已把图片粘贴到上一个窗口", 90);
}
static void ClipImgClearAll() {
    for (const auto& r : g_clipImg) ClipImgDropFiles(r);
    g_clipImg.clear();
    ClipImgFreeCache();
    g_clipImgSel = -1; g_clipImgCopiedRow = -1;
    SaveClipImg();
}
static void ClipSetImgOn(bool on) {
    g_clipImgOn = on;
    RegSetStrInt(L"ClipImgOn", on ? 1 : 0);
}
static bool CopyClipText(const std::wstring& t) {   // 把指定历史写回系统剪贴板（不新增历史）
    // 剪贴板常被别的程序短暂占用，OpenClipboard 失败时重试几次，避免“点了没反应”
    for (int tryN = 0; tryN < 5; tryN++) {
        if (OpenClipboard(NULL)) {
            EmptyClipboard();
            size_t len = t.size();
            HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, (len + 1) * sizeof(wchar_t));
            if (!hg) { CloseClipboard(); return false; }
            wchar_t* dst = (wchar_t*)GlobalLock(hg);
            if (!dst) { GlobalUnlock(hg); GlobalFree(hg); CloseClipboard(); return false; }
            memcpy(dst, t.c_str(), (len + 1) * sizeof(wchar_t));
            GlobalUnlock(hg);
            // SetClipboardData 失败时所有权仍在本进程，必须自己释放，否则每次复制泄漏一块
            bool ok = SetClipboardData(CF_UNICODETEXT, hg) != NULL;
            if (!ok) GlobalFree(hg);
            CloseClipboard();
            return ok;
        }
        Sleep(20);
    }
    return false;
}
// 从剪贴板取文本（邮箱输入框的 Ctrl+V 用）
static std::wstring ClipGetText() {
    std::wstring t;
    for (int tryN = 0; tryN < 5; tryN++) {
        if (OpenClipboard(NULL)) {
            if (IsClipboardFormatAvailable(CF_UNICODETEXT)) {
                HANDLE h = GetClipboardData(CF_UNICODETEXT);
                wchar_t* p = h ? (wchar_t*)GlobalLock(h) : NULL;
                if (p) { t = p; GlobalUnlock(h); }
            }
            CloseClipboard();
            break;
        }
        Sleep(20);
    }
    return t;
}
// 复制 + 把焦点还给打开面板前的窗口并投一次 Ctrl+V
static void ClipPasteToPrev(const std::wstring& text) {
    if (!CopyClipText(text)) { ShowBubble(L"剪贴板被占用，粘贴失败", 90); return; }
    HWND tgt = g_clipPrevWnd;
    if (!tgt || !IsWindow(tgt)) { ShowBubble(L"没有可粘贴的上一个窗口，已只复制", 120); return; }
    SetForegroundWindow(tgt);
    Sleep(160);                       // 等目标窗口真正拿到焦点，否则 Ctrl+V 会打到别处
    keybd_event(VK_CONTROL, 0, 0, 0);
    keybd_event(L'V', 0, 0, 0);
    keybd_event(L'V', 0, KEYEVENTF_KEYUP, 0);
    keybd_event(VK_CONTROL, 0, KEYEVENTF_KEYUP, 0);
    ShowBubble(L"已粘贴到上一个窗口", 90);
}
// 把一条历史压成一根小条上的单行显示文本（换行/制表压成空格，超长省略）
static std::wstring ClipRowLabel(int i) {
    if (i < 0 || i >= g_clipCount) return L"";
    std::wstring t = ClipBody(g_clip[i]);
    for (auto& c : t) if (c == L'\r' || c == L'\n' || c == L'\t') c = L' ';
    size_t b = t.find_first_not_of(L' ');
    size_t e = t.find_last_not_of(L' ');
    t = (b == std::wstring::npos) ? std::wstring(L"(空白内容)") : t.substr(b, e - b + 1);
    if (t.size() > 38) t = t.substr(0, 38) + L"…";
    std::wstring tag;
    if (ClipFav(g_clip[i])) tag = L"★ ";        // 收藏标记（并置顶显示）
    if (i == g_clipCopiedRow && (GetTickCount() - g_clipCopiedTick) < 2500) tag += L"✓ 已复制 · ";
    return tag + t;
}
static DWORD g_clipSeqSeen = 0;   // 剪贴板序列号，防消息被合并时漏记
static int   g_clipRetry = 0;     // 读失败时置位，定时器会再补一次
static int   g_clipRetryN = 0;    // 连续重试次数上限，避免剪贴板长期为空时死循环
static void PollClipboard() {   // 读取剪贴板并加入历史（供 WM_CLIPBOARDUPDATE 调用）
    TracePhase(PH_CLIP);
    // 只有真正处理完，才把序列号记为已消费；读失败/读到空则挂起重试，
    // 否则 OpenClipboard 抢不到或碰上 EmptyClipboard→SetClipboardData 的中间态就会静默漏记。
    auto consume = []() { g_clipSeqSeen = GetClipboardSequenceNumber(); g_clipRetry = 0; g_clipRetryN = 0; };
    auto retry = []() {
        if (++g_clipRetryN > 60) { g_clipSeqSeen = GetClipboardSequenceNumber(); g_clipRetryN = 0; g_clipRetry = 0; }
        else g_clipRetry = 1;
    };
    if (g_clipPaused) { consume(); return; }                             // 用户手动暂停
    if (g_clipSelfUntil && GetTickCount() < g_clipSelfUntil) { consume(); return; }   // 面板自己刚写进去的，别再记一遍
    // 先看来源进程。密码管理器/远程桌面贴进来的东西，连格式标记都不用等，直接不记。
    std::wstring owner = ClipOwnerProc();
    if (ClipProcBlacklisted(owner)) { consume(); ClipNoteSkip(L"proc=" + owner); return; }
    // 尊重密码管理器等程序自己贴的「别记录我」标记：
    //   ExcludeClipboardContentFromMonitorProcessing  → 完全不入库
    //   CanIncludeInClipboardHistory = 0             → 同样不入库
    if (IsClipboardFormatAvailable(RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing"))) {
        consume();
        ClipNoteSkip(L"exclude-format");
        return;
    }
    // 格式判定顺序按任务说明 2.3 落地
    //   黑名单/排除标记（上面已过） → CF_DIB 且图片开关开 → 图片分支（同批文本丢弃）
    //   → CF_DIB 但开关关 → 退回文本分支 → 都没有 → 不入库
    bool hasDib = IsClipboardFormatAvailable(CF_DIB) != FALSE;
    bool hasText = IsClipboardFormatAvailable(CF_UNICODETEXT) != FALSE;
    if (!hasDib && !hasText) { consume(); return; }
    if (!OpenClipboard(NULL)) { retry(); return; }
    UINT fmtHist = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
    if (fmtHist && IsClipboardFormatAvailable(fmtHist)) {
        HANDLE hh = GetClipboardData(fmtHist);
        DWORD allow = 1;
        if (hh) { DWORD* pd = (DWORD*)GlobalLock(hh); if (pd) { allow = *pd; GlobalUnlock(hh); } }
        if (allow == 0) { CloseClipboard(); consume(); ClipNoteSkip(L"history-off"); return; }
    }
    if (hasDib && g_clipImgOn) {
        // Word/浏览器里「复制一张图」常常同时给 CF_DIB + CF_UNICODETEXT，按文档只留图，文本这一批丢弃
        HGLOBAL hd = (HGLOBAL)GetClipboardData(CF_DIB);
        HGLOBAL copy = NULL;
        if (hd) {
            SIZE_T sz = GlobalSize(hd);
            if (sz > 0 && (long long)sz <= CLIP_IMG_BYTES_MAX) {
                copy = GlobalAlloc(GMEM_MOVEABLE, sz);
                if (copy) {
                    const void* sp = GlobalLock(hd);
                    void* dp = GlobalLock(copy);
                    bool okc = (sp && dp);
                    if (okc) memcpy(dp, sp, sz);
                    if (dp) GlobalUnlock(copy);
                    if (sp) GlobalUnlock(hd);
                    if (!okc) { GlobalFree(copy); copy = NULL; }
                }
            } else if (sz > 0) {                       // 超过 12MB 的 DIB 连拷贝都不做，直接记一次「跳过」
                g_clipImgSkip++;
                RegSetStrInt(L"ClipImgSkipCnt", g_clipImgSkip);
                ClipNoteSkip(L"img-too-big");
            }
        }
        CloseClipboard();
        if (copy) {
            bool added = ClipImgAddDib(copy, owner);
            GlobalFree(copy);
            if (added && g_clipWnd && IsWindow(g_clipWnd)) RenderGlassSheet(g_clipWnd);
        }
        consume();
        return;
    }
    if (!hasText) { CloseClipboard(); consume(); return; }
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    std::wstring txt;
    if (h) {
        wchar_t* p = (wchar_t*)GlobalLock(h);
        if (p) { txt = p; GlobalUnlock(h); }
        else { CloseClipboard(); retry(); return; }
    }
    CloseClipboard();
    if (txt.empty()) { retry(); return; }   // 空文本中间态不算处理完，交给定时器再读
    if (ClipLooksSensitive(txt)) {   // 统一走一套判定，命中就提示一句、不入历史
        consume();
        ClipNoteSkip(L"sensitive");
        ShowBubble(L"这条像密码或密钥，我没往历史里存喵", 120);
        return;
    }
    AddClip(txt);
    consume();
}
static void CheckAnniv() {
    if (g_annivItems.empty()) return;
    SYSTEMTIME st; GetLocalTime(&st);
    int ymd = st.wYear * 10000 + st.wMonth * 100 + st.wDay;
    if (g_lastAnnivCheck == ymd) return;      // 今天已检查过，防重复
    g_lastAnnivCheck = ymd;
    int today = st.wMonth * 100 + st.wDay;
    struct tm tt = {};                        // 明天日期
    tt.tm_year = st.wYear - 1900; tt.tm_mon = st.wMonth - 1; tt.tm_mday = st.wDay + 1; tt.tm_isdst = -1;
    time_t tt2 = mktime(&tt); struct tm* r = localtime(&tt2);
    int tomorrow = (r->tm_mon + 1) * 100 + r->tm_mday;
    for (auto& l : g_annivItems) {
        size_t bar = l.find(L'|'); if (bar == std::wstring::npos) continue;
        std::wstring name = l.substr(0, bar);
        std::wstring mmdd = l.substr(bar + 1);
        int v = 0; bool ok = mmdd.size() == 4;
        if (ok) for (wchar_t c : mmdd) { if (c < L'0' || c > L'9') { ok = false; break; } v = v * 10 + (c - L'0'); }
        if (!ok || v == 0) continue;
        if (v == today)      { wchar_t bb[120]; swprintf(bb,120,L"今天是%ls喵！", name.c_str()); ShowBubble(bb, 260); PlayMeow(true); }
        else if (v == tomorrow) { wchar_t bb[120]; swprintf(bb,120,L"明天是%ls喵～", name.c_str()); ShowBubble(bb, 260); PlayMeow(true); }
    }
}

// 坐下动画当前应显示的帧
static Bitmap* SitFrame(int a) {
    if (a <= 0) return g_walk[g_frame];
    if (a == 1) return g_squat[0];
    if (a == 2) return g_squat[1];
    if (a == 3) return g_squat[2];
    return (g_blink > 0) ? g_idle1 : g_idle0;
}

// ============================================================
//  3.2 抚摸反应（build29.3）
//  判定：鼠标在猫身上滑动累计位移 ≥ PET_STROKE_PX 记一次抚摸；连续 3 次（间隔 ≤ PET_COMBO_MS）进呼噜态。
//  区域按窗口内相对坐标分三段：头 / 背 / 尾（猫身占窗口 0.29~0.71 × 0.38~0.95）。
//  原则：只做"短暂覆盖 + 暂停移动"，不写 g_mode、不动好感度，右键坐下/投喂等既有状态机保持原样。
// ============================================================
static const int PET_STROKE_PX = 55;       // 一次抚摸所需累计位移（约等于一趟来回划）
static const int PET_COMBO_MS  = 3000;     // 两次抚摸间隔超过 3 秒就重新计数
static const int PET_HOLD_MS   = 1300;     // 单次反应的表现时长
static const int PURR_HOLD_MS  = 10000;    // 呼噜态时长（10 秒后回待机）

// 鼠标落在哪个抚摸段（客户区坐标）；-1 = 不在猫身上
static int PetRegionAt(int cx, int cy) {
    int sz = (int)g_animSize;
    if (sz <= 0) return -1;
    double fx = (double)cx / sz, fy = (double)cy / sz;
    if (fx < 0.30 || fx > 0.72) return -1;
    if (fy < 0.36) return -1;
    if (fy <= 0.60) return 0;      // 头
    if (fy <= 0.78) return 1;      // 背
    if (fy <= 0.96) return 2;      // 尾 / 臀
    return -1;
}

static bool PetHoldActive() { return g_purrOn || g_petUntil > GetTickCount64(); }

static void EnterPurr(int holdMs = PURR_HOLD_MS, const wchar_t* why = L"连摸三次") {
    ULONGLONG now = GetTickCount64();
    g_purrOn = true; g_purrUntil = now + (ULONGLONG)holdMs; g_purrLastPlay = 0;
    g_petUntil = 0; g_petJitUntil = 0; g_petCount = 0;
    PlayPurr();
    ShowBubble(L"呼噜呼噜呼噜……", 260);
    LogEvent(std::wstring(L"抚摸：") + why + L"进入呼噜态（10 秒后回待机）");
    BootMark(L"pet_purr_on");
}

static void PetStroke(int r) {
    ULONGLONG now = GetTickCount64();
    if (g_purrOn) { g_purrUntil = now + PURR_HOLD_MS; return; }   // 呼噜中继续摸只续时，不重复表现
    // 80 点解锁「呼噜撒娇」——摸一下背就直接整段呼噜
    if (r == 1 && AffUnlockCount() >= 4) { EnterPurr(PURR_HOLD_MS, L"好感度 80 解锁摸背"); if (g_hwnd) Redraw(g_hwnd); return; }
    if (g_petLastStroke && now - g_petLastStroke > (ULONGLONG)PET_COMBO_MS) g_petCount = 0;
    g_petLastStroke = now;
    if (++g_petCount >= 3) { EnterPurr(); if (g_hwnd) Redraw(g_hwnd); return; }
    g_petRegion = r;
    g_petUntil = now + PET_HOLD_MS;
    g_petJitUntil = (r == 2) ? now + PET_HOLD_MS : 0;   // 尾巴段额外左右甩两下
    if (r == 1) PlayPurr(); else PlayMeow();            // 背=呼噜，头/尾=喵（都不加好感度）
    ShowBubble(r == 0 ? L"摸摸头，舒服～" : r == 1 ? L"顺着背摸，呼噜…" : L"尾巴别揪啦喵！", 90);
    if (g_hwnd) Redraw(g_hwnd);
}

// WM_MOUSEMOVE 调用：只用"屏幕鼠标真实位移"累计，避免猫自己走动时窗口从鼠标底下滑过去被误判成抚摸
static void PetTrackMouse(int cx, int cy) {
    int r = PetRegionAt(cx, cy);
    if (r < 0) { g_petLastScr.x = -99999; g_petStrokeAcc = 0; return; }
    POINT sp; if (!GetCursorPos(&sp)) return;
    double dsx = sp.x - g_petLastScr.x, dsy = sp.y - g_petLastScr.y;
    bool first = (g_petLastScr.x == -99999);
    g_petLastScr = sp;
    if (first) { g_petStrokeAcc = 0; return; }
    double ds = sqrt(dsx * dsx + dsy * dsy);
    if (ds <= 0.5 || ds > 45) return;       // 没动 / 一帧跳太远（瞬移或窗口重布局）都不算
    if (g_purrOn) { g_purrUntil = GetTickCount64() + PURR_HOLD_MS; return; }
    g_petStrokeAcc += ds;
    if (g_petStrokeAcc >= (double)PET_STROKE_PX) { g_petStrokeAcc = 0; PetStroke(r); }
}

// ============================================================
//  3.3 拖拽物理感（build29.3）
//  松手按拖动速度给初速度 → 重力下落 → 落地压扁回弹 → 水平摩擦停下；
//  松手位置距左右边缘 40px 内改为「挂边」静止悬挂，点一下脱离。
//  钳制仍沿用原有 SPI_GETWORKAREA（与既有贴边吸附/多屏钳制保持同一条口径）。
// ============================================================
static void PhysBegin(double vx, double vy) {
    g_physOn = true; g_physLastT = 0; g_velX = vx; g_velY = vy; g_squashT = 0;
}

// 落地压扁量 0~1，用于绘制时横向撑开、纵向压扁
static double SquashAmount() {
    if (g_squashT <= 0) return 0.0;
    double t = (double)(SQUASH_FRAMES - g_squashT) / (double)SQUASH_FRAMES;
    return sin(3.14159 * t) * 0.42;
}

// 每帧物理推进；返回 true = 这一帧由物理接管，状态机别动
static bool PhysTick(HWND hwnd) {
    if (g_squashT > 0) g_squashT--;
    if (!g_physOn) {
        // 落地压扁回弹期间继续重绘、继续冻结状态机，否则压扁效果一帧都看不到
        if (g_squashT > 0) { if (hwnd) Redraw(hwnd); return true; }
        return false;
    }
    if (g_behavior == Behavior::TASKBAR_ONLY) { g_physOn = false; return false; }   // 任务栏模式强制贴底，物理不接管
    ULONGLONG nowT = GetTickCount64();
    double dt = g_physLastT ? (double)(nowT - g_physLastT) / 1000.0 : 0.03;
    if (dt > 0.12) dt = 0.12;                    // 卡顿/锁屏回来不要一步跨太远
    g_physLastT = nowT;
    g_velY += PHYS_GRAVITY * dt;
    g_x += g_velX * dt;
    g_y += g_velY * dt;
    g_velX *= PHYS_AIR_DRAG;

    RECT wa; SystemParametersInfo(SPI_GETWORKAREA, 0, &wa, 0);
    int sz = (int)g_animSize;
    if (sz <= 0) sz = g_curSize;
    if (g_x < wa.left)         { g_x = (double)wa.left;       g_velX = fabs(g_velX) * PHYS_WALL_BNC; }
    if (g_x + sz > wa.right)   { g_x = (double)wa.right - sz; g_velX = -fabs(g_velX) * PHYS_WALL_BNC; }
    if (g_y < wa.top)          { g_y = (double)wa.top;        g_velY = fabs(g_velY) * 0.25; }
    if (g_y + sz >= wa.bottom) {                 // 落地
        g_y = (double)wa.bottom - sz;
        if (g_velY > 0) {
            if (g_squashT <= 0) g_squashT = SQUASH_FRAMES;      // 只有"真落下"才压扁，贴着地横甩不反复抖
            g_velY = 0;
            g_velX *= 0.55;
        }
        g_velX *= PHYS_FLOOR_K;
        if (fabs(g_velX) < PHYS_FLOOR_STOP) { g_velX = 0; g_physOn = false; }
    }
    if (hwnd) Redraw(hwnd);
    return true;
}


// ---------- 气泡 ----------
static void AddRoundedRect(GraphicsPath& p, float x, float y, float w, float h, float r) {
    float d = r * 2.0f;
    p.AddArc(x, y, d, d, 180, 90);
    p.AddArc(x + w - d, y, d, d, 270, 90);
    p.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    p.AddArc(x, y + h - d, d, d, 90, 90);
    p.CloseFigure();
}
// 气泡排版一律走"实测字形宽度"，不再用字数×字号估算。
// 估算值（汉字算 1、半角算 0.55）对 Microsoft YaHei Bold 偏窄，长句折行后单行实际更宽，
// 表现为文字顶出气泡边框。这里用 Graphics::MeasureString 量真实包围盒，框宽永远是量出来的。
// 单段文字的实测宽度（不做任何折行）
static float MeasureRunW(Graphics& g, Font& f, const std::wstring& s) {
    if (s.empty()) return 0.0f;
    RectF box;
    if (g.MeasureString(s.c_str(), (int)s.size(), &f, RectF(0, 0, 1e6f, 1e6f), NULL, &box) != Ok) return 0.0f;
    return box.Width;
}

// 自己按字宽断行：每行都用真实测量，绝不把折行交给 DrawString，
// 避免 MeasureString 与 DrawString 的折行口径不一致导致文字冲出边框。
static void WrapBubbleText(Graphics& g, Font& f, const std::wstring& s, float maxW,
                           std::vector<std::wstring>& out) {
    out.clear();
    std::wstring cur;
    for (size_t i = 0; i < s.size(); ++i) {
        wchar_t ch = s[i];
        if (ch == L'\n') { out.push_back(cur); cur.clear(); continue; }
        if (cur.empty()) { cur.push_back(ch); continue; }
        std::wstring next = cur; next.push_back(ch);
        if (MeasureRunW(g, f, next) > maxW) {
            // 中文避头标点：不把 ，。！？、；：）」』 这类字符丢到行首
            bool head = (ch == L'，' || ch == L'。' || ch == L'！' || ch == L'？' || ch == L'、' ||
                         ch == L'；' || ch == L'：' || ch == L'）' || ch == L'」' || ch == L'』' ||
                         ch == L',' || ch == L'.' || ch == L'!' || ch == L'?');
            if (!head) {
                // 原来是纯按字宽硬断，「番茄钟结束，休息一下吧！」被断成
                // 「番茄钟结束，休息一 / 下吧！」，把「一下」拆到两行，读着像断句断了。
                // 现在先在当前行里回看最近的标点：句读处断行比硬切字自然得多；
                // 只有那个标点落在行尾一半以前（断出来第一行太短）才退回硬断。
                size_t cut = std::wstring::npos;
                for (size_t k = cur.size(); k > 0; --k) {
                    wchar_t c2 = cur[k - 1];
                    if (c2 == L'，' || c2 == L'。' || c2 == L'！' || c2 == L'？' || c2 == L'、' ||
                        c2 == L'；' || c2 == L'：' || c2 == L',' || c2 == L'.' || c2 == L'!' || c2 == L'?') {
                        cut = k;
                        break;
                    }
                }
                // 数字/英文连续段不劈开（「好感度 50」原来被断成「好感度 5 / 0」）。
                // 若正好切在字母数字中间，把这一整段移到下一行；只有整段占了大半行才迁就硬断。
                bool chAlnum = (ch < 128 && iswalnum((wint_t)ch)) != 0;
                size_t runCut = std::wstring::npos;
                if (chAlnum) {
                    size_t k = cur.size();
                    while (k > 0 && cur[k - 1] < 128 && iswalnum((wint_t)cur[k - 1])) --k;
                    if (k > 0 && k < cur.size() && k >= cur.size() / 3) runCut = k;
                }
                if (runCut != std::wstring::npos && (cut == std::wstring::npos || runCut > cut)) {
                    std::wstring head2 = cur.substr(0, runCut);
                    while (!head2.empty() && (head2.back() == L' ' || head2.back() == L'　')) head2.pop_back();
                    out.push_back(head2);
                    cur = cur.substr(runCut);
                } else if (cut != std::wstring::npos && cut >= cur.size() / 2 && cut >= 2 && cut < cur.size()) {
                    out.push_back(cur.substr(0, cut));
                    cur = cur.substr(cut);
                } else {
                    out.push_back(cur);
                    cur.clear();
                }
            }
            cur.push_back(ch);
        } else {
            cur = next;
        }
    }
    if (!cur.empty()) out.push_back(cur);
}

// 排版：先定字号（过高就逐档缩字号），再定框宽框高，同时把断好的行交回去逐行绘制。
static void LayoutBubbleBox(Graphics& g, const wchar_t* txt, float size,
                            float fsInit, float maxWRatio, float minWRatio,
                            float& fsOut, float& bwOut, float& bhOut,
                            float& padXOut, float& padYOut,
                            std::vector<std::wstring>& linesOut, float& lineHOut) {
    fsOut = fsInit;
    padXOut = size * 0.042f;
    padYOut = size * 0.035f;
    const float maxW = size * maxWRatio;
    const float minW = size * minWRatio;
    const float maxH = size * 0.40f;          // 气泡总高上限（宠物尺寸的 40%）
    const float minFs = size * 0.062f;
    std::wstring text(txt ? txt : L"");

    // 高度硬上限。原来只靠"字号逐步缩小"来压高度，字号触底后行数就不再收敛，
    // 长文气泡会高过整只猫、尾巴被画到窗口外、末行被窗口下沿切掉。这里直接把"最多几行"
    // 算出来，超出的行丢掉并在末行补省略号，保证气泡永远不高过 maxH。
    auto clampLines = [&](std::vector<std::wstring>& lines, Font& font, float innerW, float lineH) {
        float innerMaxH = maxH - padYOut * 2.0f;
        if (innerMaxH < lineH) innerMaxH = lineH;
        int maxLines = (int)(innerMaxH / lineH);
        if (maxLines < 1) maxLines = 1;
        if ((int)lines.size() <= maxLines) return;
        lines.resize((size_t)maxLines);
        std::wstring& last = lines.back();
        std::wstring cand = last + L"…";
        while (!last.empty() && MeasureRunW(g, font, cand) > innerW) {
            last.erase(last.size() - 1);
            cand = last + L"…";
        }
        last = cand;
    };

    for (int iter = 0; iter < 12; ++iter) {
        Font font(L"Microsoft YaHei UI", fsOut, FontStyleBold, UnitPixel);
        lineHOut = font.GetHeight(&g);
        float innerW = maxW - padXOut * 2.0f;
        std::vector<std::wstring> lines;
        WrapBubbleText(g, font, text, innerW, lines);
        if (fsOut <= minFs) { fsOut = minFs; clampLines(lines, font, innerW, lineHOut); }
        float maxLineW = 0.0f;
        for (size_t i = 0; i < lines.size(); ++i) {
            float ww = MeasureRunW(g, font, lines[i]);
            if (ww > maxLineW) maxLineW = ww;
        }
        float totalH = lineHOut * (float)lines.size();
        if (totalH <= maxH || fsOut <= minFs) {
            if (fsOut < minFs) fsOut = minFs;
            linesOut = lines;
            bwOut = maxLineW + padXOut * 2.0f + fsOut * 0.60f;   // 余量从 0.30 提到 0.60，避免 GDI+ 实测与绘制的小偏差把行尾字切掉
            if (bwOut > maxW) bwOut = maxW;
            if (bwOut < minW) bwOut = minW;
            bhOut = totalH + padYOut * 2.0f;
            if (bhOut < size * 0.16f) bhOut = size * 0.16f;
            return;
        }
        fsOut *= 0.90f;
    }
    // 兜底：按最小字号再排一次，同样按高度上限截断（原实现此时只写死 bw=maxW/bh=maxH，
    // 行内容留着不给，下游会退回"整段交给 DrawString"的旧路径）
    {
        fsOut = minFs;
        Font font(L"Microsoft YaHei UI", fsOut, FontStyleBold, UnitPixel);
        lineHOut = font.GetHeight(&g);
        float innerW = maxW - padXOut * 2.0f;
        std::vector<std::wstring> lines;
        WrapBubbleText(g, font, text, innerW, lines);
        clampLines(lines, font, innerW, lineHOut);
        float maxLineW = 0.0f;
        for (size_t i = 0; i < lines.size(); ++i) {
            float ww = MeasureRunW(g, font, lines[i]);
            if (ww > maxLineW) maxLineW = ww;
        }
        linesOut = lines;
        bwOut = maxLineW + padXOut * 2.0f + fsOut * 0.30f;
        if (bwOut > maxW) bwOut = maxW;
        if (bwOut < minW) bwOut = minW;
        bhOut = lineHOut * (float)lines.size() + padYOut * 2.0f;
        if (bhOut < size * 0.16f) bhOut = size * 0.16f;
    }
}

static void DrawBubble(Graphics& g, int size) {
    const wchar_t* txt = L"喵~";
    float fsize = size * 0.20f;
    float bw = size * 0.66f, bh = size * 0.30f, bx = size * 0.05f, by = size * 0.03f;
    float padX = 0.0f, padY = 0.0f;   // 通用气泡才有内边距，其它分支保持原居中口径
    float lineH = 0.0f;
    std::vector<std::wstring> lines;
    if (g_feedHintT > 0) { txt = L"先开启投喂回收站"; LayoutBubbleBox(g, txt, (float)size, size * 0.11f, 0.96f, 0.55f, fsize, bw, bh, padX, padY, lines, lineH); }
    else if (g_feedT > 0) {   // 吃饭气泡也走自断行定框，原来 38 号字塞进 125 宽的框里必然折出边框
        txt = L"好吃～喵！";
        LayoutBubbleBox(g, txt, (float)size, size * 0.17f, 0.96f, 0.55f, fsize, bw, bh, padX, padY, lines, lineH);
    }
    else if (g_bubbleT > 0) {   // 通用提醒气泡——先按真实字宽断行，再按行数定框
        txt = g_bubbleText.c_str();
        LayoutBubbleBox(g, txt, (float)size, size * 0.085f, 0.96f, 0.42f, fsize, bw, bh, padX, padY, lines, lineH);
    }
    if (padX > 0.0f) {
        bx = (size - bw) * 0.5f;  by = size * 0.02f;
    }
    SolidBrush white(Color(235,255,255,255));
    int penW = (size / 60 < 2) ? 2 : (size / 60);
    Pen orange(Color(255,230,140,60), (REAL)penW);
    GraphicsPath path;
    AddRoundedRect(path, bx, by, bw, bh, bh * 0.5f);
    g.FillPath(&white, &path);
    g.DrawPath(&orange, &path);
    PointF tail[3];
    tail[0] = PointF(bx + bw*0.35f, by + bh);
    tail[1] = PointF(bx + bw*0.42f, by + bh + bh*0.45f);
    tail[2] = PointF(bx + bw*0.55f, by + bh);
    g.DrawLines(&orange, tail, 3);
    Font font(L"Microsoft YaHei UI", fsize, FontStyleBold, UnitPixel);
    SolidBrush textC(Color(255,120,60,20));
    StringFormat sf;
    sf.SetAlignment(StringAlignmentCenter);
    sf.SetLineAlignment(StringAlignmentCenter);
    // 断行已由 WrapBubbleText 做完，这里必须禁掉 DrawString 自己的折行，
    // 否则它会按自己的口径把行尾最后一个字挤到第二行，再被文本区裁剪掉（「好吃～喵！」丢「！」）
    sf.SetFormatFlags(StringFormatFlagsNoWrap);
    if (padX > 0.0f && !lines.empty()) {
        // 逐行绘制：每行宽度都已实测且不超过框内宽，绝不会再折出框外
        float inner = bw - padX * 2.0f;
        float y = by + padY;
        // 再给文本区加一道裁剪，即使测量与绘制有偏差也画不到框外
        // 裁剪边界放宽到圆角内的整片区域（左右各留 padX*0.5），
        //          否则 GDI+ 实测比绘制窄几像素时，行尾的字会被整块切掉（「好吃～喵！ 」丢「！」）
        float clipX = bx + padX * 0.5f;
        float clipW = bw - padX;
        g.SetClip(RectF(clipX, by + padY * 0.5f, clipW, lineH * (float)lines.size() + padY));
        for (size_t i = 0; i < lines.size(); ++i) {
            RectF r(bx + padX, y, inner, lineH);
            g.DrawString(lines[i].c_str(), (int)lines[i].size(), &font, r, &sf, &textC);
            y += lineH;
        }
        g.ResetClip();
    } else {
        // 兜底分支（喵~ 这类极短文案）同样夹一道裁剪，杜绝任何一次测量偏差画到框外
        g.SetClip(RectF(bx, by, bw, bh));
        RectF rc(bx, by + (bh - fsize*1.4f)/2, bw, bh);
        g.DrawString(txt, -1, &font, rc, &sf, &textC);
        g.ResetClip();
    }
}

// ---------- 重绘 ----------
// 预缩放帧缓存：同一张源帧 + 同一尺寸 + 同一朝向，缩放结果只算一次。
// 走路时每 3 帧才换一次图，命中率极高；每帧只剩一次 1:1 位图拷贝。
static Bitmap* s_scaleCache = NULL;      // 提到文件作用域，换皮肤时能整体作废
static ULONG_PTR s_scaleKey = 0;
static int s_scaleSize = 0;
static bool s_scaleMirror = false;
static void ResetScaledFrameCache() {
    if (s_scaleCache) { delete s_scaleCache; s_scaleCache = NULL; }
    s_scaleKey = 0; s_scaleSize = 0; s_scaleMirror = false;
}
static Bitmap* ScaledFrame(Bitmap* src, int size, bool mirror) {
    ULONG_PTR key = (ULONG_PTR)src;
    if (s_scaleCache && s_scaleKey == key && s_scaleSize == size && s_scaleMirror == mirror) return s_scaleCache;
    if (s_scaleCache) { delete s_scaleCache; s_scaleCache = NULL; }
    Bitmap* cache = (s_scaleCache = new Bitmap(size, size, PixelFormat32bppPARGB));
    {
        Graphics g2(cache);
        g2.Clear(Color(0, 0, 0, 0));
        g2.SetInterpolationMode(InterpolationModeHighQualityBicubic);   // 只在换帧/改尺寸时做一次，质量用好点
        if (mirror) { g2.TranslateTransform((float)size, 0.0f); g2.ScaleTransform(-1.0f, 1.0f); }
        g2.DrawImage(src, RectF(0, 0, (float)size, (float)size), 0, 0,
                     (float)src->GetWidth(), (float)src->GetHeight(), UnitPixel);
    }
    s_scaleKey = key; s_scaleSize = size; s_scaleMirror = mirror;
    return cache;
}

// 标签条左侧图标改用大橘浏览器专用图标（猫头 + 地球），惰性加载一次
static Bitmap* BrowserIconBmp() {
    if (g_brIcon) return g_brIcon;
    HICON hi = LoadIconW(g_hInst, MAKEINTRESOURCE(IDI_BROWSERICON));
    if (!hi) return NULL;
    g_brIcon = Bitmap::FromHICON(hi);
    return g_brIcon;
}

static void Redraw(HWND hwnd) {    TracePhase(PH_REDRAW);
    int size = (int)g_animSize;
    static Bitmap* buffer = NULL;                 // 复用画布，避免每帧 new/delete
    static int bufferSize = 0;
    if (!buffer || bufferSize != size) {
        delete buffer;
        buffer = new Bitmap(size, size, PixelFormat32bppPARGB);
        bufferSize = size;
    }
    {
        Graphics g(buffer);
        g.Clear(Color(0,0,0,0));
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.SetSmoothingMode(SmoothingModeAntiAlias);

        bool mirror = false;
        Bitmap* src;
        if (g_mode == Mode::WALK) {
            if (g_faceUserT > 0) { src = g_happy; mirror = false; }
            else                 { src = g_walk[g_frame]; mirror = (g_dir < 0); }
        } else if (g_mode == Mode::IDLE) {
            src = SitFrame(g_sitAnim);
            if (g_sitAnim < 4) mirror = (g_dir < 0);
        } else { src = g_happy; }

        // （3.2 / 3.3）：拖拽悬挂 / 挂边 / 惯性下落 / 抚摸反应都只覆盖画面，不改 g_mode
        ULONGLONG petNow = GetTickCount64();
        int jx = 0;
        if (g_dragging && g_dragMoved && g_pet2)      { src = g_pet2; mirror = false; }
        else if ((g_hangOn || g_physOn) && g_pet2)    { src = g_pet2; mirror = false; }
        else if (g_purrOn && g_pet1)                  { src = g_pet1; mirror = false; }
        else if (g_petUntil > petNow) {
            if (g_petRegion == 0 && g_pet0)      { src = g_pet0;  mirror = false; }
            else if (g_petRegion == 1 && g_pet1) { src = g_pet1;  mirror = false; }
            else if (g_petRegion == 2 && g_happy){ src = g_happy; mirror = false; }   // 尾巴：扭头帧 + 左右甩
        }
        if (g_petJitUntil > petNow) jx = (int)(3.0 * sin((double)(g_petJitUntil - petNow) * 0.06));

        // 关键性能点：源帧 512×512，实际只显示 ~200px。缩放结果由 ScaledFrame 缓存，
        // 每帧只剩一次 1:1 位图拷贝；只有投喂（要气泡 + 轻微起伏）才走实时缩放那条路。
        // ---- 动画重做（走路循环 / 待机呼吸眨眼 / 动作切换过渡）----
        ULONGLONG animNow = GetTickCount64();
        static int s_lastMode = -1;
        static ULONGLONG s_modeTick = 0;
        if ((int)g_mode != s_lastMode) { s_lastMode = (int)g_mode; s_modeTick = animNow; }
        static int s_nextBlink = 0, s_blinkUntil = 0;
        double tsec = (double)(animNow % 60000ULL) / 1000.0;
        int bob = 0;
        int rockX = 0;                 // 走路时的左右轻摇
        float effH = (float)size;
        bool realScale = false;        // 只有眨眼那段走实时缩放，其余保持缓存 1:1 拷贝
        int fadeA = 255;               // 切动作 220ms 淡入，避免坐/走/睡硬切
        {
            ULONGLONG el = animNow - s_modeTick;
            if (el < 220) fadeA = (int)(40 + (215 * el) / 220);
        }
        // ---- 朝向跟随鼠标（待机时按鼠标在左/右侧翻面 + 轻微倾身）----
        int leanX = 0, leanY = 0;
        static bool s_faceLeft = false;
        static ULONGLONG s_faceFlipTick = 0;
        {
            POINT cp; RECT wr;
            if (GetCursorPos(&cp) && GetWindowRect(hwnd, &wr)) {
                int cx = (wr.left + wr.right) / 2, cy = (wr.top + wr.bottom) / 2;
                int dx = cp.x - cx, dy = cp.y - cy;
                int cap = size / 60 > 0 ? size / 60 : 1;              // 180px 时约 ±3px
                leanX = dx / 260; if (leanX > cap) leanX = cap; if (leanX < -cap) leanX = -cap;
                leanY = dy / 400; if (leanY > 2) leanY = 2; if (leanY < -2) leanY = -2;
                // 回滞 + 400ms 冷却：只在鼠标离中线超过一个身位时翻面，避免临界点抖动
                if (g_mode == Mode::IDLE && !g_dragging && animNow - s_faceFlipTick > 400) {
                    if (dx < -size)      { s_faceLeft = true;  s_faceFlipTick = animNow; }
                    else if (dx > size)  { s_faceLeft = false; s_faceFlipTick = animNow; }
                }
            }
        }
        if (g_mode == Mode::IDLE && !g_dragging) mirror = s_faceLeft;
        if (g_mode == Mode::WALK) {
            bob   = (int)(1.8 * sin(tsec * 8.2));      // 步伐起伏，随走路节拍
            rockX = (int)(1.2 * sin(tsec * 4.1));      // 半个节拍的身体轻摇
        }
        if (g_mode == Mode::IDLE && g_sitAnim >= 4) bob = g_bob;
        if (g_mode == Mode::IDLE && !g_dragging) {
            bob += (int)(1.6 * sin(tsec * 2.2));                     // 慢呼吸，约 3 秒一轮
            int nowMs = (int)(animNow % 100000ULL);
            if (s_nextBlink == 0) s_nextBlink = nowMs + 3500 + (int)(rand() % 3000);
            if (nowMs >= s_nextBlink) { s_blinkUntil = nowMs + 110; s_nextBlink = nowMs + 3500 + (int)(rand() % 3000); }
            if (nowMs < s_blinkUntil) { effH = (float)size * 0.86f; realScale = true; }   // 眨眼：纵向压扁一瞬，底边不动
        }
        if (g_mode == Mode::HAPPY && g_feedT > 0) {
            bob = (int)(2.5 * sin(g_feedT * 0.9));                      // 轻微咀嚼浮动，不再大幅跳
            effH = (float)size * (1.0f + 0.025f * (REAL)sin(g_feedT * 0.7));   // 轻微身体起伏
            if (mirror) { g.TranslateTransform((float)size, 0.0f); g.ScaleTransform(-1.0f, 1.0f); }
            RectF dest((float)(leanX + 0.0), (float)(bob + leanY) + (size - effH) / 2.0f, (float)size, effH);
            g.DrawImage(src, dest, 0, 0, (float)src->GetWidth(), (float)src->GetHeight(), UnitPixel);
        } else if (SquashAmount() > 0.02) {                             // 3.3：落地压扁回弹（横向撑开、纵向压扁，底边对齐地面）
            double sq = SquashAmount();
            double w = (double)size * (1.0 + 0.42 * sq);
            double h = (double)size * (1.0 - 0.62 * sq);
            RectF dest((float)((size - w) / 2.0) + leanX, (float)(size - h) + leanY, (float)w, (float)h);
            g.DrawImage(src, dest, 0, 0, (float)src->GetWidth(), (float)src->GetHeight(), UnitPixel);
        } else if (realScale) {                                        // 眨眼压扁，底边贴地
            if (mirror) { g.TranslateTransform((float)size, 0.0f); g.ScaleTransform(-1.0f, 1.0f); }
            RectF dest((float)leanX, (float)(size - effH + bob + leanY), (float)size, effH);
            g.DrawImage(src, dest, 0, 0, (float)src->GetWidth(), (float)src->GetHeight(), UnitPixel);
            if (mirror) g.ResetTransform();
        } else {
            Bitmap* sc = ScaledFrame(src, size, mirror);                // 镜像与缩放都在缓存里，绘制按 1:1 走
            Rect dst(jx + rockX + leanX, bob + leanY, size, size);
            if (fadeA < 254) {                                         // 动作切换淡入
                ImageAttributes ia;
                ColorMatrix cm = {};            // 修复：RGB 对角线必须置 1，只设 alpha 会把整只猫乘成黑色
                cm.m[0][0] = 1.0f;
                cm.m[1][1] = 1.0f;
                cm.m[2][2] = 1.0f;
                cm.m[3][3] = (float)fadeA / 255.0f;
                ia.SetColorMatrix(&cm, ColorMatrixFlagsDefault, ColorAdjustTypeBitmap);
                g.DrawImage(sc, dst, 0, 0, size, size, UnitPixel, &ia);
            } else {
                g.DrawImage(sc, dst, 0, 0, size, size, UnitPixel);
            }
        }
        if (g_mode == Mode::HAPPY || g_bubbleT > 0) DrawBubble(g, size);   // 普通提醒气泡也不再被心情态挡掉
    }
    // 可见性自检。长跑到 4~5 小时出现过"窗口在动、但每帧全透明"（猫隐形且鼠标穿透），
    // 说明画面被画空了而不是编排停了。这里每隔若干帧抽样 alpha，连续多帧全 0 就重建画布自愈，
    // 并把 size/mode/maxAlpha 打进 boot.log 便于事后定位。
    static int hbTick = 0, hbZeroRun = 0;
    int maxA = 255;
    if (++hbTick % 32 == 0) {
        BitmapData bd;
        Rect rc(0, 0, size, size);
        if (buffer->LockBits(&rc, ImageLockModeRead, PixelFormat32bppPARGB, &bd) == Ok) {
            maxA = 0;
            BYTE* base = (BYTE*)bd.Scan0;
            for (int yy = 0; yy < size; yy += (size / 8 > 0 ? size / 8 : 1)) {
                BYTE* row = base + (size_t)yy * bd.Stride;
                for (int xx = 3; xx < size * 4; xx += 4 * (size / 8 > 0 ? size / 8 : 1)) {
                    int a = *(int*)(row + xx) >> 24;      // PARGB：高 8 位是 alpha
                    if (a > maxA) maxA = a;
                }
            }
            buffer->UnlockBits(&bd);
            if (maxA <= 0) {
                if (++hbZeroRun >= 6) {                        // 约 6 次抽样（≈6 秒）全空 → 重建画布
                    wchar_t hb[128];
                    swprintf(hb, 128, L"hb_heal size=%d mode=%d tick=%d", size, (int)g_mode, hbTick);
                    BootMark(hb);
                    delete buffer; buffer = NULL; bufferSize = 0;
                    hbZeroRun = 0;
                    Redraw(hwnd);                       // 立即用新画布重画这一帧
                    return;
                }
            } else {
                hbZeroRun = 0;
            }
            if (hbTick % 8192 == 0) {                      // 约 4 分钟打一次心跳，避免日志膨胀
                wchar_t hb[128];
                swprintf(hb, 128, L"hb size=%d mode=%d frame=%d maxA=%d", size, (int)g_mode, g_frame, maxA);
                BootMark(hb);
            }
        }
    }
    // 主窗被面板 SW_HIDE 后，若收尾分支没跑到，猫会一直隐形（用户视角就是"桌宠凭空消失"）。
    // 这里每 256 帧（约 4 秒）检查一次可见性，隐藏态就投一条消息回消息循环，由 WndProc 判面板是否已清空再决定恢复。
    static int visTick = 0;
    if (++visTick % 256 == 0 && !IsWindowVisible(hwnd)) PostMessageW(hwnd, WM_APP_VISHEAL, 0, 0);
    HBITMAP hbmp = NULL;
    buffer->GetHBITMAP(Color(0,0,0,0), &hbmp);
    // UpdateLayeredWindow 的 pptDst/pSize 已经负责移动与改大小，原来多调一次 MoveWindow 是纯浪费
    HDC memdc = CreateCompatibleDC(NULL);
    HBITMAP old = (HBITMAP)SelectObject(memdc, hbmp);
    SIZE ws = { size, size };
    POINT spt = { 0, 0 }, dpt = { (int)g_x, (int)g_y };
    BLENDFUNCTION bf;
    bf.BlendOp = AC_SRC_OVER; bf.BlendFlags = 0; bf.SourceConstantAlpha = 255; bf.AlphaFormat = AC_SRC_ALPHA;
    UpdateLayeredWindow(hwnd, memdc, &dpt, &ws, memdc, &spt, 0, &bf, ULW_ALPHA);
    SelectObject(memdc, old);
    DeleteDC(memdc);
    DeleteObject(hbmp);
}

// ---------- 随机行为 ----------
static void TickRandom(HWND hwnd) {
    if (g_dragging) return;
    if (g_mode == Mode::HAPPY) {
        if (g_feedHintT > 0) --g_feedHintT;
        if (g_feedT > 0) --g_feedT;
        if (--g_happyT <= 0) {
            g_mode = g_userStopped ? Mode::IDLE : Mode::WALK;
            if (g_homeReopenAfterFeed) { g_homeReopenAfterFeed = false; CreateHomeSheet(); }   // 吃完自动回到面板
        }
        return;
    }
    if (g_mode == Mode::WALK) {
        if (--g_randT <= 0) {
            if (rand() % 100 < 42) {
                g_mode = Mode::IDLE; g_sitAnim = 0; g_sitTick = 0;
                g_sitT = 35 + rand() % 70;
            } else g_randT = 30 + rand() % 180;
        }
    } else if (g_mode == Mode::IDLE) {
        if (!g_userStopped && --g_sitT <= 0) {   // 用户主动停过后不再自动走动
            if (rand() % 100 < 78) { g_mode = Mode::WALK; g_randT = 20 + rand() % 160; }
            else g_sitT = 40 + rand() % 50;
        }
    }
}

// ---------- 每帧逻辑 ----------
static void MoveToRecycleBin(const std::wstring& path);   // 前向声明（定义在后）
// 工作区缓存：主循环 30ms 一帧，每帧都调 SPI_GETWORKAREA 纯属浪费，1 秒刷一次足够
static RECT WorkAreaCached() {
    static RECT wa = {0, 0, 0, 0};
    static ULONGLONG lastMs = 0;
    ULONGLONG now = GetTickCount64();
    if (!lastMs || now - lastMs >= 1000) { SystemParametersInfo(SPI_GETWORKAREA, 0, &wa, 0); lastMs = now; }
    return wa;
}
static void OnTick(HWND hwnd) {
    TracePhase(PH_TICK);
    if (g_bubbleT > 0) g_bubbleT--;      // 提醒气泡倒计时（独立于模式）
    // 节日祝福延迟显示（避开启动问候气泡）
    if (g_festivalDelay > 0 && --g_festivalDelay == 0 && !g_festivalMsg.empty()) {
        ShowBubble(g_festivalMsg, 220);
        g_festivalMsg.clear();
    }
    // 随机心情气泡：约每 2~4 分钟概率冒一句（任意状态）
    if (--g_moodT <= 0) {
        g_moodT = 4000 + (rand() % 4000);
        if ((rand() % 100) < 25) {
            const wchar_t* msgs[] = { L"想你了喵", L"今天也要开心喵", L"摸摸头喵～", L"喝水时间到喵" };
            const wchar_t* msg = msgs[rand() % 4];
            // 好感度解锁的台词混进来（20/60/100 三档）
            int u = AffUnlockCount();
            const wchar_t* extra[3]; int en = 0;
            if (u >= 1) extra[en++] = L"你有好好吃饭吗喵";
            if (u >= 3) extra[en++] = L"别太累了，我陪着你喵";
            if (u >= 5) extra[en++] = L"又回头看你一眼喵";
            if (en > 0 && (rand() % 100) < 45) msg = extra[rand() % en];
            ShowBubble(msg, 150);
        }
    }
    RECT wa = WorkAreaCached();
    // 大小平滑过渡
    g_animSize += (g_sizeTarget - g_animSize) * 0.12;
    if (fabs(g_sizeTarget - g_animSize) < 0.8) g_animSize = (double)g_sizeTarget;
    int size = (int)g_animSize;
    if (g_feedMove) {
        if (++g_feedTimeout > 660) {                 // 约20秒未走到目标：取消投喂，恢复自由
            g_feedMove = false; g_feedTimeout = 0;
            g_feedPath.clear();
            g_mode = g_userStopped ? Mode::IDLE : Mode::WALK;
            Redraw(hwnd);
            return;
        }
        double targetCx = g_feedTx - size / 2.0;
        double targetCy = g_feedTy - size / 2.0;
        double dx = targetCx - g_x, dy = targetCy - g_y;
        double dist = sqrt(dx * dx + dy * dy);
        if (dist < 14) {
            g_feedMove = false; g_feedTimeout = 0;
            g_feedT = 240; g_feedHintT = 0; g_mode = Mode::HAPPY; g_happyT = 250;   // 吃动画约7秒，明显可见
            if (!g_feedPath.empty()) { std::wstring p = g_feedPath; g_feedPath.clear(); PlayMeow(); MoveToRecycleBin(p); FeedGained(); }
        } else {
            double step = g_speed * 2.4;
            g_x += (dx / dist) * step;
            g_y += (dy / dist) * step;
            g_dir = (dx < 0) ? -1 : 1;
            if (++g_frameT >= 3) { g_frameT = 0; g_frame = (g_frame + 1) % 4; }
            g_mode = Mode::WALK;
        }
        int sz = (int)g_animSize;
        if (g_x < wa.left) g_x = (double)wa.left;
        if (g_x + sz > wa.right) g_x = (double)wa.right - sz;
        if (g_y < wa.top) g_y = (double)wa.top;
        if (g_y + sz > wa.bottom) g_y = (double)wa.bottom - sz;
        Redraw(hwnd);
        return;
    }
    // 呼噜态计时与循环播放；抚摸/呼噜期间冻结走动与待机计时，
    // 但后面的资源采样、任务栏吸附、工作区钳制照常跑（只停"编排"，不停"看护"）。
    ULONGLONG petNow2 = GetTickCount64();
    if (g_purrOn) {
        if (petNow2 >= g_purrUntil) {
            g_purrOn = false; g_petCount = 0;
            ShowBubble(L"呼噜完啦，想再摸就再来喵", 140);
            LogEvent(L"抚摸：呼噜态结束，回到待机");
            BootMark(L"pet_purr_off");
        } else if (petNow2 - g_purrLastPlay > 2400) {
            PlayPurr();                                   // 2.4 秒一段循环，铺满整个呼噜态
        }
    }
    bool petHold = PetHoldActive();
    bool physBusy = PhysTick(hwnd);                                 // 3.3：惯性下落 / 落地回弹接管这一帧
    if (g_hangOn) physBusy = true;                                  // 挂边悬挂期间不走状态机

    if (!petHold && !physBusy) TickRandom(hwnd);

    if (g_mode == Mode::WALK && !g_dragging && !petHold && !physBusy) {
        if (++g_frameT >= 3) { g_frameT = 0; g_frame = (g_frame + 1) % 4; }
        g_x += g_dir * g_speed;
        if (g_behavior == Behavior::FREE_RANDOM) {
            if (--g_dirYT <= 0) { g_dirYT = 40 + (rand() % 120); g_dirY = (rand() % 3) - 1; }
            g_y += g_dirY * g_speed * 0.7;
        }
        if (g_x <= wa.left)         { g_x = (double)wa.left; g_dir = 1; }
        if (g_x + size >= wa.right) { g_x = (double)wa.right - size; g_dir = -1; }
        if (g_behavior == Behavior::FREE_RANDOM) {
            if (g_y <= wa.top)          { g_y = (double)wa.top; g_dirY = 1; }
            if (g_y + size >= wa.bottom){ g_y = (double)wa.bottom - size; g_dirY = -1; }
        }
        if (g_faceUserT > 0) g_faceUserT--;
        // 自动猫叫：行走途中随机喵一声（默认开，可在"大橘的家"关闭）
        if (g_autoMeow) {
            if (--g_autoMeowT <= 0) {
                PlayMeow(true);
                int f = GetFeedCount();
                int base = 420 - f * 4;                       // 好感度越高，喵得越勤（最少约 6 秒）
                if (base < 200) base = 200;
                g_autoMeowT = base + (rand() % 640);
            }
        }
    } else if (g_mode == Mode::IDLE && !petHold && !physBusy) {
        if (g_sitAnim < 4) {
            if (++g_sitTick >= 4) { g_sitTick = 0; g_sitAnim++; }
        } else {
            g_bobT++; g_bob = (int)(2.5 * sin(g_bobT * 0.15));
            if (g_blink > 0) g_blink--;
            else if (--g_blinkCD <= 0) { g_blink = 3; g_blinkCD = 60 + (rand() % 80); }
            if (!g_userStopped) {                    // 用户没主动停下时才可能自动再走
                if (--g_sitT <= 0) {
                    if (rand() % 100 < 78) { g_mode = Mode::WALK; g_randT = 20 + rand() % 160; }
                    else g_sitT = 40 + rand() % 50;
                }
            }
        }
    }

    if (g_behavior == Behavior::TASKBAR_ONLY && g_moveToTaskbar) {
        double target = (double)(wa.bottom - size);
        g_y += (target - g_y) * 0.12;
        if (fabs(target - g_y) < 1.0) { g_y = target; g_moveToTaskbar = false; }
        if (g_mode != Mode::WALK) g_mode = Mode::WALK;
    }
    if (g_behavior == Behavior::TASKBAR_ONLY) g_y = (double)(wa.bottom - size);
    else {
        if (g_y < wa.top) g_y = (double)wa.top;
        if (g_y + size > wa.bottom) g_y = (double)wa.bottom - size;
    }
    if (g_x < wa.left) g_x = (double)wa.left;
    if (g_x + size > wa.right) g_x = (double)wa.right - size;

    // 后台采样任务：旧版每 1 秒跑一次 SampleAll（内含 WMI 温度查询），这是"卡"的主因；
    // 温度/网速/内存/CPU 变化很慢，10 秒一次完全够用，把 WMI 开销摊薄 10 倍。
    if (!g_crashRecallShown && !g_crashRecall.empty() && g_bubbleT <= 0 && GetTickCount64() - g_appStartTick > 2000) {
        ShowBubble(g_crashRecall, 600); g_crashRecallShown = true;   // 等问候/天气气泡让位后再播崩点自愈提示
    }
    // 上次自动更新失败（.bat 里替换和回滚都没成）：启动后说一声，别让用户以为「点了没反应」。
    {
        static bool updFailChecked = false;
        if (!updFailChecked && GetTickCount64() - g_appStartTick > 3000) {
            updFailChecked = true;
            std::wstring mk = DP(L"update\\apply_fail.txt");
            if (GetFileAttributesW(mk.c_str()) != INVALID_FILE_ATTRIBUTES) {
                DeleteFileW(mk.c_str());
                LogEvent(L"update: 上次替换失败、已回滚旧版（apply_fail.txt）");
                ShowBubble(L"上次更新没换成，已经退回旧版本；可以再点一次检查更新重试", 400);
            }
        }
    }
    // 崩溃守护连续 3 层停手后留下的标记：让用户知道「不是坏了，是不再自己爬起来了」。
    {
        static bool guardStopChecked = false;
        if (!guardStopChecked && GetTickCount64() - g_appStartTick > 3200) {
            guardStopChecked = true;
            std::wstring gsp = DP(L"update\\guard_stop.txt");
            if (GetFileAttributesW(gsp.c_str()) != INVALID_FILE_ATTRIBUTES) {
                std::wstring when = UpdStateRead(gsp);
                DeleteFileW(gsp.c_str());
                while (!when.empty() && (when.back() == L'\r' || when.back() == L'\n' || when.back() == L' ')) when.pop_back();
                LogEvent(L"guard: 上次连续崩溃达上限已停止重启" + (when.empty() ? std::wstring() : (L"（" + when + L"）")));
                ShowBubble(L"上次连续崩了 3 次，自动重启已经停手；你手动打开我就回来了", 500);
            }
        }
    }
    // 上一轮是「更新装好后的第一次启动」：读走 pending_ver.txt，说一句升到哪个版本了。
    // 用独立的一次性开关，避免和上面 apply_fail 的检查互相影响。
    {
        static bool updPendingChecked = false;
        if (!updPendingChecked && GetTickCount64() - g_appStartTick > 3500) {
            updPendingChecked = true;
            std::wstring pv = DP(L"update\\pending_ver.txt");
            if (GetFileAttributesW(pv.c_str()) != INVALID_FILE_ATTRIBUTES) {
                std::wstring txt = UpdStateRead(pv);
                DeleteFileW(pv.c_str());
                size_t bar = txt.find(L'|');
                std::wstring nm = (bar == std::wstring::npos) ? txt : txt.substr(0, bar);
                std::wstring sq = (bar == std::wstring::npos) ? std::wstring() : txt.substr(bar + 1);
                while (!sq.empty() && (sq.back() == L'\r' || sq.back() == L'\n' || sq.back() == L' ')) sq.pop_back();
                if (nm.empty()) nm = kAppVerStr;
                LogEvent(L"update: 已更新到 " + nm + L" " + sq);
                std::wstring msg = L"已经更新到 " + nm + (sq.empty() ? std::wstring() : (L"（" + sq + L"）"));
                ShowBubble(msg + L"，数据都在喵", 500);
            }
        }
    }
    if (g_crashHits > 0 && !g_crashHitsCleared && GetTickCount64() - g_appStartTick > 300000) {
        g_crashHitsCleared = true; g_crashHits = 0; CrashSetInt(L"Hits", 0);   // 本次活了 5 分钟，清计数
    }
    // 下载进度：后台线程只动一个整数，界面每秒读一次换成气泡文字，不跨线程碰窗口对象
    if (g_updDlBusy && g_updPct > 0 && g_updPct < 100) {
        ShowBubble(std::wstring(L"正在下载新版本 ") + std::to_wstring((int)g_updPct) + L"%", 2);
    }
    if (++g_resTick >= 330) {
        const int kSampleSec = 10;            // 本块每 10 秒跑一次，下面所有计数都按"秒"增减，语义不变
        g_resTick = 0;
        SampleAll();
        CheckCdiskWarn();
        // 自身资源曲线已移到 TIMER_MEM（30 秒独立定时器），不再借这段 10 秒采样块
        // CPU 高温告警（冷却 2 分钟）
        if (g_cpuTempC >= 85 && g_warnCpuT <= 0) {
            g_warnCpuT = 120;
            ShowBubble(L"太热了喵！CPU 温度 85°C+，快清清灰", 200); PlayMeow(true);
        } else if (g_warnCpuT > 0) g_warnCpuT -= kSampleSec;
        // 内存占用告警（冷却 2 分钟）：build19 带上真实数字，别再只喊"关几个程序吧"
        // 面板里可关掉这条气泡（g_memWarnOn），降速保护不受影响
        if (g_memPct >= 90 && g_warnMemT <= 0 && g_memWarnOn) {
            g_warnMemT = 120;
            MEMORYSTATUSEX mst; mst.dwLength = sizeof(mst);
            wchar_t mbuf[128];
            if (GlobalMemoryStatusEx(&mst))
                swprintf(mbuf, 128, L"内存 %.0f%% 了喵，只剩 %.1fGB，关几个大程序吧",
                         g_memPct, (double)mst.ullAvailPhys / (1024.0 * 1024.0 * 1024.0));
            else
                swprintf(mbuf, 128, L"内存 %.0f%% 了喵，关几个大程序吧", g_memPct);
            ShowBubble(mbuf, 200); PlayMeow(true);
        } else if (g_warnMemT > 0) g_warnMemT -= kSampleSec;
        // 低电量提醒：每 60 秒检查，低于 20% 提示（冷却 10 分钟）
        if ((g_battCheckT -= kSampleSec) <= 0) {
            g_battCheckT = 60;
            SYSTEM_POWER_STATUS sp;
            if (GetSystemPowerStatus(&sp) && sp.ACLineStatus == 0 &&
                sp.BatteryLifePercent > 0 && sp.BatteryLifePercent < 20 && g_battWarnT <= 0) {
                g_battWarnT = 600;
                ShowBubble(L"电量不足 20% 喵，快接电源！", 200); PlayMeow(true);
            }
        }
        if (g_battWarnT > 0) g_battWarnT -= kSampleSec;
        // 先算「人不在」判定——空闲满 10 分钟就当人不在，久坐/喝水先攒着不喊
        g_idleMinute = UserIdleMinutes();
        if ((g_idleMinute >= 10) != g_away) {
            g_away = (g_idleMinute >= 10);
            if (!g_away && (g_missedSit || g_missedWater)) {   // 回来了：攒下的一次补掉
                std::wstring msg = L"你回来啦喵";
                if (g_missedSit && g_missedWater) msg += L"——刚才该起身活动、也该喝水了";
                else if (g_missedSit)             msg += L"——刚才坐太久啦，起来动一动";
                else                              msg += L"——刚才该喝水啦";
                ShowBubbleImportant(msg, 240, L"大橘提醒");
                PlayMeowPattern(g_missedSit ? MEOW_SIT : MEOW_WATER);
                TodayStatReset();
                if (g_missedSit) g_todaySitCnt++;
                if (g_missedWater) g_todayWaterCnt++;
                SaveSummaryStat();
                LogEvent(L"补提醒：人回来后补上了攒下的久坐/喝水提醒");
                g_missedSit = g_missedWater = false;
            }
        }
        // 久坐提醒：开启时每 50 分钟提醒一次起身活动
        // 休眠/锁屏期间不计时（g_sessionLocked），避免醒来第一次 tick 就误提醒
        if (g_sitRemind && !g_sessionLocked) {
            if ((g_sitRemindT += kSampleSec) >= 3000) {
                g_sitRemindT = 0;
                if (g_away) g_missedSit = true;          // 人不在：先攒着，回来补，不喵不计数
                else {
                    TodayStatReset(); g_todaySitCnt++; SaveSummaryStat();   // 计入今日小结
                    ShowBubbleImportant(L"坐太久啦，起来活动一下喵", 220, L"大橘提醒"); PlayMeowPattern(MEOW_SIT);
                }
            }
        }
        // 喝水提醒：开启时每 90 分钟提醒一次喝水
        if (g_waterRemind && !g_sessionLocked) {
            if ((g_waterRemindT += kSampleSec) >= 5400) {
                g_waterRemindT = 0;
                if (g_away) g_missedWater = true;
                else {
                    TodayStatReset(); g_todayWaterCnt++; SaveSummaryStat();  // 计入今日小结
                    ShowBubbleImportant(L"该喝水啦喵～", 220, L"大橘提醒"); PlayMeowPattern(MEOW_WATER);
                }
            }
        }
        CheckAnniv();                // 生日/纪念日：每日检查今天/明天
        if (g_resWnd && IsWindow(g_resWnd)) RenderGlassSheet(g_resWnd);
        // 气泡天气取失败后 60 秒自动再试一次（只靠手动刷新/整点播报太被动）
        if (g_wthFailAt && GetTickCount64() - g_wthFailAt > 60000) { g_wthFailAt = 0; StartWeatherFetch(); }
        // 天气刷新：小条开着每 30 分钟自动拉一次；小条关掉但面板还开着时也要刷，
        // 否则面板会一直停在打开那一刻的数据（原来这里只看小条，WeatherBar=0 时面板永不自动更新）。
        bool wthVisible = (g_weatherBarOn && g_weatherBar && IsWindow(g_weatherBar)) ||
                          (g_weatherWnd && IsWindow(g_weatherWnd));
        if (wthVisible) {
            unsigned long long now = GetTickCount64();
            if (now - g_barLast > 1800000ULL) StartWeatherBar();
        }
    }
    CheckTomato();                 // 番茄钟结束检查
    ClipPauseTick();               // 「暂停 30 分钟」到期自动恢复
    CheckHourlyWeather(hwnd);      // 每小时整点天气播报
    // 空闲降帧：猫坐着不动、没气泡、没尺寸过渡时，隔一帧再画（30ms→60ms）。
    // 走路/吃饭/缩放时仍是 30ms，肉眼无差别，静止守桌时的 CPU 直接砍掉一半。
    static int idleSkip = 0;
    bool quiet = (g_mode == Mode::IDLE) && g_sitAnim >= 4 && g_bubbleT <= 0 && g_feedT <= 0
                 && fabs(g_animSize - (double)g_sizeTarget) < 0.8;
    if (quiet) { if (++idleSkip & 1) return; }
    else idleSkip = 0;
    Redraw(hwnd);
}

// 闹钟星期掩码位序：bit0=周一 … bit6=周日（面板「一」到「日」是连号 IDC_AL_MON..SUN，
// 位序 0..6 就是这么来的）。而 SYSTEMTIME.wDayOfWeek 是 0=周日、1=周一…
// 原来两边直接对位，勾「一二三四五」实际在「日一二三四」响，差一天；默认掩码 0x3E 也是
// 按旧位序写的，面板因此显示「二~六」打勾。统一走下面这个换算。
static int AlarmDayBit(int wDayOfWeek) { return (wDayOfWeek == 0) ? 6 : wDayOfWeek - 1; }
static void SaveAlarmState();   // 前置声明（定义在面板一节）
// ---------- 闹钟 ----------
static void CheckAlarm(HWND hwnd) {
    if (!g_alarm.enabled) return;
    SYSTEMTIME st; GetLocalTime(&st);
    int date = st.wYear * 10000 + st.wMonth * 100 + st.wDay;
    // 去重键 = (日期, 时分)：原来把两者拼成一个 int，20261110*10000+1946 已经超过 int 上限会溢出；
    // 拆成两个 int 存，既不会溢出，也能区分「同一天改了闹钟时刻」。
    int hhmm = g_alarm.hour * 100 + g_alarm.minute;
    // 错过补提醒见 CheckAlarmCatchUp()（只在启动延后段调一次，
    // 放这里会被 30ms 主定时器反复调，用户新设一个过去时刻的闹钟会立刻被误判成"补响"）
    if (st.wHour != g_alarm.hour || st.wMinute != g_alarm.minute) return;
    bool already = (g_alarm.lastDate == date && g_alarm.lastKey == hhmm);
    bool fire = false;
    if (g_alarm.mode == 0) fire = !already;
    else if (g_alarm.mode == 1) fire = (g_alarm.weekmask & (1 << AlarmDayBit(st.wDayOfWeek))) != 0;
    else if (g_alarm.mode == 2) { bool wd = (st.wDayOfWeek>=1 && st.wDayOfWeek<=5); fire = (wd == g_alarm.workday); }
    // 修正（2026-11-10）：CheckAlarm 由 30ms 主定时器反复调用，「每周 / 工作日」两种模式
    // 原来没有按自然日去重 —— 到点那一分钟里会连续响几十次（喵声和开心表情刷屏）。
    // 统一用 (lastDate,lastKey) 兜住：同一天同一时刻只响一次。
    if (fire && already) fire = false;
    if (fire) {
        g_alarm.lastKey = hhmm; g_alarm.lastDate = date;
        // mode 0 面板文案是「今日（仅今天响一次）」，但原来响完只写去重键、enabled 一直是 true，
        // 第二天同一时刻 already 变假又响一次 —— 一次性闹钟实际成了每天响。响完就自己关掉。
        if (g_alarm.mode == 0) g_alarm.enabled = false;
        SaveAlarmState();
        // 闹钟同时给自绘气泡 + 系统托盘通知，桌宠被遮挡/隐藏时也不会漏
        wchar_t ab[128];
        swprintf(ab, 128, L"闹钟时间到啦喵！现在是 %02d:%02d 该办正事了", g_alarm.hour, g_alarm.minute);
        ShowBubbleImportant(ab, 260, L"大橘闹钟");
        PlayMeowPattern(MEOW_ALARM); if (g_hwnd){ g_mode=Mode::HAPPY; g_happyT=30; Redraw(g_hwnd); }
        wchar_t sb[96];
        swprintf(sb, 96, L"闹钟到点了，现在是 %02d 点 %02d 分，该办正事了", g_alarm.hour, g_alarm.minute);
        SpeakSay(sb);
    }
}

// ---------- 闹钟错过补提醒 ----------
// 只在启动延后段调用一次。开机时闹钟时刻早已过去，CheckAlarm 的「此刻==设定时刻」永远不成立，
// 那次闹钟等于永久丢掉。这里补一次并标明「补」，同时写去重键，避免之后重复。
static void CheckAlarmCatchUp() {
    if (!g_alarm.enabled || g_alarmCatchUpChecked) return;
    g_alarmCatchUpChecked = true;
    SYSTEMTIME st; GetLocalTime(&st);
    int date = st.wYear * 10000 + st.wMonth * 100 + st.wDay;
    int hhmm = g_alarm.hour * 100 + g_alarm.minute;
    bool todayOk = (g_alarm.mode == 0) ||
                   (g_alarm.mode == 1 && (g_alarm.weekmask & (1 << AlarmDayBit(st.wDayOfWeek))) != 0) ||
                   (g_alarm.mode == 2 && ((st.wDayOfWeek >= 1 && st.wDayOfWeek <= 5) == g_alarm.workday));
    bool notRung = !(g_alarm.lastDate == date && g_alarm.lastKey == hhmm);
    if (!todayOk || !notRung || (st.wHour * 100 + st.wMinute) <= hhmm) return;
    g_alarm.lastKey = hhmm; g_alarm.lastDate = date;
    if (g_alarm.mode == 0) g_alarm.enabled = false;      // 一次性：补完就停用
    SaveAlarmState();
    wchar_t cb[160];
    swprintf(cb, 160, L"补一声：今天 %02d:%02d 的闹钟你不在电脑前，我替你留到了现在喵", g_alarm.hour, g_alarm.minute);
    ShowBubbleImportant(cb, 260, L"大橘闹钟");
    PlayMeowPattern(MEOW_ALARM);
    LogEvent(L"闹钟补响：开机后补上了错过的闹钟");
}

// ---------- 命中测试（桌宠本体） ----------
// 触屏/笔输入判定。触摸、笔经系统"提升"成鼠标消息时，GetMessageExtraInfo()
// 会带上 MI_WP_SIGNATURE（0xFF515700）。手指面积大、点不中细边缘，命中判定要放宽。
static bool IsTouchInput() {
    ULONG_PTR ei = GetMessageExtraInfo();
    return (ei & 0xFFFFFF00ULL) == 0xFF515700ULL;
}

static LRESULT OnHitTest(HWND hwnd, LPARAM lp) {
    POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
    ScreenToClient(hwnd, &p);
    int size = (int)g_animSize;
    int sx = (int)((float)p.x / size * CANVAS);
    int sy = (int)((float)p.y / size * CANVAS);
    if (sx < 0 || sx >= CANVAS || sy < 0 || sy >= CANVAS) return HTTRANSPARENT;
    bool flip = false; Bitmap* src;
    if (g_mode == Mode::WALK) {
        src = (g_faceUserT > 0) ? g_happy : g_walk[g_frame];
        flip = (g_faceUserT <= 0 && g_dir < 0);
    } else if (g_mode == Mode::IDLE) {
        src = SitFrame(g_sitAnim);
        flip = (g_sitAnim < 4 && g_dir < 0);
    } else { src = g_happy; }
    // 命中区跟着"实际画出来的那一帧"走，悬挂/挂边/抚摸覆盖时才点得中。
    ULONGLONG nowT = GetTickCount64();
    if ((g_dragging && g_dragMoved) || g_hangOn || g_physOn) {
        if (g_pet2) { src = g_pet2; flip = false; }
    } else if (g_purrOn && g_pet1) {
        src = g_pet1; flip = false;
    } else if (g_petUntil > nowT) {
        if (g_petRegion == 0 && g_pet0)       src = g_pet0;
        else if (g_petRegion == 1 && g_pet1)  src = g_pet1;
        else if (g_petRegion == 2 && g_happy) src = g_happy;
        flip = false;
    }
    if (flip) sx = CANVAS - 1 - sx;
    Color c;
    if (src->GetPixel(sx, sy, &c) != Ok) return HTTRANSPARENT;
    // 鼠标要求 alpha>=40 的实心像素，触摸放宽到 20，避免手指点在边缘"点了没反应"
    if (c.GetAlpha() < (IsTouchInput() ? 20 : 40)) return HTTRANSPARENT;
    return HTCLIENT;
}

// ============================================================
//  自绘真液态毛玻璃面板
//  原理：窗口为逐像素透明(UpdateLayeredWindow)；
//       每 250ms 捕获面板区域屏幕背景 -> 高斯模糊(缩放法) ->
//       叠亮白高光渐变 -> 自绘全部控件 -> 呈现真毛玻璃。
// ============================================================
enum class GC { LABEL, RADIO, CHECK, BUTTON, EDIT, TEXT, CARD, TITLE };
struct GlassCtrl { GC type; int id; RECT r; std::wstring text; bool* pChecked; };

static HWND g_focusEdit = NULL;       // 当前聚焦的自绘编辑框
static int  g_editTarget = 0;         // 聚焦的是哪个编辑框(IDC_AL_HOUR/MIN)
static int  g_editLen = 0;            // 已输入位数
static bool g_glassHover = false;

static void SetSheetKind(HWND h, SheetKind k) { SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)k); }
static SheetKind GetSheetKind(HWND h) { return (SheetKind)GetWindowLongPtrW(h, GWLP_USERDATA); }

// 各面板控件清单（返回引用，绘制/命中共用）
// “大橘的家”改成占满工作区的大面板（不含任务栏），功能按类别分卡片摆放。
// 布局随面板尺寸重算，尺寸变了自动重建。
static int g_homeW = 0, g_homeH = 0;
static bool g_homeMax = true;      // true=占满工作区的大面板，false=460×600 小菜单（回到原位置）
static float g_homeScale = 1.0f;   // 大面板整体缩放（小屏 / 高 DPI 时按工作区高度自适应）
static float g_uiScale = 1.0f;     // 绘制时实际使用的缩放（只在 HOME 大面板生效，其余面板恒为 1）

static const std::vector<GlassCtrl>& HomeControls() {
    static std::vector<GlassCtrl> v;
    static int builtW = -999, builtH = -999;
    static bool builtMax = false;
    static int builtRev = -1;            // 版本号/检查更新状态的版本，变了才重建（见 g_updStatusRev）
    if (!v.empty() && builtW == g_homeW && builtH == g_homeH && builtMax == g_homeMax
        && builtRev == g_updStatusRev) return v;
    v.clear();
    builtW = g_homeW; builtH = g_homeH; builtMax = g_homeMax; builtRev = g_updStatusRev;

    if (!g_homeMax) {
        // ---------- 小菜单（460×600，原版布局，位置/尺寸和以前一致） ----------
        int W = 460, H = 600;
        v.push_back({GC::LABEL, 0, {20, 14, 300, 46}, L"大橘的家", NULL});
        v.push_back({GC::BUTTON, IDC_HOME_MAXTGL, {W - 168, 12, W - 88, 46}, L"最大化", NULL});
        v.push_back({GC::BUTTON, IDC_HOME_CLOSE,  {W - 78, 12, W - 16, 46}, L"关闭", NULL});
        v.push_back({GC::LABEL, 0, {20,60,240,80}, L"外观", NULL});
        v.push_back({GC::RADIO, IDC_SIZE_SMALL,  {20,86,110,112},   L"小", NULL});
        v.push_back({GC::RADIO, IDC_SIZE_MEDIUM, {120,86,210,112},  L"中", NULL});
        v.push_back({GC::RADIO, IDC_SIZE_LARGE,  {220,86,310,112},  L"大", NULL});
        v.push_back({GC::LABEL, 0, {20,128,240,148}, L"行为模式", NULL});
        v.push_back({GC::RADIO, IDC_BEHAV_FREE,    {20,152,180,180}, L"自主随机走动", NULL});
        v.push_back({GC::RADIO, IDC_BEHAV_TASKBAR, {20,184,200,212}, L"只在任务栏走动", NULL});
        v.push_back({GC::BUTTON, IDC_HOME_FEED, {300,152,430,180}, L"投喂食物", NULL});
        v.push_back({GC::CHECK, IDC_HOME_TRAYMENU, {240,184,440,212}, L"托盘左键弹菜单", NULL});
        v.push_back({GC::CHECK, IDC_HOME_AUTOSTART, {20,220,210,248}, L"开机自启", NULL});
        v.push_back({GC::CHECK, IDC_HOME_AUTOMEOW,  {20,258,210,286}, L"自动猫叫", NULL});
        v.push_back({GC::CHECK, IDC_HOME_SILENT,    {20,296,210,324}, L"静音", NULL});
        v.push_back({GC::CHECK, IDC_HOME_SITREMIND, {20,334,210,362}, L"久坐提醒", NULL});
        v.push_back({GC::CHECK, IDC_HOME_WATER,      {240,220,430,248}, L"喝水提醒", NULL});
        v.push_back({GC::CHECK, IDC_HOME_WEATHERBAR, {240,258,430,286}, L"天气小条", NULL});
        v.push_back({GC::CHECK, IDC_HOME_STICKY,     {240,296,430,324}, L"桌面便签", NULL});
        v.push_back({GC::CHECK, IDC_HOME_HOTKEY,     {240,334,430,362}, L"全局热键", NULL});
        v.push_back({GC::CHECK, IDC_HOME_TODOMINI, {20,372,120,400}, L"待办浮窗", NULL});
        // 新增「提醒框」开关（右下角提醒小条），和待办浮窗挤在同一行
        v.push_back({GC::CHECK, IDC_HOME_REMIND,   {126,372,236,400}, L"提醒框", NULL});
        v.push_back({GC::CHECK, IDC_HOME_SAFEMODE, {242,372,430,400}, L"安全模式", NULL});
        v.push_back({GC::LABEL, 0, {20,414,120,438}, L"气泡停留", NULL});
        v.push_back({GC::RADIO, IDC_HOME_BUBBLE_SHORT, {140,412,218,438}, L"短", NULL});
        v.push_back({GC::RADIO, IDC_HOME_BUBBLE_NORM,  {222,412,340,438}, L"标准（推荐）", NULL});
        v.push_back({GC::RADIO, IDC_HOME_BUBBLE_LONG,  {346,412,440,438}, L"长", NULL});
        // 喵叫音量 → 整体音量（喵叫 + 呼噜 + 播报一起生效）
        v.push_back({GC::LABEL, 0, {20,448,120,472}, L"音量", NULL});
        v.push_back({GC::RADIO, IDC_HOME_MEOW_LO,  {130,446,190,472}, L"小", NULL});
        v.push_back({GC::RADIO, IDC_HOME_MEOW_MID, {196,446,256,472}, L"中", NULL});
        v.push_back({GC::RADIO, IDC_HOME_MEOW_HI,  {262,446,322,472}, L"大", NULL});
        v.push_back({GC::CHECK, IDC_HOME_MEMWARN,  {340,446,448,472}, L"内存告警", NULL});
        v.push_back({GC::CHECK, IDC_HOME_QUIET, {20,482,210,510}, L"夜间免打扰", NULL});
        v.push_back({GC::LABEL, 0, {240,484,448,508}, L"安静时段 23:00–07:00", NULL});
        v.push_back({GC::BUTTON, IDC_HOME_CLEANDISK, {20,516,220,546}, L"清理C盘", NULL});
        // 「网页跳转」放这里（邮件里的网址 / AI 打开的网址走哪儿）
        v.push_back({GC::BUTTON, IDM_WEBMODE, {228,516,440,546}, L"", NULL});
        // 小菜单原本这行只是版本号文字。2026-11-30 改成可点按钮：点它就是查更新，
        // 版本号仍显示在按钮上（kAppVerStr 统一取常量，避免升版漏改）。
        // 2026-12-01：按钮要能自己报结果——面板压着桌宠窗，气泡看不见，
        // 所以「正在检查… / 未发现任何新版本 / 连不上」直接写在这颗按钮上。
        v.push_back({GC::BUTTON, IDM_CHECKUPDATE, {130,554,350,580},
                     g_updStatus.empty() ? (std::wstring(L"检查更新 · ") + kAppVerStr) : g_updStatus, NULL});
        return v;
    }

    // ---------- 大面板（贴满工作区，功能按类别分卡片） ----------
    int W = (g_homeW > 400) ? g_homeW : 900;
    int H = (g_homeH > 400) ? g_homeH : 700;
    // 小屏 / 高缩放自适应。六张卡两行排布，每卡最多 5 行，
    // 未缩放时至少要 2×(56 + 5×30 + 12) ≈ 476 的可用高度；不够就按比例整体缩，
    // 字号、行距、卡片内边距一起缩，行不会再被压到卡片下沿之外。
    float sc = 1.0f;
    {
        float availH = (float)(H - 104 - 58 - 22);
        float needH  = 2.0f * (56.0f + 5.0f * 30.0f + 12.0f);
        if (availH < needH) sc = availH / needH;
        if (sc > 1.0f) sc = 1.0f;
        if (sc < 0.70f) sc = 0.70f;
        g_homeScale = sc;
    }
    int padX = (int)(36 * sc);      if (padX < 14) padX = 14;
    int titleY = (int)(26 * sc);    if (titleY < 10) titleY = 10;
    int cardTop = (int)(104 * sc);  if (cardTop < 56) cardTop = 56;
    int bottomPad = (int)(58 * sc); if (bottomPad < 26) bottomPad = 26;
    int gap = (int)(22 * sc);       if (gap < 10) gap = 10;
    int cardW = (W - padX * 2 - gap * 2) / 3;
    int cardH = (H - bottomPad - cardTop - gap) / 2;

    // 顶部：标题 + 右上角［最小化］［关闭］
    int tH = (int)(48 * sc); if (tH < 26) tH = 26;
    v.push_back({GC::TITLE, 0, {padX, titleY, padX + 460, titleY + tH}, L"大橘的家", NULL});
    int bh = (int)(44 * sc); if (bh < 26) bh = 26;
    int bwC = (int)(96 * sc); if (bwC < 64) bwC = 64;
    int bwT = (int)(110 * sc); if (bwT < 74) bwT = 74;
    int gapBtn = (int)(16 * sc); if (gapBtn < 8) gapBtn = 8;
    RECT btnClose = { W - padX - bwC, titleY + 2, W - padX, titleY + 2 + bh };
    RECT btnTgl   = { btnClose.left - gapBtn - bwT, titleY + 2, btnClose.left - gapBtn, titleY + 2 + bh };
    v.push_back({GC::BUTTON, IDC_HOME_MAXTGL, btnTgl, L"最小化", NULL});
    v.push_back({GC::BUTTON, IDC_HOME_CLOSE,  btnClose, L"关闭", NULL});

    auto cardRect = [&](int col, int row) -> RECT {
        int x = padX + col * (cardW + gap);
        int y = cardTop + row * (cardH + gap);
        RECT r = { x, y, x + cardW, y + cardH };
        return r;
    };
    // 卡片内第 idx 行（共 rows 行）：行距按卡片高度自适应，整块垂直居中，避免下沿大片空白
    auto rowRect = [&](const RECT& cr, int idx, int rows) -> RECT {
        int headH = (int)(56 * sc);          // 卡片标题占位
        int rowH  = (int)(30 * sc);
        int pitch = (cardH - (int)(96 * sc)) / (rows > 1 ? rows : 1);
        int pMax = (int)(56 * sc); if (pMax < 30) pMax = 30;
        int pMin = (int)(26 * sc); if (pMin < 20) pMin = 20;
        if (pitch > pMax) pitch = pMax;
        if (pitch < pMin) pitch = pMin;
        int blockH = (rows - 1) * pitch + rowH;
        int startY = cr.top + headH + (cardH - (int)(76 * sc) - blockH) / 2;
        if (startY < cr.top + (int)(50 * sc)) startY = cr.top + (int)(50 * sc);
        RECT r = { cr.left + 22, startY + idx * pitch, cr.right - 22, startY + idx * pitch + rowH };
        return r;
    };
    auto pushCard = [&](const RECT& cr, const wchar_t* title) {
        v.push_back({GC::CARD, 0, cr, L"", NULL});
        int tt = (int)(42 * sc); if (tt < 26) tt = 26;
        v.push_back({GC::LABEL, 0, {cr.left + 22, cr.top + (int)(10 * sc), cr.right - 22, cr.top + tt}, title, NULL});
    };

    // —— 卡片 1：外观 ——
    {
        RECT cr = cardRect(0, 0);
        pushCard(cr, L"外观");
        int seg = (cardW - (int)(44 * sc)) / 3;
        RECT r0 = rowRect(cr, 0, 1);
        v.push_back({GC::RADIO, IDC_SIZE_SMALL,  {cr.left + 22, r0.top, cr.left + 22 + seg - 10, r0.bottom}, L"小", NULL});
        v.push_back({GC::RADIO, IDC_SIZE_MEDIUM, {cr.left + 22 + seg, r0.top, cr.left + 22 + seg * 2 - 10, r0.bottom}, L"中", NULL});
        v.push_back({GC::RADIO, IDC_SIZE_LARGE,  {cr.left + 22 + seg * 2, r0.top, cr.left + 22 + seg * 3, r0.bottom}, L"大", NULL});
    }

    // —— 卡片 2：行为模式 ——
    {
        RECT cr = cardRect(1, 0);
        pushCard(cr, L"行为模式");
        v.push_back({GC::RADIO, IDC_BEHAV_FREE,    rowRect(cr, 0, 4), L"自主随机走动", NULL});
        v.push_back({GC::RADIO, IDC_BEHAV_TASKBAR, rowRect(cr, 1, 4), L"只在任务栏走动", NULL});
        v.push_back({GC::CHECK, IDC_HOME_TRAYMENU, rowRect(cr, 2, 4), L"托盘左键弹菜单", NULL});
        RECT btn = rowRect(cr, 3, 4);
        btn.right = btn.left + 170;
        v.push_back({GC::BUTTON, IDC_HOME_FEED, btn, L"投喂食物", NULL});
    }

    // —— 卡片 3：提醒与看护 ——
    {
        RECT cr = cardRect(2, 0);
        pushCard(cr, L"提醒与看护");
        v.push_back({GC::CHECK, IDC_HOME_SITREMIND, rowRect(cr, 0, 5), L"久坐提醒", NULL});
        v.push_back({GC::CHECK, IDC_HOME_WATER,     rowRect(cr, 1, 5), L"喝水提醒", NULL});
        // 待办浮窗 与 提醒框 并排（提醒框是这次新加的浮窗，也要能关）
        RECT tr2 = rowRect(cr, 2, 5);
        int halfW = (tr2.right - tr2.left - 12) / 2;
        RECT trL = tr2; trL.right = trL.left + halfW;
        RECT trR = tr2; trR.left = trL.right + 12;
        v.push_back({GC::CHECK, IDC_HOME_TODOMINI,  trL, L"待办浮窗", NULL});
        v.push_back({GC::CHECK, IDC_HOME_REMIND,    trR, L"提醒框", NULL});
        v.push_back({GC::CHECK, IDC_HOME_QUIET,     rowRect(cr, 3, 5), L"夜间免打扰", NULL});
        v.push_back({GC::LABEL, 0, rowRect(cr, 4, 5), L"安静时段 23:00–07:00", NULL});
    }

    // —— 卡片 4：桌面小工具 ——
    {
        RECT cr = cardRect(0, 1);
        pushCard(cr, L"桌面小工具");
        v.push_back({GC::CHECK, IDC_HOME_WEATHERBAR, rowRect(cr, 0, 4), L"天气小条", NULL});
        v.push_back({GC::CHECK, IDC_HOME_STICKY,     rowRect(cr, 1, 4), L"桌面便签", NULL});
        v.push_back({GC::CHECK, IDC_HOME_HOTKEY,     rowRect(cr, 2, 4), L"全局热键", NULL});
        v.push_back({GC::CHECK, IDC_HOME_AUTOSTART,  rowRect(cr, 3, 4), L"开机自启", NULL});
    }

    // —— 卡片 5：气泡与声音 ——
    {
        RECT cr = cardRect(1, 1);
        pushCard(cr, L"气泡与声音");
        // 两行整体收紧往左排（最大 150 一档），"标准"标明推荐
        int seg = (cardW - (int)(44 * sc)) / 3;
        if (seg > (int)(150 * sc)) seg = (int)(150 * sc);
        RECT r0 = rowRect(cr, 0, 4), r1 = rowRect(cr, 1, 4);
        v.push_back({GC::RADIO, IDC_HOME_BUBBLE_SHORT, {cr.left + 22, r0.top, cr.left + 22 + seg - 10, r0.bottom}, L"短", NULL});
        v.push_back({GC::RADIO, IDC_HOME_BUBBLE_NORM,  {cr.left + 22 + seg, r0.top, cr.left + 22 + seg * 2 - 10, r0.bottom}, L"标准（推荐）", NULL});
        v.push_back({GC::RADIO, IDC_HOME_BUBBLE_LONG,  {cr.left + 22 + seg * 2, r0.top, cr.left + 22 + seg * 3, r0.bottom}, L"长", NULL});
        v.push_back({GC::RADIO, IDC_HOME_MEOW_LO,  {cr.left + 22, r1.top, cr.left + 22 + seg - 10, r1.bottom}, L"小", NULL});
        v.push_back({GC::RADIO, IDC_HOME_MEOW_MID, {cr.left + 22 + seg, r1.top, cr.left + 22 + seg * 2 - 10, r1.bottom}, L"中", NULL});
        v.push_back({GC::RADIO, IDC_HOME_MEOW_HI,  {cr.left + 22 + seg * 2, r1.top, cr.left + 22 + seg * 3, r1.bottom}, L"大", NULL});
        v.push_back({GC::CHECK, IDC_HOME_AUTOMEOW, rowRect(cr, 2, 4), L"自动猫叫", NULL});
        v.push_back({GC::CHECK, IDC_HOME_SILENT,   rowRect(cr, 3, 4), L"静音（不出声）", NULL});
    }

    // —— 卡片 6：系统与安全 ——
    {
        RECT cr = cardRect(2, 1);
        pushCard(cr, L"系统与安全");
        v.push_back({GC::CHECK, IDC_HOME_MEMWARN,  rowRect(cr, 0, 6), L"内存告警", NULL});
        v.push_back({GC::CHECK, IDC_HOME_SAFEMODE, rowRect(cr, 1, 6), L"安全模式", NULL});
        RECT btn = rowRect(cr, 2, 6);
        btn.right = btn.left + 190;
        v.push_back({GC::BUTTON, IDC_HOME_CLEANDISK, btn, L"清理C盘", NULL});
        RECT btn2 = rowRect(cr, 3, 6);                // 网页跳转挪到大橘的家里
        btn2.right = btn2.left + 250;
        v.push_back({GC::BUTTON, IDM_WEBMODE, btn2, L"", NULL});
        // 2026-11-30：在线更新入口。放在这张卡最下面，跟"清理C盘/网页跳转"同一列，
        // 不加新卡片、不挤动别的面板（用户要求：必须有，但不能显得繁杂）。
        // 同一行拆成两个半宽按钮：左边查更新，右边重看新手引导（不新增行，卡片高度不变）
        RECT r4 = rowRect(cr, 4, 6);
        int halfW4 = (r4.right - r4.left - 12) / 2;
        RECT b41 = r4; b41.right = b41.left + halfW4;
        RECT b42 = r4; b42.left = b41.right + 12;
        // 按钮自己也变一下：检查中的那几秒，用户要能马上看出「点了、在跑」。
        // 结论仍写在左下角版本行（这里只有半宽，塞不下整句）。
        v.push_back({GC::BUTTON, IDM_CHECKUPDATE, b41,
                     (g_updStatus == L"正在检查更新…") ? L"正在检查…" : L"检查更新", NULL});
        v.push_back({GC::BUTTON, IDM_GUIDE,       b42, L"新手引导", NULL});
        // 数据与备份：导出/导入原本只在小菜单里，这里补成同一行两个按钮，
        // 用户换机、清盘时不用先切回小菜单。功能复用既有的 ExportBackup / DoImportBackup。
        RECT r5 = rowRect(cr, 5, 6);
        int halfW2 = (r5.right - r5.left - 12) / 2;
        RECT bl = r5; bl.right = bl.left + halfW2;
        RECT br2 = r5; br2.left = bl.right + 12;
        v.push_back({GC::BUTTON, IDM_EXPORT, bl,  L"导出备份", NULL});
        v.push_back({GC::BUTTON, IDM_IMPORT, br2, L"导入数据", NULL});
    }

    // 版本号：面板左下角（统一取 kAppVerStr，避免以后升版漏改这里）
    // 2026-12-01：这一行顺带当「检查更新」的结果栏——面板盖住桌宠窗，气泡提示看不见，
    // 检查结论必须有地方落地，且这行本来就常显、不加高度不改卡片布局。
    v.push_back({GC::LABEL, 0, {padX, H - 42, padX + 320, H - 12},
                 g_updStatus.empty() ? std::wstring(kAppVerStr)
                                     : (std::wstring(kAppVerStr) + L" · " + g_updStatus), NULL});
    return v;
}
// ---------- 大面板键盘层 ----------
// 大面板原来只能用鼠标点。这里补上 Tab 走焦点、回车/空格激活、数字键跳卡片。
// 焦点用控件 ID 记，控件顺序变了也不会指错。Esc 关闭本来就有（见 SheetWndProc）。
static int g_kbdId = 0;
static bool KbdFocusable(const GlassCtrl& c) {
    return c.type == GC::BUTTON || c.type == GC::RADIO || c.type == GC::CHECK;
}
static void KbdMoveFocus(HWND hwnd, int dir) {
    const std::vector<GlassCtrl>& v = HomeControls();
    int cur = -1, n = 0;
    for (size_t i = 0; i < v.size(); i++) if (KbdFocusable(v[i])) {
        if (v[i].id == g_kbdId) cur = n;
        n++;
    }
    if (n <= 0) { g_kbdId = 0; return; }
    int next = (cur < 0) ? (dir > 0 ? 0 : n - 1) : ((cur + dir) % n + n) % n;
    int k = 0;
    for (size_t i = 0; i < v.size(); i++) if (KbdFocusable(v[i])) {
        if (k == next) { g_kbdId = v[i].id; break; }
        k++;
    }
    RenderGlassSheet(hwnd);
}
static void KbdActivate(HWND hwnd) {
    const std::vector<GlassCtrl>& v = HomeControls();
    for (size_t i = 0; i < v.size(); i++) if (v[i].id == g_kbdId && KbdFocusable(v[i])) {
        RECT r = v[i].r;
        int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
        // 复用鼠标路径：所有点击分发都在 WM_LBUTTONDOWN 里，注入一次客户区点击即可
        PostMessageW(hwnd, WM_LBUTTONDOWN, 0, MAKELPARAM(cx, cy));
        return;
    }
}
static const std::vector<GlassCtrl>& AlarmControls() {
    static std::vector<GlassCtrl> v;
    if (v.empty()) {
        v.push_back({GC::LABEL, 0, {20,14,220,40},  L"闹钟", NULL});
        v.push_back({GC::LABEL, 0, {20,52,120,70},  L"时间", NULL});
        v.push_back({GC::EDIT,  IDC_AL_HOUR, {20,74,66,100}, L"8", NULL});
        v.push_back({GC::LABEL, 0, {72,78,92,98},   L" : ", NULL});
        v.push_back({GC::EDIT,  IDC_AL_MIN, {96,74,142,100}, L"0", NULL});
        v.push_back({GC::LABEL, 0, {150,78,270,96}, L"(24小时制)", NULL});
        v.push_back({GC::LABEL, 0, {20,116,220,134}, L"触发方式", NULL});
        v.push_back({GC::RADIO, IDC_AL_TODAY,   {20,138,240,162}, L"今日（仅今天响一次）", NULL});
        v.push_back({GC::RADIO, IDC_AL_WEEKLY,  {20,164,200,188}, L"每周（选星期）", NULL});
        v.push_back({GC::RADIO, IDC_AL_WORKDAY, {20,190,180,214}, L"工作日", NULL});
        v.push_back({GC::LABEL, 0, {20,220,180,238}, L"选择星期", NULL});
        v.push_back({GC::CHECK, IDC_AL_MON, {20,242,64,266}, L"一", NULL});
        v.push_back({GC::CHECK, IDC_AL_TUE, {64,242,108,266}, L"二", NULL});
        v.push_back({GC::CHECK, IDC_AL_WED, {108,242,152,266}, L"三", NULL});
        v.push_back({GC::CHECK, IDC_AL_THU, {152,242,196,266}, L"四", NULL});
        v.push_back({GC::CHECK, IDC_AL_FRI, {196,242,240,266}, L"五", NULL});
        v.push_back({GC::CHECK, IDC_AL_SAT, {240,242,284,266}, L"六", NULL});
        v.push_back({GC::CHECK, IDC_AL_SUN, {284,242,328,266}, L"日", NULL});
        v.push_back({GC::LABEL, 0, {20,278,220,296}, L"工作日选项", NULL});
        v.push_back({GC::RADIO, IDC_AL_WD_WORK, {20,300,210,324}, L"工作日（周一至周五）", NULL});
        v.push_back({GC::RADIO, IDC_AL_WD_OFF,  {20,326,210,350}, L"非工作日（周六日）", NULL});
        v.push_back({GC::BUTTON, IDC_AL_OK,     {140,370,210,400}, L"保存", NULL});
        v.push_back({GC::BUTTON, IDC_AL_CANCEL, {222,370,292,400}, L"关闭", NULL});
        v.push_back({GC::BUTTON, IDC_AL_TOGGLE, {304,370,400,400}, L"停用闹钟", NULL});   // 开了也能关掉
    }
    return v;
}

// 日历面板控件清单（年份/月份切换按钮 + 标题 + 关闭；月历网格由 DrawCalendarGrid 另行绘制）
static const std::vector<GlassCtrl>& CalendarControls() {
    static std::vector<GlassCtrl> v;
    if (v.empty()) {
        v.push_back({GC::LABEL, 0, {20,14,220,40}, L"日历", NULL});
        v.push_back({GC::BUTTON, IDC_CAL_PREVY, {14,46,64,66}, L"◀年", NULL});
        v.push_back({GC::BUTTON, IDC_CAL_PREVM, {70,46,118,66}, L"◀月", NULL});
        v.push_back({GC::LABEL, IDC_CAL_TITLE, {124,40,276,72}, L"", NULL});   // 加宽居中，完整显示年月
        v.push_back({GC::BUTTON, IDC_CAL_NEXTM, {282,46,330,66}, L"月▶", NULL});
        v.push_back({GC::BUTTON, IDC_CAL_NEXTY, {336,46,386,66}, L"年▶", NULL});
        v.push_back({GC::LABEL, IDC_CAL_NOTELBL, {20,310,300,330}, L"", NULL});   // 动态：选中日期提示
        v.push_back({GC::EDIT,  IDC_CAL_NOTE, {20,334,300,360}, L"", NULL});       // 选中日备注输入
        v.push_back({GC::BUTTON, IDC_CAL_SAVE, {310,334,380,360}, L"保存", NULL});
        v.push_back({GC::BUTTON, IDC_CAL_ANNIV, {150,430,300,462}, L"纪念日", NULL});
        v.push_back({GC::BUTTON, IDC_CAL_CLOSE, {320,430,380,462}, L"关闭", NULL});
    }
    return v;
}

// 笔记本面板控件清单（动态布局：最大化时文本区与底部按钮随窗口尺寸扩展）
static const std::vector<GlassCtrl>& NoteControls() {
    static std::vector<GlassCtrl> v;
    v.clear();
    int W = g_noteMax ? g_noteMaxW : 420;
    int H = g_noteMax ? g_noteMaxH : 440;
    int bottom = H - 36;
    v.push_back({GC::LABEL, 0, {20,14,240,40}, L"大橘笔记本", NULL});
    v.push_back({GC::EDIT,  IDC_NOTE_TEXT, {20,44,W-20,H-52}, L"", NULL});          // 多行文本区（随尺寸扩展）
    v.push_back({GC::BUTTON, IDC_NOTE_SAVE,      {20,bottom,140,bottom+30}, L"保存", NULL});
    v.push_back({GC::BUTTON, IDC_NOTE_TRANSLATE, {150,bottom,290,bottom+30}, L"翻译", NULL});
    v.push_back({GC::BUTTON, IDC_NOTE_CLOSE,     {W-120,bottom,W-20,bottom+30}, L"关闭", NULL});
    v.push_back({GC::BUTTON, IDC_NOTE_MAX,       {W-96,14,W-16,40}, g_noteMax ? L"还原" : L"最大化", NULL});
    return v;
}

// 待办提醒面板控件清单（列表区由 DrawTodoList 动态绘制）
static const std::vector<GlassCtrl>& TodoControls() {
    static std::vector<GlassCtrl> v;
    if (v.empty()) {
        v.push_back({GC::LABEL, 0, {20,14,220,40}, L"待办提醒", NULL});
        v.push_back({GC::LABEL, 0, {20,52,84,70},  L"时间", NULL});
        v.push_back({GC::EDIT,  IDC_TODO_HOUR, {88,52,134,78}, L"9", NULL});
        v.push_back({GC::LABEL, 0, {138,56,150,74}, L" : ", NULL});
        v.push_back({GC::EDIT,  IDC_TODO_MIN,  {154,52,200,78}, L"0", NULL});
        v.push_back({GC::LABEL, 0, {20,92,84,110}, L"内容", NULL});
        v.push_back({GC::EDIT,  IDC_TODO_TEXT, {88,92,360,118}, L"", NULL});
        v.push_back({GC::LABEL, 0, {20,132,84,150}, L"重复", NULL});
        v.push_back({GC::RADIO, IDC_TODO_ONCE,    {20,154,140,178}, L"一次性", NULL});
        v.push_back({GC::RADIO, IDC_TODO_DAILY,   {150,154,280,178}, L"每日", NULL});
        v.push_back({GC::RADIO, IDC_TODO_WEEKLY,  {20,182,140,206}, L"每周", NULL});
        v.push_back({GC::RADIO, IDC_TODO_WORKDAY, {150,182,320,206}, L"工作日", NULL});
        v.push_back({GC::BUTTON, IDC_TODO_ADD,  {20,220,140,250}, L"添加提醒", NULL});
        v.push_back({GC::LABEL, 0, {20,262,120,280}, L"待办列表", NULL});
        v.push_back({GC::TEXT,  IDC_TODO_LIST, {20,284,360,392}, L"", NULL});       // 动态列表
        v.push_back({GC::BUTTON, IDC_TODO_DEL,   {20,404,140,434}, L"删除选中", NULL});
        v.push_back({GC::BUTTON, IDC_TODO_CLOSE, {300,404,380,434}, L"关闭", NULL});
        // 列表超过一页时补上翻页按钮（中间 150~290 是空位）
        v.push_back({GC::BUTTON, IDC_TODO_PREV,  {150,404,214,434}, L"上页", NULL});
        v.push_back({GC::BUTTON, IDC_TODO_NEXT,  {224,404,288,434}, L"下页", NULL});
    }
    // 列表标题带到页码（列表区高 108px 只放得下 6 行，页码不能挤在列表里）
    std::vector<int> validT;
    for (size_t i = 0; i < g_todoItems.size(); i++) if (TodoBody(g_todoItems[i]).size() >= 15) validT.push_back((int)i);
    int pagesT = ((int)validT.size() + TODO_PAGE_ROWS - 1) / TODO_PAGE_ROWS; if (pagesT < 1) pagesT = 1;
    if (g_todoPage >= pagesT) g_todoPage = pagesT - 1;
    if (g_todoPage < 0) g_todoPage = 0;
    std::wstring lbl = L"待办列表";
    if (pagesT > 1) lbl += L" " + std::to_wstring(g_todoPage + 1) + L"/" + std::to_wstring(pagesT);
    for (auto& c : v) if (c.id == 0 && c.type == GC::LABEL && c.r.top == 262) { c.text = lbl; break; }
    return v;
}

// 番茄钟面板控件（每帧重建，待办行与状态行随数据变化）
static std::wstring PomoTodoTitle(const std::wstring& body) {
    size_t p1 = body.find(L'|');
    if (p1 == std::wstring::npos) return body;
    size_t p2 = body.find(L'|', p1 + 1);
    if (p2 == std::wstring::npos) return body.substr(p1 + 1);
    return body.substr(p2 + 1);
}
static const std::vector<GlassCtrl>& PomoControls() {
    static std::vector<GlassCtrl> v;
    v.clear();
    v.push_back({GC::LABEL, 0, {20,14,220,40}, L"番茄钟", NULL});
    v.push_back({GC::LABEL, 0, {20,52,200,74}, L"专注时长", NULL});
    v.push_back({GC::RADIO, IDC_POMO_25, {20,78,150,102},  L"25 分钟", NULL});
    v.push_back({GC::RADIO, IDC_POMO_45, {158,78,288,102}, L"45 分钟", NULL});
    v.push_back({GC::RADIO, IDC_POMO_60, {296,78,392,102}, L"60 分钟", NULL});
    v.push_back({GC::LABEL, 0, {20,112,360,134}, L"绑定待办（可选，结束时自动打勾）", NULL});
    int slot = 0;
    for (size_t i = 0; i < g_todoItems.size() && slot < 4; i++) {
        if (TodoDone(g_todoItems[i])) continue;
        std::wstring body = TodoBody(g_todoItems[i]);
        std::wstring title = PomoTodoTitle(body);
        bool on = (!g_pomoBind.empty() && body == g_pomoBind);
        std::wstring label = (on ? L"● " : L"○ ") + title;
        if (label.size() > 32) label = label.substr(0, 32) + L"…";
        int top = 136 + slot * 30;
        v.push_back({GC::BUTTON, IDC_POMO_ROW0 + slot, {20, top, 380, top + 26}, label, NULL});
        slot++;
    }
    if (slot == 0) v.push_back({GC::LABEL, 0, {20,140,380,164}, L"（暂无未完成待办）", NULL});
    int stTop = 136 + (slot > 0 ? slot * 30 : 24) + 6;
    std::wstring status;
    if (g_pomoActive) {
        long long now = PomoNowSec();
        long long rem = (now < (long long)g_pomoEnd) ? ((long long)g_pomoEnd - now) : 0;
        wchar_t b[128];
        swprintf(b, 128, L"剩余 %02lld:%02lld ｜ 今日累计 %d 分钟", rem / 60, rem % 60, g_pomoTodayMin);
        status = b;
    } else {
        wchar_t b[128];
        swprintf(b, 128, L"今日累计专注 %d 分钟", g_pomoTodayMin);
        status = b;
    }
    v.push_back({GC::LABEL, 0, {20, stTop, 380, stTop + 24}, status, NULL});
    std::wstring bindLine = g_pomoBind.empty() ? L"当前未绑定待办"
                                               : (L"当前绑定：" + PomoTodoTitle(g_pomoBind));
    v.push_back({GC::LABEL, 0, {20, stTop + 26, 380, stTop + 50}, bindLine, NULL});
    int by = stTop + 58;
    v.push_back({GC::BUTTON, IDC_POMO_TOGGLE, {20, by, 190, by + 32}, g_pomoActive ? L"取消计时" : L"开始专注", NULL});
    v.push_back({GC::BUTTON, IDC_POMO_CLOSE,  {300, by, 380, by + 32}, L"关闭", NULL});
    if (!g_pomoBind.empty())
        v.push_back({GC::BUTTON, IDC_POMO_UNBIND, {200, by, 290, by + 32}, L"取消绑定", NULL});
    return v;
}

// 纪念日面板控件清单（列表区由 ControlText 动态生成）
static const std::vector<GlassCtrl>& AnnivControls() {
    static std::vector<GlassCtrl> v;
    if (v.empty()) {
        v.push_back({GC::LABEL, 0, {20,14,220,40}, L"纪念日", NULL});
        v.push_back({GC::LABEL, 0, {20,52,84,70}, L"日期", NULL});
        v.push_back({GC::EDIT,  IDC_ANNIV_MMDD, {88,52,154,78}, L"MMDD", NULL});
        v.push_back({GC::LABEL, 0, {20,92,84,110}, L"名称", NULL});
        v.push_back({GC::EDIT,  IDC_ANNIV_TEXT, {88,92,360,118}, L"", NULL});
        v.push_back({GC::BUTTON, IDC_ANNIV_ADD, {20,132,140,162}, L"添加", NULL});
        v.push_back({GC::LABEL, 0, {20,176,200,194}, L"纪念日列表", NULL});
        v.push_back({GC::TEXT,  IDC_ANNIV_LIST, {20,200,360,368}, L"", NULL});
        v.push_back({GC::BUTTON, IDC_ANNIV_DEL, {20,380,140,410}, L"删除选中", NULL});
        v.push_back({GC::BUTTON, IDC_ANNIV_CLOSE, {300,380,380,410}, L"关闭", NULL});
        // 列表一页只放 8 条，超过就翻页
        v.push_back({GC::BUTTON, IDC_ANNIV_PREV, {150,380,214,410}, L"上页", NULL});
        v.push_back({GC::BUTTON, IDC_ANNIV_NEXT, {224,380,288,410}, L"下页", NULL});
    }
    int totalA = (int)g_annivItems.size();
    int pagesA = (totalA + ANNIV_PAGE_ROWS - 1) / ANNIV_PAGE_ROWS; if (pagesA < 1) pagesA = 1;
    if (g_annivPage >= pagesA) g_annivPage = pagesA - 1;
    if (g_annivPage < 0) g_annivPage = 0;
    std::wstring lblA = L"纪念日列表";
    if (pagesA > 1) lblA += L" " + std::to_wstring(g_annivPage + 1) + L"/" + std::to_wstring(pagesA);
    for (auto& c : v) if (c.id == 0 && c.type == GC::LABEL && c.r.top == 176) { c.text = lblA; break; }
    return v;
}

// 剪贴板历史面板控件清单（每条记录一根小条按钮，点它即把该条写回系统剪贴板）
// 历史最多 CLIP_MAX 条、一页只放得下 8 根，补上一页/下一页，第 9 条以后不再是死数据
static std::wstring ClipRowLabel(int i);   // 前向声明
static int ClipPageSize() { return IDC_CLIP_ROWMAX; }
static int ClipPageCount() {
    int total = (g_clipTab == 1) ? ClipImgVisCount() : ClipVisCount();   // 页数按当前页签算
    int pages = (total + IDC_CLIP_ROWMAX - 1) / IDC_CLIP_ROWMAX;
    return pages < 1 ? 1 : pages;
}
static void ClipClampPage() {
    int pages = ClipPageCount();
    if (g_clipPage >= pages) g_clipPage = pages - 1;
    if (g_clipPage < 0) g_clipPage = 0;
}
static const std::vector<GlassCtrl>& ClipControls() {
    static std::vector<GlassCtrl> v;
    v.clear();
    ClipClampPage();
    v.push_back({GC::LABEL, 0, {20,14,300,40}, L"剪贴板历史", NULL});
    std::wstring sub;
    int pages = ClipPageCount();
    if (g_clipTab == 0) {
        int vis = ClipVisCount();
        if (!g_clipSearch.empty()) sub = L"找到 " + std::to_wstring(vis) + L" 条";
        else sub = L"共 " + std::to_wstring(g_clipCount) + L" 条 · 收藏置顶";
        if (g_clipSkipCnt > 0) sub += L" · 跳过 " + std::to_wstring(g_clipSkipCnt) + L" 条敏感";
        if (g_clipCount == 0) sub = L"还没有记录 · 复制文字后自动记一条";
    } else {
        sub = L"共 " + std::to_wstring((int)g_clipImg.size()) + L" 张";
        if (g_clipImgSkip > 0) sub += L" · 跳过 " + std::to_wstring(g_clipImgSkip);
        if (g_clipImg.empty()) sub = L"还没有图片 · 截图或复制图片后自动记一张";
    }
    if (pages > 1) sub += L" · " + std::to_wstring(g_clipPage + 1) + L"/" + std::to_wstring(pages) + L" 页";
    v.push_back({GC::LABEL, 0, {20,44,286,64}, sub, NULL});
    // 文字 / 图片两个页签（数据分文件存，零迁移）
    v.push_back({GC::BUTTON, IDC_CLIP_TAB_TEXT, {20,68,150,96}, L"文字 " + std::to_wstring(g_clipCount), NULL});
    v.push_back({GC::BUTTON, IDC_CLIP_TAB_IMG,  {156,68,286,96}, L"图片 " + std::to_wstring((int)g_clipImg.size()), NULL});
    v.push_back({GC::BUTTON, IDC_CLIP_IMGON,    {292,44,380,66}, g_clipImgOn ? L"记图片：开" : L"记图片：关", NULL});
    bool favSel = false;
    if (g_clipTab == 0) {
        // 搜索框 + 收藏按钮（图片页不搜索，位置留给收藏）
        v.push_back({GC::EDIT, IDC_CLIP_SEARCH, {20,100,300,126}, L"", NULL});
        favSel = (g_clipLastSel >= 0 && g_clipLastSel < g_clipCount && ClipFav(g_clip[g_clipLastSel]));
    } else {
        favSel = (g_clipImgSel >= 0 && g_clipImgSel < (int)g_clipImg.size() && g_clipImg[g_clipImgSel].fav);
    }
    v.push_back({GC::BUTTON, IDC_CLIP_FAV, {308,100,380,126}, favSel ? L"取消收藏" : L"★ 收藏", NULL});
    int first = g_clipPage * ClipPageSize();
    for (int i = 0; i < ClipPageSize(); i++) {
        int top = 132 + i * 32;
        if (g_clipTab == 0) {
            int idx = ClipVisAt(first + i);
            if (idx < 0) break;   // 只画有内容的条
            v.push_back({GC::BUTTON, IDC_CLIP_ROWBASE + i, {20, top, 380, top + 28}, ClipRowLabel(idx), NULL});
        } else {
            int idx = ClipImgVisAt(first + i);
            if (idx < 0) break;
            v.push_back({GC::BUTTON, IDC_CLIP_ROWBASE + i, {20, top, 380, top + 28}, ClipImgRowLabel(idx), NULL});
        }
    }
    // 底栏：粘贴回上一个窗口 / 暂停记录 / 关闭；清空 / 翻页
    v.push_back({GC::BUTTON, IDC_CLIP_PASTE, {20,392,200,422}, g_clipTab == 1 ? L"复制并粘贴回上一个窗口" : L"粘贴回上一个窗口", NULL});
    v.push_back({GC::BUTTON, IDC_CLIP_PAUSE, {206,392,294,422}, g_clipPaused ? L"恢复记录" : L"暂停记录", NULL});
    v.push_back({GC::BUTTON, IDC_CLIP_PAUSE30, {290,430,380,460}, L"暂停 30 分钟", NULL});
    v.push_back({GC::BUTTON, IDC_CLIP_CLOSE, {300,392,380,422}, L"关闭", NULL});
    v.push_back({GC::BUTTON, IDC_CLIP_CLEAR, {20,430,140,460}, L"清空历史", NULL});
    if (pages > 1) {
        v.push_back({GC::BUTTON, IDC_CLIP_PREV, {148,430,212,460}, L"上页", NULL});
        v.push_back({GC::BUTTON, IDC_CLIP_NEXT, {218,430,282,460}, L"下页", NULL});
    }
    return v;
}
// 图片行的 26×26 缩略图。放在控件循环之后自绘，避免把 GlassCtrl 结构再加字段。
static void DrawClipThumbs(Graphics& g, int w, int h) {
    if (g_clipTab != 1) return;
    (void)w; (void)h;
    int first = g_clipPage * ClipPageSize();
    for (int i = 0; i < ClipPageSize(); i++) {
        int idx = ClipImgVisAt(first + i);
        if (idx < 0) break;
        const ClipImgRec& r = g_clipImg[idx];
        Bitmap* b = NULL;
        auto it = g_thumbCache.find(r.file);
        if (it != g_thumbCache.end()) b = it->second;
        else {
            std::wstring tp = ClipThumbPath(r.file);
            if (GetFileAttributesW(tp.c_str()) == INVALID_FILE_ATTRIBUTES)
                ClipMakeThumb(ClipImgDir() + r.file, tp);      // 缩略图丢了就地补一张
            b = Bitmap::FromFile(tp.c_str());
            if (b && (b->GetLastStatus() != Ok || b->GetWidth() == 0)) { delete b; b = NULL; }
            g_thumbCache[r.file] = b;                          // 失败也缓存 NULL，避免每帧重试解码
        }
        if (!b) continue;
        int tw = (int)b->GetWidth(), th = (int)b->GetHeight();
        double s = 26.0 / (double)(tw > th ? tw : th);
        int dw = (int)(tw * s), dh = (int)(th * s);
        if (dw < 1) dw = 1;
        if (dh < 1) dh = 1;
        int boxRight = 374;
        int x = boxRight - dw, y = 132 + i * 32 + (28 - dh) / 2;
        SolidBrush white(Color(255, 255, 255, 255));           // 透明底图在深色面板上会糊成一团，垫白
        g.FillRectangle(&white, x - 1, y - 1, dw + 2, dh + 2);
        g.DrawImage(b, x, y, dw, dh);
        Pen pn(Color(210, 190, 175, 160), 1.0f);
        g.DrawRectangle(&pn, x - 1, y - 1, dw + 2, dh + 2);
    }
}

// 资源看护面板：数值行全部动态绘制（DrawResourceSheet），此处仅保留关闭按钮供点击命中
static const std::vector<GlassCtrl>& ResourceControls() {
    static std::vector<GlassCtrl> v;
    if (v.empty()) {
        v.push_back({GC::BUTTON, IDC_RES_CLOSE, {280,0,360,0}, L"关闭", NULL});   // 实际位置在 DrawResourceSheet 计算
    }
    return v;
}

// 专注模式：档位变量与相关函数实体定义在窗口过程之前，
// 菜单渲染（RenderGlassSheet）和命令分发（SheetWndProc）要先用到，这里前置。
static int g_focusMode = 0;              // 0=自动 1=始终开启 2=始终关闭
static bool g_focusManualOff = false;    // 用户右键手动恢复过：本次运行内不再自动收缩（档位保持不变）
static bool g_focusActive = false;       // 当前是否处于收缩态（小圆圈）
static ULONGLONG g_focusSnooze = 0;      // 右键恢复后的冷却截止时刻（GetTickCount64）
static std::wstring FocusModeText();
static void SetFocusModeReg(int mode);
static void CheckFocusMode(HWND hwnd);
static void EnterFocus(HWND hwnd);
static void LeaveFocus(HWND hwnd);

// 大橘口袋控件清单定义在窗口过程之后，渲染分发要先用到，这里前置
static const std::vector<GlassCtrl>& PocketControls();

// ================= 大橘皮肤面板（Daju_1 改版） =================
// 这一版解决「皮肤装多了列表就装不下、后面几套根本看不见」的问题，改动三件事：
//   1) 加「最大化 / 还原」：和「大橘之家」「大橘邮箱」同一套做法 —— 按物理工作区一步到位、
//      PrepFullBg 抓整幅底图、SheetRepaintNow 重排重绘，不做拉伸动画。
//      最大化时字号/行高按 g_skinScale 等比放大一点点（按钮也跟着变大一档），一屏能铺下 20 多套。
//   2) 加「磁贴视图」：每套皮肤一块带预览图的方块磁贴，点哪块换哪套；装十几套时比长条列表好找。
//   3) 装不下的部分用「上一页 / 下一页」翻页，行 id 与磁贴 id 都是连续段，
//      布局只由 SkinLayoutCalc 算一次，绘制 / 命中 / 点击三处共用，不会各画各的。
struct SkinLayout {
    int W, H, padX;
    int headTop, headH;
    int contentTop, contentBottom;
    int footTop, footBottom;
    int rowH, listRows;                              // 列表模式
    int tileW, tileH, tileGap, tileCols, tileRows;   // 磁贴模式
    int capacity;                                    // 一页能放几个（含「内建大橘」）
};

static SkinLayout SkinLayoutCalc() {
    SkinLayout L = SkinLayout();
    int W = (g_skinW > 200) ? g_skinW : 460;
    int H = (g_skinH > 200) ? g_skinH : 400;
    L.W = W; L.H = H;
    if (!g_skinMax) {
        // 小窗：保持原版 460×400 的骨架，只是把标题行右侧让出两个按钮的位置
        L.padX = 20; L.headTop = 8; L.headH = 30;
        L.contentTop = 44; L.contentBottom = 236;
        L.footTop = 246; L.footBottom = 276;
        if (g_skinTile) {
            // 小窗磁贴也走正方形：先按高度定边长（两行），再看宽度能排几列，能多放就多放
            int areaW = W - L.padX * 2;
            int areaH = L.contentBottom - L.contentTop;
            L.tileGap = 8;
            int side = (areaH - L.tileGap) / 2;
            L.tileW = side; L.tileH = side;
            L.tileCols = (areaW + L.tileGap) / (side + L.tileGap);
            L.tileRows = (areaH + L.tileGap) / (side + L.tileGap);
            if (L.tileCols < 1) L.tileCols = 1;
            if (L.tileRows < 1) L.tileRows = 1;
        } else {
            L.rowH = 32; L.listRows = 6;
        }
    } else {
        float sc = g_skinScale;
        L.padX = (int)(24 * sc); L.headTop = (int)(14 * sc); L.headH = (int)(34 * sc);
        L.contentTop = (int)(64 * sc);
        L.footBottom = H - (int)(18 * sc);
        L.footTop = L.footBottom - (int)(42 * sc);
        L.contentBottom = L.footTop - (int)(14 * sc);
        if (g_skinTile) {
            L.tileGap = (int)(14 * sc);
            L.tileW = (int)(176 * sc); L.tileH = L.tileW;   // 方块磁贴
            L.tileCols = (W - L.padX * 2 + L.tileGap) / (L.tileW + L.tileGap);
            if (L.tileCols < 1) L.tileCols = 1;
            L.tileRows = (L.contentBottom - L.contentTop + L.tileGap) / (L.tileH + L.tileGap);
            if (L.tileRows < 1) L.tileRows = 1;
        } else {
            L.rowH = (int)(40 * sc); L.listRows = 0;
        }
    }
    if (g_skinTile) {
        // 上限 24（磁贴 id 段只有 24 个），超出就整行砍，别出现半截的末行
        if (L.tileCols * L.tileRows > IDC_SKIN_ROWMAX) {
            L.tileRows = IDC_SKIN_ROWMAX / L.tileCols;
            if (L.tileRows < 1) L.tileRows = 1;
        }
        L.capacity = L.tileCols * L.tileRows;
    } else {
        if (L.listRows <= 0) L.listRows = (L.contentBottom - L.contentTop) / (L.rowH > 0 ? L.rowH : 1);
        if (L.listRows < 1) L.listRows = 1;
        L.capacity = L.listRows;
    }
    if (L.capacity > IDC_SKIN_ROWMAX) L.capacity = IDC_SKIN_ROWMAX;
    if (L.capacity < 1) L.capacity = 1;
    return L;
}
// slot = 本页里的第几格（0 起）→ 该格的屏幕矩形
static RECT SkinSlotRect(const SkinLayout& L, int slot) {
    if (g_skinTile) {
        int col = slot % L.tileCols, row = slot / L.tileCols;
        int x = L.padX + col * (L.tileW + L.tileGap);
        int y = L.contentTop + row * (L.tileH + L.tileGap);
        RECT r = { x, y, x + L.tileW, y + L.tileH };
        return r;
    }
    int y = L.contentTop + slot * L.rowH;
    RECT r = { L.padX, y, L.W - L.padX, y + L.rowH - 4 };
    return r;
}
static int SkinItemCount() { return 1 + (int)g_skinsList.size(); }
static int SkinPageCount() {
    SkinLayout L = SkinLayoutCalc();
    int n = SkinItemCount();
    return (n + L.capacity - 1) / L.capacity;
}
static std::wstring SkinItemName(int item) {
    if (item == 0) return L"大橘原皮";                  // 内建那套改名：大橘 → 大橘原皮
    int k = item - 1;
    if (k < 0 || k >= (int)g_skinsList.size()) return L"";
    std::wstring disp = SkinDisplayName(g_skinsList[k]);
    // 两个目录的 skin.ini name= 撞名时（比如 blucat 和「夜色蓝猫」都叫夜色蓝猫），
    // 光看名字分不清是哪一个：第一份保留显示名，后面的直接显示目录名，稳定不随选中变化
    for (size_t i = 0; i < g_skinsList.size(); ++i) {
        if ((int)i == k) continue;
        if (SkinDisplayName(g_skinsList[i]) == disp) {
            // 目录名和显示名不一样的那一份改用目录名区分（blucat ↔ 夜色蓝猫 这类），
            // 目录名本就等于显示名的那一份保持原样，两边永远能分清
            if (g_skinsList[k] != disp) return g_skinsList[k];
            break;
        }
    }
    return disp;
}
static bool SkinItemIsCurrent(int item) {
    if (item == 0) return g_skinName.empty();
    int k = item - 1;
    if (k < 0 || k >= (int)g_skinsList.size()) return false;
    return g_skinName == g_skinsList[k];
}
static std::wstring SkinRowText(int idx) {
    std::wstring disp = SkinItemName(idx);
    if (disp.empty()) return disp;
    if (SkinItemIsCurrent(idx)) disp += L"（当前）";
    return disp;
}

// 磁贴预览图缓存：按「皮肤目录名 + 边长」缓存，换皮肤/关面板时统一释放。
struct SkinThumbEntry { std::wstring key; int size; Bitmap* bmp; };
static std::vector<SkinThumbEntry> g_skinThumbs;
static void FreeSkinThumbs() {
    for (size_t i = 0; i < g_skinThumbs.size(); ++i) if (g_skinThumbs[i].bmp) delete g_skinThumbs[i].bmp;
    g_skinThumbs.clear();
}
static Bitmap* SkinThumbBmp(const std::wstring& dirName, int size) {
    if (size < 24) size = 24;
    if (size > 256) size = 256;
    for (size_t i = 0; i < g_skinThumbs.size(); ++i)
        if (g_skinThumbs[i].size == size && g_skinThumbs[i].key == dirName) return g_skinThumbs[i].bmp;
    Bitmap* src = NULL;
    if (dirName.empty()) {
        // 内建大橘的预览必须现从资源里读：g_idle0 是「当前生效的那套」，
        // 换了皮肤就被替换，直接用它会让「大橘原皮」那块磁贴显示成正在用的皮肤
        src = LoadPngResource(IDR_IDLE0);
    } else {
        std::wstring dir = SkinRoot() + dirName + L"\\";
        std::wstring p = SkinPicPath(dir, L"idle0");
        if (p.empty()) p = SkinPicPath(dir, L"squat2");
        if (p.empty()) p = SkinPicPath(dir, L"walk0");
        if (!p.empty()) src = LoadPngFile(p);
    }
    Bitmap* out = NULL;
    if (src) {
        out = new Bitmap(size, size, PixelFormat32bppPARGB);
        Graphics gs(out);
        gs.Clear(Color(0, 0, 0, 0));
        gs.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        double sw = (double)src->GetWidth(), sh = (double)src->GetHeight();
        if (sw > 0 && sh > 0) {
            double k = (size * 0.94) / (sw > sh ? sw : sh);   // 留一点边，别顶满
            int dw = (int)(sw * k), dh = (int)(sh * k);
            if (dw < 1) dw = 1; if (dh < 1) dh = 1;
            gs.DrawImage(src, RectF((float)((size - dw) / 2), (float)((size - dh) / 2), (float)dw, (float)dh),
                         0, 0, (float)src->GetWidth(), (float)src->GetHeight(), UnitPixel);
        }
        delete src;                                     // 两份都是自己 load 出来的，用完就删
    }
    SkinThumbEntry e; e.key = dirName; e.size = size; e.bmp = out;
    g_skinThumbs.push_back(e);
    return out;
}

// 皮肤面板控件清单：尺寸 / 视图 / 页码 / 皮肤数任一变化就重建（绘制与命中共用）
static const std::vector<GlassCtrl>& SkinControls() {
    static std::vector<GlassCtrl> v;
    static int bw = -999, bh = -999, bp = -1, bi = -1;
    static bool bmax = false, btile = false;
    if (!v.empty() && bw == g_skinW && bh == g_skinH && bmax == g_skinMax
        && btile == g_skinTile && bp == g_skinPage && bi == (int)g_skinsList.size()) return v;
    v.clear();
    bw = g_skinW; bh = g_skinH; bmax = g_skinMax; btile = g_skinTile;
    bp = g_skinPage; bi = (int)g_skinsList.size();

    SkinLayout L = SkinLayoutCalc();
    float sc = g_skinMax ? g_skinScale : 1.0f;
    int btnH = L.headH;
    int bwMax  = (int)(140 * sc); if (bwMax > 170) bwMax = 170;
    int bwTile = (int)(120 * sc); if (bwTile > 150) bwTile = 150;
    int gapBtn = (int)(8 * sc);   if (gapBtn < 6) gapBtn = 6;
    RECT rMax  = { L.W - L.padX - bwMax, L.headTop, L.W - L.padX, L.headTop + btnH };
    RECT rTile = { rMax.left - gapBtn - bwTile, L.headTop, rMax.left - gapBtn, L.headTop + btnH };

    v.push_back({GC::LABEL, 0, { L.padX, L.headTop, rTile.left - gapBtn, L.headTop + btnH },
                 L"大橘皮肤", NULL});
    v.push_back({GC::BUTTON, IDC_SKIN_TILE, rTile, g_skinTile ? L"列表" : L"磁贴", NULL});
    v.push_back({GC::BUTTON, IDC_SKIN_MAXTGL, rMax, g_skinMax ? L"还原" : L"最大化", NULL});

    // 内容区：列表行 或 磁贴块，一页最多 capacity 个
    int total = SkinItemCount();
    int base = g_skinPage * L.capacity;
    for (int slot = 0; slot < L.capacity; ++slot) {
        if (base + slot >= total) break;
        RECT r = SkinSlotRect(L, slot);
        if (g_skinTile) v.push_back({GC::BUTTON, IDC_SKIN_TILE0 + slot, r, L"", NULL});
        else           v.push_back({GC::BUTTON, IDC_SKIN_ROW0 + slot, r, L"", NULL});
    }

    // 底栏
    if (!g_skinMax) {
        v.push_back({GC::BUTTON, IDC_SKIN_IMPORT, {20, 246, 220, 276}, L"导入皮肤包", NULL});
        v.push_back({GC::BUTTON, IDC_SKIN_DIR,    {240, 246, 440, 276}, L"打开皮肤目录", NULL});
        // 小窗一页放不下时给翻页（原来 6 行 + 底栏占满，装到第 7 套就再也点不到）
        if (SkinPageCount() > 1) {
            wchar_t pg[32] = {0};
            swprintf_s(pg, 32, L"%d / %d", g_skinPage + 1, SkinPageCount());
            v.push_back({GC::BUTTON, IDC_SKIN_PREV, {20, 282, 170, 312}, L"上一页", NULL});
            v.push_back({GC::LABEL,  0,            {190, 282, 270, 312}, pg, NULL});
            v.push_back({GC::BUTTON, IDC_SKIN_NEXT, {290, 282, 440, 312}, L"下一页", NULL});
        }
        v.push_back({GC::BUTTON, IDC_SKIN_CLOSE,  {20, 318, 440, 352}, L"关闭", NULL});
    } else {
        int fh = L.footBottom - L.footTop;
        int wImp = (int)(150 * sc), wDir = (int)(170 * sc), wPg = (int)(84 * sc);
        RECT rImp = { L.padX, L.footTop, L.padX + wImp, L.footTop + fh };
        RECT rDir = { rImp.right + gapBtn, L.footTop, rImp.right + gapBtn + wDir, L.footTop + fh };
        v.push_back({GC::BUTTON, IDC_SKIN_IMPORT, rImp, L"导入皮肤包", NULL});
        v.push_back({GC::BUTTON, IDC_SKIN_DIR,    rDir, L"打开皮肤目录", NULL});
        RECT rClose = { L.W - L.padX - wImp, L.footTop, L.W - L.padX, L.footTop + fh };
        v.push_back({GC::BUTTON, IDC_SKIN_CLOSE, rClose, L"关闭", NULL});
        if (SkinPageCount() > 1) {
            RECT rNext = { rClose.left - gapBtn - wPg, L.footTop, rClose.left - gapBtn, L.footTop + fh };
            RECT rPrev = { rNext.left - gapBtn - wPg, L.footTop, rNext.left - gapBtn, L.footTop + fh };
            v.push_back({GC::BUTTON, IDC_SKIN_PREV, rPrev, L"上一页", NULL});
            v.push_back({GC::BUTTON, IDC_SKIN_NEXT, rNext, L"下一页", NULL});
        }
    }
    return v;
}
// 磁贴视图的方块（图片 + 名字 + 当前标记）：控件环里画的是空壳按钮，外观在这里补
static void DrawSkinSheet(Graphics& g, int W, int H) {
    if (!g_skinTile) return;
    SkinLayout L = SkinLayoutCalc();
    float us = g_uiScale; if (us < 0.70f) us = 0.70f; if (us > 1.20f) us = 1.20f;
    int total = SkinItemCount();
    int base = g_skinPage * L.capacity;
    int lh = (int)(L.tileW * 0.18); if (lh < 18) lh = 18; if (lh > 34) lh = 34;
    float fs = 12.5f * us;
    if (fs > (float)L.tileW * 0.135f) fs = (float)L.tileW * 0.135f;   // 小窗磁贴小，字号跟着压
    if (fs < 9.0f) fs = 9.0f;
    Font fn(L"Microsoft YaHei UI", fs, FontStyleRegular, UnitPixel);
    Font fc(L"Microsoft YaHei UI", fs, FontStyleBold, UnitPixel);
    StringFormat fmid; fmid.SetAlignment(StringAlignmentCenter); fmid.SetLineAlignment(StringAlignmentCenter);
    // 名字一行显示、超出就省略号，否则「夜色蓝猫（blucat）」这种长名会折行溢出卡片
    fmid.SetTrimming(StringTrimmingEllipsisCharacter);
    fmid.SetFormatFlags(StringFormatFlagsNoWrap);
    for (int slot = 0; slot < L.capacity; ++slot) {
        int item = base + slot;
        if (item >= total) break;
        RECT box = SkinSlotRect(L, slot);
        bool cur = SkinItemIsCurrent(item);
        bool hov = (g_hoverId == IDC_SKIN_TILE0 + slot);
        GraphicsPath p;
        AddRoundedRect(p, (float)box.left, (float)box.top, (float)(box.right - box.left), (float)(box.bottom - box.top), 12.0f);
        SolidBrush fill(hov ? Color(255, 252, 238, 222) : (cur ? Color(255, 255, 243, 229) : Color(225, 255, 255, 255)));
        g.FillPath(&fill, &p);
        Pen pen(cur ? Color(255, 235, 120, 60) : Color(150, 240, 180, 140), cur ? 2.2f : 1.0f);
        g.DrawPath(&pen, &p);

        // 预览图：正方形，居中放在上半部分
        int imgTop = box.top + 6, imgBottom = box.bottom - lh - 2;
        int imgH = imgBottom - imgTop;
        int imgW = box.right - box.left - 16;
        int side = (imgW < imgH ? imgW : imgH);
        if (side < 24) side = 24;
        Bitmap* th = SkinThumbBmp(item == 0 ? std::wstring() : g_skinsList[item - 1], side);
        if (th) {
            g.DrawImage(th, (int)(box.left + (box.right - box.left - side) / 2), imgTop + (imgH - side) / 2, side, side);
        }
        // 名字（当前的那套加个橙点 + 加粗）
        std::wstring name = SkinItemName(item);
        if (name.empty()) continue;
        if (cur) name = L"● " + name;
        RectF rf((float)box.left + 4, (float)(box.bottom - lh - 2), (float)(box.right - box.left) - 8, (float)lh);
        SolidBrush tb(cur ? Color(255, 200, 84, 30) : Color(255, 70, 60, 50));
        g.DrawString(name.c_str(), -1, (cur ? &fc : &fn), rf, &fmid, &tb);
    }
}


// ---------- 皮肤改名小窗（右键任一套皮肤弹出） ----------
static std::wstring SkinNameDefault(const std::wstring& dir);   // 定义在 SkinDisplayName 之后
static const std::vector<GlassCtrl>& SkinNameControls() {
    static std::vector<GlassCtrl> v;
    if (v.empty()) {
        v.push_back({GC::LABEL, 0, {20, 14, 300, 38}, L"给这套皮肤起个名字", NULL});
        v.push_back({GC::EDIT, IDC_SKN_EDIT, {20, 48, 300, 82}, L"", NULL});
        v.push_back({GC::BUTTON, IDC_SKN_OK,    {20, 96, 120, 128}, L"确定", NULL});
        v.push_back({GC::BUTTON, IDC_SKN_DEF,   {130, 96, 220, 128}, L"默认名", NULL});
        v.push_back({GC::BUTTON, IDC_SKN_CLOSE, {230, 96, 300, 128}, L"取消", NULL});
    }
    return v;
}

// ---------- 皮肤右键小菜单（右键某套皮肤弹出：重命名 / 删除） ----------
static const std::vector<GlassCtrl>& SkinMenuControls() {
    static std::vector<GlassCtrl> v;
    if (v.empty()) {
        v.push_back({GC::LABEL, 0, {16, 10, 244, 34}, L"", NULL});
        v.push_back({GC::BUTTON, IDC_SKNM_RENAME, {16, 40, 244, 74}, L"重命名这套皮肤", NULL});
        v.push_back({GC::BUTTON, IDC_SKNM_DEL,    {16, 80, 244, 114}, L"删除这套皮肤", NULL});
        v.push_back({GC::BUTTON, IDC_SKNM_CLOSE,  {16, 120, 244, 148}, L"取消", NULL});
    }
    return v;
}

// ---------- 音量小窗（点菜单「音量」弹出，4 档任选） ----------
static const std::vector<GlassCtrl>& VolControls() {
    static std::vector<GlassCtrl> v;
    if (v.empty()) {
        v.push_back({GC::LABEL, 0, {20,12,280,36}, L"音量", NULL});
        for (int i = 0; i < 4; ++i)
            v.push_back({GC::BUTTON, IDC_VOL_ROW0 + i, {20, 46 + 38 * i, 280, 78 + 38 * i}, L"", NULL});
        v.push_back({GC::BUTTON, IDC_VOL_CLOSE, {20,204,280,236}, L"关闭", NULL});
    }
    return v;
}
static std::wstring VolRowText(int idx) {
    if (idx < 0 || idx > 3) return L"";
    wchar_t b[96];
    swprintf(b, 96, L"%ls%ls", VolLevelName(idx), (g_volLevel == idx) ? L"（当前）" : L"");
    std::wstring t = b;
    if (idx > 0) { swprintf(b, 96, L"  · %d%%", VolPercent(idx)); t += b; }
    return t;
}

// ---------- 人声播报小窗（菜单「人声播报」打开） ----------
static const std::vector<GlassCtrl>& VoiceControls() {
    static std::vector<GlassCtrl> v;
    if (v.empty()) {
        v.push_back({GC::LABEL, 0, {20,12,440,38}, L"人声播报 · 音色设置", NULL});
        v.push_back({GC::BUTTON, IDC_VOICE_TOGGLE, {20,44,440,76}, L"", NULL});       // 动态：人声播报：开/关
        for (int i = 0; i < 5; ++i)
            v.push_back({GC::BUTTON, IDC_VOICE_ROW0 + i, {20, 84 + 34 * i, 440, 112 + 34 * i}, L"", NULL});
        v.push_back({GC::LABEL, 0, {20,262,120,290}, L"音调", NULL});
        v.push_back({GC::RADIO, IDC_VOICE_PITCH_LO,  {130,262,240,290}, L"低", NULL});
        v.push_back({GC::RADIO, IDC_VOICE_PITCH_MID, {250,262,360,290}, L"中", NULL});
        v.push_back({GC::RADIO, IDC_VOICE_PITCH_HI,  {370,262,440,290}, L"高", NULL});
        v.push_back({GC::LABEL, 0, {20,300,120,328}, L"语速", NULL});
        v.push_back({GC::RADIO, IDC_VOICE_RATE_LO,  {130,300,240,328}, L"慢", NULL});
        v.push_back({GC::RADIO, IDC_VOICE_RATE_MID, {250,300,360,328}, L"中", NULL});
        v.push_back({GC::RADIO, IDC_VOICE_RATE_HI,  {370,300,440,328}, L"快", NULL});
        v.push_back({GC::BUTTON, IDC_VOICE_PREVIEW, {20,342,340,374}, L"试听当前音色", NULL});
        v.push_back({GC::BUTTON, IDC_VOICE_CLOSE,   {20,386,440,420}, L"关闭", NULL});
    }
    return v;
}
// 音色行文字：本机系统语音列表，点一行即切换并试听
static std::wstring VoiceRowText(int idx) {
    TtsEnsure();                      // 第一次打开面板时才枚举，避免启动时拖慢
    if (idx < 0 || idx >= (int)g_ttsVoiceNames.size()) return L"（本机只有这些语音）";
    std::wstring t = g_ttsVoiceNames[idx];
    if (idx == g_ttsVoiceIdx) t += L"（当前）";
    if (idx == 0 && g_ttsVoiceNames.size() > 1) t += L"  · 默认";
    return t;
}

// ---------- 大橘邮箱小窗（菜单「大橘邮箱」打开） ----------
static std::wstring g_mailAddr, g_mailPass, g_mailHost;
static int  g_mailPort = 993;
static std::wstring g_mailSmtpHost = L"smtp.qq.com";   // 发信用
static int  g_mailSmtpPort = 465;
static std::wstring g_mailSmtpPortTxt = L"465";
static std::wstring g_mailPresetName;                  // 当前选的服务商预设名
static int  g_mailAcc = 0;                             // 当前在看第几个账户（0..2，第五轮：最多 3 个）
static bool g_mailOn   = true;            // 新邮件人声提醒开关
static std::wstring g_mailStatus = L"还没检查过";
static std::wstring g_mailLast   = L"（还没有新邮件）";
static std::wstring g_mailPortTxt;        // 端口编辑缓冲
static std::wstring MailFieldText(int id);

// ---------- 邮件列表窗 + 读整封 ----------
// 口径：列表窗只负责「最近 8 封」的浏览，点一封开二级窗口看全文。
// 正文一律按纯文本显示（HTML 邮件转文本），不引入任何渲染器。
struct MailItem { std::wstring uid, from, subj, date, body; bool bodyLoaded; bool spam; };
static std::vector<MailItem> g_mailItems;
static std::vector<std::wstring> g_mailBodyLines;   // 当前这封折行后的正文（读信窗滚动用）
static std::vector<std::wstring> g_mailLinks;      // 正文里抽出来的网址（读信窗上排按钮，点了就跳）
static std::wstring g_mailBodyRaw;                  // 未折行的正文：窗口改宽改高时按新宽度重排
static std::wstring g_mailTransRaw;                 // 译文（未折行）；空 = 还没翻译过
static bool g_mailShowTrans = false;                // 读信窗此刻显示的是译文
static bool g_mailTransBusy = false;                // 翻译请求在跑
static int  g_mlPage = 0;                           // 列表翻页：0=最新一页，往旧翻 +1
static int  g_mailSel = -1;                        // 正在看第几封（对应 g_mailItems 下标）
static int  g_mailScr = 0;                         // 读信窗已上翻多少行
static std::wstring g_mailListMsg = L"还没拉过，点「刷新」收一次";
static HWND g_mailListWnd = NULL, g_mailViewWnd = NULL;
static bool g_mailFetching = false;
static bool g_mailSpamHide = true;     // 列表窗默认把判为广告的邮件收起来（第五轮：广告拦截）
static bool g_mailSpamOn   = true;     // 广告拦截总开关
// 大橘邮箱只有一个主窗（三个页签：看邮箱 / 发邮件 / 设置），点菜单直接开它
static int g_mailTab = 0;              // 0=看邮箱 1=发邮件 2=设置
static std::wstring g_mcTo, g_mcSubj, g_mcBody, g_mcStatus;   // 发邮件页的三个输入 + 状态行
// 两个邮件窗口都是可缩放的真窗口，控件表按当前客户区重排
static int g_mvW = 640, g_mvH = 560, g_mvRows = 16;   // 读信窗
static int g_mlW = 560, g_mlH = 420, g_mlRows = 8;    // 列表窗
// 拖边缘缩放时的临时状态（两个邮件窗口共用一套）
static HWND g_mailResizeWnd = NULL;
static int  g_mailResizeEdge = 0;     // 1=左 2=右 4=上 8=下
static RECT g_mailResizeRect = {0,0,0,0};
static POINT g_mailResizePt = {0,0};

static std::wstring MailClipText(const std::wstring& s, size_t n) {
    return s.size() <= n ? s : s.substr(0, n) + L"…";
}
// 从 URL 里取出站点名（协议头之后到第一个 / 之前），点链接前给用户看一眼到底要去哪个站
static std::wstring MailDomainOf(const std::wstring& u) {
    size_t a = u.find(L"://");
    size_t b = (a == std::wstring::npos) ? 0 : a + 3;
    size_t e = u.find_first_of(L"/?#", b);
    std::wstring d = u.substr(b, (e == std::wstring::npos ? u.size() : e) - b);
    if (!d.empty() && d[0] == L'@') d.erase(0, 1);          // mailto:xxx@域名 的写法
    size_t at = d.find(L'@');
    if (at != std::wstring::npos) d = d.substr(at + 1);
    return d.empty() ? u : d;
}
static std::wstring MailShortFrom(const std::wstring& f) {
    size_t a = f.find(L'<');
    std::wstring s = (a == std::wstring::npos) ? f : f.substr(0, a);
    while (!s.empty() && (s.back() == L' ' || s.back() == L'"' || s.back() == L'\t')) s.pop_back();
    return s.empty() ? f : s;
}
// 可见行：默认把判为广告的邮件收起来（点「显示广告」放出来）
static std::vector<int> MailVisibleIdx() {
    std::vector<int> v;
    for (size_t i = 0; i < g_mailItems.size(); ++i)
        if (!(g_mailSpamHide && g_mailItems[i].spam)) v.push_back((int)i);
    return v;
}
static int MailVisibleCount() { return (int)MailVisibleIdx().size(); }
static std::wstring MailRowText(int row) {
    std::vector<int> vis = MailVisibleIdx();
    if (row == 0 && vis.empty()) return g_mailItems.empty() ? L"（还没有邮件，点「刷新」收一次）"
                                                            : L"（广告都被收起来了，点「显示广告」看）";
    if (row < 0 || row >= (int)vis.size()) return L"";
    const MailItem& it = g_mailItems[(size_t)vis[row]];
    std::wstring pre = it.spam ? L"[广告] " : L"";
    return std::to_wstring(row + 1) + L". " + pre + MailClipText(MailShortFrom(it.from), 12)
         + L" · " + MailClipText(it.subj.empty() ? L"(无主题)" : it.subj, 26)
         + L" · " + MailClipText(it.date, 16);
}
static std::wstring MailListTitleText() {
    std::wstring lab = MailAccLabel(g_mailAcc);
    if (lab.size() > 2 && lab.compare(0, 2, L"● ") == 0) lab = lab.substr(2);
    return L"大橘邮箱 · 最近邮件（" + lab + L"）";
}
// 大橘邮箱主窗（一个窗三个页签：看邮箱 / 发邮件 / 设置），全部控件按窗口尺寸重排
static const std::vector<GlassCtrl>& MailListControls() {
    static std::vector<GlassCtrl> v;
    v.clear();
    int W = (g_mlW > 500) ? g_mlW : 900;
    int H = (g_mlH > 380) ? g_mlH : 640;
    if (W < 760) W = 760;
    if (H < 560) H = 560;
    const int BOTTOM = 52, ROW_H = 34;
    v.push_back({GC::LABEL,  IDC_ML_TITLE,  {20,8,W-180,38}, L"", NULL});
    v.push_back({GC::BUTTON, IDC_ML_MIN,    {W-168,8,W-124,38}, L"—", NULL});
    v.push_back({GC::BUTTON, IDC_ML_MAX,    {W-118,8,W-74,38},  L"□", NULL});
    v.push_back({GC::BUTTON, IDC_ML_CLOSE,  {W-68,8,W-20,38},   L"✕", NULL});
    // 页签条：两个页签（邮箱 / 设置）——看邮箱与发邮件合并成一页，左右分栏
    int tabW = (W - 40) / 2;
    v.push_back({GC::BUTTON, IDC_MAILTAB_LIST, {20,44,20+tabW-8,74}, L"", NULL});
    v.push_back({GC::BUTTON, IDC_MAILTAB_SET,  {20+tabW,44,W-20,74}, L"", NULL});

    if (g_mailTab == 0) {                       // ---------- 邮箱（左列表 / 右写信） ----------
        int leftW = (int)((W - 40 - 24) * 0.42);
        if (leftW < 300) leftW = 300;
        if (leftW > 470) leftW = 470;
        int x1 = 20 + leftW;                    // 列表列右边界
        int rx0 = x1 + 24, rx1 = W - 20;        // 写信列左右边界
        // 最大化后窗口能到 1900+ 宽，右栏若直接拉到 W-20，收件人/主题/正文会被摊成几条超长横条，
        // 按钮也被拉长（这就是"拉伸太大"的来源）。右栏宽度封顶 640，多出来的宽度留白。
        if (rx1 - rx0 > 640) rx1 = rx0 + 640;
        // 左列：状态（右侧给两个翻页钮留位）+ 邮件行 + 底部两钮
        v.push_back({GC::LABEL, IDC_ML_STATUS, {20,80,x1-160,104}, L"", NULL});
        v.push_back({GC::BUTTON, IDC_ML_PREV,  {x1-156,80,x1-84,104}, L"", NULL});
        v.push_back({GC::BUTTON, IDC_ML_NEXT,  {x1-80,80,x1,104}, L"", NULL});
        int rowsTop = 110;
        int rows = (H - BOTTOM - rowsTop) / ROW_H;
        if (rows > IDC_ML_ROWMAX2) rows = IDC_ML_ROWMAX2;
        if (rows < 3) rows = 3;
        g_mlRows = rows;
        // 窗口变矮/广告开关变化后页数会缩水，别让 g_mlPage 停在一个空页上
        if (g_mlPage > 0 && g_mlPage * rows >= MailVisibleCount()) g_mlPage = 0;
        for (int i = 0; i < rows; ++i)
            v.push_back({GC::BUTTON, IDC_ML_ROW0 + i, {20, rowsTop + i * ROW_H, x1, rowsTop + 30 + i * ROW_H}, L"", NULL});
        int lHalf = 20 + (leftW - 8) / 2;
        v.push_back({GC::BUTTON, IDC_ML_REFRESH,  {20,H-BOTTOM,lHalf,H-18}, L"刷新（去收一次）", NULL});
        v.push_back({GC::BUTTON, IDC_ML_SPAMSHOW, {lHalf+8,H-BOTTOM,x1,H-18}, L"", NULL});
        // 右列：收件人 / 主题 / 正文 + 发送 + 状态
        v.push_back({GC::LABEL,  0,             {rx0,80,rx0+52,104}, L"收件人", NULL});
        v.push_back({GC::BUTTON, IDC_MC_TO,     {rx0+56,80,rx1,104}, L"", NULL});
        v.push_back({GC::LABEL,  0,             {rx0,108,rx0+52,132}, L"主题", NULL});
        v.push_back({GC::BUTTON, IDC_MC_SUBJ,   {rx0+56,108,rx1,132}, L"", NULL});
        v.push_back({GC::LABEL,  0,             {rx0,136,rx0+52,160}, L"正文", NULL});
        v.push_back({GC::BUTTON, IDC_MC_BODY,   {rx0+56,136,rx1,H-92}, L"", NULL});
        v.push_back({GC::BUTTON, IDC_MC_SEND,   {rx0,H-BOTTOM,rx0+96,H-18}, L"发送", NULL});
        v.push_back({GC::LABEL,  IDC_MC_STATUS, {rx0+102,H-BOTTOM,rx1,H-18}, L"", NULL});
    } else {                                    // ---------- 设置 ----------
        int w3 = (W - 40 - 12) / 3;
        v.push_back({GC::BUTTON, IDC_MAIL_ACC0, {20,88,20+w3,116}, L"", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_ACC1, {26+w3,88,26+w3*2,116}, L"", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_ACC2, {32+w3*2,88,W-20,116}, L"", NULL});
        int pw = (W - 40 - 30) / 6;
        v.push_back({GC::BUTTON, IDC_MAIL_P_QQ,     {20,120,20+pw-4,148}, L"QQ邮箱", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_P_163,    {20+pw,120,20+pw*2-4,148}, L"163邮箱", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_P_126,    {20+pw*2,120,20+pw*3-4,148}, L"126邮箱", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_P_OL,     {20+pw*3,120,20+pw*4-4,148}, L"Outlook", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_P_GMAIL,  {20+pw*4,120,20+pw*5-4,148}, L"Gmail", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_P_CUSTOM, {20+pw*5,120,W-20,148}, L"自定义", NULL});
        v.push_back({GC::LABEL,  0, {20,154,150,178}, L"邮箱地址", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_ADDR, {156,154,W-20,178}, L"", NULL});
        v.push_back({GC::LABEL,  0, {20,182,150,206}, L"授权码", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_PASS, {156,182,W-20,206}, L"", NULL});
        v.push_back({GC::LABEL,  0, {20,210,150,234}, L"收信 IMAP", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_HOST, {156,210,W/2+10,234}, L"", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_PORT, {W/2+18,210,W-20,234}, L"", NULL});
        v.push_back({GC::LABEL,  0, {20,238,150,262}, L"发信 SMTP", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_SMTP, {156,238,W/2+10,262}, L"", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_SMTP_PORT, {W/2+18,238,W-20,262}, L"", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_TOGGLE, {20,268,W-20,296}, L"", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_SPAM,    {20,302,W/2+10,330}, L"", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_SPAMAPI, {W/2+18,302,W-20,330}, L"", NULL});
        v.push_back({GC::LABEL,  IDC_MAIL_STATUS, {20,336,W-20,360}, L"", NULL});
        v.push_back({GC::LABEL,  IDC_MAIL_LAST,   {20,362,W-20,386}, L"", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_CHECK,  {20,392,240,424}, L"检查新邮件", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_SAVE,   {248,392,560,424}, L"保存并记住", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_ACCDEL, {568,392,W-20,424}, L"删除本账户", NULL});
        // b20：删除前的自动备份可以一键找回，整行放在删除下面（原 256 高布局下方正好空着）
        v.push_back({GC::BUTTON, IDC_MAIL_ACCREST,{20,430,W-20,462}, L"", NULL});
    }
    return v;
}
// 读信窗控件：正文区随窗口长高、折行宽度随窗口变宽，链接行与底排贴着下边
static const std::vector<GlassCtrl>& MailViewControls() {
    static std::vector<GlassCtrl> v;
    v.clear();
    int W = g_mvW, H = g_mvH;
    int bodyTop = 74;
    int linkTop = H - 52 - 42;          // 底排 52 高，链接行再上让 40
    int bodyBottom = linkTop - 6;
    int rows = (bodyBottom - bodyTop) / 20;
    if (rows < 3) rows = 3;
    g_mvRows = rows;
    v.push_back({GC::LABEL,  IDC_MV_TITLE, {20,8,W-180,40}, L"", NULL});
    v.push_back({GC::BUTTON, IDC_MV_MIN,   {W-168,8,W-124,38}, L"—", NULL});
    v.push_back({GC::BUTTON, IDC_MV_MAX,   {W-118,8,W-74,38},  L"□", NULL});
    v.push_back({GC::BUTTON, IDC_MV_CLOSE, {W-68,8,W-20,38},   L"✕", NULL});
    v.push_back({GC::LABEL,  IDC_MV_HEAD,  {20,44,W-20,70}, L"", NULL});
    v.push_back({GC::TEXT,   IDC_MV_TEXT,  {20,bodyTop,W-20,bodyBottom}, L"", NULL});
    // 正文里的网址抽成最多 3 个按钮，点一下按「网页跳转」设置直接跳
    int lw = (W - 40 - 16) / 3;
    v.push_back({GC::BUTTON, IDC_MV_LINK0, {20, linkTop, 20 + lw, linkTop + 30}, L"", NULL});
    v.push_back({GC::BUTTON, IDC_MV_LINK1, {20 + lw + 8, linkTop, 20 + lw * 2 + 8, linkTop + 30}, L"", NULL});
    v.push_back({GC::BUTTON, IDC_MV_LINK2, {20 + lw * 2 + 16, linkTop, W - 20, linkTop + 30}, L"", NULL});
    // 底排：窗口最小 640 宽，按 96/76/102/… 固定宽度排，剩下的给「返回列表」，不再是统一拉伸
    int backL = W - 250;
    if (backL < 300) backL = 300;
    v.push_back({GC::BUTTON, IDC_MV_UP,    {20,H-52,96,H-18},   L"上翻", NULL});
    v.push_back({GC::BUTTON, IDC_MV_DOWN,  {100,H-52,176,H-18}, L"下翻", NULL});
    v.push_back({GC::BUTTON, IDC_MV_COPY,  {180,H-52,282,H-18}, L"复制正文", NULL});
    v.push_back({GC::BUTTON, IDC_MV_TRANS, {286,H-52,backL-8,H-18}, L"", NULL});
    v.push_back({GC::BUTTON, IDC_MV_BACK,  {backL,H-52,W-140,H-18}, L"返回列表", NULL});
    return v;
}
static std::wstring MailLinkLabel(int i) {
    if (i < 0 || i >= (int)g_mailLinks.size()) return L"";
    return L"打开：" + MailClipText(g_mailLinks[(size_t)i], 28);
}
static const int MAIL_VIEW_ROWS = 16;              // 兼容旧引用：实际用 g_mvRows（随窗口高度算）
// 正文里有没有中文：没有就翻成中文，有就翻成英文（邮件大多是英文，默认落到中文）
static bool MailHasCjk(const std::wstring& s) {
    for (wchar_t c : s) if (c >= 0x4E00 && c <= 0x9FFF) return true;
    return false;
}
static std::wstring MailTransBtnText() {
    if (g_mailTransBusy) return L"翻译中…";
    if (g_mailShowTrans && !g_mailTransRaw.empty()) return L"看原文";
    if (!g_mailTransRaw.empty()) return L"看译文";
    return MailHasCjk(g_mailBodyRaw) ? L"翻译成英文" : L"翻译成中文";
}
// 列表翻页：共几页
static int MailPageCount() {
    int rows = g_mlRows > 0 ? g_mlRows : IDC_ML_ROWMAX;
    int n = MailVisibleCount();
    int pages = (n + rows - 1) / rows;
    return pages < 1 ? 1 : pages;
}
static std::wstring MailPageBtnText(bool older) {
    int pages = MailPageCount();
    if (pages <= 1) return older ? L"更早" : L"较新";
    int idx = older ? g_mlPage : g_mlPage;
    if (older) return (idx + 1 < pages) ? L"更早 ⟵" : L"到头了";
    return (idx > 0) ? L"⟶ 较新" : L"最新";
}
static std::wstring MailViewTitleText() {
    if (g_mailSel < 0 || g_mailSel >= (int)g_mailItems.size()) return L"邮件";
    const MailItem& it = g_mailItems[g_mailSel];
    return MailClipText(it.subj.empty() ? L"(无主题)" : it.subj, 46);
}
static std::wstring MailViewHeadText() {
    if (g_mailSel < 0 || g_mailSel >= (int)g_mailItems.size()) return L"";
    const MailItem& it = g_mailItems[g_mailSel];
    return L"发件人：" + MailClipText(MailShortFrom(it.from), 40) + L"   ·   " + it.date;
}
static std::wstring MailViewBodyText() {
    if (g_mailBodyLines.empty()) return L"（这封还没取到正文）";
    std::wstring out;
    int rows = g_mvRows > 0 ? g_mvRows : MAIL_VIEW_ROWS;
    for (int i = g_mailScr; i < (int)g_mailBodyLines.size() && i < g_mailScr + rows; ++i) {
        if (!out.empty()) out += L"\n";
        out += g_mailBodyLines[i];
    }
    return out;
}

static const std::vector<GlassCtrl>& MailControls() {
    static std::vector<GlassCtrl> v;
    if (v.empty()) {
        v.push_back({GC::LABEL, 0, {20,8,440,32}, L"大橘邮箱 · 选账户 → 选服务商 → 填地址和授权码", NULL});
        // 第五轮：最多 3 个账户，点空账户就是新建，点「删除本账户」清掉当前这个
        v.push_back({GC::BUTTON, IDC_MAIL_ACC0, {20,36,156,64},  L"", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_ACC1, {162,36,300,64}, L"", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_ACC2, {306,36,440,64}, L"", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_P_QQ,     {20,70,86,96},  L"QQ邮箱", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_P_163,    {92,70,158,96}, L"163邮箱", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_P_126,    {164,70,230,96}, L"126邮箱", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_P_OL,     {236,70,302,96}, L"Outlook", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_P_GMAIL,  {308,70,374,96}, L"Gmail", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_P_CUSTOM, {380,70,440,96}, L"自定义", NULL});
        v.push_back({GC::LABEL, 0, {20,100,124,124}, L"邮箱地址", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_ADDR, {130,100,440,124}, L"", NULL});
        v.push_back({GC::LABEL, 0, {20,130,124,154}, L"授权码", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_PASS, {130,130,440,154}, L"", NULL});
        v.push_back({GC::LABEL, 0, {20,160,124,184}, L"收信 IMAP", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_HOST, {130,160,296,184}, L"", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_PORT, {306,160,440,184}, L"", NULL});
        v.push_back({GC::LABEL, 0, {20,190,124,214}, L"发信 SMTP", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_SMTP, {130,190,296,214}, L"", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_SMTP_PORT, {306,190,440,214}, L"", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_TOGGLE, {20,218,440,246}, L"", NULL});
        v.push_back({GC::LABEL, IDC_MAIL_STATUS, {20,250,440,274}, L"", NULL});
        v.push_back({GC::LABEL, IDC_MAIL_LAST,   {20,276,440,300}, L"", NULL});
        // 第五轮：广告邮件自动拦截（本地规则先跑，接 API 后升级为模型判定）
        v.push_back({GC::BUTTON, IDC_MAIL_SPAM,    {20,304,232,332}, L"", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_SPAMAPI, {242,304,440,332}, L"AI 过滤：未接 API", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_CHECK, {20,338,220,370}, L"检查新邮件", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_LIST,  {230,338,440,370}, L"看邮件", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_SAVE,  {20,376,240,408}, L"保存并记住", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_ACCDEL, {246,376,440,408}, L"删除本账户", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_ACCREST,{20,414,300,446}, L"", NULL});
        v.push_back({GC::BUTTON, IDC_MAIL_CLOSE, {306,414,440,446}, L"关闭", NULL});
    }
    return v;
}
static std::wstring MailFieldText(int id) {
    if (id == IDC_MAIL_ADDR) return g_mailAddr.empty() ? L"（点这里填，如 you@qq.com）" : g_mailAddr;
    if (id == IDC_MAIL_PASS) {
        if (g_mailPass.empty()) return L"（点这里填授权码，不是登录密码）";
        if (g_editTarget == IDC_MAIL_PASS) return g_mailPass;
        std::wstring m(g_mailPass.size() > 12 ? 12 : g_mailPass.size(), L'*');
        return m + L"（已加密保存）";
    }
    if (id == IDC_MAIL_HOST) return g_mailHost.empty() ? L"（imap.qq.com）" : g_mailHost;
    if (id == IDC_MAIL_PORT) {
        if (g_editTarget == IDC_MAIL_PORT) return g_mailPortTxt;
        wchar_t b[16]; swprintf(b, 16, L"%d", g_mailPort); return b;
    }
    if (id == IDC_MAIL_SMTP) return g_mailSmtpHost.empty() ? L"（smtp.qq.com）" : g_mailSmtpHost;
    if (id == IDC_MAIL_SMTP_PORT) {
        if (g_editTarget == IDC_MAIL_SMTP_PORT) return g_mailSmtpPortTxt;
        wchar_t b[16]; swprintf(b, 16, L"%d", g_mailSmtpPort); return b;
    }
    if (id == IDC_MAIL_TOGGLE) return g_mailOn ? L"新邮件提醒：开（点一下关掉）" : L"新邮件提醒：关（点一下打开）";
    if (id == IDC_MAIL_STATUS) return g_mailStatus;
    if (id == IDC_MAIL_LAST)   return g_mailLast;
    if (id == IDC_MAIL_ACCDEL) return L"删除本账户（会先备份，可恢复）";
    if (id == IDC_MAIL_ACCREST) return MailAccBackupLabel();
    return L"";
}
// 服务商预设。中文厂商（QQ/163/126）走 465 加密发信，
// Outlook / Gmail 只有 587 STARTTLS 或 465 SSL 两条路，这里统一用各自最稳的一档。
static void ApplyMailPreset(int id) {
    struct P { int id; const wchar_t* name; const wchar_t* imap; int iport; const wchar_t* smtp; int sport; };
    static const P ps[] = {
        { IDC_MAIL_P_QQ,     L"QQ邮箱",  L"imap.qq.com",             993, L"smtp.qq.com",             465 },
        { IDC_MAIL_P_163,    L"163邮箱", L"imap.163.com",            993, L"smtp.163.com",            465 },
        { IDC_MAIL_P_126,    L"126邮箱", L"imap.126.com",            993, L"smtp.126.com",            465 },
        { IDC_MAIL_P_OL,     L"Outlook", L"outlook.office365.com",   993, L"smtp.office365.com",      587 },
        { IDC_MAIL_P_GMAIL,  L"Gmail",   L"imap.gmail.com",          993, L"smtp.gmail.com",          465 },
    };
    if (id == IDC_MAIL_P_CUSTOM) {
        g_mailPresetName = L"自定义";
        g_mailStatus = L"自定义：自己填收信 / 发信服务器和端口";
        return;
    }
    for (const P& p : ps) {
        if (p.id != id) continue;
        g_mailHost = p.imap;      g_mailPort = p.iport;
        g_mailSmtpHost = p.smtp;  g_mailSmtpPort = p.sport;
        wchar_t b[16]; swprintf(b, 16, L"%d", p.sport); g_mailSmtpPortTxt = b;
        swprintf(b, 16, L"%d", p.iport);
        g_mailPresetName = p.name;
        g_mailStatus = std::wstring(L"已选 ") + p.name + L"：收 " + p.imap + L" / 发 " + p.smtp;
        return;
    }
}

// b20：地址和服务商不匹配是真实踩过的坑（账户2 填了 daju2@example.com 却配 smtp.qq.com）。
// 已知域名就给出对应 IMAP/SMTP，保存时提醒一句，避免"看着填好了、其实永远收不到"。
struct MailProv { const wchar_t* dom; const wchar_t* imap; int iport; const wchar_t* smtp; int sport; const wchar_t* name; };
static const MailProv* MailProvByAddr(const std::wstring& addr) {
    static const MailProv ps[] = {
        { L"@qq.com",      L"imap.qq.com",          993, L"smtp.qq.com",       465, L"QQ邮箱"  },
        { L"@163.com",     L"imap.163.com",         993, L"smtp.163.com",      465, L"163邮箱" },
        { L"@126.com",     L"imap.126.com",         993, L"smtp.126.com",      465, L"126邮箱" },
        { L"@gmail.com",   L"imap.gmail.com",       993, L"smtp.gmail.com",    465, L"Gmail"   },
        { L"@outlook.com", L"outlook.office365.com",993, L"smtp.office365.com",587, L"Outlook" },
        { L"@hotmail.com", L"outlook.office365.com",993, L"smtp.office365.com",587, L"Outlook" },
        { L"@live.com",    L"outlook.office365.com",993, L"smtp.office365.com",587, L"Outlook" },
    };
    std::wstring low = addr;
    for (auto& c : low) if (c >= L'A' && c <= L'Z') c = (wchar_t)(c + 32);
    for (const MailProv& p : ps) {
        size_t l = wcslen(p.dom);
        if (low.size() >= l && low.compare(low.size() - l, l, p.dom) == 0) return &p;
    }
    return nullptr;
}
// 保存前的一致性检查：返回 false 表示用户选择"先不改"
static bool MailAddrHostCheck(HWND owner) {
    const MailProv* p = MailProvByAddr(g_mailAddr);
    if (!p) return true;                                   // 自定义域名：不猜，直接放行
    std::wstring lowHost = g_mailHost;
    for (auto& c : lowHost) if (c >= L'A' && c <= L'Z') c = (wchar_t)(c + 32);
    if (lowHost == p->imap && g_mailSmtpHost == p->smtp) return true;
    std::wstring msg = L"地址是 " + g_mailAddr + L"（" + p->name + L"），但现在填的是：\n\n收信 "
                     + (g_mailHost.empty() ? L"（空）" : g_mailHost) + L"  发信 "
                     + (g_mailSmtpHost.empty() ? L"（空）" : g_mailSmtpHost)
                     + L"\n\n按这个服务商应该是：收 " + p->imap + L" / 发 " + p->smtp + L"。\n"
                     L"点「是」换成正确服务器；点「否」保留你填的（自定义反代之类可以保留）。";
    if (MessageBoxW(owner, msg.c_str(), L"服务器和邮箱对不上", MB_YESNO | MB_ICONQUESTION) == IDYES) {
        g_mailHost = p->imap; g_mailPort = p->iport;
        g_mailSmtpHost = p->smtp; g_mailSmtpPort = p->sport;
        g_mailSmtpPortTxt = std::to_wstring(g_mailSmtpPort);
        g_mailPortTxt = std::to_wstring(g_mailPort);
        g_mailPresetName = p->name;
    }
    return true;
}
// ---------- 一句话速记窗（Ctrl+Alt+Q） ----------
// 目的：反复"点菜单→打开便签→打字→保存"太慢，这里只留一个输入格，回车即存进便签。
static std::wstring g_quickText;
static HWND g_quickWnd = NULL;
static const std::vector<GlassCtrl>& QuickControls() {
    static std::vector<GlassCtrl> v;
    if (v.empty()) {
        v.push_back({GC::LABEL, 0, {20,10,420,34}, L"一句话速记 · 回车存进便签", NULL});
        v.push_back({GC::BUTTON, IDC_QUICK_TEXT,   {20,40,420,74}, L"", NULL});
        v.push_back({GC::BUTTON, IDC_QUICK_STICKY, {20,82,205,114}, L"存进便签", NULL});
        v.push_back({GC::BUTTON, IDC_QUICK_TODO,   {215,82,420,114}, L"存成待办（30 分钟后）", NULL});
        v.push_back({GC::BUTTON, IDC_QUICK_CLOSE,  {20,122,420,154}, L"关闭", NULL});
    }
    return v;
}
static void QuickSaveAsSticky() {
    std::wstring t = g_quickText;
    while (!t.empty() && (t.back() == L' ' || t.back() == L'\r' || t.back() == L'\n')) t.pop_back();
    if (t.empty()) { ShowBubble(L"还没写内容", 90); return; }
    if (!g_stickyText.empty()) g_stickyText += L"\n";
    g_stickyText += t;
    SaveStickyText();
    if (g_stickyWnd && IsWindow(g_stickyWnd)) InvalidateRect(g_stickyWnd, NULL, TRUE);
    AppendUtf8File(DP(L"sticky_history.txt"),
                   std::wstring(L"       [速记] ") + t + L"\n");
    g_quickText.clear();
    LogEvent(L"quick: 存进便签");
    ShowBubble(L"记进便签了", 100);
}
static void QuickSaveAsTodo() {
    std::wstring t = g_quickText;
    while (!t.empty() && (t.back() == L' ' || t.back() == L'\r' || t.back() == L'\n')) t.pop_back();
    if (t.empty()) { ShowBubble(L"还没写内容", 90); return; }
    SYSTEMTIME st; GetLocalTime(&st);
    struct tm tt = {};
    tt.tm_year = st.wYear - 1900; tt.tm_mon = st.wMonth - 1; tt.tm_mday = st.wDay;
    tt.tm_hour = st.wHour; tt.tm_min = st.wMinute; tt.tm_isdst = -1;
    time_t now = mktime(&tt);
    if ((time_t)0 == now) return;
    time_t due = now + 30 * 60;                   // 速记默认 30 分钟后提醒，避免刚记下就吵
    struct tm* r = localtime(&due);
    if (!r) return;
    wchar_t nb[32];
    swprintf(nb, 32, L"%04d%02d%02d%02d%02d", r->tm_year + 1900, r->tm_mon + 1, r->tm_mday, r->tm_hour, r->tm_min);
    std::wstring nl = L"0|";
    nl += nb; nl += L"|0|"; nl += t;
    g_todoItems.push_back(nl);
    SaveTodo(); TodoMiniRefresh(); RemindRefreshNow();
    g_quickText.clear();
    LogEvent(L"quick: 存成待办 " + t);
    ShowBubble(L"存成待办了，30 分钟后提醒你", 110);
}

// 选过服务商后，邮箱地址只要打前缀、回车就把 @域名 补上
static const wchar_t* MailSuffix() {
    if (g_mailPresetName == L"QQ邮箱")  return L"qq.com";
    if (g_mailPresetName == L"163邮箱") return L"163.com";
    if (g_mailPresetName == L"126邮箱") return L"126.com";
    if (g_mailPresetName == L"Outlook") return L"outlook.com";
    if (g_mailPresetName == L"Gmail")   return L"gmail.com";
    return NULL;   // 自定义：域名自己写，不猜
}
// 当前正在编辑的那个邮箱输入格对应的字符串（复制、粘贴都按它取）
static std::wstring* MailEditPtr(int id) {
    if (id == IDC_MAIL_ADDR) return &g_mailAddr;
    if (id == IDC_MAIL_PASS) return &g_mailPass;
    if (id == IDC_MAIL_HOST) return &g_mailHost;
    if (id == IDC_MAIL_SMTP) return &g_mailSmtpHost;
    if (id == IDC_MAIL_PORT) return &g_mailPortTxt;
    if (id == IDC_MAIL_SMTP_PORT) return &g_mailSmtpPortTxt;
    if (id == IDC_MC_TO) return &g_mcTo;              // 发邮件三格也能 Ctrl+C/V
    if (id == IDC_MC_SUBJ) return &g_mcSubj;
    if (id == IDC_MC_BODY) return &g_mcBody;
    return NULL;
}
// 端口格只吃数字
static void MailPortCommit(int id) {
    std::wstring& buf = (id == IDC_MAIL_PORT) ? g_mailPortTxt : g_mailSmtpPortTxt;
    int p = 0; for (wchar_t c : buf) if (c >= L'0' && c <= L'9') p = p * 10 + (c - L'0');
    if (p > 0 && p < 65536) { if (id == IDC_MAIL_PORT) g_mailPort = p; else g_mailSmtpPort = p; }
}

static const std::vector<GlassCtrl>& MenuControls() {
    static std::vector<GlassCtrl> v;
    if (v.empty()) {
        // 两列布局（窗口 460×348）：左列 7 项，右列 6 项，底部跨两列退出（下方留 18px 安全边距）
        v.push_back({GC::LABEL, 0, {20,12,220,36}, L"大橘菜单", NULL});
        v.push_back({GC::BUTTON, IDM_TOGGLE_WALK, {20,44,220,74}, L"", NULL});       // 动态：开始/停止走动
        v.push_back({GC::BUTTON, IDM_FEED,      {20,80,220,110}, L"投喂食物", NULL});
        v.push_back({GC::BUTTON, IDM_HOME,      {20,116,220,146}, L"大橘的家", NULL});
        v.push_back({GC::BUTTON, IDM_CALENDAR,  {20,152,220,182}, L"日历", NULL});
        v.push_back({GC::BUTTON, IDM_ALARM,     {20,188,220,218}, L"闹钟", NULL});
        v.push_back({GC::BUTTON, IDM_STICKY,    {20,224,220,254}, L"便签", NULL});
        // 左列第 7 格 = 原「AI 对话」的位置（AI 隐藏后一直空着），现在放「好感度」
        // 以后 AI 弄回来时别再抢这一格：在它下面新加一格，菜单高度 330 → 370，底部退出按钮随之下移
        v.push_back({GC::BUTTON, IDM_AFFECTION, {20,260,220,290}, L"", NULL});   // 文字动态：好感度 N
        v.push_back({GC::BUTTON, IDM_SUMMARY,   {20,296,220,326}, L"今日小结", NULL});
        v.push_back({GC::BUTTON, IDM_EXPORT,    {20,332,220,362}, L"导出备份", NULL});   // 真备份（zip 到另一块盘/文档）
        v.push_back({GC::BUTTON, IDM_NOTEBOOK,  {240,44,440,74}, L"大橘笔记本", NULL});
        v.push_back({GC::BUTTON, IDM_RESOURCE,  {240,80,440,110}, L"资源看护", NULL});
        v.push_back({GC::BUTTON, IDM_WEATHER,   {240,116,440,146}, L"天气预报", NULL});
        v.push_back({GC::BUTTON, IDM_TOMATO,    {240,152,440,182}, L"番茄钟 25 分钟", NULL});
        v.push_back({GC::BUTTON, IDM_TODO,      {240,188,440,218}, L"待办提醒", NULL});
        v.push_back({GC::BUTTON, IDM_CLIPBOARD, {240,224,440,254}, L"剪贴板", NULL});
        v.push_back({GC::BUTTON, IDM_FOCUS,     {240,260,440,290}, L"", NULL});       // 动态：专注模式档位
        v.push_back({GC::BUTTON, IDM_POCKET,    {240,296,440,326}, L"大橘口袋", NULL});
        v.push_back({GC::BUTTON, IDM_OVERVIEW,  {240,332,440,362}, L"今日总览", NULL});   // 一屏看今天要做什么
        // 大橘浏览器。右列补一格，下面「导入/退出」整体下移 36px，窗口高度 460→496
        v.push_back({GC::BUTTON, IDM_BROWSER,   {240,368,440,398}, L"大橘浏览器", NULL});
        // AI 对话解封。左列 368 这一格原本空着，正好放回来（不挤占好感度那格）
        v.push_back({GC::BUTTON, IDM_AI,        {20,368,220,398}, L"AI 对话", NULL});
        // 新增一行（404..434）——左「静音」开关、右「皮肤」。导入/退出整体下移 36px，高度 496→532
        // 404 这一行左格「音量」（点开弹出小窗选档位），右格「皮肤」。
        // 用户要求"点一下就会出现一个小窗口，有几个档位可以选"，所以这里只放一个入口。
        v.push_back({GC::BUTTON, IDM_VOLUME, {20,404,220,434}, L"", NULL});   // 动态：音量：中等
        v.push_back({GC::BUTTON, IDM_SKIN,   {240,404,440,434}, L"大橘皮肤", NULL});
        v.push_back({GC::BUTTON, IDM_IMPORT, {20,440,440,470}, L"导入数据（换机恢复）", NULL});
        // 新增一行「人声播报」开关 + 音色设置入口；退出整体下移，高度 532 → 568
        v.push_back({GC::BUTTON, IDM_VOICE,  {20,476,440,506}, L"", NULL});    // 动态：人声播报：开
        // 再一行「大橘邮箱」；退出继续下移，高度 568 → 604
        v.push_back({GC::BUTTON, IDM_MAIL,   {20,512,440,542}, L"", NULL});    // 动态：大橘邮箱：未读 N
        // 「网页跳转」挪进「大橘的家」，菜单里这格收回，退出上移，高度 640 → 604
        v.push_back({GC::BUTTON, IDM_EXIT,   {20,548,440,582}, L"退出", NULL});   // 跨两列底部
        v.push_back({GC::BUTTON, IDC_MENU_CLOSE, {416,15,442,41}, L"", NULL});   // 右上角圆形关闭钮
    }
    return v;
}

// ---------- 今日总览（缺口表 ⑤） ----------
// 闹钟、待办、纪念日、番茄原先散在四个面板，开口径是"今天要做什么"，这里拼成一屏。
static std::wstring TodoDue(const std::wstring& l) {   // 行格式：完成位|yyyyMMddHHmm|周期|内容
    size_t a = l.find(L'|');
    if (a == std::wstring::npos) return L"";
    size_t b = l.find(L'|', a + 1);
    if (b == std::wstring::npos) return L"";
    return l.substr(a + 1, b - a - 1);
}
static std::wstring TodoTitleOf(const std::wstring& l) {   // 正文在最后一竖线之后
    size_t p = l.rfind(L'|');
    return (p == std::wstring::npos) ? l : l.substr(p + 1);
}
static std::wstring BuildOverviewText() {
    TodayStatReset();
    SYSTEMTIME st; GetLocalTime(&st);
    int ymd = st.wYear * 10000 + st.wMonth * 100 + st.wDay;
    int nowhm = st.wHour * 100 + st.wMinute;
    static const wchar_t* kWk[] = { L"周日", L"周一", L"周二", L"周三", L"周四", L"周五", L"周六" };
    std::wstring out;
    wchar_t b[512];

    swprintf(b, 512, L"%d月%d日 %ls · %ls", st.wMonth, st.wDay, kWk[st.wDayOfWeek % 7],
             g_away ? L"你不在电脑前" : L"你在电脑前");
    out += b; out += L"\n";

    // 闹钟
    if (g_alarm.enabled) {
        const wchar_t* md = L"仅今天";
        if (g_alarm.mode == 1) md = L"按星期";
        else if (g_alarm.mode == 2) md = g_alarm.workday ? L"工作日" : L"周末";
        swprintf(b, 512, L"闹钟　%02d:%02d 会响（%ls）", g_alarm.hour, g_alarm.minute, md);
    } else swprintf(b, 512, L"闹钟　未启用");
    out += b; out += L"\n";

    // 待办：未完成总数 + 今天到期的列出前 4 条
    int undone = 0, dueToday = 0, listed = 0;
    std::wstring dueLine;
    for (auto& l : g_todoItems) {
        if (TodoDone(l) || TodoBody(l).empty()) continue;
        undone++;
        std::wstring due = TodoDue(l);
        if (due.size() < 8) continue;
        int d = _wtoi(due.substr(0, 8).c_str());
        int hm = (due.size() >= 12) ? _wtoi(due.substr(8, 4).c_str()) : 0;
        if (d == ymd) {
            dueToday++;
            if (listed < 4) {
                wchar_t lb[256];
                swprintf(lb, 256, L"　　· %02d:%02d %ls%ls\n", hm / 100, hm % 100,
                         TodoTitleOf(l).c_str(), hm != 0 && hm < nowhm ? L"（已过点）" : L"");
                dueLine += lb;
                listed++;
            }
        }
    }
    if (undone == 0) swprintf(b, 512, L"待办　没有未完成的事了喵");
    else swprintf(b, 512, L"待办　%d 条未完成，今天到期 %d 条", undone, dueToday);
    out += b; out += L"\n";
    out += dueLine;

    // 纪念日：今天 / 明天
    int mmdd = st.wMonth * 100 + st.wDay;
    struct tm tt = {};
    tt.tm_year = st.wYear - 1900; tt.tm_mon = st.wMonth - 1; tt.tm_mday = st.wDay + 1; tt.tm_isdst = -1;
    time_t tt2 = mktime(&tt); struct tm* r = localtime(&tt2);
    int tmr = (r->tm_mon + 1) * 100 + r->tm_mday;
    std::wstring annv;
    for (auto& l : g_annivItems) {
        size_t bar = l.find(L'|');
        if (bar == std::wstring::npos) continue;
        std::wstring name = l.substr(0, bar);
        int v = _wtoi(l.substr(bar + 1).c_str());
        if (v == mmdd) annv += L"　　· " + name + L"（今天）\n";
        else if (v == tmr) annv += L"　　· " + name + L"（明天）\n";
    }
    if (annv.empty()) swprintf(b, 512, L"纪念日　今天和明天都没有安排");
    else swprintf(b, 512, L"纪念日");
    out += b; out += L"\n";
    out += annv;

    // 番茄
    if (g_pomoActive) {
        long long now = PomoNowSec();
        long long rem = (now < (long long)g_pomoEnd) ? ((long long)g_pomoEnd - now) : 0;
        swprintf(b, 512, L"番茄　剩 %02lld:%02lld ｜ 今日累计 %d 分钟", rem / 60, rem % 60, g_pomoTodayMin);
    } else swprintf(b, 512, L"番茄　没在计时 ｜ 今日累计 %d 分钟", g_pomoTodayMin);
    out += b; out += L"\n";

    // 提醒与剪贴板
    swprintf(b, 512, L"提醒　今天喝水 %d 次 / 久坐 %d 次", g_todayWaterCnt, g_todaySitCnt);
    out += b; out += L"\n";
    swprintf(b, 512, L"剪贴板　%d 条", g_clipCount);
    out += b;
    if (g_clipSkipCnt > 0) { swprintf(b, 512, L"，今天跳过 %d 条敏感内容", g_clipSkipCnt); out += b; }
    if (g_clipPaused) {
        if (g_clipPauseUntil > 0) {
            long long left = (long long)g_clipPauseUntil - (long long)time(NULL);
            if (left < 0) left = 0;
            swprintf(b, 512, L"（暂停中，还有 %lld 分钟）", left / 60);
        } else swprintf(b, 512, L"（已暂停记录）");
        out += b;
    }
    out += L"\n";

    // 小结：原来直接拼 BuildTodaySummary(true)，它自带「11月12日 ·」前缀，而首行已经写了日期，
    // 一屏里同一个日期出现两遍。这里只接计数部分。
    int total = 0, doneCnt = 0;
    for (auto& l : g_todoItems) { if (TodoBody(l).empty()) continue; total++; if (TodoDone(l)) doneCnt++; }
    swprintf(b, 512, L"小结　待办完成 %d/%d 条 · 专注 %d 分 · 喝水 %d 次 · 久坐 %d 次 · 剪贴板 %d 条",
             doneCnt, total, g_pomoTodayMin, g_todayWaterCnt, g_todaySitCnt, g_clipCount);
    out += b;
    return out;
}
static const std::vector<GlassCtrl>& OverviewControls() {
    static std::vector<GlassCtrl> v;
    v.clear();
    v.push_back({GC::LABEL, 0, {20,14,340,40}, L"今日总览", NULL});
    v.push_back({GC::LABEL, IDC_OV_BODY, {20,48,440,446}, BuildOverviewText().c_str(), NULL});
    v.push_back({GC::BUTTON, IDC_OV_REFRESH, {20,466,220,500}, L"刷新", NULL});
    v.push_back({GC::BUTTON, IDC_OV_CLOSE,   {240,466,440,500}, L"关闭", NULL});
    return v;
}

// 专注模式设置面板（380×300）：三档单选，点选后立即生效
static const std::vector<GlassCtrl>& FocusControls() {
    static std::vector<GlassCtrl> v;
    if (v.empty()) {
        v.push_back({GC::LABEL, 0, {20,12,240,38}, L"专注模式", NULL});
        v.push_back({GC::LABEL, 0, {20,40,360,112}, L"选一个档位，点下去立刻生效。\n自动：只在全屏游戏/视频时躲成小圆圈。\n右键小圆圈：猫回到桌面，并切成始终关闭。", NULL});
        v.push_back({GC::RADIO, IDM_FOCUS_AUTO, {20,116,360,146}, L"自动收缩", NULL});
        v.push_back({GC::RADIO, IDM_FOCUS_ON,   {20,154,360,184}, L"始终开启（一直收成小圆圈）", NULL});
        v.push_back({GC::RADIO, IDM_FOCUS_OFF,  {20,192,360,222}, L"始终关闭（一直待在桌面）", NULL});
        v.push_back({GC::BUTTON, IDM_FOCUS_CLOSE, {276,250,360,280}, L"关闭", NULL});
    }
    return v;
}

// AI 通道选择小面板（340×248）——点「大橘 AI」先在这里选云端还是本地
static const std::vector<GlassCtrl>& AiModeControls() {
    static std::vector<GlassCtrl> v;
    if (v.empty()) {
        v.push_back({GC::LABEL, 0, {20,12,220,40}, L"选择 AI 通道", NULL});
        v.push_back({GC::LABEL, 0, {20,42,320,82}, L"云端：DeepSeek / OpenAI 兼容\n本地：Ollama / llama.cpp 离线可用", NULL});
        v.push_back({GC::BUTTON, IDC_AI_DSAAPI, {20,92,320,142}, L"云端 AI（DeepSeek / OpenAI 兼容）", NULL});
        v.push_back({GC::BUTTON, IDC_AI_LOCALM, {20,150,320,200}, L"本地 AI（Ollama / llama.cpp）", NULL});
        v.push_back({GC::BUTTON, IDC_AI_CLOSE,  {238,208,320,236}, L"关闭", NULL});
    }
    return v;
}

// AI 对话面板控件清单（窗口 460×510；两态：0=配置页 1=对话页）
// 配置页：只保留「检测本地 AI 服务」+「保存配置」；对话页：纯对话 + 附件（图片/Word/Excel/文字）
static const std::vector<GlassCtrl>& AIControls() {
    static std::vector<GlassCtrl> cfg, chat;
    if (cfg.empty()) {
        cfg.push_back({GC::LABEL, 0, {20,14,220,40}, L"大橘 AI", NULL});
        cfg.push_back({GC::LABEL, 0, {20,52,440,132}, L"云端接口可以加任意多个：DeepSeek / OpenAI / Moonshot /\n"
                     L"硅基流动 / 中转站，只要兼容 OpenAI 格式就能用；本地 Ollama 也算一份。\n"
                     L"在「云端 AI 服务」里一键添加、随时切换，Agent 权限管 AI 能干哪些事。\n"
                     L"配好后点「保存配置」，下次打开直接进对话页。", NULL});
        cfg.push_back({GC::BUTTON, IDC_AI_LOCALM,    {110,140,350,178}, L"本地 AI 模型（Ollama / llama.cpp）", NULL});
        cfg.push_back({GC::BUTTON, IDC_AI_DSAAPI,    {110,188,350,226}, L"云端 AI 服务（多接口 · 可无限添加）", NULL});
        cfg.push_back({GC::BUTTON, IDC_AI_AGENTPERM, {110,236,350,274}, L"Agent 权限设置", NULL});
        cfg.push_back({GC::BUTTON, IDC_AI_DETECT,    {110,284,350,322}, L"检测本地 AI 服务", NULL});
        cfg.push_back({GC::BUTTON, IDC_AI_SAVE, {300,430,440,460}, L"保存配置", NULL});
        cfg.push_back({GC::BUTTON, IDC_AI_CLOSE, {368,470,440,500}, L"关闭", NULL});
    }
    if (chat.empty()) {
        chat.push_back({GC::LABEL, 0, {20,14,352,40}, L"大橘 AI", NULL});
        chat.push_back({GC::BUTTON, IDC_AI_RESET, {390,14,442,40}, L"重置", NULL});
        chat.push_back({GC::TEXT, IDC_AI_REPLY, {20,72,440,392}, L"", NULL});        // 回复区（多行自动换行，避开顶部状态行）
        chat.push_back({GC::TEXT, IDC_AI_ATTACHLIST, {20,394,300,422}, L"", NULL});   // 附件文件名列表
        chat.push_back({GC::BUTTON, IDC_AI_ATTACH, {20,426,120,452}, L"附件", NULL});
        chat.push_back({GC::EDIT,  IDC_AI_INPUT, {128,426,360,452}, L"", NULL});
        chat.push_back({GC::BUTTON, IDC_AI_SEND, {368,426,440,452}, L"发送", NULL});
        chat.push_back({GC::BUTTON, IDC_AI_CLEAR,{20,458,120,488}, L"清空", NULL});
        chat.push_back({GC::BUTTON, IDC_AI_SWITCH,{128,458,268,488}, L"换接口", NULL});   // 云端/本地随时切
        chat.push_back({GC::BUTTON, IDC_AI_CLOSE,{368,458,440,488}, L"关闭", NULL});
        chat[0].text = L"大橘 AI · " + std::wstring(BrowserAiActiveLabel());   // 标题显示当前接口
    }
    return g_aiState == 1 ? chat : cfg;
}

// ---------- 开机自启（注册表 Run 键） ----------
static bool IsAutoStart() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        LONG r = RegQueryValueExW(k, L"DajuPet", NULL, NULL, NULL, NULL);
        RegCloseKey(k);
        return r == ERROR_SUCCESS;
    }
    return false;
}
static void SetAutoStart(bool on) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        if (on) {
            const wchar_t* cmd = SelfExe().c_str();
            RegSetValueExW(k, L"DajuPet", 0, REG_SZ, (const BYTE*)cmd, (DWORD)((wcslen(cmd)+1)*sizeof(wchar_t)));
        } else {
            RegDeleteValueW(k, L"DajuPet");
        }
        RegCloseKey(k);
    }
}

// ---------- 投喂回收站开关（默认关） ----------
static bool IsFeedEatEnabled() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        wchar_t buf[16] = {0}; DWORD sz = sizeof(buf), type = 0;
        LONG r = RegQueryValueExW(k, L"FeedEat", NULL, &type, (BYTE*)buf, &sz);
        RegCloseKey(k);
        return (r == ERROR_SUCCESS && wcscmp(buf, L"1") == 0);
    }
    return false;
}
static void SetFeedEat(bool on) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        const wchar_t* v = on ? L"1" : L"0";
        RegSetValueExW(k, L"FeedEat", 0, REG_SZ, (const BYTE*)v, (DWORD)((wcslen(v)+1)*sizeof(wchar_t)));
        RegCloseKey(k);
    }
}

// ---------- 自动猫叫开关（默认开） ----------
static bool IsAutoMeow() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        wchar_t buf[16] = {0}; DWORD sz = sizeof(buf), type = 0;
        LONG r = RegQueryValueExW(k, L"AutoMeow", NULL, &type, (BYTE*)buf, &sz);
        RegCloseKey(k);
        if (r == ERROR_SUCCESS) return wcscmp(buf, L"0") != 0;   // 显式存 "0" 才关闭
    }
    return true;                                                  // 未配置 = 默认开启
}
static void SetAutoMeow(bool on) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        const wchar_t* v = on ? L"1" : L"0";
        RegSetValueExW(k, L"AutoMeow", 0, REG_SZ, (const BYTE*)v, (DWORD)((wcslen(v)+1)*sizeof(wchar_t)));
        RegCloseKey(k);
    }
}

// ---------- 投喂好感度（持久化计数） ----------
static int GetFeedCount() {
    HKEY k; DWORD v = 0; DWORD sz = sizeof(v), type = REG_DWORD;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        RegQueryValueExW(k, L"FeedCount", NULL, &type, (BYTE*)&v, &sz);
        RegCloseKey(k);
    }
    return (int)v;
}
static void AddFeedCount() {
    int n = GetFeedCount() + 1;
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        DWORD v = (DWORD)n;
        RegSetValueExW(k, L"FeedCount", 0, REG_DWORD, (BYTE*)&v, sizeof(v));
        RegCloseKey(k);
    }
}
static void FeedGained() {   // 投喂成功后：好感+1，随机台词/晋升庆祝
    ULONGLONG now = GetTickCount64();
    // 冷却期内不再加分。原来连点"投喂食物"能无限刷好感，一分钟刷到"离不开你"。
    if (g_lastFeedTick && now - g_lastFeedTick < FEED_COOL_MS) {
        wchar_t cb[96];
        int left = (int)((FEED_COOL_MS - (now - g_lastFeedTick)) / 1000ULL) + 1;
        swprintf(cb, 96, L"还没到投喂时间哦喵～再等 %d 秒", left);
        ShowBubble(cb, 120);
        return;
    }
    g_lastFeedTick = now;
    int before = GetFeedCount();
    AddFeedCount();
    int after = before + 1;
    wchar_t bb[160];
    if (AffectionTier(after) > AffectionTier(before)) {          // 档位晋升，只庆祝这一次
        swprintf(bb, 160, L"好感度 %d 啦！现在「%ls」喵～", after, AffectionLevel(after));
        ShowBubble(bb, 200); PlayMeow(true);
    } else if ((rand() % 100) < 22) {                            // 随机台词，不再只有一句
        static const wchar_t* kLines[] = {
            L"好吃喵～", L"谢谢喵！", L"好香啊喵～", L"还有吗喵？", L"再来一口喵！"
        };
        int li = rand() % (int)(sizeof(kLines) / sizeof(kLines[0]));
        // 120 点解锁鼓励台词
        if (AffUnlockCount() >= 6) swprintf(bb, 160, L"你对我最好啦喵～ 好感度 %d", after);
        else                       swprintf(bb, 160, L"%ls 好感度 %d", kLines[li], after);
        ShowBubble(bb, 140);
    }
    AffectionUnlockCheck(after);                                 // 跨档提示放最后，压过上面的随机台词气泡
}

// ---------- 好感度查看（数值就是累计投喂次数，注册表 FeedCount） ----------
static const wchar_t* AffectionLevel(int n) {
    if (n <= 0)   return L"还没喂过我";
    if (n < 10)   return L"刚认识";
    if (n < 30)   return L"有点熟";
    if (n < 60)   return L"很亲近";
    if (n < 120)  return L"特别黏人";
    return L"离不开你";
}
// 档位序号，和 AffectionLevel 的阈值严格一一对应（两处改动必须同步）
static int AffectionTier(int n) {
    if (n <= 0)   return 0;
    if (n < 10)   return 1;
    if (n < 30)   return 2;
    if (n < 60)   return 3;
    if (n < 120)  return 4;
    return 5;
}
static std::wstring AffectionText() {
    int n = GetFeedCount();
    AffectionUnlockCheck(n);                         // 只在读好感度时按阈值查表
    wchar_t b[64];
    swprintf(b, 64, L"好感度 %d", n);
    return std::wstring(b);
}
static void ShowAffection() {
    int n = GetFeedCount();
    AffectionUnlockCheck(n);
    std::wstring msg = L"好感度 ";
    msg += std::to_wstring(n);
    msg += L" · ";
    msg += AffectionLevel(n);
    ShowBubble(msg, 150);
}

// ============================================================
//  好感度解锁
//  每 20 点一档，解锁一项"看得见"的内容（台词 / 动作）。规则：
//   · 不做新的存档：解锁档位只由 FeedCount 现算，清空数据自然回退；
//   · 不改投喂 30 秒冷却，不动菜单「好感度」格的数值与文案；
//   · 提示只出一次：g_affSeen 记住已提示到第几档，回退时静默跟随。
// ============================================================
struct AffUnlockItem { int at; const wchar_t* what; };
static const AffUnlockItem kAffUnlocks[] = {
    {  20, L"撒娇台词：心情气泡里会多几句黏人的话" },
    {  40, L"歪头卖萌：点一下会眯眼歪头" },
    {  60, L"关心台词：会提醒你别太累" },
    {  80, L"呼噜撒娇：摸一下背就打呼噜" },
    { 100, L"黏人台词：会时不时回头看你在干嘛" },
    { 120, L"鼓励台词：吃完会多说两句夸奖" },
};
static const int kAffUnlockMax = (int)(sizeof(kAffUnlocks) / sizeof(kAffUnlocks[0]));
static int g_affSeen = -1;          // 已提示到第几档（-1 = 还没读过好感度）

static int AffUnlockCount() {
    int cnt = GetFeedCount() / 20;
    return cnt > kAffUnlockMax ? kAffUnlockMax : cnt;
}
static void AffectionUnlockCheck(int n) {
    int cnt = n / 20;
    if (cnt > kAffUnlockMax) cnt = kAffUnlockMax;
    if (g_affSeen < 0)  { g_affSeen = cnt; return; }        // 首次读：已达成的记为"已见"，启动不刷屏
    if (cnt <= g_affSeen) { if (cnt < g_affSeen) g_affSeen = cnt; return; }   // 清空数据：静默回退档位
    for (int i = g_affSeen; i < cnt; ++i) {
        wchar_t b[200];
        swprintf(b, 200, L"解锁新内容喵：「%ls」（好感度 %d）", kAffUnlocks[i].what, kAffUnlocks[i].at);
        ShowBubble(b, 240);
        PlayMeow(true);
        std::wstring lg = std::wstring(L"好感度解锁：") + kAffUnlocks[i].what + L"，当前好感度 " + std::to_wstring(n);
        LogEvent(lg);
    }
    g_affSeen = cnt;
}

// ---------- 全局静音 ----------
// 静音不再是一个独立开关，而是音量 4 档里的第 0 档（0=静音）。
// 这样「大橘的家」里的静音勾选框和菜单里的 4 档按钮永远是同一份状态，不会打架。
static bool IsSilent() { return g_volLevel == 0; }
static void SetSilent(bool on) { ApplyVolLevel(on ? 0 : (g_volLevel == 0 ? 2 : g_volLevel), false); }
static bool SilentRegRead() {   // 仍保留旧键读取，供启动时判断是否首次升级
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        wchar_t buf[16] = {0}; DWORD sz = sizeof(buf), type = 0;
        LONG r = RegQueryValueExW(k, L"Silent", NULL, &type, (BYTE*)buf, &sz);
        RegCloseKey(k);
        if (r == ERROR_SUCCESS) return wcscmp(buf, L"1") == 0;
    }
    return false;
}

// ---------- 久坐提醒开关（默认关） ----------
static bool IsSitRemind() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        wchar_t buf[16] = {0}; DWORD sz = sizeof(buf), type = 0;
        LONG r = RegQueryValueExW(k, L"SitRemind", NULL, &type, (BYTE*)buf, &sz);
        RegCloseKey(k);
        if (r == ERROR_SUCCESS) return wcscmp(buf, L"1") == 0;
    }
    return false;
}
static void SetSitRemind(bool on) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        const wchar_t* v = on ? L"1" : L"0";
        RegSetValueExW(k, L"SitRemind", 0, REG_SZ, (const BYTE*)v, (DWORD)((wcslen(v)+1)*sizeof(wchar_t)));
        RegCloseKey(k);
    }
}

// ---------- 喝水提醒开关（默认开） ----------
static bool IsWaterRemind() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        wchar_t buf[16] = {0}; DWORD sz = sizeof(buf), type = 0;
        LONG r = RegQueryValueExW(k, L"WaterRemind", NULL, &type, (BYTE*)buf, &sz);
        RegCloseKey(k);
        if (r == ERROR_SUCCESS) return wcscmp(buf, L"1") == 0;
    }
    return true;   // 默认开
}
static void SetWaterRemind(bool on) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        const wchar_t* v = on ? L"1" : L"0";
        RegSetValueExW(k, L"WaterRemind", 0, REG_SZ, (const BYTE*)v, (DWORD)((wcslen(v)+1)*sizeof(wchar_t)));
        RegCloseKey(k);
    }
}

// ---------- 常驻天气小条开关（默认开） ----------
static bool IsWeatherBar() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        wchar_t buf[16] = {0}; DWORD sz = sizeof(buf), type = 0;
        LONG r = RegQueryValueExW(k, L"WeatherBar", NULL, &type, (BYTE*)buf, &sz);
        RegCloseKey(k);
        if (r == ERROR_SUCCESS) return wcscmp(buf, L"1") == 0;
    }
    return true;   // 默认开
}
static void SetWeatherBar(bool on) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        const wchar_t* v = on ? L"1" : L"0";
        RegSetValueExW(k, L"WeatherBar", 0, REG_SZ, (const BYTE*)v, (DWORD)((wcslen(v)+1)*sizeof(wchar_t)));
        RegCloseKey(k);
    }
}

// 提醒浮框开关（0 = 关掉不显示，关不掉的问题就出在这里没开关）
static bool IsRemind() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        wchar_t buf[16] = {0}; DWORD sz = sizeof(buf), type = 0;
        LONG r = RegQueryValueExW(k, L"RemindOn", NULL, &type, (BYTE*)buf, &sz);
        RegCloseKey(k);
        if (r == ERROR_SUCCESS) return wcscmp(buf, L"1") == 0;
    }
    return true;   // 默认开
}
static void SetRemind(bool on) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        const wchar_t* v = on ? L"1" : L"0";
        RegSetValueExW(k, L"RemindOn", 0, REG_SZ, (const BYTE*)v, (DWORD)((wcslen(v)+1)*sizeof(wchar_t)));
        RegCloseKey(k);
    }
}

// ============================================================
// 人声播报（本地 SAPI5，零联网）
//  用户口径：可自定义——音色可换、可试听、音调/语速可调，开关放在大橘菜单里。
//  诚实口径：音色来自系统已安装的语音（真人声库），不是"猫腔"；猫味仍由内置喵叫素材承担。
// ============================================================
static bool g_ttsOn       = true;    // 人声播报总开关（注册表 TtsOn，默认开）
static int  g_ttsPitch    = 4;       // 音调 -10..10，默认偏高一点（听感更萌）
static int  g_ttsRate     = 0;       // 语速 -10..10
static IDispatch* g_ttsVoice = NULL;
static std::vector<std::wstring> g_ttsVoiceClsids;
static IDispatch* TtsTokenFor(int idx);   // 前向声明（TtsEnsure 里要用）
// MinGW 的 kTtsNullIID 只有声明没有实体，自带一个全零 IID 顶上
static const IID kTtsNullIID = {0,0,0,{0,0,0,0,0,0,0,0}};
static bool g_ttsTried = false;      // 只尝试初始化一次，失败就不再反复试

static std::wstring TtsRegStr(const wchar_t* name, const wchar_t* def) {
    HKEY k; std::wstring out = def;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        wchar_t buf[4096] = {0}; DWORD sz = sizeof(buf), type = 0;
        if (RegQueryValueExW(k, name, NULL, &type, (BYTE*)buf, &sz) == ERROR_SUCCESS && buf[0]) out = buf;
        RegCloseKey(k);
    }
    return out;
}
static void TtsRegSet(const wchar_t* name, const wchar_t* val) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)val, (DWORD)((wcslen(val) + 1) * sizeof(wchar_t)));
        RegCloseKey(k);
    }
}
static DISPID TtsDispId(IDispatch* o, const wchar_t* name) {
    if (!o) return 0;
    DISPID id = 0;
    LPOLESTR nm = (LPOLESTR)name;
    o->GetIDsOfNames(kTtsNullIID, &nm, 1, LOCALE_USER_DEFAULT, &id);
    return id;
}
static bool TtsPutNum(IDispatch* o, const wchar_t* name, long v) {
    DISPID id = TtsDispId(o, name); if (!id) return false;
    VARIANT arg; VariantInit(&arg); arg.vt = VT_I4; arg.lVal = v;
    DISPID pid = DISPID_PROPERTYPUT;
    DISPPARAMS dp = { &arg, &pid, 1, 1 };
    HRESULT hr = o->Invoke(id, kTtsNullIID, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYPUT, &dp, NULL, NULL, NULL);
    VariantClear(&arg);
    return hr == S_OK;
}
static bool TtsPutObj(IDispatch* o, const wchar_t* name, IDispatch* val) {
    DISPID id = TtsDispId(o, name); if (!id || !val) return false;
    VARIANT arg; VariantInit(&arg); arg.vt = VT_DISPATCH; arg.pdispVal = val;
    DISPID pid = DISPID_PROPERTYPUT;
    DISPPARAMS dp = { &arg, &pid, 1, 1 };
    HRESULT hr = o->Invoke(id, kTtsNullIID, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYPUT, &dp, NULL, NULL, NULL);
    VariantClear(&arg);
    return hr == S_OK;
}
// 取音色名：ISpeechObjectToken::GetDescription()，参数是可选属性名，先 0 参调、失败再带空串
static std::wstring TtsTokenDesc(IDispatch* tok) {
    std::wstring desc;
    DISPID id = TtsDispId(tok, L"GetDescription");
    if (!id) return desc;
    for (int pass = 0; pass < 2 && desc.empty(); ++pass) {
        VARIANT arg; VariantInit(&arg);
        DISPPARAMS dp = { NULL, NULL, 0, 0 };
        if (pass == 1) { arg.vt = VT_BSTR; arg.bstrVal = SysAllocString(L""); dp.rgvarg = &arg; dp.cArgs = 1; }
        VARIANT out; VariantInit(&out);
        if (tok->Invoke(id, kTtsNullIID, LOCALE_USER_DEFAULT, DISPATCH_METHOD, &dp, &out, NULL, NULL) == S_OK
            && out.vt == VT_BSTR && out.bstrVal && *out.bstrVal) desc = out.bstrVal;
        VariantClear(&out);
        VariantClear(&arg);
    }
    return desc;
}

// 读注册表里的语音 Token：每支下面有 Name（显示名）和 CLSID（Token 类）
static void TtsScanTokens(HKEY root, const wchar_t* path) {
    HKEY h = NULL;
    LONG op = RegOpenKeyExW(root, path, 0, KEY_READ, &h);
    (void)op;
    for (DWORD i = 0; i < 16 && (int)g_ttsVoiceNames.size() < 8; i++) {
        wchar_t sub[256] = {0};
        DWORD nlen = 256;
        if (RegEnumKeyExW(h, i, sub, &nlen, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
        HKEY t = NULL;
        if (RegOpenKeyExW(h, sub, 0, KEY_READ, &t) != ERROR_SUCCESS) continue;
        wchar_t name[256] = {0}, clsid[128] = {0};
        DWORD sz = sizeof(clsid), ty = 0;
        if (RegQueryValueExW(t, L"CLSID", NULL, &ty, (BYTE*)clsid, &sz) != ERROR_SUCCESS) clsid[0] = 0;
        RegCloseKey(t);
        // 显示名在 <token>\Attributes\Name，语言码 Language（804=中文，409=英文）
        HKEY a = NULL;
        std::wstring at = std::wstring(sub) + L"\\Attributes";
        wchar_t lang[32] = {0};
        if (RegOpenKeyExW(h, at.c_str(), 0, KEY_READ, &a) == ERROR_SUCCESS) {
            DWORD sz2 = sizeof(name), ty2 = 0;
            if (RegQueryValueExW(a, L"Name", NULL, &ty2, (BYTE*)name, &sz2) != ERROR_SUCCESS) name[0] = 0;
            sz2 = sizeof(lang); ty2 = 0;
            RegQueryValueExW(a, L"Language", NULL, &ty2, (BYTE*)lang, &sz2);
            RegCloseKey(a);
        }
        if (!name[0] || !clsid[0]) continue;
        std::wstring disp = name;
        if (wcscmp(lang, L"804") == 0 || wcsstr(lang, L"804")) disp += L"（中文）";
        else if (wcscmp(lang, L"409") == 0 || wcsstr(lang, L"409")) disp += L"（英文）";
        g_ttsVoiceNames.push_back(disp);
        g_ttsVoiceClsids.push_back(clsid);
    }
    RegCloseKey(h);
}

// 初始化：拿 SpVoice 对象 + 枚举本机音色。返回 false 表示本机没有可用语音引擎。
static bool TtsEnsure() {
    if (g_ttsVoice) return true;
    if (g_ttsTried) return false;
    g_ttsTried = true;
    CLSID clsid; if (FAILED(CLSIDFromString((LPOLESTR)L"{96749377-3391-11D2-9EE3-00C04F797396}", &clsid))) return false;
    IDispatch* sp = NULL;
    if (FAILED(CoCreateInstance(clsid, NULL, CLSCTX_ALL, IID_IDispatch, (void**)&sp)) || !sp) { BootMark(L"tts_nospvoice"); return false; }
    g_ttsVoice = sp;
    TtsPutNum(g_ttsVoice, L"Volume", 100);   // 人声播报不受喵叫音量档影响，开关只管它自己
    TtsPutNum(g_ttsVoice, L"Rate", g_ttsRate);
    // 枚举音色：直接读注册表里的语音 Token。
    // 曾试过 IDispatch 调 GetVoices/Count/Item，在 MinGW 下枚举结果为空，改用注册表最稳。
    g_ttsVoiceNames.clear(); g_ttsVoiceTokens.clear(); g_ttsVoiceClsids.clear();
    TtsScanTokens(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Speech\\Voices\\Tokens");
    TtsScanTokens(HKEY_CURRENT_USER,  L"Software\\Microsoft\\Speech\\Voices\\Tokens");
    if (g_ttsVoiceNames.empty()) { BootMark(L"tts_noenum"); g_ttsVoiceNames.push_back(L"系统默认语音"); g_ttsVoiceClsids.push_back(L""); }
    g_ttsVoiceTokens.resize(g_ttsVoiceNames.size(), NULL);
    // 恢复上次选中的音色（按名字找；找不到就回到第 1 个 = 系统默认）
    std::wstring want = TtsRegStr(L"TtsVoice", L"");
    int idx = 0;
    for (size_t i = 0; i < g_ttsVoiceNames.size(); i++) if (want == g_ttsVoiceNames[i]) { idx = (int)i; break; }
    g_ttsVoiceIdx = idx;
    IDispatch* tk = TtsTokenFor(g_ttsVoiceIdx);
    if (tk) TtsPutObj(g_ttsVoice, L"Voice", tk);
    wchar_t b[96]; swprintf(b, 96, L"tts_ready voices=%d", (int)g_ttsVoiceNames.size());
    BootMark(b);
    return true;
}

// 按 CLSID 造一个 ISpeechObjectToken（拿它才能 SetVoice）
static IDispatch* TtsTokenByClsid(const std::wstring& s) {
    if (s.empty()) return NULL;
    CLSID c; if (FAILED(CLSIDFromString((LPOLESTR)s.c_str(), &c))) return NULL;
    IDispatch* tk = NULL;
    if (FAILED(CoCreateInstance(c, NULL, CLSCTX_ALL, IID_IDispatch, (void**)&tk))) return NULL;
    return tk;
}
// 取第 idx 个音色的 Token（懒创建并缓存）
static IDispatch* TtsTokenFor(int idx) {
    if (idx <= 0 || idx >= (int)g_ttsVoiceClsids.size()) return NULL;
    if (idx < (int)g_ttsVoiceTokens.size() && g_ttsVoiceTokens[idx]) return g_ttsVoiceTokens[idx];
    if ((int)g_ttsVoiceTokens.size() <= idx) g_ttsVoiceTokens.resize(idx + 1, NULL);
    g_ttsVoiceTokens[idx] = TtsTokenByClsid(g_ttsVoiceClsids[idx]);
    return g_ttsVoiceTokens[idx];
}

// 应用当前音色 / 音调 / 语速到引擎（面板改动后立刻生效，并试听一句）
static void TtsApplyVoice() {
    if (!TtsEnsure()) return;
    IDispatch* tk = TtsTokenFor(g_ttsVoiceIdx);
    if (tk) TtsPutObj(g_ttsVoice, L"Voice", tk);
    else    TtsPutObj(g_ttsVoice, L"Voice", NULL);   // 第 1 项 = 系统默认，不指定
    TtsPutNum(g_ttsVoice, L"Rate", g_ttsRate);
    TtsPutNum(g_ttsVoice, L"Volume", 100);   // 人声播报不受喵叫音量档影响，开关只管它自己
    TtsRegSet(L"TtsVoice", g_ttsVoiceNames.empty() ? L"" : g_ttsVoiceNames[g_ttsVoiceIdx < (int)g_ttsVoiceNames.size() ? g_ttsVoiceIdx : 0].c_str());
    TtsRegSet(L"TtsOn", g_ttsOn ? L"1" : L"0");
    wchar_t pb[16], rb[16];
    swprintf(pb, 16, L"%d", g_ttsPitch);
    swprintf(rb, 16, L"%d", g_ttsRate);
    TtsRegSet(L"TtsPitch", pb);
    TtsRegSet(L"TtsRate", rb);
}

// 朗读一句。force=true 用于试听（绕过夜间免打扰，但仍受静音与总开关约束）
static bool SpeakSay(const std::wstring& text, bool force) {
    if (!g_ttsOn || text.empty()) return false;
    if (!force && InQuietHours()) return false;
    if (!TtsEnsure()) return false;
    std::wstring esc;
    for (wchar_t c : text) {
        if (c == L'&')      esc += L"&amp;";
        else if (c == L'<') esc += L"&lt;";
        else if (c == L'>') esc += L"&gt;";
        else                esc += c;
    }
    wchar_t head[96];
    swprintf(head, 96, L"<pitch absmiddle=\"%d\"/><rate absspeed=\"%d\"/>", g_ttsPitch, g_ttsRate);
    std::wstring xml = std::wstring(head) + esc;
    TtsPutNum(g_ttsVoice, L"Volume", 100);   // 人声播报不受喵叫音量档影响，开关只管它自己
    VARIANT at, af; VariantInit(&at); VariantInit(&af);
    at.vt = VT_BSTR; at.bstrVal = SysAllocString(xml.c_str());
    af.vt = VT_I4;   af.lVal = 1 | 2 | 8;      // 异步 + 打断前一句 + 按 XML 解析
    VARIANT args[2] = { af, at };              // 参数从右到左：Flags 在左？这里 (Text, Flags) → args[0]=Flags
    bool ok = false;
    DISPID id = TtsDispId(g_ttsVoice, L"Speak");
    if (id) {
        VARIANT out; VariantInit(&out);
        DISPPARAMS dp = { args, NULL, 2, 0 };
        ok = (g_ttsVoice->Invoke(id, kTtsNullIID, LOCALE_USER_DEFAULT, DISPATCH_METHOD, &dp, &out, NULL, NULL) == S_OK);
        VariantClear(&out);
    }
    VariantClear(&at); VariantClear(&af);
    BootMark(ok ? L"tts_ok" : L"tts_fail");
    return ok;
}

// ============================================================
// 大橘邮箱（IMAP 收信提醒）
//  口径：不新增任何第三方依赖。TLS 与 IMAP 都交给 Windows 自带的 curl.exe
//        （它的 libcurl 用 Schannel 做 TLS，系统自带，体积/依赖都不变）。
//  授权码用 DPAPI 加密后存注册表，只有本机当前用户能解；不落明文、不进日志。
// ============================================================
static ULONGLONG    g_mailNext   = 0;     // 下次自动检查时刻（GetTickCount64）
static std::wstring g_mailSig;            // 上次新邮件指纹（发件人|主题）
static bool g_mailBusy = false;
// 邮件网络任务一律丢给工作线程，界面线程只负责起任务和收结果
struct MailJob {
    int kind = 0;                    // 1 = 检查未读，2 = 拉列表，3 = 发信
    bool manual = false;
    std::wstring host, addr, pass, smtpHost, to, subj, body;
    int port = 993, smtpPort = 465;
    bool ok = false;
    std::wstring err;
    std::vector<std::wstring> uids;
    std::vector<std::string> raws;
};
static bool MailJobStart(MailJob* j);
static void MailCheckApply(MailJob* j);
static void MailListApply(MailJob* j);
static void MailSendApply(MailJob* j);
static HWND g_mailWnd  = NULL;

static std::string MailToHex(const BYTE* p, DWORD n) {
    std::string s; char b[8];
    for (DWORD i = 0; i < n; ++i) { sprintf(b, "%02x", (unsigned)p[i]); s += b; }
    return s;
}
static std::vector<BYTE> MailFromHex(const std::string& s) {
    std::vector<BYTE> v;
    auto cv = [](int c)->int { if (c >= '0' && c <= '9') return c - '0';
                               if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                               if (c >= 'A' && c <= 'F') return c - 'A' + 10; return 0; };
    for (size_t i = 0; i + 1 < s.size(); i += 2) v.push_back((BYTE)((cv(s[i]) << 4) | cv(s[i + 1])));
    return v;
}
static std::string MailUtf8(const std::wstring& w) {
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL);
    std::string s((size_t)n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, NULL, NULL);
    return s;
}
static std::wstring MailFromUtf8(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0);
    std::wstring w((size_t)n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}
static std::wstring MailFromBytes(const std::string& s, bool utf8) {
    if (s.empty()) return std::wstring();
    UINT cp = utf8 ? CP_UTF8 : 936;
    int n = MultiByteToWideChar(cp, 0, s.c_str(), (int)s.size(), NULL, 0);
    if (n <= 0 && !utf8) n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0);
    if (n <= 0) return std::wstring();
    std::wstring w((size_t)n, 0);
    MultiByteToWideChar(utf8 ? CP_UTF8 : cp, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}
static std::string MailB64(const std::string& in) {
    std::string out; int val = 0, bits = -8;
    for (unsigned char c : in) {
        if (c == '=') break;
        int d = -1;
        if (c >= 'A' && c <= 'Z') d = c - 'A';
        else if (c >= 'a' && c <= 'z') d = c - 'a' + 26;
        else if (c >= '0' && c <= '9') d = c - '0' + 52;
        else if (c == '+') d = 62;
        else if (c == '/') d = 63;
        if (d < 0) continue;
        val = (val << 6) + d; bits += 6;
        if (bits >= 0) { out.push_back((char)((val >> bits) & 0xFF)); bits -= 8; }
    }
    return out;
}
// RFC2047 编码头（=?utf-8?B?xxx?= / =?gbk?B?xxx?=）解码；Q 编码只做最小还原
static std::wstring MailDecodeHeader(const std::wstring& raw) {
    std::wstring out; size_t i = 0;
    while (i < raw.size()) {
        size_t st = raw.find(L"=?", i);
        if (st == std::wstring::npos) { out += raw.substr(i); break; }
        out += raw.substr(i, st - i);
        size_t q1 = raw.find(L'?', st + 2);
        size_t q2 = (q1 == std::wstring::npos) ? std::wstring::npos : raw.find(L'?', q1 + 1);
        size_t en = (q2 == std::wstring::npos) ? std::wstring::npos : raw.find(L"?=", q2 + 1);
        if (q1 == std::wstring::npos || q2 == std::wstring::npos || en == std::wstring::npos) { out += raw.substr(st); break; }
        std::wstring enc  = raw.substr(q2 + 1, en - q2 - 1);
        std::wstring cs   = raw.substr(st + 2, q1 - st - 2);
        wchar_t kind = (q1 + 1 < raw.size()) ? raw[q1 + 1] : L'B';
        for (auto& c : cs) c = (wchar_t)towlower(c);
        bool utf8 = (cs.find(L"utf-8") != std::wstring::npos || cs.find(L"utf8") != std::wstring::npos);
        std::string bytes;
        if (kind == L'B' || kind == L'b') {
            std::string b64 = MailUtf8(enc), clean;
            for (char c : b64) if (c != ' ' && c != '\r' && c != '\n' && c != '\t') clean += c;
            bytes = MailB64(clean);
        } else {                                   // Q 编码：_ = 空格，=XX = 字节
            std::string q = MailUtf8(enc);
            for (size_t k = 0; k < q.size(); ++k) {
                if (q[k] == '_') bytes += ' ';
                else if (q[k] == '=' && k + 2 < q.size()) {
                    auto cv = [](int c)->int { if (c >= '0' && c <= '9') return c - '0';
                                               if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                                               if (c >= 'A' && c <= 'F') return c - 'A' + 10; return 0; };
                    bytes += (char)((cv(q[k + 1]) << 4) | cv(q[k + 2])); k += 2;
                } else bytes += q[k];
            }
        }
        out += MailFromBytes(bytes, utf8);
        i = en + 2;
    }
    return out;
}
static std::wstring MailProtect(const std::wstring& plain) {
    if (plain.empty()) return L"";
    std::string u = MailUtf8(plain);
    DATA_BLOB in = { (DWORD)u.size(), (BYTE*)u.data() }, out = { 0, NULL };
    if (!CryptProtectData(&in, L"大橘邮箱授权码", NULL, NULL, NULL, 0, &out)) return L"";
    std::string hex = MailToHex(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return MailFromUtf8(hex);
}
static std::wstring MailUnprotect(const std::wstring& hexW) {
    if (hexW.empty()) return L"";
    std::string hex = MailUtf8(hexW);
    std::vector<BYTE> raw = MailFromHex(hex);
    if (raw.empty()) return L"";
    DATA_BLOB in = { (DWORD)raw.size(), raw.data() }, out = { 0, NULL };
    if (!CryptUnprotectData(&in, NULL, NULL, NULL, NULL, 0, &out)) return L"";
    std::wstring w = MailFromBytes(std::string((char*)out.pbData, out.cbData), true);
    LocalFree(out.pbData);
    return w;
}
// 自带的 IMAP 客户端（SChannel TLS + 手工发 ID 命令）。
// 网易在 SELECT 前强制要 ID，curl 发不出来（退出码 67），所以收信改走这里。
// 实现在 src\mail_imap.cpp。
bool ImapFetchRecent(const std::wstring& host, int port, const std::wstring& user, const std::wstring& pass,
                     bool unseen, int maxMsgs, std::vector<std::wstring>* uids,
                     std::vector<std::string>* raws, std::wstring* errOut);
// 从整封原文里取一个头字段（只扫头部，遇到空行就停；折行续行也拼上）
static std::wstring MailHeadValue(const std::string& raw, const char* key) {
    std::string want = std::string(key) + ":";
    for (auto& ch : want) ch = (char)tolower((unsigned char)ch);
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t e = raw.find('\n', pos);
        if (e == std::string::npos) break;
        std::string line = raw.substr(pos, e - pos);
        pos = e + 1;
        while (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) break;                       // 头部结束
        std::string low = line;
        for (size_t i = 0; i < low.size() && i < want.size(); ++i) low[i] = (char)tolower((unsigned char)low[i]);
        if (low.rfind(want, 0) == 0) {
            std::string v = line.substr(want.size());
            while (!v.empty() && v[0] == ' ') v.erase(0, 1);
            return MailDecodeHeader(MailFromUtf8(v));
        }
    }
    return std::wstring();
}
static std::wstring MailCurlExe() {
    std::wstring p = L"C:\\Windows\\System32\\curl.exe";
    if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return p;
    wchar_t buf[MAX_PATH] = { 0 };
    DWORD n = SearchPathW(NULL, L"curl.exe", NULL, MAX_PATH, buf, NULL);
    if (n > 0 && n < MAX_PATH) return std::wstring(buf, n);
    return L"";
}
static std::string MailReadFile(const std::wstring& p) {
    std::string s;
    HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return s;
    DWORD sz = GetFileSize(h, NULL);
    if (sz > 500000) sz = 500000;
    s.resize((size_t)sz);
    DWORD rd = 0;
    if (sz) ReadFile(h, s.data(), sz, &rd, NULL);
    s.resize((size_t)rd);
    CloseHandle(h);
    return s;
}
// 跑一次 curl：-K 读配置（账号在配置文件里，不出现在进程命令行上）
static bool MailRun(const std::wstring& cfg, const std::wstring& outp, DWORD& code, std::wstring& err) {
    std::wstring exe = MailCurlExe();
    if (exe.empty()) { err = L"本机找不到 curl.exe"; return false; }
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE hOut = CreateFileW(outp.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hOut == INVALID_HANDLE_VALUE) { err = L"临时文件写不进去"; return false; }
    STARTUPINFOW si; ZeroMemory(&si, sizeof(si)); si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    si.hStdOutput = hOut; si.hStdError = hOut; si.hStdInput = NULL;
    PROCESS_INFORMATION pi; ZeroMemory(&pi, sizeof(pi));
    std::wstring cmd = L"\"" + exe + L"\" -sS -K \"" + cfg + L"\"";
    BOOL ok = CreateProcessW(NULL, cmd.data(), NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    if (!ok) { CloseHandle(hOut); DeleteFileW(outp.c_str()); err = L"curl 起不来"; return false; }
    DWORD w = WaitForSingleObject(pi.hProcess, 35000);   // 比 curl 自己的 max-time 多留 5 秒给进程收尾
    if (w == WAIT_TIMEOUT) { TerminateProcess(pi.hProcess, 99); code = 99; err = L"超时（连不上服务器）"; }
    else GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess); CloseHandle(hOut);
    return true;
}
static std::wstring MailCut(const std::wstring& s, size_t n) {
    return s.size() <= n ? s : s.substr(0, n) + L"…";
}
static std::wstring MailFromName(const std::wstring& f) {   // "张三 <x@y>" → "张三"
    size_t a = f.find(L'<');
    std::wstring s = (a == std::wstring::npos) ? f : f.substr(0, a);
    while (!s.empty() && (s.back() == L' ' || s.back() == L'\t' || s.back() == L'"')) s.pop_back();
    if (s.empty()) return f;
    return s;
}
// ---------- 多邮箱账户（最多 3 个，各自独立配置与缓存） ----------
// 账户 0 沿用原来的 MailAddr / MailPass…（保证老配置不丢），账户 1、2 的键加后缀 "1"/"2"；
// 缓存目录同理：账户 0 = data\，账户 1 = data\mail1\，账户 2 = data\mail2\。
static const wchar_t* MailAccSuffix(int acc) { return acc == 1 ? L"1" : (acc == 2 ? L"2" : L""); }
static std::wstring MailAccDir(int acc) {
    if (acc <= 0) return g_dataDir;
    return g_dataDir + L"mail" + std::to_wstring(acc) + L"\\";
}
static bool MailAccFilled(int acc) {
    wchar_t k[40]; swprintf(k, 40, L"MailAddr%s", MailAccSuffix(acc));
    return !TtsRegStr(k, L"").empty();
}
// b20：删账户前先备份到 Bak* 一组键（只留最近一次），删完能在 UI 里一键恢复，
// 不用再手动改注册表。空账户不备份，避免把上一次有效备份顶掉。
static void MailAccBackup(int acc) {
    wchar_t k[40];
    swprintf(k, 40, L"MailAddr%s", MailAccSuffix(acc));     std::wstring addr = TtsRegStr(k, L"");
    swprintf(k, 40, L"MailPass%s", MailAccSuffix(acc));     std::wstring pass = TtsRegStr(k, L"");
    if (addr.empty() && pass.empty()) return;               // 本来就是空账户：没有可备份的内容
    swprintf(k, 40, L"MailHost%s", MailAccSuffix(acc));     std::wstring host = TtsRegStr(k, L"");
    swprintf(k, 40, L"MailPort%s", MailAccSuffix(acc));     std::wstring port = TtsRegStr(k, L"");
    swprintf(k, 40, L"MailSmtpHost%s", MailAccSuffix(acc)); std::wstring smtp = TtsRegStr(k, L"");
    swprintf(k, 40, L"MailSmtpPort%s", MailAccSuffix(acc)); std::wstring sport = TtsRegStr(k, L"");
    swprintf(k, 40, L"MailPreset%s", MailAccSuffix(acc));   std::wstring preset = TtsRegStr(k, L"");
    TtsRegSet(L"BakAcc",  std::to_wstring(acc).c_str());
    TtsRegSet(L"BakAddr", addr.c_str());
    TtsRegSet(L"BakHost", host.c_str());
    TtsRegSet(L"BakPass", pass.c_str());
    TtsRegSet(L"BakPort", port.c_str());
    TtsRegSet(L"BakSmtp", smtp.c_str());
    TtsRegSet(L"BakSmtpPort", sport.c_str());
    TtsRegSet(L"BakPreset", preset.c_str());
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t ts[32]; swprintf(ts, 32, L"%02d-%02d %02d:%02d", st.wMonth, st.wDay, st.wHour, st.wMinute);
    TtsRegSet(L"BakTime", ts);
}
static bool MailAccHasBackup() {
    return !TtsRegStr(L"BakAddr", L"").empty() || !TtsRegStr(L"BakPass", L"").empty();
}
static std::wstring MailAccBackupLabel() {
    if (!MailAccHasBackup()) return L"恢复已删账户（无备份）";
    std::wstring t = TtsRegStr(L"BakTime", L"");
    return t.empty() ? L"恢复已删账户" : (L"恢复已删账户（" + t + L"）");
}
static bool MailAccRestore() {                      // 把删除前备份的账户写回它原来的槽位
    if (!MailAccHasBackup()) return false;
    int acc = 0;
    std::wstring a = TtsRegStr(L"BakAcc", L"0");
    for (wchar_t c : a) if (c >= L'0' && c <= L'9') acc = acc * 10 + (c - L'0');
    if (acc < 0 || acc > 2) acc = 0;
    wchar_t k[40];
    swprintf(k, 40, L"MailAddr%s", MailAccSuffix(acc));     TtsRegSet(k, TtsRegStr(L"BakAddr", L"").c_str());
    swprintf(k, 40, L"MailHost%s", MailAccSuffix(acc));     TtsRegSet(k, TtsRegStr(L"BakHost", L"").c_str());
    swprintf(k, 40, L"MailPass%s", MailAccSuffix(acc));     TtsRegSet(k, TtsRegStr(L"BakPass", L"").c_str());
    swprintf(k, 40, L"MailPort%s", MailAccSuffix(acc));     TtsRegSet(k, TtsRegStr(L"BakPort", L"").c_str());
    swprintf(k, 40, L"MailSmtpHost%s", MailAccSuffix(acc)); TtsRegSet(k, TtsRegStr(L"BakSmtp", L"").c_str());
    swprintf(k, 40, L"MailSmtpPort%s", MailAccSuffix(acc)); TtsRegSet(k, TtsRegStr(L"BakSmtpPort", L"").c_str());
    swprintf(k, 40, L"MailPreset%s", MailAccSuffix(acc));   TtsRegSet(k, TtsRegStr(L"BakPreset", L"").c_str());
    g_mailAcc = acc;
    TtsRegSet(L"MailAcc", std::to_wstring(acc).c_str());
    MailLoad();
    g_mailStatus = L"已恢复账户" + std::to_wstring(acc + 1) + L"，授权码也一起回来了";
    return true;
}
static void MailAccClear(int acc) {                 // 删账户：抹掉该账户的键与列表缓存（正文目录留着不占事）
    wchar_t k[40];
    const wchar_t* keys[] = { L"MailAddr%s", L"MailHost%s", L"MailPass%s", L"MailPort%s",
                              L"MailSmtpHost%s", L"MailSmtpPort%s", L"MailPreset%s" };
    for (auto f : keys) { swprintf(k, 40, f, MailAccSuffix(acc)); TtsRegSet(k, L""); }
    DeleteFileW((MailAccDir(acc) + L"mail_list.dat").c_str());
    g_mailItems.clear(); g_mailSel = 0;
    if (acc == g_mailAcc) {
        g_mailAddr.clear(); g_mailPass.clear(); g_mailStatus.clear(); g_mailListMsg.clear();
    }
}
static std::wstring MailAccLabel(int acc) {
    wchar_t k[40]; swprintf(k, 40, L"MailAddr%s", MailAccSuffix(acc));
    std::wstring a = TtsRegStr(k, L"");
    std::wstring t = (acc == g_mailAcc ? L"● " : L"") + std::wstring(L"账户") + std::to_wstring(acc + 1);
    if (a.empty()) return t + L"（空）";
    size_t at = a.find(L'@');
    if (at != std::wstring::npos) a = a.substr(0, at);           // 按钮窄，只显示 @ 前面那段
    return t + L"：" + MailClipText(a, 8);
}
static void MailSave() {
    wchar_t k[40];
    swprintf(k, 40, L"MailAddr%s", MailAccSuffix(g_mailAcc));    TtsRegSet(k, g_mailAddr.c_str());
    swprintf(k, 40, L"MailHost%s", MailAccSuffix(g_mailAcc));    TtsRegSet(k, g_mailHost.c_str());
    swprintf(k, 40, L"MailPass%s", MailAccSuffix(g_mailAcc));    TtsRegSet(k, MailProtect(g_mailPass).c_str());
    wchar_t b[16]; swprintf(b, 16, L"%d", g_mailPort);
    swprintf(k, 40, L"MailPort%s", MailAccSuffix(g_mailAcc));    TtsRegSet(k, b);
    TtsRegSet(L"MailOn", g_mailOn ? L"1" : L"0");
    swprintf(k, 40, L"MailSmtpHost%s", MailAccSuffix(g_mailAcc)); TtsRegSet(k, g_mailSmtpHost.c_str());
    swprintf(b, 16, L"%d", g_mailSmtpPort);
    swprintf(k, 40, L"MailSmtpPort%s", MailAccSuffix(g_mailAcc)); TtsRegSet(k, b);
    swprintf(k, 40, L"MailPreset%s", MailAccSuffix(g_mailAcc));  TtsRegSet(k, g_mailPresetName.c_str());
    TtsRegSet(L"MailAcc", std::to_wstring(g_mailAcc).c_str());   // 记住上次用的账户
    BootMark(L"mail_saved");
}
static void MailLoad() {
    wchar_t k[40];
    swprintf(k, 40, L"MailAddr%s", MailAccSuffix(g_mailAcc));   g_mailAddr = TtsRegStr(k, L"");
    swprintf(k, 40, L"MailHost%s", MailAccSuffix(g_mailAcc));   g_mailHost = TtsRegStr(k, L"imap.qq.com");
    swprintf(k, 40, L"MailPass%s", MailAccSuffix(g_mailAcc));   g_mailPass = MailUnprotect(TtsRegStr(k, L""));
    swprintf(k, 40, L"MailPort%s", MailAccSuffix(g_mailAcc));
    std::wstring port = TtsRegStr(k, L"993");
    int p = 0; for (wchar_t c : port) if (c >= L'0' && c <= L'9') p = p * 10 + (c - L'0');
    if (p > 0) g_mailPort = p;
    g_mailOn = RegGetStrInt(L"MailOn", 1) != 0;
    swprintf(k, 40, L"MailPreset%s", MailAccSuffix(g_mailAcc)); g_mailPresetName = TtsRegStr(k, L"QQ邮箱");
    swprintf(k, 40, L"MailSmtpHost%s", MailAccSuffix(g_mailAcc)); g_mailSmtpHost = TtsRegStr(k, L"");
    if (g_mailSmtpHost.empty()) {                      // 新账户没填过 SMTP：按选的服务商补一个默认
        if (g_mailPresetName.find(L"163") != std::wstring::npos)      g_mailSmtpHost = L"smtp.163.com";
        else if (g_mailPresetName.find(L"126") != std::wstring::npos) g_mailSmtpHost = L"smtp.126.com";
        else if (g_mailPresetName.find(L"Outlook") != std::wstring::npos) g_mailSmtpHost = L"smtp.office365.com";
        else if (g_mailPresetName.find(L"Gmail") != std::wstring::npos) g_mailSmtpHost = L"smtp.gmail.com";
        else g_mailSmtpHost = L"smtp.qq.com";
    }
    swprintf(k, 40, L"MailSmtpPort%s", MailAccSuffix(g_mailAcc));
    std::wstring sp = TtsRegStr(k, L"465");
    int spv = 0; for (wchar_t c : sp) if (c >= L'0' && c <= L'9') spv = spv * 10 + (c - L'0');
    if (spv > 0) g_mailSmtpPort = spv;
    g_mailSmtpPortTxt = std::to_wstring(g_mailSmtpPort);
    swprintf(k, 40, L"MailPreset%s", MailAccSuffix(g_mailAcc)); g_mailPresetName = TtsRegStr(k, L"QQ邮箱");
    if (!g_mailPass.empty()) g_mailStatus = L"已保存账号，点「检查新邮件」试试";
    g_mailSpamOn   = RegGetStrInt(L"SpamOn", 1) != 0;      // 第五轮：广告拦截总开关
    g_mailSpamHide = RegGetStrInt(L"SpamHide", 1) != 0;
}
// 真正去拉一次：未读邮件数 + 最新一封的发件人/主题
static void MailCheckApply(MailJob* j) {
    time_t now = time(NULL); struct tm* lt = localtime(&now);
    wchar_t tb[32]; swprintf(tb, 32, L"%02d:%02d", lt ? lt->tm_hour : 0, lt ? lt->tm_min : 0);
    std::wstring tm = tb;

    if (!j->ok) {
        g_mailStatus = L"检查失败：" + j->err + L"（" + tm + L"）";
        BootMark(L"mail_fail_imap");
    } else {
        int cnt = (int)j->raws.size();
        if (cnt > 0) {
            std::wstring lastFrom = MailHeadValue(j->raws.back(), "From");
            std::wstring lastSubj = MailHeadValue(j->raws.back(), "Subject");
            g_mailStatus = std::wstring(L"未读 ") + std::to_wstring(cnt) + L" 封（检查于 " + tm + L"）";
            g_mailLast = L"最新：" + MailCut(MailFromName(lastFrom), 18) + L" · " + MailCut(lastSubj.empty() ? L"(无主题)" : lastSubj, 26);
            std::wstring sig = lastFrom + L"|" + lastSubj;
            if (sig != g_mailSig) {
                g_mailSig = sig;
                if (g_mailOn) {
                    SpeakSay(L"你有新邮件，来自" + MailCut(MailFromName(lastFrom), 12) + L"，主题是" + MailCut(lastSubj, 30), false);
                    ShowBubble(L"📮 新邮件：" + MailCut(lastSubj.empty() ? L"(无主题)" : lastSubj, 24), 150);
                    BootMark(L"mail_new");
                }
            }
        } else {
            g_mailStatus = L"没有未读邮件（检查于 " + tm + L"）";
            g_mailSig.clear();
        }
        BootMark(L"mail_ok");
    }
    g_mailNext = GetTickCount64() + 300000ULL;   // 5 分钟后再自动看一眼
    if (g_mailWnd) RenderGlassSheet(g_mailWnd);
}
static void MailCheck(bool manual) {
    if (g_mailBusy) return;
    if (g_mailAddr.empty() || g_mailPass.empty() || g_mailHost.empty()) {
        g_mailStatus = L"还没填全：地址 / 授权码 / 服务器";
        if (g_mailWnd) RenderGlassSheet(g_mailWnd);
        if (manual) ShowBubble(L"先在面板里把邮箱地址和授权码填上", 130);
        g_mailNext = GetTickCount64() + 60000ULL;
        return;
    }
    MailJob* j = new MailJob;
    j->kind = 1;
    j->manual = manual;
    j->host = g_mailHost; j->port = g_mailPort; j->addr = g_mailAddr; j->pass = g_mailPass;
    if (!MailJobStart(j)) { if (manual) ShowBubble(L"上一件邮件的事还没做完，稍等一下", 110); return; }
    g_mailBusy = true;
    g_mailStatus = L"正在检查未读…";
    if (g_mailWnd) RenderGlassSheet(g_mailWnd);
}
static void MailTick() {   // 挂在主定时器上，靠时间戳节流，不额外开定时器
    if (!g_mailOn) return;
    if (g_mailAddr.empty() || g_mailPass.empty() || g_mailHost.empty()) return;
    if (g_mailNext && GetTickCount64() < g_mailNext) return;
    MailCheck(false);
}

// ============================================================
// 邮件列表的拉取、解析与本地缓存
//  路线不变（系统 curl.exe 走 imaps），不引入第三方库。
//  一次刷新取「最近 8 封」：先 SEARCH 拿 UID，再逐封拉整封；
//  正文在本地折行缓存，点开直接看，不用再连服务器。
// ============================================================
static std::string MailCurlRaw(const std::wstring& pathSuffix, DWORD& code, std::wstring& err, bool& ran) {
    ran = false;
    if (MailCurlExe().empty()) { err = L"本机找不到 curl.exe"; return std::string(); }
    std::wstring cfg = DP(L"mail_cfg2.tmp"), outp = DP(L"mail_out2.tmp");
    std::string c;
    c += "url = \"imaps://" + MailUtf8(g_mailHost) + ":" + std::to_string(g_mailPort) + "/" + MailUtf8(pathSuffix) + "\"\r\n";
    std::string u = MailUtf8(g_mailAddr) + ":" + MailUtf8(g_mailPass);
    std::string esc;
    for (char ch : u) { if (ch == '"' || ch == '\\') esc += '\\'; esc += ch; }
    c += "user = \"" + esc + "\"\r\n";
    c += "silent\r\nmax-time = 20\r\n";
    HANDLE h = CreateFileW(cfg.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD wr = 0; WriteFile(h, c.data(), (DWORD)c.size(), &wr, NULL); CloseHandle(h);
    }
    ran = MailRun(cfg, outp, code, err);
    std::string raw = MailReadFile(outp);
    DeleteFileW(cfg.c_str());       // 配置里是明文授权码，用完立刻删
    DeleteFileW(outp.c_str());
    return raw;
}
static std::wstring MailWideCP(const std::string& s, UINT cp) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(cp, 0, s.c_str(), (int)s.size(), NULL, 0);
    if (n <= 0) return std::wstring();
    std::wstring w((size_t)n, 0);
    MultiByteToWideChar(cp, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}
static bool MailLooksUtf8(const std::string& s) {
    int need = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = (unsigned char)s[i];
        if (need) { if ((c & 0xC0) != 0x80) return false; --need; }
        else if (c >= 0x80) {
            if ((c & 0xE0) == 0xC0) need = 1;
            else if ((c & 0xF0) == 0xE0) need = 2;
            else if ((c & 0xF8) == 0xF0) need = 3;
            else return false;
        }
    }
    return need == 0;
}
static std::wstring MailWideByCharset(const std::string& s, const std::wstring& csIn) {
    if (s.empty()) return std::wstring();
    std::wstring cs = csIn;
    for (auto& ch : cs) ch = (wchar_t)towlower(ch);
    while (!cs.empty() && (cs[0] == L' ' || cs[0] == L'"' || cs[0] == L'\'')) cs.erase(0, 1);
    size_t q = cs.find_first_of(L"\"'; \t");
    if (q != std::wstring::npos) cs.resize(q);
    if (cs.find(L"utf-8") != std::wstring::npos || cs.find(L"utf8") != std::wstring::npos)
        return MailFromBytes(s, true);
    if (cs.find(L"gb") != std::wstring::npos || cs.find(L"cp936") != std::wstring::npos)
        return MailFromBytes(s, false);
    if (cs.find(L"big5") != std::wstring::npos)   return MailWideCP(s, 950);
    if (cs.find(L"iso-8859") != std::wstring::npos) return MailWideCP(s, 28591);
    if (cs.find(L"ks_c") != std::wstring::npos)   return MailWideCP(s, 949);
    if (!cs.empty()) return MailFromBytes(s, true);
    return MailLooksUtf8(s) ? MailFromBytes(s, true) : MailFromBytes(s, false);
}
static std::string MailLowerStr(const std::string& s) {
    std::string out = s;
    for (auto& ch : out) ch = (char)tolower((unsigned char)ch);
    return out;
}
static std::string MailQpDecode(const std::string& in) {
    std::string out;
    auto cv = [](int c)->int { if (c >= '0' && c <= '9') return c - '0';
                               if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                               if (c >= 'A' && c <= 'F') return c - 'A' + 10; return -1; };
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '=' && i + 1 < in.size()) {
            if (in[i + 1] == '\r' || in[i + 1] == '\n') {      // 软换行：整段丢掉
                i += 1;
                if (in[i] == '\r' && i + 1 < in.size() && in[i + 1] == '\n') i += 1;
                continue;
            }
            if (i + 2 < in.size()) {
                int a = cv(in[i + 1]), b = cv(in[i + 2]);
                if (a >= 0 && b >= 0) { out += (char)((a << 4) | b); i += 2; continue; }
            }
        }
        out += in[i];
    }
    return out;
}
static void MailSplitHead(const std::string& msg, std::string& head, std::string& body) {
    size_t p = msg.find("\r\n\r\n");
    if (p == std::string::npos) p = msg.find("\n\n");
    if (p == std::string::npos) { head = msg; body.clear(); return; }
    head = msg.substr(0, p);
    body = msg.substr(p + (msg[p] == '\r' ? 4 : 2));
}
static std::vector<std::pair<std::string, std::string>> MailHeadFields(const std::string& head) {
    std::vector<std::pair<std::string, std::string>> v;
    size_t pos = 0;
    while (pos < head.size()) {
        size_t e = head.find('\n', pos);
        std::string line = head.substr(pos, (e == std::string::npos ? head.size() : e) - pos);
        pos = (e == std::string::npos) ? head.size() : e + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.empty()) continue;
        if (line[0] == ' ' || line[0] == '\t') {              // 折行续行
            if (!v.empty()) v.back().second += " " + line.substr(1);
            continue;
        }
        size_t c = line.find(':');
        if (c == std::string::npos) continue;
        std::string nm = MailLowerStr(line.substr(0, c)), val = line.substr(c + 1);
        while (!val.empty() && val[0] == ' ') val.erase(0, 1);
        v.push_back({ nm, val });
    }
    return v;
}
static std::string MailFieldOf(const std::vector<std::pair<std::string, std::string>>& fs, const char* name) {
    std::string want = MailLowerStr(name);
    for (const auto& f : fs) if (f.first == want) return f.second;
    return std::string();
}
static std::wstring MailHeadText(const std::string& v) {   // 头字段 → 宽字符（含 RFC2047 解码）
    if (v.empty()) return std::wstring();
    return MailDecodeHeader(MailWideByCharset(v, L""));
}
static std::string MailBodyDecode(const std::string& body, const std::string& cte) {
    std::string low = MailLowerStr(cte);
    if (low.find("base64") != std::string::npos) {
        std::string clean;
        for (char ch : body)
            if (ch != ' ' && ch != '\r' && ch != '\n' && ch != '\t') clean += ch;
        return MailB64(clean);
    }
    if (low.find("quoted-printable") != std::string::npos) return MailQpDecode(body);
    return body;
}
static void MailReplaceAll(std::wstring& s, const std::wstring& from, const std::wstring& to) {
    if (from.empty()) return;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::wstring::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
}
static std::wstring MailHtmlEnt(const std::wstring& in) {
    std::wstring s = in;
    MailReplaceAll(s, L"&nbsp;", L" ");
    MailReplaceAll(s, L"&lt;", L"<");
    MailReplaceAll(s, L"&gt;", L">");
    MailReplaceAll(s, L"&quot;", L"\"");
    MailReplaceAll(s, L"&#39;", L"'");
    MailReplaceAll(s, L"&#160;", L" ");
    MailReplaceAll(s, L"&amp;", L"&");
    // 数字实体 &#123; / &#x7b;
    for (size_t i = 0; i + 3 < s.size(); ) {
        if (s[i] == L'&' && s[i + 1] == L'#') {
            size_t e = s.find(L';', i);
            if (e == std::wstring::npos || e - i > 9) { ++i; continue; }
            std::wstring num = s.substr(i + 2, e - i - 2);
            long v = 0; bool hex = (!num.empty() && (num[0] == L'x' || num[0] == L'X'));
            for (size_t k = hex ? 1 : 0; k < num.size(); ++k) {
                wchar_t c = num[k];
                int d = (c >= L'0' && c <= L'9') ? (c - L'0')
                      : (c >= L'a' && c <= L'f') ? (c - L'a' + 10)
                      : (c >= L'A' && c <= L'F') ? (c - L'A' + 10) : -1;
                if (d < 0) { v = -1; break; }
                v = v * (hex ? 16 : 10) + d;
            }
            if (v > 0 && v < 0x10000) { s.replace(i, e - i + 1, 1, (wchar_t)v); ++i; }
            else ++i;
        } else ++i;
    }
    return s;
}
static std::wstring MailHtmlText(const std::wstring& h) {   // HTML → 纯文本（够看正文，不做排版）
    std::wstring low = h;
    for (auto& c : low) c = (wchar_t)towlower(c);
    std::wstring out;
    for (size_t i = 0; i < h.size(); ++i) {
        if (h[i] != L'<') { if (h[i] != L'\r') out += h[i]; continue; }
        size_t e = h.find(L'>', i);
        if (e == std::wstring::npos) break;
        std::wstring tag = low.substr(i + 1, e - i - 1);
        while (!tag.empty() && tag[0] == L'/') tag.erase(0, 1);
        size_t sp = tag.find_first_of(L" \t");
        if (sp != std::wstring::npos) tag.resize(sp);
        if (tag == L"br" || tag == L"p" || tag == L"div" || tag == L"tr" || tag == L"li" || tag == L"h1"
            || tag == L"h2" || tag == L"h3" || tag == L"blockquote") out += L'\n';
        if (tag == L"script" || tag == L"style") {          // 整段跳过
            std::wstring close = L"</" + tag + L">";
            size_t e2 = low.find(close, i);
            if (e2 == std::wstring::npos) break;
            i = e2 + close.size() - 1;
            continue;
        }
        i = e;
    }
    return MailHtmlEnt(out);
}
static void MailMimeCollect(const std::string& part, int depth, std::wstring& plain, std::wstring& html) {
    if (depth > 5) return;
    std::string head, body;
    MailSplitHead(part, head, body);
    auto fs = MailHeadFields(head);
    std::string ct = MailLowerStr(MailFieldOf(fs, "content-type"));
    std::string cte = MailFieldOf(fs, "content-transfer-encoding");
    std::wstring charset;
    size_t cs = ct.find("charset=");
    if (cs != std::string::npos) charset = MailFromUtf8(ct.substr(cs + 8));
    while (!charset.empty() && (charset.back() == L' ' || charset.back() == L';' || charset.back() == L'"'))
        charset.pop_back();
    if (ct.rfind("multipart/", 0) == 0 || ct.empty()) {
        size_t bp = ct.find("boundary=");
        std::string bnd;
        if (bp != std::string::npos) {
            bnd = MailFieldOf(fs, "content-type").substr(bp + 9);
            while (!bnd.empty() && (bnd[0] == '"' || bnd[0] == ' ')) bnd.erase(0, 1);
            size_t q2 = bnd.find('"');
            if (q2 != std::string::npos) bnd.resize(q2);
            while (!bnd.empty() && (bnd.back() == ' ' || bnd.back() == ';')) bnd.pop_back();
        }
        if (!bnd.empty()) {
            std::string delim = "--" + bnd;
            size_t pos = 0;
            while (true) {
                size_t st = body.find(delim, pos);
                if (st == std::string::npos) break;
                size_t nx = body.find(delim, st + delim.size());
                if (nx == std::string::npos) break;
                std::string sub = body.substr(st + delim.size(), nx - st - delim.size());
                pos = nx;
                while (!sub.empty() && (sub[0] == '\r' || sub[0] == '\n')) sub.erase(0, 1);
                while (!sub.empty() && (sub.back() == '\r' || sub.back() == '\n')) sub.pop_back();
                if (sub.empty()) continue;
                MailMimeCollect(sub, depth + 1, plain, html);
                if (!plain.empty() && html.empty()) break;   // 已经拿到纯文本正文，不必再挖
            }
            return;
        }
    }
    std::string dec = MailBodyDecode(body, cte);
    if (ct.rfind("text/plain", 0) == 0 || ct.empty()) {
        if (plain.empty()) plain = MailWideByCharset(dec, charset);
    } else if (ct.rfind("text/html", 0) == 0) {
        if (html.empty()) html = MailHtmlText(MailWideByCharset(dec, charset));
    }
}
static std::wstring MailCleanText(const std::wstring& in) {
    std::wstring s = in;
    MailReplaceAll(s, L"\r", L"");
    // 每行尾部空白去掉、3 个以上空行压成 1 个
    std::wstring out;
    int blank = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != L'\n') { out += s[i]; blank = 0; continue; }
        while (!out.empty() && (out.back() == L' ' || out.back() == L'\t')) out.pop_back();
        if (out.empty() || out.back() == L'\n') { if (++blank > 1) continue; }
        out += L'\n';
    }
    while (!out.empty() && (out.back() == L'\n' || out.back() == L' ')) out.pop_back();
    size_t i0 = 0;
    while (i0 < out.size() && (out[i0] == L'\n' || out[i0] == L' ')) ++i0;
    out.erase(0, i0);
    if (out.size() > 40000) out.resize(40000);
    return out;
}
static void MailWrapInto(const std::wstring& text, size_t width, std::vector<std::wstring>& out) {
    out.clear();
    std::wstring line; size_t w = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        wchar_t c = text[i];
        if (c == L'\n') { out.push_back(line); line.clear(); w = 0; continue; }
        size_t cw = (c < 0x80) ? 1 : 2;           // 中文按两格算，折行位置才不歪
        if (w + cw > width) { out.push_back(line); line.clear(); w = 0; }
        line += c; w += cw;
    }
    if (!line.empty()) out.push_back(line);
    while (!out.empty() && out.back().empty()) out.pop_back();
}
static std::wstring MailBodyPath(const std::wstring& uid) { return MailAccDir(g_mailAcc) + L"mailbody\\" + uid + L".txt"; }
static std::wstring MailListPath() { return MailAccDir(g_mailAcc) + L"mail_list.dat"; }
static void MailListLoadCache() {
    if (!g_mailItems.empty()) return;
    std::wstring txt = ReadUtf8File(MailListPath());
    if (txt.empty()) return;
    size_t pos = 0;
    while (pos < txt.size()) {
        size_t e = txt.find(L'\n', pos);
        std::wstring line = txt.substr(pos, (e == std::wstring::npos ? txt.size() : e) - pos);
        pos = (e == std::wstring::npos) ? txt.size() : e + 1;
        if (line.empty()) continue;
        std::vector<std::wstring> p;                 // 按竖线拆（本文件没有 SplitW，就地拆）
        {
            size_t a = 0;
            while (true) {
                size_t b = line.find(L'|', a);
                if (b == std::wstring::npos) { p.push_back(line.substr(a)); break; }
                p.push_back(line.substr(a, b - a)); a = b + 1;
            }
        }
        MailItem it; it.uid = p.size() > 0 ? p[0] : L"";        it.date = p.size() > 1 ? p[1] : L"";
        it.from = p.size() > 2 ? p[2] : L"";
        it.subj = p.size() > 3 ? p[3] : L"";
        it.spam = p.size() > 4 && p[4] == L"1";
        it.bodyLoaded = false;
        if (!it.uid.empty()) g_mailItems.push_back(it);
        if ((int)g_mailItems.size() >= 400) break;      // 缓存里留 400 封，列表按页翻
    }
    if (!g_mailItems.empty() && g_mailListMsg == L"还没拉过，点「刷新」收一次")
        g_mailListMsg = L"上次拉到的 " + std::to_wstring(g_mailItems.size()) + L" 封（本地缓存），点「刷新」收新的";
}
static void MailListSaveCache() {
    std::wstring txt;
    for (const auto& it : g_mailItems) {
        std::wstring f = it.from, s = it.subj, d = it.date;
        MailReplaceAll(f, L"|", L"／"); MailReplaceAll(s, L"|", L"／"); MailReplaceAll(d, L"|", L"／");
        MailReplaceAll(f, L"\n", L" "); MailReplaceAll(s, L"\n", L" ");
        txt += it.uid + L"|" + d + L"|" + f + L"|" + s + L"|" + (it.spam ? L"1" : L"0") + L"\n";
    }
    EnsureDirPath(MailAccDir(g_mailAcc));
    WriteUtf8File(MailListPath(), txt);
}
static void MailParseUidList(const std::string& raw, std::vector<std::wstring>& out) {
    size_t pos = 0; bool sawKey = false;
    while (pos < raw.size()) {
        size_t e = raw.find('\n', pos);
        std::string line = raw.substr(pos, (e == std::string::npos ? raw.size() : e) - pos);
        pos = (e == std::string::npos) ? raw.size() : e + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        std::string low = MailLowerStr(line);
        size_t key = low.find("search");
        if (key == std::string::npos) continue;
        sawKey = true;
        size_t i = key + 6;
        while (i < line.size()) {
            if (line[i] >= '0' && line[i] <= '9') {
                size_t st = i;
                while (i < line.size() && line[i] >= '0' && line[i] <= '9') ++i;
                out.push_back(MailFromUtf8(line.substr(st, i - st)));
            } else ++i;
        }
    }
    if (sawKey) return;
    size_t p2 = 0;                                       // 兜底：只吐了一串数字的版本
    while (p2 < raw.size()) {
        size_t e = raw.find('\n', p2);
        std::string line = raw.substr(p2, (e == std::string::npos ? raw.size() : e) - p2);
        p2 = (e == std::string::npos) ? raw.size() : e + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.empty()) continue;
        bool digits = true;
        for (char ch : line) if (ch < '0' || ch > '9') { digits = false; break; }
        if (digits) out.push_back(MailFromUtf8(line));
    }
}
// 拉一次列表：SEARCH → 逐封整封 → 存缓存
static void MailListApply(MailJob* j) {
    if (!j->ok) {
        g_mailListMsg = L"拉取失败：" + j->err;
        if (g_mailListWnd) RenderGlassSheet(g_mailListWnd);
        return;
    }
    if (j->raws.empty()) {
        g_mailListMsg = L"信箱是空的（一封都没有）";
        if (g_mailListWnd) RenderGlassSheet(g_mailListWnd);
        return;
    }

    g_mailItems.clear();
    g_mlPage = 0;                                       // 收到新邮件就回最新一页
    int fail = 0;
    for (size_t k = 0; k < j->raws.size(); ++k) {          // 服务器端已经按「新→旧」返回
        std::string msg = j->raws[k];
        if (msg.empty()) { ++fail; continue; }
        std::string head, body;
        MailSplitHead(msg, head, body);
        auto fs = MailHeadFields(head);
        MailItem it;
        it.uid = j->uids[k];
        it.from = MailHeadText(MailFieldOf(fs, "from"));
        it.subj = MailHeadText(MailFieldOf(fs, "subject"));
        it.date = MailHeadText(MailFieldOf(fs, "date"));
        std::wstring plain, html;
        MailMimeCollect(msg, 0, plain, html);
        std::wstring txt = MailCleanText(plain.empty() ? html : plain);
        if (txt.empty()) txt = L"（这封没有可显示的纯文本正文，可能是图片或附件邮件）";
        it.body = txt;
        it.bodyLoaded = true;
        it.spam = MailSpamJudge(it.from, it.subj, txt);     // 拉下来就判一次，列表里标 [广告]
        g_mailItems.push_back(it);
        EnsureDirPath(MailAccDir(g_mailAcc) + L"mailbody\\");
        WriteUtf8File(MailBodyPath(it.uid), txt);
    }
    if (g_mailItems.empty()) {
        g_mailListMsg = L"拉取失败：一封都没取到（" + std::to_wstring(fail) + L" 封出错）";
        if (g_mailListWnd) RenderGlassSheet(g_mailListWnd);
        return;
    }
    MailListSaveCache();
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t tb[32]; swprintf(tb, 32, L"%02d:%02d", st.wHour, st.wMinute);
    g_mailListMsg = L"收了最近 " + std::to_wstring(g_mailItems.size()) + L" 封（" + tb + L" 拉的）；更早的用「更早」翻页";
    if (fail) g_mailListMsg += L"，另有 " + std::to_wstring(fail) + L" 封出错";
    BootMark(L"mail_list_ok");
    if (j->manual) ShowBubble(L"邮件拉好了，点一封看全文", 130);
    if (g_mailListWnd) RenderGlassSheet(g_mailListWnd);
}
// 拉一次列表：网络部分在工作线程，解析与落盘回到界面线程
static void MailListRefresh(bool manual) {
    if (g_mailFetching) return;
    if (g_mailAddr.empty() || g_mailPass.empty() || g_mailHost.empty()) {
        g_mailListMsg = L"还没填全：先在大橘邮箱面板填邮箱地址和授权码";
        if (g_mailListWnd) RenderGlassSheet(g_mailListWnd);
        if (manual) ShowBubble(L"先把邮箱地址和授权码填上", 130);
        return;
    }
    MailJob* j = new MailJob;
    j->kind = 2;
    j->manual = manual;
    j->host = g_mailHost; j->port = g_mailPort; j->addr = g_mailAddr; j->pass = g_mailPass;
    if (!MailJobStart(j)) { if (manual) ShowBubble(L"上一件邮件的事还没做完，稍等一下", 110); return; }
    g_mailFetching = true;
    g_mailListMsg = L"正在后台拉最近邮件…（界面不用等）";
    if (g_mailListWnd) RenderGlassSheet(g_mailListWnd);
}
// ---------- 发邮件（SMTP 走 curl，和收信共用同一套账号/授权码） ----------
static std::string MailB64Enc(const std::string& in) {
    static const char* tb = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out; int val = 0, bits = -6;
    for (unsigned char c : in) {
        val = (val << 8) | (int)c; bits += 8;
        while (bits >= 0) { out.push_back(tb[(val >> bits) & 0x3F]); bits -= 6; }
    }
    if (bits > -6) out.push_back(tb[((val << 8) >> (bits + 8)) & 0x3F]);
    while (out.size() % 4) out.push_back('=');
    return out;
}
static bool MailSend(const std::wstring& fromAddr, const std::wstring& pass,
                     const std::wstring& smtpHost, int smtpPort,
                     const std::wstring& to, const std::wstring& subj, const std::wstring& body, std::wstring& why) {
    if (fromAddr.empty() || pass.empty() || smtpHost.empty()) {
        why = L"先在「设置」页填好邮箱地址、授权码和 SMTP 服务器（填完点保存）";
        return false;
    }
    if (to.find(L'@') == std::wstring::npos) { why = L"收件人不像邮箱地址（要带 @）"; return false; }
    std::wstring eml = DP(L"mail_send.eml"), cfg = DP(L"mail_send.tmp"), outp = DP(L"mail_send_out.tmp");
    {
        std::string m;
        m += "From: <" + MailUtf8(fromAddr) + ">\r\n";
        m += "To: <" + MailUtf8(to) + ">\r\n";
        m += "Subject: =?UTF-8?B?" + MailB64Enc(MailUtf8(subj.empty() ? L"（无主题）" : subj)) + "?=\r\n";
        m += "MIME-Version: 1.0\r\n";
        m += "Content-Type: text/plain; charset=utf-8\r\n";
        m += "Content-Transfer-Encoding: 8bit\r\n";
        m += "\r\n";
        std::string b = MailUtf8(body);
        for (size_t i = 0; i < b.size(); ++i) {
            if (b[i] == '\n' && (i == 0 || b[i - 1] != '\r')) m += "\r\n";
            else if (b[i] != '\r') m += b[i];
        }
        m += "\r\n";
        HANDLE h = CreateFileW(eml.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE) { why = L"临时文件写不进去"; return false; }
        DWORD wr = 0; WriteFile(h, m.data(), (DWORD)m.size(), &wr, NULL); CloseHandle(h);
    }
    {
        std::string c;
        c += "url = \"smtps://" + MailUtf8(smtpHost) + ":" + std::to_string(smtpPort) + "\"\r\n";
        std::string u = MailUtf8(fromAddr) + ":" + MailUtf8(pass);
        std::string esc;
        for (char ch : u) { if (ch == '"' || ch == '\\') esc += '\\'; esc += ch; }
        c += "user = \"" + esc + "\"\r\n";
        c += "mail-from = \"" + MailUtf8(fromAddr) + "\"\r\n";
        c += "mail-rcpt = \"" + MailUtf8(to) + "\"\r\n";
        c += "upload-file = \"" + MailUtf8(eml) + "\"\r\n";
        c += "silent\r\nmax-time = 30\r\n";
        HANDLE h = CreateFileW(cfg.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE) { DeleteFileW(eml.c_str()); why = L"临时文件写不进去"; return false; }
        DWORD wr = 0; WriteFile(h, c.data(), (DWORD)c.size(), &wr, NULL); CloseHandle(h);
    }
    DWORD code = 0; std::wstring err;
    bool ran = MailRun(cfg, outp, code, err);
    std::string raw = MailReadFile(outp);
    DeleteFileW(cfg.c_str()); DeleteFileW(eml.c_str());       // 里面有明文授权码和正文，用完就删
    DeleteFileW(outp.c_str());
    if (!ran) { why = L"发不出去：" + err; return false; }
    if (code != 0) {
        std::string low = raw;
        for (auto& ch : low) ch = (char)tolower((unsigned char)ch);
        if (low.find("auth") != std::string::npos || low.find("535") != std::string::npos)
            why = L"服务器拒了授权码（SMTP 要用邮箱的授权码，不是登录密码）";
        else if (low.find("resolve") != std::string::npos) why = L"连不上 SMTP 服务器（域名或网络不对）";
        else if (low.find("rcpt") != std::string::npos || low.find("550") != std::string::npos
                 || low.find("551") != std::string::npos || low.find("553") != std::string::npos
                 || low.find("554") != std::string::npos || low.find("552") != std::string::npos)
            why = L"收件人被服务器拒了（地址不存在或被判垃圾邮件）";
        else if (low.find("too slow") != std::string::npos || low.find("timeout") != std::string::npos)
            why = L"SMTP 服务器响应太慢，过一会儿再试";
        else why = L"发送失败（网络或服务器原因，退出码 " + std::to_wstring(code) + L"）";
        return false;
    }
    return true;
}

// ---------- 邮件后台任务：网络都在工作线程，界面线程只起任务 + 收结果 ----------
static volatile LONG g_mailJobRunning = 0;      // 同一时刻只跑一个网络任务，避免两条连接互相拖慢
static HANDLE g_mailJobThread = NULL;

static DWORD WINAPI MailJobProc(LPVOID p) {
    MailJob* j = (MailJob*)p;
    if (j->kind == 3)
        j->ok = MailSend(j->addr, j->pass, j->smtpHost, j->smtpPort, j->to, j->subj, j->body, j->err);
    else
        j->ok = ImapFetchRecent(j->host, j->port, j->addr, j->pass, j->kind == 1,
                                j->kind == 1 ? 30 : 30, &j->uids, &j->raws, &j->err);   // 一次收最近 30 封，列表按页翻，旧的也能翻到
    if (g_hwnd && IsWindow(g_hwnd)) {
        PostMessageW(g_hwnd, WM_APP_MAILJOB, 0, (LPARAM)j);
    } else {                                     // 主窗已经没了（正在退出），自己收尾，别把标志留在真上
        delete j;
        InterlockedExchange(&g_mailJobRunning, 0);
    }
    return 0;
}
static bool MailJobStart(MailJob* j) {
    if (InterlockedCompareExchange(&g_mailJobRunning, 1, 0) != 0) { delete j; return false; }
    g_mailJobThread = CreateThread(NULL, 0, MailJobProc, j, 0, NULL);
    if (!g_mailJobThread) { delete j; InterlockedExchange(&g_mailJobRunning, 0); return false; }
    return true;
}
static void MailSendApply(MailJob* j) {
    if (j->ok) {
        g_mcBody.clear();
        g_mcSubj.clear();
        g_mcStatus = L"发出去了（SMTP 已接收），正文已清空";
    } else {
        g_mcStatus = j->err;
    }
    ShowBubble(g_mcStatus.c_str(), 200);
    if (g_mailListWnd) RenderGlassSheet(g_mailListWnd);
}
// 界面线程统一收尾：复位忙碌标志，按任务类型落地结果
static void MailJobDone(MailJob* j) {
    InterlockedExchange(&g_mailJobRunning, 0);
    if (g_mailJobThread) { CloseHandle(g_mailJobThread); g_mailJobThread = NULL; }
    if (j->kind == 1) { g_mailBusy = false; MailCheckApply(j); }
    else if (j->kind == 2) { g_mailFetching = false; MailListApply(j); }
    else MailSendApply(j);
    delete j;
}

// 点开某一封：正文优先用内存，其次本地缓存
static void MailExtractLinks(const std::wstring& body, std::vector<std::wstring>& out) {
    out.clear();
    std::wstring low = body;
    for (auto& c : low) c = (wchar_t)towlower(c);
    size_t i = 0;
    while (i + 7 < low.size() && (int)out.size() < 3) {
        size_t st = low.find(L"http", i);
        if (st == std::wstring::npos) break;
        std::wstring head = low.substr(st, 8);
        bool ok = (head.compare(0, 7, L"http://") == 0) || (head.compare(0, 8, L"https://") == 0);
        if (!ok) { i = st + 4; continue; }
        size_t e = st;
        while (e < body.size()) {
            wchar_t c = body[e];
            if (c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == L'<' || c == L'>'
                || c == L'"' || c == L'\'' || c == L')' || c == L']' || c == L'。' || c == L'，'
                || c == L'、' || c == L'）' || c == L'》' || c == L'"' || c == L'」') break;
            ++e;
        }
        std::wstring u = body.substr(st, e - st);
        while (!u.empty() && (u.back() == L'.' || u.back() == L',' || u.back() == L';' || u.back() == L'!')) u.pop_back();
        bool dup = false;
        for (const auto& x : out) if (x == u) { dup = true; break; }
        if (!dup && u.size() > 10 && u.size() < 600) out.push_back(u);
        i = e > st ? e : st + 4;
    }
}
// 按当前窗口宽度重排正文（窗口拉宽/缩窄时调用；13px 微软雅黑 1 个半角单位约 7px）
static void MailRewrap(int widthPx) {
    int units = (widthPx - 40) / 7;
    if (units < 40) units = 40;
    int keep = g_mailScr;
    // 现在显示译文时按译文折行，切回原文就按原文——两边各自保留，来回切换不丢
    MailWrapInto(g_mailShowTrans && !g_mailTransRaw.empty() ? g_mailTransRaw : g_mailBodyRaw,
                 (size_t)units, g_mailBodyLines);
    int rows = g_mvRows > 0 ? g_mvRows : MAIL_VIEW_ROWS;
    int maxScr = (int)g_mailBodyLines.size() - rows; if (maxScr < 0) maxScr = 0;
    g_mailScr = keep > maxScr ? maxScr : keep;
    if (g_mailScr < 0) g_mailScr = 0;
}
// ---------- 广告邮件自动拦截 ----------
// 本地规则先跑（发件人特征 + 主题关键词 + 正文退订/推销密度），命中就在列表标 [广告] 并默认收起；
// 真正的“智能判定”要靠接 API（SpamApiUrl / SpamApiKey 已留键位，按钮里给入口）。
static bool MailSpamJudge(const std::wstring& from, const std::wstring& subj, const std::wstring& body) {
    if (!g_mailSpamOn) return false;
    std::wstring s = from + L" " + subj;
    for (auto& c : s) c = (wchar_t)towlower(c);
    int score = 0;
    static const wchar_t* kFrom[] = { L"noreply", L"no-reply", L"newsletter", L"marketing", L"promo", L"mailer-daemon", L"edm" };
    static const wchar_t* kSubj[] = { L"退订", L"促销", L"秒杀", L"限时", L"优惠券", L"中奖", L"领取", L"特价", L"广告", L"unsubscribe", L"sale", L"off", L"deal" };
    for (auto k : kFrom) if (s.find(k) != std::wstring::npos) { score += 2; break; }
    for (auto k : kSubj) if (s.find(k) != std::wstring::npos) { score += 2; break; }
    if (!body.empty()) {
        int hits = 0;
        if (body.find(L"退订") != std::wstring::npos) ++hits;
        if (body.find(L"unsubscribe") != std::wstring::npos) ++hits;
        if (body.find(L"点击查看") != std::wstring::npos) ++hits;
        score += hits;
    }
    return score >= 2;
}
static std::wstring MailSpamText() {
    if (!g_mailSpamOn) return L"广告拦截：关（点一下打开）";
    return g_mailSpamHide ? L"广告拦截：开 · 已隐藏命中邮件" : L"广告拦截：开 · 暂不隐藏";
}
static std::wstring MailSpamApiText() {
    std::wstring u = TtsRegStr(L"SpamApiUrl", L"");
    std::wstring k = TtsRegStr(L"SpamApiKey", L"");
    if (u.empty()) return L"AI 过滤：未接 API";
    if (k.empty()) return L"AI 过滤：缺 API Key";
    return L"AI 过滤：已配置";
}

static void MailBodyLoad(int idx) {
    g_mailBodyLines.clear();
    g_mailLinks.clear();
    g_mailBodyRaw.clear();
    g_mailTransRaw.clear();          // 换了一封：上一封的译文不能留着
    g_mailShowTrans = false;
    g_mailScr = 0;
    if (idx < 0 || idx >= (int)g_mailItems.size()) return;
    MailItem& it = g_mailItems[(size_t)idx];
    if (!it.bodyLoaded) {
        it.body = ReadUtf8File(MailBodyPath(it.uid));
        it.bodyLoaded = true;
    }
    if (it.body.empty()) it.body = L"（这封还没取到正文，点「刷新（去收一次）」重新拉一遍）";
    it.spam = MailSpamJudge(it.from, it.subj, it.body);   // 拿到全文再判一次，比只看标题准
    g_mailBodyRaw = it.body;
    MailRewrap(g_mvW);
    MailExtractLinks(it.body, g_mailLinks);
}

// ---------- 邮件翻译 ----------
// 口径：优先走已经配好的大橘 AI（云端 DeepSeek / 本地 Ollama），没配就退回 MyMemory 免费接口，
// 这样没填 Key 的用户也能用。译文只放在内存和当前会话里，不写回本地缓存（原文永远保留）。
static std::wstring MailTransChunk(const std::wstring& seg, bool toZh, std::wstring& err) {
    std::wstring pair = toZh ? L"en|zh-CN" : L"zh-CN|en-GB";
    std::wstring url = L"https://api.mymemory.translated.net/get?q=" + UrlEncodeW(seg) + L"&langpair=" + pair;
    std::wstring raw = HttpGet(url.c_str());
    if (raw.empty()) { err = L"翻译服务器没有回应"; return L""; }
    return ExtractJsonStr(raw, L"translatedText");
}
static std::wstring MailTranslateText(const std::wstring& text, bool toZh, std::wstring& err) {
    AiConfig cfg = g_aiCfg;
    bool aiUsable = AiModeIsCloud() ? !cfg.apiKey.empty() : !cfg.baseUrl.empty();
    // 云端欠费就不再往外发，直接把原因带回去
    if (aiUsable && !AiSendDisabled()) {
        std::wstring sys = L"你是翻译工具。把用户给的邮件正文翻译成目标语言，保留段落与换行，"
                           L"不要解释、不要加标题、不要复述原文，只输出译文。";
        std::wstring ask = (toZh ? L"请把下面这封邮件翻成简体中文：\n\n" : L"Please translate this email into English:\n\n") + text;
        std::wstring out = AiChat(cfg, sys, ask, err);
        if (!out.empty()) return out;
        if (err.empty()) err = L"大橘 AI 没有返回内容";
    }
    // 免费接口兜底：单次别塞太长，按 300 字切段，段间保留换行
    std::wstring all;
    size_t p = 0;
    while (p < text.size()) {
        size_t n = text.size() - p;
        if (n > 300) n = 300;
        std::wstring seg = text.substr(p, n);
        p += n;
        std::wstring tr = MailTransChunk(seg, toZh, err);
        if (tr.empty()) continue;             // 这一段没翻出来就跳过，别让整封都失败
        all += tr;
        if (p < text.size() && !all.empty() && all.back() != L'\n') all += L"\n";
    }
    return all;
}
static DWORD WINAPI MailTransThreadProc(LPVOID p) {
    std::wstring* in = (std::wstring*)p;
    std::wstring text = *in;
    delete in;
    std::wstring err;
    std::wstring out = MailTranslateText(text, !MailHasCjk(text), err);
    if (out.empty() && err.empty()) err = L"没拿到译文";
    std::wstring* res = new std::wstring(out.empty() ? err : out);
    if (g_hwnd) {
        if (!PostMessageW(g_hwnd, WM_APP_MAILTRANS, out.empty() ? 0 : 1, (LPARAM)res)) delete res;
    } else delete res;
    return 0;
}
static void MailTranslateStart() {
    if (g_mailTransBusy) return;
    std::wstring text = g_mailBodyRaw;
    if (text.empty()) return;
    if (text.size() > 2000) text = text.substr(0, 2000) + L"\n…（这封比较长，本次只翻了前面这一段）";
    g_mailTransBusy = true;
    std::wstring* p = new std::wstring(text);
    HANDLE h = CreateThread(NULL, 0, MailTransThreadProc, (LPVOID)p, 0, NULL);
    if (!h) { delete p; g_mailTransBusy = false; return; }
    CloseHandle(h);
}

// ---------- 网页跳转设置 ----------
// 0 = 大橘内部浏览器（默认）  1 = 系统默认浏览器
// 口径：Daju 自己要去某个网址时先读这个开关，统一入口 OpenWebUrl 出去。
static int g_webMode = -1;    // -1=还没读
static int WebModeGet() {
    if (g_webMode < 0) g_webMode = RegGetStrInt(L"WebOpenMode", 0) ? 1 : 0;
    return g_webMode;
}
static std::wstring WebModeText() {
    return WebModeGet() == 1 ? L"网页跳转：系统浏览器" : L"网页跳转：大橘浏览器";
}
static void OpenWebUrl(const std::wstring& url) {
    if (url.empty()) return;
    if (WebModeGet() == 1) { ShellExecuteW(NULL, L"open", url.c_str(), NULL, NULL, SW_SHOWNORMAL); return; }
    CreateBrowserSheetPanel();
    bool ok = BrowserNavigate(url.c_str());
    if (!ok) { Sleep(400); ok = BrowserNavigate(url.c_str()); }   // 内核还在起，等一拍再试
    if (!ok) ShellExecuteW(NULL, L"open", url.c_str(), NULL, NULL, SW_SHOWNORMAL);
}

// 朗读扩展 —— 每天第一次「开口」时读一句当天情况（启动 90 秒后才念，避开启动期抢资源）
static void BriefTick() {
    if (!g_ttsOn) return;
    if (InQuietHours()) return;
    static ULONGLONG t0 = GetTickCount64();          // 注意：GetTickCount64 是开机时长，不是本进程时长
    if (GetTickCount64() - t0 < 90000ULL) return;    // 所以这里记一次自身起点，启动 90 秒后再念
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t key[16];
    swprintf(key, 16, L"%04d%02d%02d", st.wYear, st.wMonth, st.wDay);
    if (TtsRegStr(L"BriefDate", L"") == std::wstring(key)) return;   // 今天已经念过
    size_t undone = 0;
    for (auto& l : g_todoItems) if (!TodoDone(l)) undone++;
    std::wstring hello = (st.wHour < 11) ? L"早上好" : (st.wHour < 14 ? L"中午好" : (st.wHour < 18 ? L"下午好" : L"晚上好"));
    std::wstring say = undone
        ? (hello + L"，今天还有 " + std::to_wstring((long long)undone) + L" 件待办在等你")
        : (hello + L"，今天没有待办，想记什么按 Ctrl Alt Q");
    if (SpeakSay(say, false)) {
        TtsRegSet(L"BriefDate", key);
        BootMark(L"brief_spoken");
    }
}

// ---------- 位置记忆（重启后回到上次位置） ----------
static void SavePetPos(int x, int y) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        DWORD vx = (DWORD)x, vy = (DWORD)y;
        RegSetValueExW(k, L"PetX", 0, REG_DWORD, (BYTE*)&vx, sizeof(vx));
        RegSetValueExW(k, L"PetY", 0, REG_DWORD, (BYTE*)&vy, sizeof(vy));
        RegCloseKey(k);
    }
}
static void LoadPetPos(int& x, int& y) {   // 返回 false 表示无有效记录
    HKEY k; DWORD vx = 0, vy = 0; DWORD sz = sizeof(vx), type = REG_DWORD;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        LONG r1 = RegQueryValueExW(k, L"PetX", NULL, &type, (BYTE*)&vx, &sz);
        LONG r2 = RegQueryValueExW(k, L"PetY", NULL, &type, (BYTE*)&vy, &sz);
        RegCloseKey(k);
        if (r1 == ERROR_SUCCESS && r2 == ERROR_SUCCESS) { x = (int)vx; y = (int)vy; return; }
    }
    x = -1; y = -1;
}

// ---------- 闹钟设置持久化（2026-11-10 新增） ----------
// 原来 g_alarm 只活在内存里：面板点「保存」记得住，下次启动却回到默认 8:00 / 未启用，
// 相当于闹钟重启即失效。这里补上注册表读写（十进制字符串，和本程序其它开关一致）。
static int RegGetStrInt(const wchar_t* name, int def) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        wchar_t buf[32] = {0}; DWORD sz = sizeof(buf), type = 0;
        LONG r = RegQueryValueExW(k, name, NULL, &type, (BYTE*)buf, &sz);
        RegCloseKey(k);
        if (r == ERROR_SUCCESS) {
            int v = 0; bool any = false;
            for (const wchar_t* p = buf; *p >= L'0' && *p <= L'9'; ++p) { v = v * 10 + (*p - L'0'); any = true; }
            if (any) return v;
        }
    }
    return def;
}
static void RegSetStrInt(const wchar_t* name, int v) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        wchar_t b[32]; swprintf(b, 32, L"%d", v);
        RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)b, (DWORD)((wcslen(b) + 1) * sizeof(wchar_t)));
        RegCloseKey(k);
    }
}
// 番茄钟配置落盘（档位 / 今日累计 / 绑定待办）。绑定存待办正文，列表变化不会指错。
static void SavePomoCfg() {
    RegSetStrInt(L"PomoMinutes",  g_pomoMinutes);
    RegSetStrInt(L"PomoTodayDate", g_pomoTodayDate);
    RegSetStrInt(L"PomoTodayMin",  g_pomoTodayMin);
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL,
                        REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        const wchar_t* s = g_pomoBind.c_str();
        RegSetValueExW(k, L"PomoBind", 0, REG_SZ, (const BYTE*)s,
                       (DWORD)((wcslen(s) + 1) * sizeof(wchar_t)));
        RegCloseKey(k);
    }
}
static void LoadPomoCfg() {
    g_pomoMinutes = RegGetStrInt(L"PomoMinutes", 25);
    if (g_pomoMinutes != 25 && g_pomoMinutes != 45 && g_pomoMinutes != 60) g_pomoMinutes = 25;
    g_pomoTodayDate = RegGetStrInt(L"PomoTodayDate", 0);
    g_pomoTodayMin  = RegGetStrInt(L"PomoTodayMin", 0);
    if (g_pomoTodayMin < 0) g_pomoTodayMin = 0;
    g_pomoBind.clear();
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        wchar_t buf[512] = {0}; DWORD sz = sizeof(buf), type = 0;
        if (RegQueryValueExW(k, L"PomoBind", NULL, &type, (BYTE*)buf, &sz) == ERROR_SUCCESS)
            g_pomoBind = buf;
        RegCloseKey(k);
    }
    PomoTodayReset();      // 跨天把今日累计清零
}
static void SaveAlarmState() {
    RegSetStrInt(L"AlarmOn",       g_alarm.enabled ? 1 : 0);
    RegSetStrInt(L"AlarmHour",     g_alarm.hour);
    RegSetStrInt(L"AlarmMin",      g_alarm.minute);
    RegSetStrInt(L"AlarmMode",     g_alarm.mode);
    RegSetStrInt(L"AlarmMask",     g_alarm.weekmask);
    RegSetStrInt(L"AlarmWorkday",  g_alarm.workday ? 1 : 0);
    RegSetStrInt(L"AlarmLastDate", g_alarm.lastDate);
    RegSetStrInt(L"AlarmLastKey",  g_alarm.lastKey);
    RegSetStrInt(L"AlarmMaskV2",   1);
    RemindRefreshNow();          // 闹钟改了，提醒浮框立刻重算
}
// 停用闹钟：面板按钮和 --alarm-off 走同一段逻辑（面板按钮只能鼠标点，命令行入口便于自检）
static void AlarmDisable() {
    g_alarm.enabled = false;
    g_alarm.lastDate = 0; g_alarm.lastKey = 0;
    SaveAlarmState();
    LogEvent(L"alarm: 手动停用");
    ShowBubble(L"闹钟已停用，不会再响了喵", 200);
    if (g_hwnd) Redraw(g_hwnd);
}
static void LoadAlarmState() {
    g_alarm.enabled  = RegGetStrInt(L"AlarmOn", 0) != 0;
    g_alarm.hour     = RegGetStrInt(L"AlarmHour", 8);
    g_alarm.minute   = RegGetStrInt(L"AlarmMin", 0);
    g_alarm.mode     = RegGetStrInt(L"AlarmMode", 0);
    g_alarm.weekmask = RegGetStrInt(L"AlarmMask", 0x1F);
    g_alarm.workday  = RegGetStrInt(L"AlarmWorkday", 1) != 0;
    g_alarm.lastDate = RegGetStrInt(L"AlarmLastDate", 0);
    g_alarm.lastKey  = RegGetStrInt(L"AlarmLastKey", 0);
    // 一次性迁移：旧版掩码按 wDayOfWeek（0=周日）置位，新版按面板按钮（0=周一）置位。
    // 不换算的话老用户勾的星期会在面板上整体错开一天。
    if (RegGetStrInt(L"AlarmMaskV2", 0) == 0) {
        int oldm = g_alarm.weekmask, nm = 0;
        for (int d = 0; d <= 6; d++) if (oldm & (1 << d)) nm |= (1 << AlarmDayBit(d));
        g_alarm.weekmask = nm;
        RegSetStrInt(L"AlarmMask", nm);
        RegSetStrInt(L"AlarmMaskV2", 1);
    }
    if (g_alarm.hour < 0 || g_alarm.hour > 23) g_alarm.hour = 8;
    if (g_alarm.minute < 0 || g_alarm.minute > 59) g_alarm.minute = 0;
    if (g_alarm.mode < 0 || g_alarm.mode > 2) g_alarm.mode = 0;
    if (g_alarm.weekmask < 0 || g_alarm.weekmask > 0x7F) g_alarm.weekmask = 0x1F;
}

// ---------- 读取桌面当前选中的文件夹/文件 ----------
static std::wstring GetDesktopSelection() {
    HWND prog = FindWindowW(L"Progman", NULL);
    if (prog) SetForegroundWindow(prog);
    Sleep(90);
    if (OpenClipboard(NULL)) { EmptyClipboard(); CloseClipboard(); }
    keybd_event(VK_CONTROL, 0, 0, 0);
    keybd_event(0x43, 0, 0, 0);
    keybd_event(0x43, 0, KEYEVENTF_KEYUP, 0);
    keybd_event(VK_CONTROL, 0, KEYEVENTF_KEYUP, 0);
    std::wstring path;
    if (!OpenClipboard(NULL)) return path;
    HANDLE h = GetClipboardData(CF_HDROP);
    if (h) {
        HDROP drop = (HDROP)h;
        UINT n = DragQueryFileW(drop, 0xFFFFFFFF, NULL, 0);
        if (n > 0) { wchar_t buf[MAX_PATH] = {0}; DragQueryFileW(drop, 0, buf, MAX_PATH); path = buf; }
    }
    CloseClipboard();
    return path;
}

// ---------- 按文件名精确查找桌面图标位置（UIA 从桌面 ListView 匹配，最准） ----------
static BOOL CALLBACK EnumDesktopLvProc(HWND hwnd, LPARAM lp) {
    wchar_t cls[64];
    if (GetClassNameW(hwnd, cls, 64) > 0 && wcscmp(cls, L"SysListView32") == 0) {
        *(HWND*)lp = hwnd;
        return FALSE;
    }
    return TRUE;
}

static HWND FindDesktopListView() {
    HWND lv = NULL;
    HWND prog = FindWindowW(L"Progman", NULL);
    if (prog) EnumChildWindows(prog, EnumDesktopLvProc, (LPARAM)&lv);
    if (!lv) {
        for (HWND w = NULL; ; w = FindWindowExW(NULL, w, L"WorkerW", NULL)) {
            if (!w) break;
            EnumChildWindows(w, EnumDesktopLvProc, (LPARAM)&lv);
            if (lv) break;
        }
    }
    return lv;
}

// ---------- 获取桌面当前选中图标的位置（屏幕坐标） ----------
// 方案1：UI Automation（系统级，自动处理 DPI/边距，坐标准确）
// 方案2：跨进程 SysListView32（回退）
static bool GetSelectedDesktopItemPos(int& outX, int& outY) {
    // 只有本次真的成功初始化了 COM 才由本函数负责反初始化。
    // 若线程已处于 MTA（RPC_E_CHANGED_MODE），CoInitializeEx 不增加引用计数，
    // 此时再 CoUninitialize 会把 COM 引用计数打负、提前卸载 COM，后续 WMI/UIA 调用会崩。
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    // 只有 S_OK 才是本次新拿的套间计数，才由本函数 CoUninitialize；S_FALSE（线程已是 STA）
    // 与失败码都不增计数，不能卸载，否则会把主线程的 COM 引用计数打负。
    bool comOwned = (hr == S_OK);
    IUIAutomation* uia = NULL;
    if (SUCCEEDED(CoCreateInstance(__uuidof(CUIAutomation), NULL, CLSCTX_INPROC_SERVER,
                                   __uuidof(IUIAutomation), (void**)&uia))) {
        IUIAutomationElement* root = NULL;
        if (SUCCEEDED(uia->GetRootElement(&root)) && root) {
            VARIANT v; v.vt = VT_BOOL; v.boolVal = VARIANT_TRUE;
            IUIAutomationCondition* cond = NULL;
            if (SUCCEEDED(uia->CreatePropertyCondition(UIA_SelectionItemIsSelectedPropertyId, v, &cond)) && cond) {
                IUIAutomationElementArray* arr = NULL;
                if (SUCCEEDED(root->FindAll(TreeScope_Descendants, cond, &arr)) && arr) {
                    int n = 0; arr->get_Length(&n);
                    for (int i = 0; i < n; i++) {
                        IUIAutomationElement* el = NULL;
                        if (SUCCEEDED(arr->GetElement(i, &el)) && el) {
                            RECT r;
                            if (SUCCEEDED(el->get_CurrentBoundingRectangle(&r)) && r.right > r.left && r.bottom > r.top) {
                                outX = (r.left + r.right) / 2;
                                outY = (r.top + r.bottom) / 2;
                                el->Release(); arr->Release(); cond->Release(); root->Release(); uia->Release();
                                if (comOwned) CoUninitialize();
                                return true;
                            }
                            el->Release();
                        }
                    }
                    arr->Release();
                }
                cond->Release();
            }
            root->Release();
        }
        uia->Release();
    }
    if (comOwned) CoUninitialize();

    // 方案2：跨进程 SysListView32（回退）
    HWND defv = NULL;
    HWND prog = FindWindowW(L"Progman", NULL);
    if (prog) defv = FindWindowExW(prog, NULL, L"SHELLDLL_DefView", NULL);
    if (!defv) {
        for (HWND w = NULL; ; w = FindWindowExW(NULL, w, L"WorkerW", NULL)) {
            if (!w) break;
            HWND dv = FindWindowExW(w, NULL, L"SHELLDLL_DefView", NULL);
            if (dv) { defv = dv; break; }
        }
    }
    if (!defv) return false;
    HWND lv = FindWindowExW(defv, NULL, L"SysListView32", NULL);
    if (!lv) return false;
    DWORD pid; GetWindowThreadProcessId(lv, &pid);
    if (!pid) return false;
    HANDLE hProc = OpenProcess(PROCESS_VM_OPERATION | PROCESS_VM_READ | PROCESS_VM_WRITE, FALSE, pid);
    if (!hProc) return false;
    LRESULT sel = SendMessageTimeoutW(lv, LVM_GETNEXTITEM, -1, LVNI_SELECTED, SMTO_ABORTIFHUNG, 3000, NULL);
    if (sel < 0) { CloseHandle(hProc); return false; }
    LPPOINT mem = (LPPOINT)VirtualAllocEx(hProc, NULL, sizeof(POINT), MEM_COMMIT, PAGE_READWRITE);
    if (!mem) { CloseHandle(hProc); return false; }
    LRESULT ok = SendMessageTimeoutW(lv, LVM_GETITEMPOSITION, sel, (LPARAM)mem, SMTO_ABORTIFHUNG, 3000, NULL);
    POINT pt = {0, 0};
    if (ok) ReadProcessMemory(hProc, mem, &pt, sizeof(POINT), NULL);
    VirtualFreeEx(hProc, mem, 0, MEM_RELEASE);
    CloseHandle(hProc);
    if (ok) {
        RECT lvrc; GetWindowRect(lv, &lvrc);      // 客户端坐标 → 屏幕坐标
        outX = pt.x + lvrc.left;
        outY = pt.y + lvrc.top;
        return true;
    }
    return false;
}

// 方案3：跨进程 LVM 按名称匹配桌面图标（最精确，不依赖 UIA）
static bool GetDesktopItemPosByName(const std::wstring& fileName, int& outX, int& outY) {
    HWND lv = FindDesktopListView();
    if (!lv) return false;
    DWORD pid; GetWindowThreadProcessId(lv, &pid);
    if (!pid) return false;
    HANDLE hProc = OpenProcess(PROCESS_VM_OPERATION | PROCESS_VM_READ | PROCESS_VM_WRITE, FALSE, pid);
    if (!hProc) return false;
    LRESULT count = SendMessageTimeoutW(lv, LVM_GETITEMCOUNT, 0, 0, SMTO_ABORTIFHUNG, 3000, NULL);
    if (count <= 0) { CloseHandle(hProc); return false; }
    const int MAXTEXT = 512;
    size_t liSize = sizeof(LVITEM);
    LPVOID mem = VirtualAllocEx(hProc, NULL, liSize + MAXTEXT * sizeof(wchar_t), MEM_COMMIT, PAGE_READWRITE);
    if (!mem) { CloseHandle(hProc); return false; }
    LPVOID pText = (char*)mem + liSize;
    wchar_t nameBuf[MAXTEXT];
    for (LONG i = 0; i < count; i++) {
        LVITEM li;
        ZeroMemory(&li, sizeof(li));
        li.mask = LVIF_TEXT;
        li.iItem = i;
        li.iSubItem = 0;
        li.pszText = (LPWSTR)pText;
        li.cchTextMax = MAXTEXT;
        WriteProcessMemory(hProc, mem, &li, sizeof(li), NULL);
        LRESULT len = SendMessageTimeoutW(lv, LVM_GETITEMTEXT, i, (LPARAM)mem, SMTO_ABORTIFHUNG, 2000, NULL);
        if (len <= 0) continue;
        ZeroMemory(nameBuf, sizeof(nameBuf));
        ReadProcessMemory(hProc, pText, nameBuf, (MAXTEXT - 1) * sizeof(wchar_t), NULL);
        if (fileName == nameBuf) {
            LPPOINT pm = (LPPOINT)VirtualAllocEx(hProc, NULL, sizeof(POINT), MEM_COMMIT, PAGE_READWRITE);
            if (pm) {
                LRESULT ok = SendMessageTimeoutW(lv, LVM_GETITEMPOSITION, i, (LPARAM)pm, SMTO_ABORTIFHUNG, 2000, NULL);
                POINT pt = {0, 0};
                if (ok) ReadProcessMemory(hProc, pm, &pt, sizeof(POINT), NULL);
                VirtualFreeEx(hProc, pm, 0, MEM_RELEASE);
                if (ok) {
                    RECT lvrc; GetWindowRect(lv, &lvrc);
                    outX = pt.x + lvrc.left;   // 客户端坐标 → 屏幕坐标
                    outY = pt.y + lvrc.top;
                    VirtualFreeEx(hProc, mem, 0, MEM_RELEASE);
                    CloseHandle(hProc);
                    return true;
                }
            }
        }
    }
    VirtualFreeEx(hProc, mem, 0, MEM_RELEASE);
    CloseHandle(hProc);
    return false;
}

// ---------- 投喂入口：走过去吃掉文件/文件夹 ----------
static void MoveToRecycleBin(const std::wstring& path);   // 前向声明
// 记录用户最近一次右键位置（投喂前必然右键文件，位置即图标）。
// 2026-12-02 稳定性加固：原来这里装的是 WH_MOUSE_LL 全局低级鼠标钩子。
// 那是系统级钩子——每个鼠标事件都要投递到本进程的界面线程回调一次，界面线程一旦被
// MessageBox / Sleep / 抓屏挡住，整台机器的鼠标都会被挂住；超时次数多了系统还会静默
// 摘掉钩子，投喂定位随之失效且不报任何错误（比崩溃更难查）。
// 现在改成 SetWinEventHook(EVENT_SYSTEM_MENUPOPUPSTART, WINEVENT_OUTOFCONTEXT)：
// 只在"某个弹出菜单刚出现"这一下回调一次，此刻光标还停在右键落点，GetCursorPos 即可。
// 零注入、零逐事件成本，也不依赖界面线程的实时响应。
static void CALLBACK MenuPopupEvtProc(HWINEVENTHOOK, DWORD ev, HWND wnd, LONG, LONG, DWORD, DWORD) {
    if (ev != EVENT_SYSTEM_MENUPOPUPSTART) return;
    // 只要外部（资源管理器 / 别的程序）的弹出菜单：本程序自己的面板全是自绘的，
    // 不会触发这个事件；万一日后真触发，按 pid 排除，免得把自己菜单的位置当成目标
    DWORD pid = 0;
    if (wnd) GetWindowThreadProcessId(wnd, &pid);
    if (pid == GetCurrentProcessId()) return;
    POINT p;
    if (GetCursorPos(&p)) {
        g_rightClickPos.x = p.x; g_rightClickPos.y = p.y;
        // 留一行日志：这个钩子换成 WinEvent 之后，投喂定位是否还在工作，靠 event.log 就能看。
        // 右键在各种程序里都可能弹菜单，30 秒才记一条，免得把日志刷满。
        static DWORD lastLogTick = 0;
        DWORD now = GetTickCount();
        if (now - lastLogTick > 30000) {
            lastLogTick = now;
            LogEvent(L"feed: 记录右键位置 " + std::to_wstring(p.x) + L"," + std::to_wstring(p.y));
        }
    }
}

static void DoFeed(const std::wstring& path) {
    if (g_hwnd == NULL) return;
    g_feedMove = false; g_feedTimeout = 0;        // 重置上一轮残留投喂
    g_feedPath = path;
    int tx, ty;
    RECT wa; SystemParametersInfo(SPI_GETWORKAREA, 0, &wa, 0);
    int sz = (int)g_animSize;
    int minX = wa.left + sz / 2, maxX = wa.right - sz / 2;
    int minY = wa.top + sz / 2, maxY = wa.bottom - sz / 2;
    // 目标 = 用户最近一次右键位置。投喂流程必然是"右键文件→点投喂给大橘"，
    // 所以右键点就落在被投喂文件的图标上，位置精确且不受跨进程限制。
    bool gotPos = false;
    if (g_rightClickPos.x != 0 || g_rightClickPos.y != 0) {
        tx = g_rightClickPos.x;
        ty = g_rightClickPos.y;
        gotPos = true;
    }
    if (gotPos) {
        if (tx < minX) tx = minX;  if (tx > maxX) tx = maxX;   // 目标钳制在工作区内，防止撞墙
        if (ty < minY) ty = minY;  if (ty > maxY) ty = maxY;
    } else {
        tx = wa.left + (wa.right - wa.left) / 2;
        ty = wa.bottom - (int)g_curSize - 8;
    }
    g_feedTx = tx; g_feedTy = ty;
    g_feedMove = true; g_feedT = 0; g_feedHintT = 0;
    g_mode = Mode::WALK;
    Redraw(g_hwnd);
}

// ---------- 移动到回收站 ----------
static void MoveToRecycleBin(const std::wstring& path) {
    wchar_t from[MAX_PATH * 2] = {0};
    // 2026-12-02 稳定性加固：原来用 wcscpy_s，源串超过缓冲区时它不是截断而是走
    // invalid parameter handler —— 会直接把进程终止掉（投喂一个超长路径的文件就能触发）。
    // 改成 _TRUNCATE 版本：超长就截断，最多是这个文件删不掉，不会崩。
    // 后面那句 from[len+1]=0 也不用再手动写：wcsncpy_s 已经补了结尾的 NUL，
    // 而 SHFileOperation 要求的是"双 NUL 结尾"，这里靠数组整体清零满足。
    wcsncpy_s(from, _countof(from), path.c_str(), _TRUNCATE);
    SHFILEOPSTRUCTW fo = {0};
    fo.hwnd = g_hwnd;
    fo.wFunc = FO_DELETE;
    fo.pFrom = from;
    fo.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    SHFileOperationW(&fo);
}

// ---------- 在文件/文件夹右键菜单注册"投喂给大橘"（带大橘图标） ----------
static void RegisterShellMenu() {
    const std::wstring exe = SelfExe();
    const std::wstring cmdline = exe + L" --feed \"%1\"";
    const wchar_t* roots[] = {
        L"Software\\Classes\\*\\shell\\投喂给大橘",
        L"Software\\Classes\\Directory\\shell\\投喂给大橘"
    };
    for (int i = 0; i < 2; i++) {
        std::wstring base = roots[i];
        HKEY k;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, base.c_str(), 0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
            RegSetValueExW(k, L"Icon", 0, REG_SZ, (const BYTE*)exe.c_str(), (DWORD)((exe.size()+1)*sizeof(wchar_t)));
            RegCloseKey(k);
        }
        std::wstring cmdk = base + L"\\command";
        if (RegCreateKeyExW(HKEY_CURRENT_USER, cmdk.c_str(), 0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
            RegSetValueExW(k, NULL, 0, REG_SZ, (const BYTE*)cmdline.c_str(), (DWORD)((cmdline.size()+1)*sizeof(wchar_t)));
            RegCloseKey(k);
        }
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, NULL, NULL);
}
// ---------- 托盘左键行为（默认唤回本体，可选直接弹大橘菜单） ----------
static bool IsTrayMenuOn() {
    HKEY k; DWORD v = 0, sz = sizeof(v);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        RegQueryValueExW(k, L"TrayMenu", NULL, NULL, (BYTE*)&v, &sz);
        RegCloseKey(k);
    }
    return v != 0;
}
static void SetTrayMenuOn(bool on) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        DWORD v = on ? 1 : 0;
        RegSetValueExW(k, L"TrayMenu", 0, REG_DWORD, (BYTE*)&v, sizeof(v));
        RegCloseKey(k);
    }
}
// ---------- 喵叫音量（40 / 70 / 100）+ 内存告警气泡开关 ----------
static int GetMeowVolReg() {
    HKEY k; DWORD v = 100, sz = sizeof(v);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        RegQueryValueExW(k, L"MeowVolume", NULL, NULL, (BYTE*)&v, &sz);
        RegCloseKey(k);
    }
    return (v == 40 || v == 70) ? (int)v : 100;
}
static void SetMeowVolReg(int v) {
    if (v != 40 && v != 70 && v != 100) v = 100;
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        DWORD d = (DWORD)v;
        RegSetValueExW(k, L"MeowVolume", 0, REG_DWORD, (BYTE*)&d, sizeof(d));
        RegCloseKey(k);
    }
}
static bool IsMemWarnOn() {
    HKEY k; DWORD v = 1, sz = sizeof(v);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        RegQueryValueExW(k, L"MemWarn", NULL, NULL, (BYTE*)&v, &sz);
        RegCloseKey(k);
    }
    return v != 0;
}
static void SetMemWarnOn(bool on) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        DWORD v = on ? 1 : 0;
        RegSetValueExW(k, L"MemWarn", 0, REG_DWORD, (BYTE*)&v, sizeof(v));
        RegCloseKey(k);
    }
}
// ---------- 夜间免打扰（安静时段内不自动喵叫） ----------
static bool IsQuietOn() {
    HKEY k; DWORD v = 0, sz = sizeof(v);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        RegQueryValueExW(k, L"QuietMode", NULL, NULL, (BYTE*)&v, &sz);
        RegCloseKey(k);
    }
    return v != 0;
}
static void SetQuietOn(bool on) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        DWORD v = on ? 1 : 0;
        RegSetValueExW(k, L"QuietMode", 0, REG_DWORD, (BYTE*)&v, sizeof(v));
        RegCloseKey(k);
    }
}
// ---------- “大橘的家”上次开的是大面板还是小菜单（下次打开沿用） ----------
static bool IsHomeMaxOn() {
    HKEY k; DWORD v = 1, sz = sizeof(v);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        RegQueryValueExW(k, L"HomeMax", NULL, NULL, (BYTE*)&v, &sz);
        RegCloseKey(k);
    }
    return v != 0;
}
static void SetHomeMaxOn(bool on) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        DWORD v = on ? 1 : 0;
        RegSetValueExW(k, L"HomeMax", 0, REG_DWORD, (BYTE*)&v, sizeof(v));
        RegCloseKey(k);
    }
}
// ---------- 气泡停留时长（60 / 100 / 150 三档倍率） ----------
static int GetBubbleScaleReg() {
    HKEY k; DWORD v = 100, sz = sizeof(v);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        RegQueryValueExW(k, L"BubbleScale", NULL, NULL, (BYTE*)&v, &sz);
        RegCloseKey(k);
    }
    return (v == 60 || v == 150) ? (int)v : 100;
}
static void SetBubbleScaleReg(int v) {
    if (v != 60 && v != 100 && v != 150) v = 100;
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        DWORD d = (DWORD)v;
        RegSetValueExW(k, L"BubbleScale", 0, REG_DWORD, (BYTE*)&d, sizeof(d));
        RegCloseKey(k);
    }
}
// 判断一个控件当前是否被选中
static bool ControlChecked(int id) {
    if (id == IDC_HOME_AUTOSTART) return IsAutoStart();
    if (id == IDC_HOME_AUTOMEOW) return IsAutoMeow();
    if (id == IDC_HOME_SILENT) return IsSilent();
    if (id == IDC_HOME_SITREMIND) return IsSitRemind();
    if (id == IDC_HOME_WATER) return IsWaterRemind();
    if (id == IDC_HOME_WEATHERBAR) return IsWeatherBar();
    if (id == IDC_HOME_STICKY) return IsSticky();
    if (id == IDC_HOME_HOTKEY) return IsHotKey();
    if (id == IDC_HOME_TODOMINI) return IsTodoMini();
    if (id == IDC_HOME_REMIND) return IsRemind();
    if (id == IDC_HOME_SAFEMODE) return CrashGetInt(L"Manual", 0) == 1;
    // 语音小窗
    if (id == IDC_VOICE_TOGGLE) return g_ttsOn;
    if (id == IDC_VOICE_PITCH_LO)  return g_ttsPitch <= 0;
    if (id == IDC_VOICE_PITCH_MID) return g_ttsPitch > 0 && g_ttsPitch <= 5;
    if (id == IDC_VOICE_PITCH_HI)  return g_ttsPitch > 5;
    if (id == IDC_VOICE_RATE_LO)  return g_ttsRate < 0;
    if (id == IDC_VOICE_RATE_MID) return g_ttsRate == 0;
    if (id == IDC_VOICE_RATE_HI)  return g_ttsRate > 0;
    if (id == IDC_HOME_TRAYMENU) return IsTrayMenuOn();
    if (id == IDC_HOME_BUBBLE_SHORT) return g_bubbleScale == 60;
    if (id == IDC_HOME_BUBBLE_NORM)  return g_bubbleScale == 100;
    if (id == IDC_HOME_BUBBLE_LONG)  return g_bubbleScale == 150;
    if (id == IDC_HOME_MEOW_LO)  return g_volLevel == 1;
    if (id == IDC_HOME_MEOW_MID) return g_volLevel == 2;
    if (id == IDC_HOME_MEOW_HI)  return g_volLevel == 3;
    // 静音勾选框 = 音量档 0
    if (id == IDM_VOL0) return g_volLevel == 0;
    if (id == IDM_VOL1) return g_volLevel == 1;
    if (id == IDM_VOL2) return g_volLevel == 2;
    if (id == IDM_VOL3) return g_volLevel == 3;
    if (id == IDC_HOME_MEMWARN)  return g_memWarnOn;
    if (id == IDC_HOME_QUIET)    return g_quietOn;
    if (id == IDC_SIZE_SMALL) return g_curSize == SIZE_SMALL;
    if (id == IDC_SIZE_MEDIUM) return g_curSize == SIZE_MEDIUM;
    if (id == IDC_SIZE_LARGE) return g_curSize == SIZE_LARGE;
    if (id == IDC_BEHAV_FREE) return g_behavior == Behavior::FREE_RANDOM;
    if (id == IDC_BEHAV_TASKBAR) return g_behavior == Behavior::TASKBAR_ONLY;
    if (id == IDC_AL_TODAY) return g_alarm.mode == 0;
    if (id == IDC_AL_WEEKLY) return g_alarm.mode == 1;
    if (id == IDC_AL_WORKDAY) return g_alarm.mode == 2;
    if (id >= IDC_AL_MON && id <= IDC_AL_SUN) return (g_alarm.weekmask & (1 << (id - IDC_AL_MON))) != 0;
    if (id == IDC_AL_WD_WORK) return g_alarm.workday;
    if (id == IDC_AL_WD_OFF) return !g_alarm.workday;
    if (id == IDC_TODO_ONCE) return g_todoRepeat == 0;
    if (id == IDC_TODO_DAILY) return g_todoRepeat == 1;
    if (id == IDC_TODO_WEEKLY) return g_todoRepeat == 2;
    if (id == IDC_TODO_WORKDAY) return g_todoRepeat == 3;
    if (id == IDM_FOCUS_AUTO) return g_focusMode == 0;
    if (id == IDM_FOCUS_ON)   return g_focusMode == 1;
    if (id == IDM_FOCUS_OFF)  return g_focusMode == 2;
    // 番茄钟三档
    if (id == IDC_POMO_25) return g_pomoMinutes == 25;
    if (id == IDC_POMO_45) return g_pomoMinutes == 45;
    if (id == IDC_POMO_60) return g_pomoMinutes == 60;
    return false;
}

static std::wstring ControlText(int id) {
    if (id == IDC_SKN_EDIT) return g_sknText;    // 皮肤改名输入格
    if (id == IDC_AL_HOUR) { wchar_t b[8]; swprintf(b,8,L"%d",g_alarm.hour); return b; }
    if (id == IDC_AL_MIN)  { wchar_t b[8]; swprintf(b,8,L"%d",g_alarm.minute); return b; }
    if (id == IDC_CLIP_SEARCH) return g_clipSearch.empty() ? std::wstring(L"输入关键词筛选…") : g_clipSearch;
    if (id == IDC_CAL_TITLE) { wchar_t b[64]; swprintf(b,64,L"%d年%d月",g_calYear,g_calMonth); return b; }
    if (id == IDC_CAL_NOTE) return g_calNoteEdit;
    if (id == IDC_CAL_NOTELBL) {
        if (g_selDay > 0) {
            // 显示公历 + 农历 + 节气/节日
            int ly, lm, ld; bool leap;
            SolarToLunar(g_calYear, g_calMonth, g_selDay, ly, lm, ld, leap);
            wchar_t ld2[16]; LunarDayLabel(ld, ld2, 16);
            wchar_t lm2[16];
            if (leap) swprintf(lm2, 16, L"闰%d月", lm); else swprintf(lm2, 16, L"%d月", lm);
            std::wstring fest = GetFestival(g_calYear, g_calMonth, g_selDay);
            std::wstring term;
            for (int i = 0; i < 24; i++) {
                if (g_calMonth == ((i / 2) + 1)) {   // 节气按两两分月
                    int td = SolarTermDay(g_calYear, i);
                    if (td == g_selDay) { term = g_solarTermNames[i]; break; }
                }
            }
            wchar_t b[160];
            if (!fest.empty())
                swprintf(b, 160, L"选中 %d月%d日 · 农历%ls%ls · %ls · 写备注：", g_calMonth, g_selDay, lm2, ld2, fest.c_str());
            else if (!term.empty())
                swprintf(b, 160, L"选中 %d月%d日 · 农历%ls%ls · %ls · 写备注：", g_calMonth, g_selDay, lm2, ld2, term.c_str());
            else
                swprintf(b, 160, L"选中 %d月%d日 · 农历%ls%ls · 写备注：", g_calMonth, g_selDay, lm2, ld2);
            return b;
        }
        return L"点击上方日期，为其写备注：";
    }
    if (id == IDC_TODO_HOUR) { wchar_t b[8]; swprintf(b,8,L"%d",g_todoHour); return b; }
    if (id == IDC_TODO_MIN)  { wchar_t b[8]; swprintf(b,8,L"%d",g_todoMin); return b; }
    if (id == IDC_TODO_TEXT) return g_todoText;
    if (id == IDC_ANNIV_MMDD) return g_annivMMDD;
    if (id == IDC_ANNIV_TEXT) return g_annivText;
    if (id == IDC_ANNIV_LIST) {
        static std::wstring cache;
        cache.clear();
        int total = (int)g_annivItems.size();
        int pages = (total + ANNIV_PAGE_ROWS - 1) / ANNIV_PAGE_ROWS; if (pages < 1) pages = 1;
        if (g_annivPage >= pages) g_annivPage = pages - 1;
        if (g_annivPage < 0) g_annivPage = 0;
        if (total == 0) { cache = L"（暂无纪念日）"; return cache; }
        int first = g_annivPage * ANNIV_PAGE_ROWS;
        int end = first + ANNIV_PAGE_ROWS; if (end > total) end = total;
        for (int i = first; i < end; i++) {
            const std::wstring& l = g_annivItems[i];
            size_t bar = l.find(L'|');
            std::wstring name = (bar == std::wstring::npos) ? l : l.substr(0, bar);
            std::wstring mmdd = (bar == std::wstring::npos) ? L"" : l.substr(bar + 1);
            cache += (i == g_annivSel) ? L"▶ " : L"  ";
            cache += mmdd + L"  " + name + L"\n";
        }
        return cache;
    }
    if (id == IDC_TODO_LIST) {
        // 待办列表文本：每行 "MM-dd HH:mm 内容"，已完成行前缀 ✔，选中行前缀 ▶
        // 原来最多只画 7 行、多的写成"…还有 N 条"，那些待办既选不中也删不掉。
        // 改成按页显示，每页 7 行，配合面板底部的上页/下页。
        static std::wstring cache;
        cache.clear();
        std::vector<int> valid;
        for (size_t i = 0; i < g_todoItems.size(); i++) {
            if (TodoBody(g_todoItems[i]).size() >= 15) valid.push_back((int)i);
        }
        int total = (int)valid.size();
        int pages = (total + TODO_PAGE_ROWS - 1) / TODO_PAGE_ROWS; if (pages < 1) pages = 1;
        if (g_todoPage >= pages) g_todoPage = pages - 1;
        if (g_todoPage < 0) g_todoPage = 0;
        if (total == 0) { cache = L"（暂无待办）"; return cache; }
        int first = g_todoPage * TODO_PAGE_ROWS;
        int end = first + TODO_PAGE_ROWS; if (end > total) end = total;
        for (int k = first; k < end; k++) {
            int i = valid[k];
            const std::wstring& l = g_todoItems[i];
            std::wstring body = TodoBody(l);
            std::wstring ts = body.substr(4, 2) + L"-" + body.substr(6, 2) + L" " + body.substr(8, 2) + L":" + body.substr(10, 2);
            std::wstring content = body.substr(15);     // 15 = 12 位时间 + '|' + 周期 + '|'
            cache += (i == g_todoSel) ? L"▶ " : L"  ";
            if (TodoDone(l)) { cache += L"✔ "; }
            cache += ts + L"  " + content + L"\n";
        }
        // 页码显示在列表标题里，列表区只放行
        return cache;
    }
    if (id == IDC_CLIP_LIST) {
        static std::wstring cache;
        cache.clear();
        int shown = 0;
        for (int i = 0; i < g_clipCount; i++) {
            if (shown >= 15) { cache += L"…共 " + std::to_wstring(g_clipCount) + L" 条"; break; }
            cache += ((int)i == g_clipSel) ? L"▶ " : L"  ";
            cache += g_clip[i] + L"\n";
            shown++;
        }
        if (g_clipCount == 0) cache = L"（暂无复制记录，复制任意文字后自动记录）";
        return cache;
    }
    if (id == IDC_AI_INPUT) return g_aiInput;
    if (id == IDC_AI_ATTACHLIST) {
        static std::wstring cache;
        cache.clear();
        if (g_aiAttach.empty()) cache = L"（未添加附件）";
        else {
            for (size_t i = 0; i < g_aiAttach.size(); i++) {
                if (i >= 3) { cache += L"…共 " + std::to_wstring((int)g_aiAttach.size()) + L" 个\n"; break; }
                std::wstring fn = g_aiAttach[i];
                size_t bar = fn.find_last_of(L"\\/");
                if (bar != std::wstring::npos) fn = fn.substr(bar + 1);
                cache += L"📎 " + fn + L"\n";
            }
        }
        return cache;
    }
    if (id == IDC_AI_REPLY) {
        if (!g_aiReply.empty()) return g_aiReply;
        // 空态文案按通道分支。云端从来没有「本地服务」这回事，
        // 旧文案会把选好云端的人引去启动 Ollama，直接把「云端用不成」的错觉做实。
        if (AiModeIsCloud()) {
            if (g_aiCfg.apiKey.empty())
                return L"云端接口已经选好，但还没填 API Key。\n点下方「换接口」→ 在那张接口卡片上点「申请 Key」，\n跳到对应平台创建，复制回来粘进 Key 框、点「保存这一份」，\n再回来发送即可。";
            // 余额为 0 时「发送」是灰的，正文不能再写「直接输入问题发送」
            if (AiSendDisabled()) {
                std::wstring why = g_aiBalMsg.empty()
                    ? L"账户余额不足，去 platform.deepseek.com 充值后再发。"
                    : g_aiBalMsg;
                return L"云端接口已选好，但现在发不出去：\n" + why +
                       L"\n充值到账后点一次「发送」，大橘会重新核对余额并放开。\n支持发送：文字、图片、Word、Excel。";
            }
            return L"云端接口已就绪，直接输入问题发送。\n支持发送：文字、图片、Word、Excel。\n（图片 / 文档会先在本机解析成文字再上传。）";
        }
        // 空态文案跟随真实探测状态，不写死「已连接」，避免与顶部状态行矛盾
        if (g_aiDetecting)
            return L"正在检测本地 AI 服务…\n（Ollama 默认端口 11434，llama.cpp server 默认 8080）";
        if (!g_aiStatusOk)
            return L"还没连上本地 AI，暂时无法对话。\n先把 Ollama 或 llama.cpp server 启动起来，\n再点「重置」回到配置页重新检测。\n检测通过后可发送：文字、图片、Word、Excel，全程离线。";
        return L"已连接本地 AI，可直接对话。\n支持发送：文字、图片、Word、Excel。\n（图片 / 文档会先在本机解析成文字，\n再交给本地模型回答，全程离线。）";
    }
    return L"";
}

// ---------- 日历：月历计算 ----------
static int DaysInMonth(int y, int m) {
    static const int d[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
    return d[m - 1];
}
static int FirstWeekday(int y, int m) {   // 当月 1 日是星期几：0=周日 … 6=周六
    struct tm t = {}; t.tm_year = y - 1900; t.tm_mon = m - 1; t.tm_mday = 1;
    t.tm_hour = 12; t.tm_isdst = -1;
    time_t tt = mktime(&t);
    struct tm* r = localtime(&tt);
    return r->tm_wday;
}
// 绘制月历网格（星期表头 + 日期格；今天高亮）
// ---------- 日历备注 / 笔记本：C 盘大橘目录文件读写 ----------
static std::wstring CalNotePath(int y, int m) {
    wchar_t p[MAX_PATH]; std::wstring caldir = g_baseDir + L"日历记录\\"; std::wstring calfmt = caldir + L"%04d-%02d.txt"; swprintf(p, MAX_PATH, calfmt.c_str(), y, m); return p;
}
static void AppendUtf8File(const std::wstring& path, const std::wstring& s) {
    int uu = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0, NULL, NULL);
    std::string u(uu > 0 ? uu : 0, '\0');
    if (uu > 0) WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), &u[0], uu, NULL, NULL);
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        SetFilePointer(h, 0, NULL, FILE_END);
        DWORD wr = 0; WriteFile(h, u.c_str(), (DWORD)u.size(), &wr, NULL); CloseHandle(h);
    }
}
static std::wstring ReadUtf8File(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return L"";
    DWORD sz = GetFileSize(h, NULL); std::wstring s;
    if (sz > 0) {
        std::string u(sz, '\0'); DWORD rd = 0; ReadFile(h, &u[0], sz, &rd, NULL);
        int wn = MultiByteToWideChar(CP_UTF8, 0, u.c_str(), (int)u.size(), NULL, 0);
        s.resize(wn > 0 ? wn : 0);
        if (wn > 0) MultiByteToWideChar(CP_UTF8, 0, u.c_str(), (int)u.size(), &s[0], wn);
    }
    CloseHandle(h); return s;
}
static void WriteUtf8File(const std::wstring& path, const std::wstring& s) {
    int uu = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0, NULL, NULL);
    std::string u(uu > 0 ? uu : 0, '\0');
    if (uu > 0) WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), &u[0], uu, NULL, NULL);
    // 原子写：先写 .tmp，Flush 后 rename 替换，断电/崩溃时不会留下半截损坏的目标文件
    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD wr = 0; WriteFile(h, u.c_str(), (DWORD)u.size(), &wr, NULL);
        FlushFileBuffers(h);
        CloseHandle(h);
        MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }
}

// ---------- 番茄钟持久化：data\tomato.dat（1|绝对结束时间戳（秒） 或 0|0） ----------
// 修正（2026-11-10）：原来存的是 GetTickCount64()（开机以来毫秒），重启后这个值归零，
// 于是"重启后 end 仍然大于当前 tick" → 番茄钟自己复活，剩余时间还回满到 25 分钟。
// 改成存绝对时间（time(NULL) 秒），重启后按真实剩余时间恢复，超时就清理。
static void SaveTomatoState() {
    CreateDirectoryW(g_dataDir.c_str(), NULL);
    wchar_t b[64];
    if (g_pomoActive) {
        long long now = PomoNowSec();
        long long rem = (now < (long long)g_pomoEnd) ? ((long long)g_pomoEnd - now) : 0;
        long long absSec = now + rem;
        swprintf(b, 64, L"1|%lld", absSec);
    } else swprintf(b, 64, L"0|0");
    WriteUtf8File(DP(L"tomato.dat"), b);
}
static void LoadTomatoState() {
    std::wstring s = ReadUtf8File(DP(L"tomato.dat"));
    if (s.empty()) return;
    int on = 0; long long absSec = 0;
    if (swscanf(s.c_str(), L"%d|%lld", &on, &absSec) != 2) return;
    if (on == 1 && absSec > 1700000000LL) {        // 新格式：绝对时间戳（2023 年后才可能出现）
        long long rem = absSec - (long long)time(NULL);
        if (rem > 0 && rem <= 7200) {             // 上界 3600→7200，否则 45/60 分钟档重启后恢复不了
            g_pomoActive = true;
            g_pomoEnd = (ULONGLONG)(PomoNowSec() + rem);
            // 反推本轮的起点，重启后取消也能正确计入已专注分钟
            long long total = (long long)g_pomoMinutes * 60LL;
            g_pomoStart = (total > rem) ? (ULONGLONG)(PomoNowSec() - (total - rem)) : (ULONGLONG)PomoNowSec();
            ShowBubble(L"番茄钟继续计时中", 150);
            return;
        }
        g_pomoActive = false;                     // 已超时（关机/重启/时钟变了）：清理并提示
        WriteUtf8File(DP(L"tomato.dat"), L"0|0");
        ShowBubble(L"上次的番茄钟已结束", 200);
        return;
    }
    if (on == 1) {                                // 旧格式（开机 tick）：无法判断真实剩余，一律按已结束处理
        g_pomoActive = false;
        WriteUtf8File(DP(L"tomato.dat"), L"0|0");
        ShowBubble(L"上次的番茄钟已结束", 200);
    }
}
// 修复：日期键必须按“行首”匹配。原来是裸子串 find("1|")，会命中 "11|" / "21|" 的行，
// 结果 1 号读到 11 号的备注，保存时还会把 11/21/31 号的备注整行删掉、并把文件写坏（实测已复现）。
static bool CalLineStartsWith(const std::wstring& line, const std::wstring& key) {
    if (line.size() < key.size()) return false;
    return line.compare(0, key.size(), key) == 0;
}
static std::wstring GetCalDayNote(int y, int m, int d) {
    std::wstring s = ReadUtf8File(CalNotePath(y, m));
    std::wstring key = std::to_wstring(d) + L"|";
    std::wstring cur; std::vector<std::wstring> lines;
    for (wchar_t c : s) { if (c == L'\n') { lines.push_back(cur); cur.clear(); } else cur += c; }
    if (!cur.empty()) lines.push_back(cur);
    for (const auto& l : lines) {
        if (!CalLineStartsWith(l, key)) continue;
        std::wstring v = l.substr(key.size());
        if (!v.empty() && v.back() == L'\r') v.pop_back();
        return v;
    }
    return L"";
}
static void SetCalDayNote(int y, int m, int d, const std::wstring& note) {
    CreateDirectoryW((g_baseDir + L"日历记录").c_str(), NULL);
    std::wstring s = ReadUtf8File(CalNotePath(y, m));
    std::wstring key = std::to_wstring(d) + L"|";
    std::wstring out; std::wstring cur;
    for (wchar_t c : s) {
        if (c == L'\n') {
            if (!CalLineStartsWith(cur, key) && !cur.empty()) { out += cur; out += L"\n"; }
            cur.clear();
        } else cur += c;
    }
    if (!cur.empty() && !CalLineStartsWith(cur, key)) { out += cur; out += L"\n"; }
    if (!note.empty()) out += key + note + L"\n";
    WriteUtf8File(CalNotePath(y, m), out);
}
// 笔记本原来存在 exe 根目录（AP），而其余所有持久化数据都在 data\ 下。
// 结果是从旧机器搬来的 data\notebook.txt 根本读不到，写成新文件也散落在 exe 旁边。
// 统一到 data\notebook.txt，并兼容读一次老位置（读到非空就迁到新位置）。
static std::wstring NoteBookPath() { return g_dataDir + L"notebook.txt"; }
static void LoadNotebook() {
    g_noteText = ReadUtf8File(NoteBookPath());
    if (g_noteText.empty()) {
        std::wstring legacy = ReadUtf8File(AP(L"notebook.txt"));
        if (!legacy.empty()) { g_noteText = legacy; WriteUtf8File(NoteBookPath(), g_noteText); }
    }
}
static void SaveNotebook() {
    WriteUtf8File(NoteBookPath(), g_noteText);
}
// 笔记本多行文本绘制（逐行画，越界裁剪）
static void DrawNoteText(Graphics& g) {
    int W = g_noteMax ? g_noteMaxW : 420, H = g_noteMax ? g_noteMaxH : 440;
    int lx = 24, ly = 48, lw = W - 48, lh = H - 92;   // 文本区底边留在按钮行之上（按钮行在 H-36），否则会把按钮盖成灰白
    SolidBrush bg(Color(235,255,255,255)); g.FillRectangle(&bg, lx, ly, lw, lh);
    Pen pen(Color(255,200,150,90), 1.0f); g.DrawRectangle(&pen, lx, ly, lw - 1, lh - 1);
    Font f(L"Microsoft YaHei UI", 14.0f, FontStyleRegular, UnitPixel);
    SolidBrush tb(Color(255,20,20,20));
    StringFormat sf; sf.SetAlignment(StringAlignmentNear); sf.SetLineAlignment(StringAlignmentNear);
    int y = ly + 6, lhpx = 21;
    std::wstring cur;
    int caretX = lx + 6, caretY = ly + 6;   // 光标默认第一行行首
    for (wchar_t ch : g_noteText) {
        if (ch == L'\n') {
            if (y <= ly + lh - 4) { RectF r((float)(lx+6),(float)y,(float)(lw-12),(float)lhpx); g.DrawString(cur.c_str(),-1,&f,r,&sf,&tb); }
            caretX = lx + 6; caretY = y + lhpx;
            y += lhpx; cur.clear();
        } else cur += ch;
    }
    if (!cur.empty() && y <= ly + lh - 4) { RectF r((float)(lx+6),(float)y,(float)(lw-12),(float)lhpx); g.DrawString(cur.c_str(),-1,&f,r,&sf,&tb); }
    // 编辑光标：聚焦时在文本末尾画一条竖线（1.5px 宽，与文字同高）
    if (g_noteFocus) {
        RectF fr((float)lx,(float)y,(float)(lw-12),(float)lhpx);
        g.MeasureString(cur.c_str(), -1, &f, fr, &sf, &fr);
        caretX = lx + 6 + (int)fr.Width;
        caretY = y;
        SolidBrush cb(Color(255,0,0,0));
        g.FillRectangle(&cb, (float)caretX, (float)(caretY+2), 1.5f, (float)(lhpx-4));
    }
}

// 便签历史面板控件（大橘菜单 → 便签 → 查看历史）
static std::vector<RECT> g_stickyHistDelBtns;   // 每行删除按钮区域（绘制时更新，供命中）
static std::vector<int>  g_stickyHistRowIdx;    // 当前屏幕每行对应的绝对下标（翻页后行号≠下标）
static int g_shPage = 0;                        // 便签历史当前页（0 基）
static const int SH_PAGE_ROWS = 20;             // 便签历史一屏 20 条（面板高 460，行高 18）
// 新增：历史多了以后一屏放不下，原来后面几条既不显示也不能单独删，只有"清空全部"一条路。
// 这里按行切开复用，供绘制/翻页/删除统一取用。
static std::vector<std::wstring> LoadStickyHistLines() {
    std::wstring hist = ReadUtf8File(DP(L"sticky_history.txt"));
    std::vector<std::wstring> lines; std::wstring cur;
    for (wchar_t c : hist) { if (c == L'\n') { lines.push_back(cur); cur.clear(); } else cur += c; }
    if (!cur.empty()) lines.push_back(cur);
    return lines;
}
static void DeleteStickyHistoryRow(size_t row) {   // 从 sticky_history.txt 删除第 row 条
    std::wstring hist = ReadUtf8File(DP(L"sticky_history.txt"));
    std::vector<std::wstring> lines; std::wstring cur;
    for (wchar_t c : hist) { if (c == L'\n') { lines.push_back(cur); cur.clear(); } else cur += c; }
    if (!cur.empty()) lines.push_back(cur);
    if (row < lines.size()) lines.erase(lines.begin() + row);
    std::wstring out;
    for (auto& l : lines) { out += l; out += L'\n'; }
    CreateDirectoryW(g_dataDir.c_str(), NULL);
    WriteUtf8File(DP(L"sticky_history.txt"), out);
}
static const std::vector<GlassCtrl>& StickyHistoryControls() {
    static std::vector<GlassCtrl> v;
    v.clear();
    std::vector<std::wstring> lines = LoadStickyHistLines();
    int total = (int)lines.size();
    int pages = (total + SH_PAGE_ROWS - 1) / SH_PAGE_ROWS; if (pages < 1) pages = 1;
    if (g_shPage >= pages) g_shPage = pages - 1;
    if (g_shPage < 0) g_shPage = 0;
    std::wstring label = L"大橘便签历史";
    if (pages > 1) label = L"大橘便签 " + std::to_wstring(total) + L" 条 · " +
                              std::to_wstring(g_shPage + 1) + L"/" + std::to_wstring(pages) + L" 页";
    v.push_back({GC::LABEL, 0, {20,12,240,36}, label.c_str(), NULL});
    v.push_back({GC::BUTTON, IDC_SH_CLEAR, {250,12,380,36}, L"清空全部", NULL});
    if (pages > 1) {
        v.push_back({GC::BUTTON, IDC_SH_PREV, {130,414,196,444}, L"上页", NULL});
        v.push_back({GC::BUTTON, IDC_SH_NEXT, {204,414,270,444}, L"下页", NULL});
        v.push_back({GC::BUTTON, IDC_SH_CLOSE, {286,414,380,444}, L"关闭", NULL});
    } else {
        v.push_back({GC::BUTTON, IDC_SH_CLOSE, {280,414,380,444}, L"关闭", NULL});
    }
    return v;
}
// 便签历史面板内容：逐条显示 sticky_history.txt（关闭便签时自动保存历史）
// 改成按页显示（每页 20 条），历史再多也能翻到、也能逐条删。
static void DrawStickyHistory(Graphics& g, int W, int H) {
    Font f(L"Microsoft YaHei UI", 12.0f, FontStyleRegular, UnitPixel);
    SolidBrush tb(Color(255,60,45,10));
    SolidBrush db(Color(220,200,60,50));          // 删除按钮字色（红）
    StringFormat sf; sf.SetAlignment(StringAlignmentNear); sf.SetLineAlignment(StringAlignmentNear);
    g_stickyHistDelBtns.clear();
    g_stickyHistRowIdx.clear();
    int y = 46, lhpx = 18;
    std::vector<std::wstring> lines = LoadStickyHistLines();
    if (lines.empty()) {
        RectF r((float)24,(float)46,(float)(W-48),(float)lhpx);
        g.DrawString(L"（暂无历史记录，关闭便签时自动保存）", -1, &f, r, &sf, &tb);
        return;
    }
    int total = (int)lines.size();
    int pages = (total + SH_PAGE_ROWS - 1) / SH_PAGE_ROWS; if (pages < 1) pages = 1;
    if (g_shPage >= pages) g_shPage = pages - 1;
    if (g_shPage < 0) g_shPage = 0;
    int first = g_shPage * SH_PAGE_ROWS;
    auto drawLine = [&](const std::wstring& line, int yy, int absIdx) {
        if (yy > H - 48) return;
        RectF r((float)24,(float)yy,(float)(W-76),(float)lhpx);
        g.DrawString(line.c_str(),-1,&f,r,&sf,&tb);
        RECT del = {W-64, yy, W-24, yy+18};
        g_stickyHistDelBtns.push_back(del);
        g_stickyHistRowIdx.push_back(absIdx);
        RectF dr((float)(W-64),(float)yy,(float)40,(float)lhpx);
        StringFormat csf; csf.SetAlignment(StringAlignmentCenter); csf.SetLineAlignment(StringAlignmentCenter);
        g.DrawString(L"删除", -1, &f, dr, &csf, &db);
    };
    int end = first + SH_PAGE_ROWS; if (end > total) end = total;
    for (int i = first; i < end; i++) { drawLine(lines[i], y, i); y += lhpx; }
}

// 菜单右上角圆形关闭按钮：半透明白底圆圈 + 红色叉
static void DrawMenuClose(Graphics& g, const RECT& r) {
    int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
    float rad = (r.right - r.left) / 2.0f - 1.0f;
    GraphicsPath ring;
    ring.AddEllipse(cx - rad, cy - rad, rad*2, rad*2);
    ring.AddEllipse(cx - rad*0.6f, cy - rad*0.6f, rad*1.2f, rad*1.2f);
    SolidBrush bg(Color(210,255,255,255));
    g.FillPath(&bg, &ring);                          // 白色圆环（圆圈）
    SolidBrush dot(Color(255,230,90,60));
    g.FillEllipse(&dot, cx - 3.5f, cy - 3.5f, 7.0f, 7.0f);   // 中心红点
}
static void DrawCalendarGrid(Graphics& g) {
    if (g_calYear < 1999 || g_calYear > 2030 || g_calMonth < 1 || g_calMonth > 12) return;
    int left = 20, right = 380, top = 74;
    int cw = (right - left) / 7;
    Font f(L"Microsoft YaHei UI", 13.0f, FontStyleRegular, UnitPixel);
    StringFormat sf; sf.SetAlignment(StringAlignmentCenter); sf.SetLineAlignment(StringAlignmentCenter);
    const wchar_t* wd[] = { L"日",L"一",L"二",L"三",L"四",L"五",L"六" };
    for (int i = 0; i < 7; i++) {
        RectF r((float)(left + i * cw), (float)top, (float)cw, 24.0f);
        SolidBrush b(Color(190,140,60,30)); g.DrawString(wd[i], -1, &f, r, &sf, &b);
    }
    int y0 = top + 24, cellh = 34;
    int days = DaysInMonth(g_calYear, g_calMonth);
    int w0 = FirstWeekday(g_calYear, g_calMonth);
    SYSTEMTIME st; GetLocalTime(&st);
    bool isCur = (st.wYear == g_calYear && st.wMonth == g_calMonth);
    for (int d = 1; d <= days; d++) {
        int idx = w0 + d - 1;
        int row = idx / 7, col = idx % 7;
        int cx = left + col * cw, cy = y0 + row * cellh;
        RectF r((float)cx, (float)cy, (float)cw, (float)cellh);
        wchar_t b[8]; swprintf(b, 8, L"%d", d);
        bool selToday = (isCur && d == st.wDay);
        bool selected = (g_selDay == d);
        if (selected) {
            SolidBrush bg(Color(255,235,120,60));
            g.FillEllipse(&bg, (float)(cx + cw/2 - 14), (float)(cy + cellh/2 - 14), 28.0f, 28.0f);
            SolidBrush tw(Color(255,255,255,255));
            g.DrawString(b, -1, &f, r, &sf, &tw);
        } else if (selToday) {
            SolidBrush bg(Color(150,140,200,90));
            g.FillEllipse(&bg, (float)(cx + cw/2 - 14), (float)(cy + cellh/2 - 14), 28.0f, 28.0f);
            SolidBrush tw(Color(255,255,255,255));
            g.DrawString(b, -1, &f, r, &sf, &tw);
        } else {
            SolidBrush tb(Color(255,40,40,40));
            g.DrawString(b, -1, &f, r, &sf, &tb);
        }
        if (!GetCalDayNote(g_calYear, g_calMonth, d).empty()) {   // 有备注：右上角小圆点
            SolidBrush dot(Color(255,235,80,60));
            g.FillEllipse(&dot, (float)(cx + cw - 18), (float)(cy + 3), 7.0f, 7.0f);
        }
        // 底部一行：节日（红"休"）> 节气名（橙）> 农历日（灰），优先显示最有信息量的
        Font fLunar(L"Microsoft YaHei UI", 9.0f, FontStyleRegular, UnitPixel);
        StringFormat sfl; sfl.SetAlignment(StringAlignmentCenter); sfl.SetLineAlignment(StringAlignmentCenter);
        RectF lr((float)cx, (float)(cy + cellh - 13), (float)cw, 13.0f);
        std::wstring fest = GetFestival(g_calYear, g_calMonth, d);
        if (!fest.empty()) {
            Font fF(L"Microsoft YaHei UI", 9.0f, FontStyleBold, UnitPixel);
            SolidBrush fB(selected ? Color(255,255,255,255) : Color(255,210,50,30));
            g.DrawString(L"休", -1, &fF, lr, &sfl, &fB);
        } else {
            std::wstring term;
            for (int i = 0; i < 24; i++) {
                if (g_calMonth == ((i / 2) + 1) && SolarTermDay(g_calYear, i) == d) { term = g_solarTermNames[i]; break; }
            }
            if (!term.empty()) {
                Font fT(L"Microsoft YaHei UI", 9.0f, FontStyleBold, UnitPixel);
                SolidBrush tB(selected ? Color(255,255,255,255) : Color(255,220,120,40));
                g.DrawString(term.c_str(), -1, &fT, lr, &sfl, &tB);
            } else {
                int ly2, lm2, ld2; bool leap2;
                SolarToLunar(g_calYear, g_calMonth, d, ly2, lm2, ld2, leap2);
                wchar_t lb[16]; LunarDayLabel(ld2, lb, 16);
                SolidBrush lunarB(selected ? Color(255,255,255,255) : Color(200,95,95,95));
                g.DrawString(lb, -1, &fLunar, lr, &sfl, &lunarB);
            }
        }
    }
}

// 高斯模糊：GDI 抓屏 -> 拷贝为 32bpp 位图 -> 缩放模糊
static Bitmap* CaptureBlur(int x, int y, int w, int h) {
    HDC screenDC = GetDC(NULL);
    HDC mem = CreateCompatibleDC(screenDC);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;          // 自顶向下
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = NULL;
    HBITMAP hbmp = CreateDIBSection(screenDC, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!hbmp) { ReleaseDC(NULL, screenDC); DeleteDC(mem); return new Bitmap(w, h, PixelFormat32bppPARGB); }
    HBITMAP old = (HBITMAP)SelectObject(mem, hbmp);
    BitBlt(mem, 0, 0, w, h, screenDC, x, y, SRCCOPY);
    SelectObject(mem, old);
    DeleteDC(mem);
    ReleaseDC(NULL, screenDC);

    Bitmap* full = new Bitmap(w, h, PixelFormat32bppPARGB);
    BitmapData bd; Rect rr(0, 0, w, h);
    if (full->LockBits(&rr, ImageLockModeWrite, PixelFormat32bppARGB, &bd) == Ok) {
        memcpy(bd.Scan0, bits, (size_t)w * h * 4);
        // GDI 抓屏写出来的 DIB 只填了 RGB，alpha 字节恒为 0。
        // 原样拷进 ARGB 位图会让整张背景全透明，面板看起来"透底发黑发灰"。
        // 这里强制 alpha=255，让毛玻璃底真正不透明。
        unsigned int* px = (unsigned int*)bd.Scan0;
        for (size_t i = 0, n = (size_t)w * h; i < n; ++i) px[i] |= 0xFF000000u;
        full->UnlockBits(&bd);
    }
    DeleteObject(hbmp);

    int sw = (w / 7 < 8) ? 8 : w / 7, sh = (h / 7 < 8) ? 8 : h / 7;
    Bitmap small(sw, sh, PixelFormat32bppPARGB);
    {
        Graphics gs(&small);
        gs.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        gs.DrawImage(full, 0, 0, sw, sh);
    }
    Graphics g2(full);
    g2.Clear(Color(0, 0, 0, 0));
    g2.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    g2.DrawImage(&small, 0, 0, w, h);
    return full;
}

// 绘制单个自绘控件
static void DrawGlassCtrl(Graphics& g, const GlassCtrl& c) {
    static StringFormat fL, fC, fMN;
    static bool init = false;
    if (!init) {
        fL.SetAlignment(StringAlignmentNear); fL.SetLineAlignment(StringAlignmentCenter);
        fC.SetAlignment(StringAlignmentCenter); fC.SetLineAlignment(StringAlignmentCenter);
        fL.SetTrimming(StringTrimmingEllipsisCharacter); fC.SetTrimming(StringTrimmingEllipsisCharacter);
        // 多行文本专用：顶部对齐、不裁剪，避免首/末行被切
        fMN.SetAlignment(StringAlignmentNear); fMN.SetLineAlignment(StringAlignmentNear);
        init = true;
    }
    // 大面板在小屏 / 高缩放下按 g_uiScale 整体缩字号；其他面板 g_uiScale 恒为 1，排版与原来一致。
    // 皮肤面板最大化时允许放大到 1.10，按钮与字号一起大一号。
    float us = g_uiScale; if (us < 0.70f) us = 0.70f; if (us > 1.20f) us = 1.20f;
    Font f(L"Microsoft YaHei UI", 14.0f * us, FontStyleRegular, UnitPixel);
    int lx = c.r.left, ly = c.r.top, lw = c.r.right - c.r.left, lh = c.r.bottom - c.r.top;
    RectF rf((float)lx, (float)ly, (float)lw, (float)lh);
    switch (c.type) {
    case GC::CARD: {
        // 分类卡底：半透明白 + 极淡橙边，把同类功能框成一组
        GraphicsPath p;
        AddRoundedRect(p, (float)lx, (float)ly, (float)lw, (float)lh, 14.0f);
        SolidBrush fill(Color(150, 255, 255, 255));
        g.FillPath(&fill, &p);
        Pen edge(Color(110, 235, 140, 70), 1.2f);
        g.DrawPath(&edge, &p);
        break;
    }
    case GC::TITLE: {
        Font ft(L"Microsoft YaHei UI", 26.0f * us, FontStyleBold, UnitPixel);
        SolidBrush b(Color(255, 70, 45, 20));
        g.DrawString(c.text.c_str(), -1, &ft, rf, &fL, &b);
        break;
    }
    case GC::LABEL: {
        if (c.id == IDC_CAL_TITLE) {
            // 年月标题：放大、居中、醒目，保证完整显示
            Font fb(L"Microsoft YaHei UI", 18.0f, FontStyleBold, UnitPixel);
            SolidBrush b(Color(255,70,45,20));
            std::wstring txt = ControlText(c.id);
            g.DrawString(txt.c_str(), -1, &fb, rf, &fC, &b);
        } else if (c.id == IDC_OV_BODY) {
            // 今日总览一整屏：段落短、行数多，交给 DrawString 自动折行会与 MeasureString 口径
            // 不一致而顶出底部，所以按实测字宽自己断行，超出可用高度的部分截断加省略号。
            Font fb(L"Microsoft YaHei UI", 13.5f * us, FontStyleRegular, UnitPixel);
            SolidBrush b(Color(255,45,45,45));
            std::vector<std::wstring> lines;
            WrapBubbleText(g, fb, c.text, (float)lw - 8.0f, lines);
            float lh2 = 20.5f * us, y0 = (float)ly;
            int maxLines = (int)((float)lh / lh2);
            if (maxLines < 1) maxLines = 1;
            for (size_t i = 0; i < lines.size() && (int)i < maxLines; i++) {
                std::wstring t = lines[i];
                if ((int)i == maxLines - 1 && (int)lines.size() > maxLines) {
                    while (!t.empty() && MeasureRunW(g, fb, t + L"…") > (float)lw - 8.0f) t.pop_back();
                    t += L"…";
                }
                g.DrawString(t.c_str(), -1, &fb, RectF((float)lx, y0, (float)lw, lh2), &fL, &b);
                y0 += lh2;
            }
        } else {
            SolidBrush b(Color(255,60,60,60));
            Font fb(L"Microsoft YaHei UI", 15.0f * us, FontStyleBold, UnitPixel);
            if (c.text.find(L'\n') != std::wstring::npos) {
                // 多行说明：顶部对齐（Y 上移 3px 防字形上沿被裁），高度放宽 6px
                RectF rmn((float)lx, (float)ly - 3.0f, (float)lw, (float)lh + 6.0f);
                g.DrawString(c.text.c_str(), -1, &fb, rmn, &fMN, &b);
            } else {
                g.DrawString(c.text.c_str(), -1, &fb, rf, &fL, &b);
            }
        }
        break;
    }
    case GC::RADIO: {
        if (c.id == g_hoverId) {                                 // 悬停整行淡橙底：点哪儿都明确有反馈
            SolidBrush hb(Color(255, 250, 236, 220));
            g.FillRectangle(&hb, lx - 6, ly - 2, lw + 12, lh + 2);
        }
        int cx = lx + 11, cy = ly + lh/2, r = 8;
        SolidBrush bg(Color(255,255,255,255));
        g.FillEllipse(&bg, cx-r, cy-r, 2*r, 2*r);
        Pen pen(Color(255,150,150,160), 1.5f); g.DrawEllipse(&pen, cx-r, cy-r, 2*r, 2*r);
        if (ControlChecked(c.id)) { SolidBrush dot(Color(255,235,120,60)); g.FillEllipse(&dot, cx-3, cy-3, 6, 6); }
        SolidBrush tb(Color(255,40,40,40));
        RectF trf((float)(lx+24), (float)ly, (float)(lw-24), (float)lh);
        g.DrawString(c.text.c_str(), -1, &f, trf, &fL, &tb);
        break;
    }
    case GC::CHECK: {
        int cx = lx, cy = ly + lh/2 - 6;
        SolidBrush bg(Color(255,255,255,255));
        g.FillRectangle(&bg, cx, cy, 13, 13);
        Pen pen(Color(255,150,150,160), 1.0f); g.DrawRectangle(&pen, cx, cy, 12, 12);
        if (ControlChecked(c.id)) {
            SolidBrush ck(Color(255,235,120,60));
            Pen ckp(Color(255,235,120,60), 2.0f);
            PointF pts[3] = { {(float)(cx+2),(float)(cy+7)}, {(float)(cx+5),(float)(cy+10)}, {(float)(cx+11),(float)(cy+3)} };
            g.DrawLines(&ckp, pts, 3);
        }
        SolidBrush tb(Color(255,40,40,40));
        RectF trf((float)(lx+18), (float)ly, (float)(lw-18), (float)lh);
        g.DrawString(c.text.c_str(), -1, &f, trf, &fL, &tb);
        break;
    }
    case GC::BUTTON: {
        // 云端欠费时「发送」画成灰底灰字，一眼看出现在按不动
        bool off = (c.id == IDC_AI_SEND && AiSendDisabled());
        GraphicsPath p;
        AddRoundedRect(p, (float)lx, (float)ly, (float)lw, (float)lh, 6.0f);
        bool hover = (c.id == g_hoverId) && !off;
        SolidBrush bg(off ? Color(255,236,232,228) : (hover ? Color(255,242,214,178) : Color(255,255,255,255)));
        g.FillPath(&bg, &p);
        Pen pen(off ? Color(255,205,196,190) : (hover ? Color(255,235,120,60) : Color(255,200,140,90)), hover ? 2.0f : 1.0f);
        g.DrawPath(&pen, &p);
        SolidBrush tb(off ? Color(255,150,140,132) : Color(255,80,50,30));
        // 输入类字段左对齐（原来一律居中：正文/收件人/主题的文字会从框正中间冒出来）。
        // 正文是多行，额外用顶部对齐 + 内边距，第一行贴左上角。
        bool fieldSingle = (c.id == IDC_MC_TO || c.id == IDC_MC_SUBJ
                            || c.id == IDC_MAIL_ADDR || c.id == IDC_MAIL_PASS || c.id == IDC_MAIL_HOST
                            || c.id == IDC_MAIL_PORT || c.id == IDC_MAIL_SMTP || c.id == IDC_MAIL_SMTP_PORT);
        bool fieldMulti  = (c.id == IDC_MC_BODY);
        if (fieldMulti) {
            RectF trf((float)(lx + 10), (float)(ly + 6), (float)(lw - 20), (float)(lh - 12));
            g.DrawString(c.text.c_str(), -1, &f, trf, &fMN, &tb);
        } else if (fieldSingle) {
            RectF trf((float)(lx + 10), (float)ly, (float)(lw - 20), (float)lh);
            g.DrawString(c.text.c_str(), -1, &f, trf, &fL, &tb);
        } else {
            g.DrawString(c.text.c_str(), -1, &f, rf, &fC, &tb);
        }
        break;
    }
    case GC::EDIT: {
        SolidBrush bg(Color(255,255,255,250));
        g.FillRectangle(&bg, lx, ly, lw, lh);
        Pen pen(Color(255,180,120,80), 1.0f); g.DrawRectangle(&pen, lx, ly, lw-1, lh-1);
        std::wstring t = ControlText(c.id);
        SolidBrush tb(Color(255,20,20,20));
        RectF trf((float)(lx+6), (float)ly, (float)(lw-12), (float)lh);
        g.DrawString(t.c_str(), -1, &f, trf, &fL, &tb);
        // 聚焦编辑框：文字末尾画闪烁光标（GetTickCount 半秒切换）
        if (c.id == g_editTarget && ((GetTickCount() / 400) & 1) == 0) {
            RectF tr;
            g.MeasureString(t.c_str(), (INT)t.size(), &f, trf, &fL, &tr);
            float cx2 = trf.X + tr.Width + 2;
            Pen cp(Color(255,235,120,60), 1.5f);
            g.DrawLine(&cp, cx2, (REAL)(ly + 4), cx2, (REAL)(ly + lh - 4));
        }
        break;
    }
    case GC::TEXT: {
        std::wstring t = ControlText(c.id);
        if (t.empty()) t = c.text;
        Font ft(L"Microsoft YaHei UI", 13.0f, FontStyleRegular, UnitPixel);
        SolidBrush tb(Color(255,50,50,50));
        RectF trf((float)(lx+4), (float)ly - 2.0f, (float)(lw-8), (float)lh + 4.0f);
        StringFormat ftop;
        ftop.SetAlignment(StringAlignmentNear); ftop.SetLineAlignment(StringAlignmentNear);
        g.DrawString(t.c_str(), -1, &ft, trf, &ftop, &tb);
        break;
    }
    }
}

static void DrawAISheet(Gdiplus::Graphics& g, int W, int H) {
    if (g_aiState == 0) {   // 配置页：说明下方画检测状态
        if (!g_aiStatus.empty()) {
            Font fs(L"Microsoft YaHei UI", 11.0f, FontStyleRegular, UnitPixel);
            SolidBrush sb(g_aiStatusOk ? Color(255,50,130,70) : Color(255,210,110,30));
            RectF srf(20, 232, (REAL)(W - 40), 56);
            StringFormat sfS;
            sfS.SetAlignment(StringAlignmentNear); sfS.SetLineAlignment(StringAlignmentNear);
            g.DrawString(g_aiStatus.c_str(), -1, &fs, srf, &sfS, &sb);
        }
        return;
    }
    // 对话页：顶部状态行（连接结果）；回复区与附件由 TEXT 控件绘制
    if (!g_aiStatus.empty()) {
        Font fs(L"Microsoft YaHei UI", 11.0f, FontStyleRegular, UnitPixel);
        SolidBrush sb(g_aiStatusOk ? Color(255,50,130,70) : Color(255,210,110,30));
        RectF srf(20, 48, (REAL)(W - 100), 24);
        StringFormat sfS(StringFormatFlagsNoWrap);       // 单行不换行，超宽用省略号，避免压住回复区
        sfS.SetTrimming(StringTrimmingEllipsisCharacter);
        sfS.SetAlignment(StringAlignmentNear); sfS.SetLineAlignment(StringAlignmentNear);
        g.DrawString(g_aiStatus.c_str(), -1, &fs, srf, &sfS, &sb);
    }
}

// 渲染整个毛玻璃面板
// 资源看护面板动态绘制：GPU 行数随适配器数量变化
static void DrawResourceSheet(Gdiplus::Graphics& g, int W, int H) {
    Font fTitle(L"Microsoft YaHei UI", 16.0f, FontStyleBold, UnitPixel);
    SolidBrush tb(Color(255,40,40,40));
    g.DrawString(L"资源看护", -1, &fTitle, PointF(20,12), NULL, &tb);
    Font fRow(L"Microsoft YaHei UI", 13.0f, FontStyleRegular, UnitPixel);
    int y = 44;
    wchar_t b[160];
    swprintf(b,160,L"CPU   占用：%.0f%%",g_cpuPct);
    g.DrawString(b,-1,&fRow,PointF(24,(REAL)y),NULL,&tb);
    y += 28;
    if (g_cpuTempC >= 0) swprintf(b,160,L"温度  CPU：%d°C",g_cpuTempC);
    else swprintf(b,160,L"温度  CPU：不可用（本机未提供 ACPI 热区）");
    g.DrawString(b,-1,&fRow,PointF(24,(REAL)y),NULL,&tb);
    y += 28;
    if (g_gpuRows.empty()) {
        g.DrawString(L"GPU   占用：无可用适配器",-1,&fRow,PointF(24,(REAL)y),NULL,&tb);
        y += 28;
    } else {
        int gi = 1;
        for (auto& rw : g_gpuRows) {
            swprintf(b,160,L"GPU %d  %ls：%.0f%%", gi, rw.name.c_str(), rw.pct);
            g.DrawString(b,-1,&fRow,PointF(24,(REAL)y),NULL,&tb);
            y += 28; gi++;
        }
    }
    swprintf(b,160,L"内存  占用：%.0f%%（已用 %.1f / %.1f GB）",g_memPct,g_memPct/100.0*g_totalGB,g_totalGB);
    g.DrawString(b,-1,&fRow,PointF(24,(REAL)y),NULL,&tb);
    y += 28;
    swprintf(b,160,L"C盘   剩余：%.1f GB（%.0f%%）",g_cFreeGB,g_cFreePct);
    g.DrawString(b,-1,&fRow,PointF(24,(REAL)y),NULL,&tb);
    y += 28;
    // 网速：自动 KB/s ↔ MB/s
    const wchar_t* dn = L"KB/s"; double dv = g_netDownKB;
    const wchar_t* up = L"KB/s"; double uv = g_netUpKB;
    if (dv >= 1024) { dv /= 1024; dn = L"MB/s"; }
    if (uv >= 1024) { uv /= 1024; up = L"MB/s"; }
    swprintf(b,160,L"网速  下载：%.1f %ls　上传：%.1f %ls",dv,dn,uv,up);
    g.DrawString(b,-1,&fRow,PointF(24,(REAL)y),NULL,&tb);
    y += 28;
    if (g_npuName.empty()) g.DrawString(L"NPU   设备：未检测到",-1,&fRow,PointF(24,(REAL)y),NULL,&tb);
    else { swprintf(b,160,L"NPU   设备：%ls",g_npuName.c_str()); g.DrawString(b,-1,&fRow,PointF(24,(REAL)y),NULL,&tb); }
    // 关闭按钮（底部，随 GPU 行数自动下移）
    RECT br = { W-90, H-48, W-18, H-18 };
    GlassCtrl c; c.type=GC::BUTTON; c.id=IDC_RES_CLOSE; c.r=br; c.text=L"关闭"; c.pChecked=NULL;
    DrawGlassCtrl(g, c);
}
static void AddRoundRect(Gdiplus::GraphicsPath& p, int x, int y, int w, int h, int r) {
    p.AddArc(x, y, r, r, 180, 90);
    p.AddArc(x+w-r, y, r, r, 270, 90);
    p.AddArc(x+w-r, y+h-r, r, r, 0, 90);
    p.AddArc(x, y+h-r, r, r, 90, 90);
    p.CloseFigure();
}
static void DrawGlassCard(Gdiplus::Graphics& g, int x, int y, int w, int h, const wchar_t* label, const std::wstring& val) {
    Gdiplus::GraphicsPath p; AddRoundRect(p, x, y, w, h, 12);
    Gdiplus::SolidBrush bg(Color(95,255,255,255));
    g.FillPath(&bg, &p);
    Gdiplus::Pen edge(Color(140,255,255,255), 1.0f);
    g.DrawPath(&edge, &p);
    Gdiplus::Font fL(L"Microsoft YaHei UI", 11.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush cb(Color(130,90,90,90));
    g.DrawString(label, -1, &fL, Gdiplus::PointF((REAL)(x+10),(REAL)(y+7)), NULL, &cb);
    Gdiplus::Font fV(L"Microsoft YaHei UI", 15.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush vb(Color(255,40,40,40));
    g.DrawString(val.c_str(), -1, &fV, Gdiplus::PointF((REAL)(x+10),(REAL)(y+29)), NULL, &vb);
}
static void DrawWeatherSheet(Gdiplus::Graphics& g, int W, int H) {
    // 主卡片：今日日期 + 天气描述 + 大号温度 + 更新时间
    Gdiplus::GraphicsPath mp; AddRoundRect(mp, 20, 40, W-40, 84, 14);
    Gdiplus::SolidBrush mb(Color(120,255,255,255));
    g.FillPath(&mb, &mp);
    Gdiplus::Pen mpe(Color(160,255,255,255), 1.5f);
    g.DrawPath(&mpe, &mp);
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t db[80];
    swprintf(db, 80, L"今日 %d月%d日 · %ls", st.wMonth, st.wDay, g_wthDesc.empty() ? L"正在获取…" : g_wthDesc.c_str());
    Gdiplus::Font fT(L"Microsoft YaHei UI", 17.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush tb(Color(255,40,40,40));
    g.DrawString(db, -1, &fT, Gdiplus::PointF(34,52), NULL, &tb);
    if (!g_wthTemp.empty()) {
        Gdiplus::Font fTemp(L"Microsoft YaHei UI", 34.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        g.DrawString(g_wthTemp.c_str(), -1, &fTemp, Gdiplus::PointF((REAL)(W-160),48), NULL, &tb);
    }
    wchar_t ub[64];
    swprintf(ub, 64, L"更新 %ls", g_wthTime.empty() ? L"--:--" : g_wthTime.c_str());
    Gdiplus::Font fU(L"Microsoft YaHei UI", 11.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush ub2(Color(130,90,90,90));
    g.DrawString(ub, -1, &fU, Gdiplus::PointF(34,96), NULL, &ub2);
    // 分类卡片 5行×2列（实际温度 / 体感冷热 / 湿度 / 风力 / 降雨 / 紫外线 / 气压 / 月相 / 日出 / 日落）
    int cw = 175, ch = 58, x1 = 20, x2 = W-20-cw, y0 = 140, gap = 12;
    std::wstring sunR = g_wthSunR.size()>=5 ? g_wthSunR.substr(0,5) : g_wthSunR;
    std::wstring sunS = g_wthSunS.size()>=5 ? g_wthSunS.substr(0,5) : g_wthSunS;
    std::wstring feels = g_wthFeels.empty() ? L"--" : g_wthFeels + L" · " + FeelText(TempInt(g_wthFeels));
    DrawGlassCard(g, x1, y0,        cw, ch, L"实际温度", g_wthTemp.empty() ? L"--" : g_wthTemp);
    DrawGlassCard(g, x2, y0,        cw, ch, L"体感温度", feels);
    DrawGlassCard(g, x1, y0+ch+gap, cw, ch, L"湿度",     g_wthHum.empty()   ? L"--" : g_wthHum);
    DrawGlassCard(g, x2, y0+ch+gap, cw, ch, L"风力",     g_wthWindLv.empty() ? L"--" : (g_wthWindLv + L"（" + g_wthWind + L"）"));
    DrawGlassCard(g, x1, y0+2*(ch+gap), cw, ch, L"降雨量", g_wthRain.empty() ? L"--" : g_wthRain);
    DrawGlassCard(g, x2, y0+2*(ch+gap), cw, ch, L"紫外线", g_wthUV.empty()   ? L"--" : g_wthUV);
    DrawGlassCard(g, x1, y0+3*(ch+gap), cw, ch, L"气压",   g_wthPres.empty()  ? L"--" : g_wthPres);
    DrawGlassCard(g, x2, y0+3*(ch+gap), cw, ch, L"月相",   g_wthMoon.empty()  ? L"--" : g_wthMoon);
    DrawGlassCard(g, x1, y0+4*(ch+gap), cw, ch, L"日出",   sunR.empty() ? L"--" : sunR);
    DrawGlassCard(g, x2, y0+4*(ch+gap), cw, ch, L"日落",   sunS.empty() ? L"--" : sunS);
    // 底部按钮
    GlassCtrl c; c.type=GC::BUTTON; c.pChecked=NULL;
    c.id=IDC_WTH_REFRESH; c.r={20,H-44,130,H-14}; c.text=L"刷新"; DrawGlassCtrl(g, c);
    c.id=IDC_WTH_CLOSE;   c.r={W-90,H-44,W-18,H-14}; c.text=L"关闭"; DrawGlassCtrl(g, c);
}
// 天气面板命中控件（固定 560 高：底部按钮在 y=H-44..H-14）
static const std::vector<GlassCtrl>& WeatherControls() {
    static std::vector<GlassCtrl> v;
    if (v.empty()) {
        v.push_back({GC::BUTTON, IDC_WTH_REFRESH, {20,516,130,546}, L"刷新", NULL});
        v.push_back({GC::BUTTON, IDC_WTH_CLOSE,   {310,516,380,546}, L"关闭", NULL});
    }
    return v;
}
static void RenderGlassSheet(HWND hwnd, const RECT* forceRect) {
    TracePhase(PH_SHEET_PAINT);
    SheetKind kind = GetSheetKind(hwnd);
    if (kind == SheetKind::NONE) return;
    RECT wr; GetWindowRect(hwnd, &wr);
    // 放大/还原专用：直接把「目标矩形」当窗口矩形来出图，交由末尾的 UpdateLayeredWindow
    // 一次性完成「挪位 + 改尺寸 + 换位图」。原来的做法是先 SetWindowPos 再重绘，
    // 中间会有一帧「窗口已跳到左上角、位图还是旧尺寸」，肉眼就是先扑左上角再变大。
    if (forceRect) wr = *forceRect;
    int w = wr.right - wr.left, h = wr.bottom - wr.top;
    Bitmap* bg = GetPanelBg(hwnd);
    if (!bg || bg->GetWidth() < w || bg->GetHeight() < h) {   // 没有/尺寸不够就按本窗口重捕获
        if (bg) FreePanelBg(hwnd);
        bg = CaptureBlur(wr.left, wr.top, w, h);
        if (bg) SetPanelBg(hwnd, bg);
    }
    Bitmap* bmp = NULL;
    if (bg && bg->GetWidth() >= w && bg->GetHeight() >= h) {
        bmp = bg->Clone(0, 0, w, h, PixelFormat32bppARGB);
    }
    if (!bmp) {   // 捕获失败兜底：浅色不透明底（旧版兜底是深灰 46,50,56，正是"面板发黑发灰"的观感来源）
        bmp = new Bitmap(w > 0 ? w : 1, h > 0 ? h : 1, PixelFormat32bppARGB);
        Graphics gg(bmp);
        SolidBrush db(Color(255, 250, 250, 252));
        gg.FillRectangle(&db, 0, 0, w, h);
    }
    if (!bmp) return;
    {
        Graphics g(bmp);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        const int R = 16;                                   // 面板统一圆角半径
        Gdiplus::GraphicsPath sheetPath;
        AddRoundRect(sheetPath, 0, 0, w, h, R);
        g.SetClip(&sheetPath);                              // 内容裁剪进圆角，避免文字/控件溢出四角
        // 四角清成透明：整矩形挖掉圆角区域 → 圆角外全部 alpha 0，形成圆角外观
        Gdiplus::GraphicsPath punch;
        punch.AddRectangle(Rect(0, 0, w, h));
        punch.AddPath(&sheetPath, FALSE);
        punch.SetFillMode(FillModeAlternate);
        SolidBrush clearBrush(Color(0, 0, 0, 0));
        g.FillPath(&clearBrush, &punch);
        // 亮白高光渐变（iOS 玻璃感）：上亮下稍淡，沿圆角填充
        // 底色已改为不透明，这里把白层调到 240→200，保证深色桌面下文字依然清晰（不再发灰）
        // 邮箱主窗/读信窗/「大橘的家」按用户要求改成完全不透底（alpha 255），
        // 其它面板仍保留原来的半透明玻璃观感。
        bool opaqueSheet = (kind == SheetKind::MAILLIST || kind == SheetKind::MAILVIEW || kind == SheetKind::HOME);
        LinearGradientBrush lg(Rect(0,0,w,h),
            Color(opaqueSheet ? 255 : 240, 255, 255, 255),
            Color(opaqueSheet ? 255 : 200, 250, 250, 252), LinearGradientModeVertical);
        g.FillPath(&lg, &sheetPath);
        // 四周柔和高光描边（沿圆角路径）
        Pen hp(Color(150,255,255,255), 1.5f);
        g.DrawPath(&hp, &sheetPath);

        const std::vector<GlassCtrl>* list = NULL;
        if (kind == SheetKind::HOME)  list = &HomeControls();
        else if (kind == SheetKind::ALARM) list = &AlarmControls();
        else if (kind == SheetKind::CALENDAR) list = &CalendarControls();
        else if (kind == SheetKind::NOTEBOOK) list = &NoteControls();
        else if (kind == SheetKind::STICKYHIST) list = &StickyHistoryControls();
        else if (kind == SheetKind::TODO) list = &TodoControls();
        else if (kind == SheetKind::ANNIVERSARY) list = &AnnivControls();
        else if (kind == SheetKind::CLIPBOARD) list = &ClipControls();
        else if (kind == SheetKind::MENU) list = &MenuControls();
        else if (kind == SheetKind::SKIN) list = &SkinControls();
        else if (kind == SheetKind::SKINNAME) list = &SkinNameControls();
        else if (kind == SheetKind::SKNMENU) list = &SkinMenuControls();
        else if (kind == SheetKind::VOL) list = &VolControls();
        else if (kind == SheetKind::VOICE) list = &VoiceControls();
        else if (kind == SheetKind::MAIL) list = &MailControls();
        else if (kind == SheetKind::QUICKNOTE) list = &QuickControls();
        else if (kind == SheetKind::MAILLIST) list = &MailListControls();
        else if (kind == SheetKind::MAILVIEW) list = &MailViewControls();
        else if (kind == SheetKind::AI) list = &AIControls();
        else if (kind == SheetKind::AIMODE) list = &AiModeControls();
        else if (kind == SheetKind::FOCUS) list = &FocusControls();
        else if (kind == SheetKind::TOMATO) list = &PomoControls();
        else if (kind == SheetKind::POCKET) list = &PocketControls();
        else if (kind == SheetKind::OVERVIEW) list = &OverviewControls();
        // 只有 HOME 大面板才缩放字号；其余面板 g_uiScale 复位为 1，排版与原版一致
        // 「大橘的家」大面板按尺寸整体缩字号；皮肤面板最大化时按 g_skinScale 放大一点点（按钮也跟着大一号）
        g_uiScale = (kind == SheetKind::HOME && g_homeMax) ? g_homeScale
                  : ((kind == SheetKind::SKIN && g_skinMax) ? g_skinScale : 1.0f);
        if (list) for (const auto& c : *list) {
            if (kind == SheetKind::NOTEBOOK && c.id == IDC_NOTE_TEXT) continue;
            if (kind == SheetKind::SKIN && c.id >= IDC_SKIN_ROW0 && c.id < IDC_SKIN_ROW0 + IDC_SKIN_ROWMAX) {
                int item = g_skinPage * SkinLayoutCalc().capacity + (c.id - IDC_SKIN_ROW0);
                GlassCtrl t = c; t.text = SkinRowText(item); DrawGlassCtrl(g, t);
                continue;
            }
            if (kind == SheetKind::VOL && c.id >= IDC_VOL_ROW0 && c.id <= IDC_VOL_ROW3) {
                GlassCtrl t = c; t.text = VolRowText(c.id - IDC_VOL_ROW0); DrawGlassCtrl(g, t);
                continue;
            }
            // 语音小窗的开关与音色行文字（逐条 continue，避免被空文字重画成白板）
            if (kind == SheetKind::VOICE && c.id == IDC_VOICE_TOGGLE) {
                GlassCtrl t = c; t.text = g_ttsOn ? L"人声播报：开（点一下关掉）" : L"人声播报：关（点一下打开）";
                DrawGlassCtrl(g, t); continue;
            }
            if (kind == SheetKind::VOICE && c.id >= IDC_VOICE_ROW0 && c.id <= IDC_VOICE_ROW4) {
                GlassCtrl t = c; t.text = VoiceRowText(c.id - IDC_VOICE_ROW0); DrawGlassCtrl(g, t);
                continue;
            }
            // 邮箱小窗的动态文字（输入框/开关/状态/摘要）
            if (kind == SheetKind::MAIL && (c.id == IDC_MAIL_ADDR || c.id == IDC_MAIL_PASS || c.id == IDC_MAIL_HOST
                                            || c.id == IDC_MAIL_PORT || c.id == IDC_MAIL_TOGGLE
                                            || c.id == IDC_MAIL_SMTP || c.id == IDC_MAIL_SMTP_PORT
                                            || c.id == IDC_MAIL_STATUS || c.id == IDC_MAIL_LAST
                                            || c.id == IDC_MAIL_ACCREST)) {
                GlassCtrl t = c; t.text = MailFieldText(c.id); DrawGlassCtrl(g, t);
                continue;
            }
            if (kind == SheetKind::SKINNAME && c.id == IDC_SKN_EDIT) {
                GlassCtrl t = c;
                t.text = g_sknText.empty() ? SkinNameDefault(g_sknDir) : g_sknText;
                DrawGlassCtrl(g, t); continue;
            }
            if (kind == SheetKind::QUICKNOTE && c.id == IDC_QUICK_TEXT) {
                GlassCtrl t = c; t.text = g_quickText.empty() ? L"（在这里打一句话，回车就存进便签）" : g_quickText;
                DrawGlassCtrl(g, t); continue;
            }
            if (kind == SheetKind::SKNMENU) {
                GlassCtrl t = c;
                if (c.type == GC::LABEL) t.text = SkinDisplayName(g_sknMenuDir);
                else if (c.id == IDC_SKNM_DEL) t.text = g_sknDelArm ? L"再按一次真的删除" : L"删除这套皮肤";
                DrawGlassCtrl(g, t); continue;
            }
            // 邮件列表行与状态、读信窗标题/发件人/正文
            if (kind == SheetKind::MAILLIST && c.id >= IDC_ML_ROW0 && c.id < IDC_ML_ROW0 + IDC_ML_ROWMAX2) {
                int ri = g_mlPage * (g_mlRows > 0 ? g_mlRows : IDC_ML_ROWMAX) + (c.id - IDC_ML_ROW0);
                if (ri >= MailVisibleCount() && ri > 0) continue;        // 没有邮件的那几行不画空格子
                GlassCtrl t = c; t.text = MailRowText(ri); DrawGlassCtrl(g, t); continue;
            }
            if (kind == SheetKind::MAILLIST && c.id == IDC_ML_TITLE) {
                GlassCtrl t = c; t.text = L"大橘邮箱 · 账户" + std::to_wstring(g_mailAcc + 1); DrawGlassCtrl(g, t); continue;
            }
            if (kind == SheetKind::MAILLIST && (c.id == IDC_MAILTAB_LIST || c.id == IDC_MAILTAB_SET)) {
                int ti = (c.id == IDC_MAILTAB_LIST) ? 0 : 1;
                std::wstring tx = ti == 0 ? L"邮箱" : L"设置";
                if (ti == g_mailTab) tx = L"● " + tx;
                GlassCtrl t = c; t.text = tx; DrawGlassCtrl(g, t); continue;
            }
            if (kind == SheetKind::MAILLIST && (c.id == IDC_MC_TO || c.id == IDC_MC_SUBJ || c.id == IDC_MC_BODY)) {
                GlassCtrl t = c;
                t.text = (c.id == IDC_MC_TO) ? (g_mcTo.empty() ? L"（填收件人）" : g_mcTo)
                       : (c.id == IDC_MC_SUBJ) ? (g_mcSubj.empty() ? L"（填主题）" : g_mcSubj)
                       : (g_mcBody.empty() ? L"（写正文，可换行）" : g_mcBody);
                DrawGlassCtrl(g, t); continue;
            }
            if (kind == SheetKind::MAILLIST && c.id == IDC_MC_STATUS) {
                GlassCtrl t = c;
                size_t fit = (size_t)((c.r.right - c.r.left) / 15);       // 状态行只有发送键右边那一条，估计放不下就先截（比按 7px 保守，宁可提前省略也不顶到窗口边）
                t.text = MailCut(g_mcStatus, fit > 4 ? fit : 4);
                DrawGlassCtrl(g, t); continue;
            }
            // 设置页复用邮箱面板那套动态文字（同一批 id，同一个落盘逻辑）
            if (kind == SheetKind::MAILLIST && (c.id == IDC_MAIL_ADDR || c.id == IDC_MAIL_PASS || c.id == IDC_MAIL_HOST
                                                || c.id == IDC_MAIL_PORT || c.id == IDC_MAIL_TOGGLE
                                                || c.id == IDC_MAIL_SMTP || c.id == IDC_MAIL_SMTP_PORT
                                                || c.id == IDC_MAIL_STATUS || c.id == IDC_MAIL_LAST)) {
                GlassCtrl t = c; t.text = MailFieldText(c.id); DrawGlassCtrl(g, t); continue;
            }
            if (kind == SheetKind::MAILLIST && (c.id == IDC_MAIL_ACCDEL || c.id == IDC_MAIL_ACCREST)) {
                GlassCtrl t = c; t.text = MailFieldText(c.id); DrawGlassCtrl(g, t); continue;   // b20：删除带备份、恢复带时间
            }
            if (kind == SheetKind::MAILLIST && c.id >= IDC_MAIL_ACC0 && c.id <= IDC_MAIL_ACC2) {
                GlassCtrl t = c; t.text = MailAccLabel(c.id - IDC_MAIL_ACC0); DrawGlassCtrl(g, t); continue;
            }
            if (kind == SheetKind::MAILLIST && c.id == IDC_MAIL_SPAM) {
                GlassCtrl t = c; t.text = MailSpamText(); DrawGlassCtrl(g, t); continue;
            }
            if (kind == SheetKind::MAILLIST && c.id == IDC_MAIL_SPAMAPI) {
                GlassCtrl t = c; t.text = MailSpamApiText(); DrawGlassCtrl(g, t); continue;
            }
            if (kind == SheetKind::MAILLIST && c.id == IDC_ML_SPAMSHOW) {
                GlassCtrl t = c; t.text = g_mailSpamHide ? L"显示广告" : L"隐藏广告";
                DrawGlassCtrl(g, t); continue;
            }
            if (kind == SheetKind::MAILLIST && c.id == IDC_ML_STATUS) {
                GlassCtrl t = c; t.text = g_mailListMsg; DrawGlassCtrl(g, t); continue;
            }
            // 邮箱面板的账户条与广告拦截开关
            if (kind == SheetKind::MAIL && c.id >= IDC_MAIL_ACC0 && c.id <= IDC_MAIL_ACC2) {
                GlassCtrl t = c; t.text = MailAccLabel(c.id - IDC_MAIL_ACC0); DrawGlassCtrl(g, t); continue;
            }
            if (kind == SheetKind::MAIL && c.id == IDC_MAIL_SPAM) {
                GlassCtrl t = c; t.text = MailSpamText(); DrawGlassCtrl(g, t); continue;
            }
            if (kind == SheetKind::MAIL && c.id == IDC_MAIL_SPAMAPI) {
                GlassCtrl t = c; t.text = MailSpamApiText(); DrawGlassCtrl(g, t); continue;
            }
            if (kind == SheetKind::MAILVIEW && c.id == IDC_MV_TITLE) {
                GlassCtrl t = c; t.text = MailViewTitleText(); DrawGlassCtrl(g, t); continue;
            }
            if (kind == SheetKind::MAILVIEW && c.id == IDC_MV_HEAD) {
                GlassCtrl t = c; t.text = MailViewHeadText(); DrawGlassCtrl(g, t); continue;
            }
            if (kind == SheetKind::MAILVIEW && c.id == IDC_MV_TEXT) {
                GlassCtrl t = c; t.text = MailViewBodyText(); DrawGlassCtrl(g, t); continue;
            }
            if (kind == SheetKind::MAILVIEW && c.id == IDC_MV_TRANS) {
                GlassCtrl t = c; t.text = MailTransBtnText(); DrawGlassCtrl(g, t); continue;
            }
            if (kind == SheetKind::MAILLIST && (c.id == IDC_ML_PREV || c.id == IDC_ML_NEXT)) {
                GlassCtrl t = c; t.text = MailPageBtnText(c.id == IDC_ML_PREV); DrawGlassCtrl(g, t); continue;
            }
            if (kind == SheetKind::MAILVIEW && c.id >= IDC_MV_LINK0 && c.id <= IDC_MV_LINK2) {
                std::wstring lb = MailLinkLabel(c.id - IDC_MV_LINK0);
                if (lb.empty()) continue;                     // 这封没那么多网址：不画空按钮
                GlassCtrl t = c; t.text = lb; DrawGlassCtrl(g, t); continue;
            }
            if (kind == SheetKind::MENU && c.id == IDM_MAIL) {
                GlassCtrl t = c; t.text = L"大橘邮箱（看信 · 写信 · 设置）"; DrawGlassCtrl(g, t); continue;
            }
            if (kind == SheetKind::HOME && c.id == IDM_WEBMODE) { GlassCtrl t = c; t.text = WebModeText(); DrawGlassCtrl(g, t); continue; }
            // 菜单里“文字动态”的几格必须就地 continue。
            // 原来这里写成独立 if + 另一条 if/else 链，第一遍画上文字后，第二遍又用空文字重画，
            // 结果「停止走动 / 好感度 / 专注档位 / 番茄钟」全部显示成空白按钮。
            if (kind == SheetKind::MENU && c.id == IDM_TOGGLE_WALK) { GlassCtrl t = c; t.text = g_userStopped ? L"开始走动" : L"停止走动"; DrawGlassCtrl(g, t); continue; }
            if (kind == SheetKind::MENU && c.id == IDM_FOCUS) { GlassCtrl t = c; t.text = FocusModeText(); DrawGlassCtrl(g, t); continue; }
            if (kind == SheetKind::MENU && c.id == IDM_AFFECTION) { GlassCtrl t = c; t.text = AffectionText(); DrawGlassCtrl(g, t); continue; }
            if (kind == SheetKind::MENU && c.id == IDM_TOMATO) { GlassCtrl t = c; t.text = TomatoText(); DrawGlassCtrl(g, t); continue; }
            if (kind == SheetKind::MENU && c.id == IDM_VOLUME) { GlassCtrl t = c; t.text = std::wstring(L"音量：") + VolLevelName(g_volLevel); DrawGlassCtrl(g, t); continue; }
            if (kind == SheetKind::MENU && c.id == IDM_VOICE) { GlassCtrl t = c; t.text = g_ttsOn ? L"人声播报：开（点开换音色）" : L"人声播报：关"; DrawGlassCtrl(g, t); continue; }
            if (kind == SheetKind::MENU && c.id == IDM_SILENT) { GlassCtrl t = c; t.text = IsSilent() ? L"静音：已开（全无声）" : L"静音：关"; DrawGlassCtrl(g, t); continue; }
            if (kind == SheetKind::MENU && c.id == IDM_SKIN) { GlassCtrl t = c; t.text = g_skinName.empty() ? L"大橘皮肤（原皮）" : L"皮肤：" + SkinDisplayName(g_skinName); DrawGlassCtrl(g, t); continue; }
            if (kind == SheetKind::MENU && c.id == IDC_MENU_CLOSE) { DrawMenuClose(g, c.r); continue; }
            DrawGlassCtrl(g, c);
            // 键盘焦点框（大面板专用）
            if (kind == SheetKind::HOME && g_kbdId && c.id == g_kbdId && KbdFocusable(c)) {
                GraphicsPath fp;
                AddRoundedRect(fp, (float)c.r.left - 4, (float)c.r.top - 3,
                               (float)(c.r.right - c.r.left) + 8, (float)(c.r.bottom - c.r.top) + 6, 5.0f);
                Pen fpen(Color(255, 235, 120, 60), 2.0f);
                g.DrawPath(&fpen, &fp);
            }
        }
        if (kind == SheetKind::CALENDAR) DrawCalendarGrid(g);
        if (kind == SheetKind::NOTEBOOK) DrawNoteText(g);
        if (kind == SheetKind::STICKYHIST) DrawStickyHistory(g, w, h);
        if (kind == SheetKind::CLIPBOARD) DrawClipThumbs(g, w, h);   // 图片页行尾缩略图
        if (kind == SheetKind::RESOURCE) DrawResourceSheet(g, w, h);
        if (kind == SheetKind::WEATHER) DrawWeatherSheet(g, w, h);
        if (kind == SheetKind::AI) DrawAISheet(g, w, h);
        if (kind == SheetKind::SKIN) DrawSkinSheet(g, w, h);   // 磁贴视图的缩略图方块
    }
    HBITMAP hbmp = NULL;
    bmp->GetHBITMAP(Color(0,0,0,0), &hbmp);
    HDC mdc = CreateCompatibleDC(NULL);
    HBITMAP old = (HBITMAP)SelectObject(mdc, hbmp);
    SIZE sz = { w, h };
    POINT spt = { 0, 0 }, dpt = { wr.left, wr.top };
    BLENDFUNCTION bf;
    bf.BlendOp = AC_SRC_OVER; bf.BlendFlags = 0; bf.SourceConstantAlpha = 255; bf.AlphaFormat = AC_SRC_ALPHA;
    UpdateLayeredWindow(hwnd, mdc, &dpt, &sz, mdc, &spt, 0, &bf, ULW_ALPHA);
    SelectObject(mdc, old);
    DeleteDC(mdc);
    DeleteObject(hbmp);
    delete bmp;
}

// 命中控件：返回命中的 id，找不到返回 0
static int HitGlass(HWND hwnd, POINT pt) {
    SheetKind kind = GetSheetKind(hwnd);
    const std::vector<GlassCtrl>* list = NULL;
    if (kind == SheetKind::HOME)  list = &HomeControls();
    else if (kind == SheetKind::ALARM) list = &AlarmControls();
    else if (kind == SheetKind::CALENDAR) list = &CalendarControls();
    else if (kind == SheetKind::NOTEBOOK) list = &NoteControls();
    else if (kind == SheetKind::STICKYHIST) list = &StickyHistoryControls();
    else if (kind == SheetKind::TODO) list = &TodoControls();
    else if (kind == SheetKind::ANNIVERSARY) list = &AnnivControls();
    else if (kind == SheetKind::CLIPBOARD) list = &ClipControls();
    else if (kind == SheetKind::MENU) list = &MenuControls();
    else if (kind == SheetKind::SKIN) list = &SkinControls();
    else if (kind == SheetKind::SKINNAME) list = &SkinNameControls();
    else if (kind == SheetKind::SKNMENU) list = &SkinMenuControls();
    else if (kind == SheetKind::VOL) list = &VolControls();
    else if (kind == SheetKind::VOICE) list = &VoiceControls();
    else if (kind == SheetKind::MAIL) list = &MailControls();
    else if (kind == SheetKind::QUICKNOTE) list = &QuickControls();
    else if (kind == SheetKind::MAILLIST) list = &MailListControls();
    else if (kind == SheetKind::MAILVIEW) list = &MailViewControls();
    else if (kind == SheetKind::BROWSER) {
        RECT wr2; GetClientRect(hwnd, &wr2);
        int W = wr2.right - wr2.left;
        g_tabBarW = W;   // 标签自适应宽度：命中与渲染必须同一宽度
        // 右上角自绘三钮（无系统标题栏，所以自己判）
        {
            RECT brClose = BrWinBtnRect(W, 0);
            RECT brMax   = BrWinBtnRect(W, 1);
            RECT brMin   = BrWinBtnRect(W, 2);
            if (PtInRect(&brClose, pt)) return IDC_BR_CLOSE;
            if (PtInRect(&brMax, pt)) return IDC_BR_MAX;
            if (PtInRect(&brMin, pt)) return IDC_BR_MIN;
        }
        static const int brIds[5] = { IDC_BR_TAB, IDC_BR_FAV, IDC_BR_DL, IDC_BR_WS, IDC_BR_SET };
        for (int i = 0; i < 5; ++i) {   // 所有情景都保留这排功能钮的命中（换皮不能丢入口）
            RECT tb = BrToolBtn(W, i);
            if (PtInRect(&tb, pt)) return brIds[i];
        }
        // 最右「…」：Edge 式溢出面板
        { RECT mb = BrMoreBtn(W); if (PtInRect(&mb, pt)) return IDC_BR_MORE; }
        // 右半搜索框空白处（放大镜左侧留白）：点一下就聚焦搜索框
        {
            RECT sr = BrSearchRect(W);
            if (PtInRect(&sr, pt)) return IDC_BR_SEARCH;
            RECT ur = BrUrlRect(W);
            if (PtInRect(&ur, pt)) return IDC_BR_SEARCHFOCUSURL;
        }
        // 网址框左侧的收藏夹星标钮（所有情景都保留）
        {
            RECT star = BrStarRect(W);
            if (PtInRect(&star, pt)) return IDC_BR_STAR;
        }
        // 地址栏左侧四个导航钮：后退 / 前进 / 回新建标签页 / 刷新
        static const int navIds[4] = { IDC_BR_BACK, IDC_BR_FWD, IDC_BR_HOME, IDC_BR_RELOAD };
        for (int i = 0; i < 4; ++i) {
            RECT nb = BrNavBtnRect(W, i);
            if (PtInRect(&nb, pt)) return navIds[i];
        }
        return 0;                              // 其余区域的鼠标交给 WebView 子窗口
    }
    else if (kind == SheetKind::RESOURCE) {
        RECT wr; GetClientRect(hwnd, &wr);
        int W = wr.right - wr.left, H = wr.bottom - wr.top;
        RECT br = { W-90, H-48, W-18, H-18 };   // 与 DrawResourceSheet 一致的关闭按钮位置
        if (PtInRect(&br, pt)) return IDC_RES_CLOSE;
        return 0;
    }
    else if (kind == SheetKind::WEATHER) { list = &WeatherControls(); }
    else if (kind == SheetKind::AI) list = &AIControls();
    else if (kind == SheetKind::AIMODE) list = &AiModeControls();
    else if (kind == SheetKind::FOCUS) list = &FocusControls();
    else if (kind == SheetKind::TOMATO) list = &PomoControls();
    else if (kind == SheetKind::OVERVIEW) list = &OverviewControls();
    if (!list) return 0;
    for (const auto& c : *list) {
        if (PtInRect(&c.r, pt) && (c.type==GC::RADIO||c.type==GC::CHECK||c.type==GC::BUTTON||c.type==GC::EDIT)) return c.id;
    }
    return 0;
}

// 皮肤相关面板（皮肤本体 / 右键小菜单 / 改名窗）的命中换算。
// 实测结论：125% 缩放下弹出面板实际是设计尺寸的 1.25 倍（设计 260x170 实际 325x212），
// 系统送来的鼠标坐标同样是放大后的客户区坐标，而控件矩形是按设计尺寸排的。
// 于是「点删除(视觉 y 约 122)」按原样去比会落到下方的「取消(120-148)」上，点重命名又落到删除上。
// 之前那种「先按原样试、不中再 /k、再 *k」的猜法，只要第一档不中就永远串到邻居按钮上——
// 用户看到的「点不同选项都乱套」就是这么来的。这里改成按窗口自报的客户区尺寸算一次确定比例，不猜。
static int SkinPopupHit(HWND hwnd, const std::vector<GlassCtrl>& list, POINT pt, int layoutW, int layoutH) {
    auto match = [&](POINT p) -> int {
        for (const auto& c : list)
            if (PtInRect(&c.r, p) && (c.type == GC::BUTTON || c.type == GC::EDIT)) return c.id;
        return 0;
    };
    RECT cr; GetClientRect(hwnd, &cr);
    int cw = cr.right, ch = cr.bottom;
    int hit = 0;
    // 1) 客户区实测尺寸 != 布局尺寸：按比例一次换算（客户区是 325x212、布局 260x170 时比例正好 0.8）
    if (layoutW > 0 && layoutH > 0 && cw > 0 && ch > 0 && (cw != layoutW || ch != layoutH))
        hit = match(POINT{ (LONG)((long long)pt.x * layoutW / cw), (LONG)((long long)pt.y * layoutH / ch) });
    // 2) 客户区就是布局尺寸：坐标本来就对，直接比
    if (!hit) hit = match(pt);
    // 3) 兜底：坐标明显超出布局范围（客户区报的是设计尺寸、消息坐标却被整倍放大）
    if (!hit && layoutW > 0 && layoutH > 0 && (pt.x >= layoutW || pt.y >= layoutH)) {
        double k = (double)GetDpiForWindow(hwnd) / 96.0;
        if (k > 1.01) hit = match(POINT{ (LONG)(pt.x / k), (LONG)(pt.y / k) });
    }
    {   // 实测留痕：出问题能直接看出是客户区不等于布局尺寸，还是坐标本来就对不上
        FILE* f = NULL;
        if (_wfopen_s(&f, L"C:\\DesktopPet\\dbg_hit.txt", L"a") == 0 && f) {
            fprintf(f, "lay=%dx%d cli=%dx%d raw=%ld,%ld hit=%d\n", layoutW, layoutH, cw, ch, (long)pt.x, (long)pt.y, hit);
            fclose(f);
        }
    }
    return hit;
}
// 面板窗口统一按「设计物理尺寸」下发并居中。
// 实测结论（两次对照：PowerShell 侧 SetWindowPos 与进程内 SetWindowPos 落点不同）：
//   本进程是 per-monitor aware，进程内 SetWindowPos 收到的是物理像素、1:1 落地；
//   而 CreateWindowExW 建出来的 WS_POPUP 面板却是 1.25 倍（设计 460×496 实际 575×620），
//   内容按设计像素绘制，于是屏幕右侧与底部露出一大块玻璃空白——右键菜单那块空白就是这个。
//   所以面板建窗后必须用 SetWindowPos 再摆一次到设计物理尺寸；居中按物理工作区算。
static void WorkAreaPhysical(RECT& out) {
    // 实测：本进程（per-monitor aware）里 SPI_GETWORKAREA 直接返回物理像素（1920×1080），
    // 不要再按 DPI 折算，否则会把 1920 又乘成 2400，窗口被推到屏幕右外侧。
    SystemParametersInfo(SPI_GETWORKAREA, 0, &out, 0);
    if (out.right <= out.left || out.bottom <= out.top) { out.left = 0; out.top = 0; out.right = 1920; out.bottom = 1080; }
}

static void SheetFitDesign(HWND h, int W, int H, UINT extraFlags) {
    if (!h || !IsWindow(h)) return;
    RECT wa; WorkAreaPhysical(wa);
    int waW = wa.right - wa.left, waH = wa.bottom - wa.top;
    int lx = wa.left + (waW - W) / 2;
    int ly = wa.top + (waH - H) / 2;
    SetWindowPos(h, NULL, lx, ly, W, H, SWP_NOZORDER | SWP_NOACTIVATE | extraFlags);
}

// 面板创建通用入口
static HWND CreateGlassSheet(LPCWSTR title, int W, int H, SheetKind kind, HWND avoid = NULL) {
    RECT wa; SystemParametersInfo(SPI_GETWORKAREA, 0, &wa, 0);
    int cx = wa.left + (wa.right - wa.left - W) / 2;
    int cy = wa.top + (wa.bottom - wa.top - H) / 2;
    // 去掉 WS_EX_APPWINDOW。它和 WS_EX_TOOLWINDOW 并存时任务栏优先按 APPWINDOW 处理，
    // 于是每开一次面板，任务栏就多一个「小房子」按钮，右键还显示 Daju.exe。
    HWND wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        L"DajuSheetWnd", title, WS_POPUP, cx, cy, W, H, NULL, NULL, g_hInst, NULL);
    if (!wnd) return NULL;
    // 按设计物理尺寸把窗口摆在物理 W×H（内部折算成逻辑值再下发）。
    // 原先传设计值会让窗口落地成 1.25 倍，内容只占左上角，屏幕右/下露出空白。
    SheetFitDesign(wnd, W, H, 0);
    SetSheetKind(wnd, kind);
    // 可选：给一块「别压住它」的窗口（皮肤面板传桌宠本体）。面板默认居中，常常正好盖在猫身上，
    // 用户换皮肤时看不到本体变化。这里在窗口还没显示、背景还没抓之前先挪到旁边，
    // 背景抓的是挪完之后的位置，所以毛玻璃底图不会错位。
    if (avoid && IsWindow(avoid)) {
        RECT pr, wr, wkr;
        GetWindowRect(wnd, &pr); GetWindowRect(avoid, &wr); SystemParametersInfo(SPI_GETWORKAREA, 0, &wkr, 0);
        int pw = pr.right - pr.left, ph = pr.bottom - pr.top, gap = 10;
        bool hit = !(pr.right + gap < wr.left || wr.right + gap < pr.left ||
                     pr.bottom + gap < wr.top || wr.bottom + gap < pr.top);
        if (hit) {
            int nl = pr.left, nt = pr.top; bool done = false;
            if (wr.right + gap + pw <= wkr.right)      { nl = wr.right + gap;                       done = true; }
            else if (wr.left - gap - pw >= wkr.left)   { nl = wr.left - gap - pw;                   done = true; }
            else if (wr.top - gap - ph >= wkr.top)     { nt = wr.top - gap - ph;                    done = true; }
            else if (wr.bottom + gap + ph <= wkr.bottom){ nt = wr.bottom + gap;                     done = true; }
            if (!done) { nl = wkr.left + 12; nt = wkr.top + 12; }     // 实在没地方：靠左上角，猫至少看得见
            if (nl + pw > wkr.right)  nl = wkr.right - pw - 4;
            if (nt + ph > wkr.bottom) nt = wkr.bottom - ph - 4;
            if (nl < wkr.left) nl = wkr.left;
            if (nt < wkr.top)  nt = wkr.top;
            SetWindowPos(wnd, NULL, nl, nt, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }
    g_hoverId = 0;        // 悬停 id 是全局的：上个面板的 id 会被新面板误当成自己的控件而高亮错行
    // 先隐藏桌宠本体，等桌面重绘后再抓背景。否则桌宠（以及其它置顶小组件）会被捕进面板背景，
    // 在“大橘的家”这种大面板上会看到明显的半透明“鬼影”。
    if (g_hwnd) ShowWindow(g_hwnd, SW_HIDE);
    Sleep(80);
    RECT wr; GetWindowRect(wnd, &wr);
    int bw = wr.right - wr.left, bh = wr.bottom - wr.top;
    // 捕获一次干净的桌面背景（此时面板尚未显示，不会把面板自身捕进去），按窗口句柄各自持有
    SetPanelBg(wnd, CaptureBlur(wr.left, wr.top, bw, bh));
    RenderGlassSheet(wnd);                     // 先渲染（用静态背景）再显示
    ShowWindow(wnd, SW_SHOW);
    // 面板之间互不遮挡：强制提到最顶层，避免被便签/天气条这类同样置顶的窗口压住
    SetWindowPos(wnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetForegroundWindow(wnd); SetActiveWindow(wnd); SetFocus(wnd);   // 激活并聚焦，保证键盘输入生效
    return wnd;
}

static void CreateCalendarSheet() {
    if (g_calWnd) { SetForegroundWindow(g_calWnd); return; }
    SYSTEMTIME st; GetLocalTime(&st);
    g_calYear = st.wYear; g_calMonth = st.wMonth;
    if (g_calYear < 1999) g_calYear = 1999;
    if (g_calYear > 2030) g_calYear = 2030;
    // 高度 470→488。底栏「纪念日/关闭」矩形下沿 462 离面板边只有 8px，圆角描边易被裁。
    g_calWnd = CreateGlassSheet(L"日历", 400, 488, SheetKind::CALENDAR);
}

static void CreateNotebookSheet() {
    if (g_noteWnd) { SetForegroundWindow(g_noteWnd); return; }
    LoadNotebook();
    g_noteFocus = true;                        // 打开即聚焦文本区，可直接打字
    g_noteWnd = CreateGlassSheet(L"大橘笔记本", 420, 440, SheetKind::NOTEBOOK);
}

// 便签历史面板：大橘菜单 → 便签 → 查看每次记录
static void CreateStickyHistorySheet() {
    if (g_stickyHistWnd) { SetForegroundWindow(g_stickyHistWnd); return; }
    g_stickyHistWnd = CreateGlassSheet(L"大橘便签历史", 400, 460, SheetKind::STICKYHIST);
}

// 右键一级菜单：在鼠标位置弹出毛玻璃面板
// ---------- 系统托盘（常驻图标 + 右键弹菜单 + 彻底退出）----------
static NOTIFYICONDATAW g_nid = {};

// 时机事件与通知结果统一记一行到 data\event.log。
// 休眠/唤醒、锁屏/解锁、托盘通知这类"看不见"的能力，只能靠日志验收。
// 这里有两个历史坑，一起修掉：
//  1) 原来是「整文件读出来 + 拼一行 + 整文件写回」。event.log 到 64KB 时，每写一行都要
//     读 64KB、写 64KB，而 LogEvent 在更新线程、邮件线程里也会被调用（一秒十几条时磁盘
//     直接被打满）。现在小于上限只做追加，超限才读-裁-写一次。
//  2) 读改写没有任何锁。两条线程同时进来，后写的把先写的整段覆盖掉——日志丢行，正好丢掉
//     排查崩溃最需要的那几行。加一把进程内 SRWLOCK。
static void AppendUtf8Line(const std::wstring& path, const std::wstring& s) {
    std::string u = WideToUtf8(s);
    if (u.empty()) return;
    HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD wr = 0;
    WriteFile(h, u.data(), (DWORD)u.size(), &wr, NULL);
    CloseHandle(h);
}
static void LogEvent(const std::wstring& what) {
    static SRWLOCK s_logLock = SRWLOCK_INIT;
    AcquireSRWLockExclusive(&s_logLock);
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t line[256];
    std::wstring body = what.size() > 200 ? what.substr(0, 200) : what;
    swprintf(line, 256, L"%04d-%02d-%02d %02d:%02d:%02d  %ls\n",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, body.c_str());
    std::wstring path = DP(L"event.log");
    WIN32_FILE_ATTRIBUTE_DATA fad = {};
    bool tooBig = GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad) &&
                  fad.nFileSizeHigh == 0 && fad.nFileSizeLow > 64 * 1024;
    if (tooBig) {
        std::wstring cur = ReadUtf8File(path);
        // 从 32KB 处往后找第一个换行再裁，避免把半行（甚至半条时间戳）留在文件头
        size_t cut = cur.size() > 32 * 1024 ? cur.size() - 32 * 1024 : 0;
        size_t nl = cur.find(L'\n', cut);
        if (nl != std::wstring::npos) cur = cur.substr(nl + 1);
        WriteUtf8File(path, cur + line);
    } else {
        AppendUtf8Line(path, line);
    }
    ReleaseSRWLockExclusive(&s_logLock);
}
// 托盘图标固定 GUID。崩溃/强杀时来不及 NIM_DELETE，换窗口句柄再挂会多出一个；
// 用固定 GUID 后 Windows 只维护同一条目，重启多少次都只有一个。
static const GUID kTrayGuid = { 0x7C3A91D2, 0x4B18, 0x4F6A, { 0x8E, 0x2D, 0x51, 0xC4, 0x9A, 0x06, 0x7B, 0x33 } };
static bool g_trayAdded = false;
static bool g_trayUseGuid = true;    // 带 GUID 加不上时退回普通注册，这里记住当前用的是哪种
static UINT g_wmTaskbarCreated = 0;
// 修：这里原来是写死的 1，和动画定时器 TIMER_ID(1) 撞了同一个 ID。
// 后果：托盘图标添加失败时 SetTimer(hwnd,1,8000) 把 30ms 动画定时器顶成 8 秒一次，
// 加成功后再 KillTimer(hwnd,1) 直接把动画定时器整个杀掉 —— 桌宠能拖动但完全不动。
// 现在改用独立的 TIMER_TRAY，只影响自己的重试节奏。
static UINT_PTR kTrayRetryId = TIMER_TRAY;
static void TrayRemove() {
    if (g_trayAdded) { Shell_NotifyIconW(NIM_DELETE, &g_nid); g_trayAdded = false; }
}

// ---------- 热键统一入口 ----------
// 原来只有 Ctrl+Alt+D（菜单）与 Ctrl+Alt+Space（停/走）。图④指出记一句话要走
// "热键→找菜单→点便签→输入"四步，所以补两条直达：N 开便签编辑、T 开待办输入。
// 注册/注销集中在这里，切换「全局热键」开关和启动时走同一份清单，不会漏。
static void RegisterDajuHotkeys(HWND h) {
    if (!h) return;
    if (!RegisterHotKey(h, 1, MOD_CONTROL | MOD_ALT, L'D'))
        MessageBoxW(h, L"Ctrl+Alt+D 已被其他程序占用，请释放冲突后重试。", L"大橘", MB_OK | MB_ICONINFORMATION);
    RegisterHotKey(h, 2, MOD_CONTROL | MOD_ALT, VK_SPACE);
    RegisterHotKey(h, 3, MOD_CONTROL | MOD_ALT, L'N');   // 直达便签
    RegisterHotKey(h, 4, MOD_CONTROL | MOD_ALT, L'T');   // 直达待办
    RegisterHotKey(h, 5, MOD_CONTROL | MOD_ALT, L'Q');   // Ctrl+Alt+Q 一句话速记
}
static void UnregisterDajuHotkeys(HWND h) {
    if (!h) return;
    for (int i = 1; i <= 5; i++) UnregisterHotKey(h, i);
}

static void TrayFill(HWND hwnd, bool useGuid) {
    ZeroMemory(&g_nid, sizeof(g_nid));
    g_nid.cbSize = sizeof(NOTIFYICONDATAW);
    g_nid.hWnd = hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | (useGuid ? NIF_GUID : 0);
    if (useGuid) g_nid.guidItem = kTrayGuid;
    g_nid.uCallbackMessage = WM_APP_TRAY;
    HINSTANCE hi = g_hInst ? g_hInst : GetModuleHandleW(NULL);
    g_nid.hIcon = LoadIconW(hi, MAKEINTRESOURCE(IDI_APPICON));
    if (!g_nid.hIcon) g_nid.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    lstrcpynW(g_nid.szTip, L"大橘桌面宠物 · 右键打开菜单", 128);
}

// 托盘图标消失（托盘里看不到大橘）的根因是“一次加不上就再也不试”。
// 固定 GUID 是 build19 解决“崩溃后图标越积越多”的手段，但代价是：进程被强杀/崩溃后，
// Shell 里会留下同 GUID 的旧条目，下一次 NIM_ADD 直接返回 FALSE，图标就彻底不出现
// （桌宠本体、右键菜单、热键都正常，只是托盘少了那一个，很像“图标丢了”）。
// 现在按四步走：带 GUID 加 → 加不上先删旧条目再试 → 仍不行退回不带 GUID 的普通注册 → 还不行挂重试定时器。
static void TrayAdd(HWND hwnd) {
    if (g_trayAdded) return;
    g_trayUseGuid = true;
    TrayFill(hwnd, true);
    if (Shell_NotifyIconW(NIM_ADD, &g_nid)) { g_trayAdded = true; KillTimer(hwnd, kTrayRetryId); BootMark(L"tray_ok_guid"); return; }
    BootMark(L"tray_fail_guid");

    Shell_NotifyIconW(NIM_DELETE, &g_nid);       // 清掉同 GUID 的陈旧条目（可能属于已死进程的旧窗口）
    Sleep(150);
    if (Shell_NotifyIconW(NIM_ADD, &g_nid)) { g_trayAdded = true; KillTimer(hwnd, kTrayRetryId); BootMark(L"tray_ok_afterdel"); return; }

    g_trayUseGuid = false;                       // 退回普通注册：先保证图标看得见，重复条目问题次之
    TrayFill(hwnd, false);
    if (Shell_NotifyIconW(NIM_ADD, &g_nid)) { g_trayAdded = true; KillTimer(hwnd, kTrayRetryId); BootMark(L"tray_ok_plain"); return; }
    BootMark(L"tray_all_fail");

    SetTimer(hwnd, kTrayRetryId, 8000, NULL);    // 都失败：交给定时器，8 秒后再试
}

// 系统级通知兜底。自绘气泡在桌宠不可见时（专注收缩、被遮挡、被隐藏）用户看不见，
// 所以关键提醒（闹钟/待办/久坐/喝水/番茄结束/今日小结）再弹一条托盘气泡。
// 用 GUID 注册过托盘图标时必须带 NIF_GUID 一起定位，否则 NIM_MODIFY 找不到那条图标。
static void BalloonNotify(const std::wstring& title, const std::wstring& text) {
    if (!g_trayAdded) { LogEvent(std::wstring(L"notify skip · 托盘未就绪 · ") + title); return; }
    NOTIFYICONDATAW n = g_nid;
    wcsncpy_s(n.szInfoTitle, 64, title.c_str(), _TRUNCATE);
    wcsncpy_s(n.szInfo, 256, text.c_str(), _TRUNCATE);
    n.uTimeout = 10000;
    // 用户反馈通知左侧还是系统的「i」图标，不是大橘。
    // NIIF_NONE 就是让系统画那个 i；要换成大橘只能 NIIF_USER + hBalloonIcon。
    // 历史踩过：直接用 NIIF_USER 会让 NIM_MODIFY 返回失败（整条提醒丢失，比图标难看严重得多）。
    // 所以这里两段式：先试「大橘图标」，失败立刻退回 NIIF_NONE 再发一次，保证提醒必达。
    HICON hCat = LoadIconW(g_hInst, MAKEINTRESOURCE(IDI_APPICON));
    bool done = false;
    // 试 1：不带 NIF_GUID 的 NIIF_USER（GUID 模式下 hBalloonIcon 会被系统忽略/拒收，实测过）
    if (hCat) {
        for (int variant = 1; variant <= 2 && !done; variant++) {
            n.uFlags = NIF_INFO | NIF_ICON | ((variant == 2 && g_trayUseGuid) ? NIF_GUID : 0);
            n.dwInfoFlags = NIIF_USER;
            n.hBalloonIcon = hCat;
            if (Shell_NotifyIconW(NIM_MODIFY, &n)) {
                done = true;
                LogEvent(std::wstring(L"notify ok(cat") + (variant == 2 ? L",guid" : L"") + L") · " + title);
            }
        }
    }
    if (!done) {
        n.uFlags = NIF_INFO | (g_trayUseGuid ? NIF_GUID : 0);
        n.dwInfoFlags = NIIF_NONE;
        n.hBalloonIcon = NULL;
        BOOL ok = Shell_NotifyIconW(NIM_MODIFY, &n);
        LogEvent(std::wstring(L"notify ") + (ok ? L"ok" : L"fail") + L" · " + title);
    }
}

// 退出流程：先摘托盘图标，再关掉所有副窗口，最后关主窗口触发 PostQuitMessage。
static BOOL CALLBACK QuitKillOtherProc(HWND w, LPARAM) {
    if (w == g_hwnd) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid == GetCurrentProcessId()) DestroyWindow(w);     // 菜单面板/便签/天气条/待办浮窗/笔记本一并关掉
    return TRUE;
}

static void QuitDajuFully() {
    TrayRemove();                                            // 摘图标，避免任务栏留"幽灵图标"到鼠标划过
    SetHomeMaxOn(g_homeMax);                                 // 退出时把“大橘的家”大小态再落一次盘
    if (g_hwnd) SavePetPos((int)g_x, (int)g_y);
    EnumWindows(QuitKillOtherProc, 0);
    if (g_hwnd) PostMessageW(g_hwnd, WM_CLOSE, 0, 0);         // 主窗口 WM_CLOSE → DestroyWindow → PostQuitMessage
}

// 皮肤面板开着时把本体放回桌面并提到最上层：面板自己也是 HWND_TOPMOST，
// 本体不提一次就会被盖住，用户点磁贴看不到任何变化（这正是「点了没反应」的来源）。
static void SkinShowPetOverPanel() {
    if (!g_hwnd || g_focusActive) return;                 // 专注收缩态本来就不显示本体
    if (!IsWindowVisible(g_hwnd)) ShowWindow(g_hwnd, SW_SHOW);
    SetWindowPos(g_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    Redraw(g_hwnd);
}

// 皮肤右键小菜单：列出「重命名 / 删除」，删除要按两次确认（一次误按不至于把皮肤弄没）
static void CreateSkinMenuSheet(const std::wstring& dir, POINT screenPt) {
    if (dir.empty()) return;
    if (g_sknMenuWnd) { DestroyWindow(g_sknMenuWnd); g_sknMenuWnd = NULL; }
    g_sknMenuDir = dir;
    g_sknDelArm = false;
    g_sknMenuWnd = CreateGlassSheet(L"皮肤操作", 260, 170, SheetKind::SKNMENU, g_skinWnd);
    if (!g_sknMenuWnd) return;
    // 贴着右键点弹出，别压在鼠标底下；超出工作区就往回挪
    RECT wa; WorkAreaPhysical(wa);
    RECT wr; GetWindowRect(g_sknMenuWnd, &wr);
    int w = wr.right - wr.left, h = wr.bottom - wr.top;
    int x = screenPt.x + 6, y = screenPt.y + 6;
    if (x + w > wa.right)  x = screenPt.x - w - 6;
    if (y + h > wa.bottom) y = screenPt.y - h - 6;
    if (x < wa.left) x = wa.left;
    if (y < wa.top)  y = wa.top;
    SetWindowPos(g_sknMenuWnd, HWND_TOPMOST, x, y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
    SetForegroundWindow(g_sknMenuWnd);
}

// 皮肤改名小窗：打开时把文件设定名填进输入格；留空点确定 = 恢复文件设定名
static void CreateSkinNameSheet(const std::wstring& dir) {
    if (dir.empty()) return;
    if (g_sknWnd) { DestroyWindow(g_sknWnd); g_sknWnd = NULL; }
    g_sknDir = dir;
    g_sknText = SkinNameDefault(dir);   // 预填文件里设定的名字，用户直接改就行
    g_sknDirty = false;
    g_sknWnd = CreateGlassSheet(L"皮肤改名", 320, 150, SheetKind::SKINNAME, g_skinWnd);
    if (g_sknWnd) {
        g_editTarget = IDC_SKN_EDIT; g_focusEdit = g_sknWnd; g_editLen = 0;
        SetFocus(g_sknWnd);
    }
}

static void CreateSkinSheet() {
    if (g_skinWnd) { SetForegroundWindow(g_skinWnd); return; }
    SkinList(g_skinsList);                       // 每次打开都重扫目录，手工拷进去的皮肤也能看到
    FreeSkinThumbs();                            // 重扫过目录，旧缩略图（可能已被删的皮肤）一并丢掉
    g_skinPage = 0;
    // 上次是大面板还开着就还是大面板（和「大橘之家」一样沿用大小态），磁贴视图也一并沿用
    g_skinMax = RegGetStrInt(L"SkinMax", 0) != 0;
    g_skinTile = RegGetStrInt(L"SkinTile", 0) != 0;
    RECT wa; WorkAreaPhysical(wa);
    if (wa.right <= wa.left || wa.bottom <= wa.top) { wa.left = 0; wa.top = 0; wa.right = 1920; wa.bottom = 1080; }
    if (g_skinMax) { g_skinW = wa.right - wa.left; g_skinH = wa.bottom - wa.top; }
    else           { g_skinW = 460; g_skinH = 400; }
    // 打开时直接翻到当前那套所在的页，不然装十几套时开面板看到的是第一页、找不到「（当前）」
    {
        SkinLayout L0 = SkinLayoutCalc();
        int curItem = 0;
        for (size_t i = 0; i < g_skinsList.size(); ++i)
            if (g_skinsList[i] == g_skinName) { curItem = (int)i + 1; break; }
        g_skinPage = (L0.capacity > 0) ? curItem / L0.capacity : 0;
        int pc = SkinPageCount();
        if (g_skinPage >= pc) g_skinPage = pc > 0 ? pc - 1 : 0;
    }
    g_skinWnd = CreateGlassSheet(L"大橘皮肤", g_skinW, g_skinH, SheetKind::SKIN, g_hwnd);
    // 修「点皮肤没反应」：CreateGlassSheet 为了抓干净背景会把本体 SW_HIDE 掉，皮肤面板又一直开着，
    // 用户点磁贴时桌面上根本没有猫可看，只能看到格子里的选中框变，就以为没换皮。
    // 这里面板一建好就把本体放回来并提到最上层，让每一次点击都能当场看见本体变形。
    SkinShowPetOverPanel();
}

// 点菜单「音量」→ 弹出这个小窗口，里面 4 个档位任选（选中项标（当前））
static void CreateVolSheet() {
    if (g_volWnd) { SetForegroundWindow(g_volWnd); return; }
    g_volWnd = CreateGlassSheet(L"大橘音量", 300, 260, SheetKind::VOL);
}
// 菜单「人声播报」→ 这个小窗：开关 + 音色列表 + 音调/语速 + 试听
static void CreateVoiceSheet() {
    if (g_ttsWnd) { SetForegroundWindow(g_ttsWnd); return; }
    g_ttsWnd = CreateGlassSheet(L"大橘语音", 460, 460, SheetKind::VOICE);
}
static void CreateMailListSheet();      // 定义在后面（主窗创建）
// 菜单「大橘邮箱」不再弹小配置窗，直接开主窗（看邮箱 / 发邮件 / 设置三页）
static void CreateMailSheet() {
    if (g_mailListWnd && IsWindow(g_mailListWnd)) {
        g_mailTab = 0;
        ShowWindow(g_mailListWnd, SW_SHOW);
        SetForegroundWindow(g_mailListWnd);
        RenderGlassSheet(g_mailListWnd);
        return;
    }
    int acc = RegGetStrInt(L"MailAcc", 0);
    g_mailAcc = (acc >= 0 && acc <= 2) ? acc : 0;
    MailLoad();
    if (g_mailItems.empty()) MailListLoadCache();
    CreateMailListSheet();
}
// Ctrl+Alt+Q → 一句话速记窗（只有一个输入格）
static void CreateQuickNoteSheet() {
    if (g_quickWnd) { SetForegroundWindow(g_quickWnd); SetFocus(g_quickWnd); return; }
    g_quickWnd = CreateGlassSheet(L"一句话速记", 440, 180, SheetKind::QUICKNOTE);
    if (g_quickWnd) { g_editTarget = IDC_QUICK_TEXT; g_focusEdit = g_quickWnd; g_editLen = 0; SetFocus(g_quickWnd); }
}

// ---------- 邮件列表窗 / 读信窗 ----------
// 第五轮：两个窗口都改成「真窗口」——自绘三钮（最小化/最大化·还原/关闭）、标题条可拖动、
// 四边四角可缩放、尺寸位置记忆到注册表；控件表按客户区尺寸重排，正文按新宽度重新折行。
static bool g_mvMax = false, g_mlMax = false;
static RECT g_mvPrev = {0,0,0,0}, g_mlPrev = {0,0,0,0};

// 修：原来用 swprintf(L"Mail%s%s") 拼键名，MinGW 的宽字符 swprintf 把 %s 当窄字符串，
// 只吃进每个参数的第一个字符，键名缩成 MailLW / MailLM …（记忆互相覆盖，Max 还被残留成 1 → 一开窗就最大化）。
// 改成 std::wstring 拼接，键名才是完整的 MailListW / MailListMax。
static std::wstring MailWinGeomKeyStr(const wchar_t* kindName, const wchar_t* field) {
    return std::wstring(L"Mail") + kindName + field;
}
static int  MailWinGeomGet(const wchar_t* kindName, const wchar_t* field, int def) {
    return RegGetStrInt(MailWinGeomKeyStr(kindName, field).c_str(), def);
}
static void MailWinGeomSet(const wchar_t* kindName, const wchar_t* field, int val) {
    TtsRegSet(MailWinGeomKeyStr(kindName, field).c_str(), std::to_wstring(val).c_str());
}
// 旧的短键（MailLW/MailLH/MailLX/MailLY/MailLM、MailVW…）删掉，免得留着没人用
static void MailWinGeomCleanOldKeys() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_SET_VALUE, &k) == ERROR_SUCCESS) {
        for (const wchar_t* n : { L"MailLW", L"MailLH", L"MailLX", L"MailLY", L"MailLM",
                                  L"MailVW", L"MailVH", L"MailVX", L"MailVY", L"MailVM" })
            RegDeleteValueW(k, n);
        RegCloseKey(k);
    }
}
// 记忆里的窗口矩形：没记过/越界就用默认尺寸居中（按物理工作区算，125% 缩放下才不会偏）
static RECT MailWinRestoreRect(const wchar_t* kindName, int defW, int defH, int& outW, int& outH) {
    RECT wa; WorkAreaPhysical(wa);
    int w = MailWinGeomGet(kindName, L"W", defW);
    int h = MailWinGeomGet(kindName, L"H", defH);
    if (w < 420) w = defW; if (h < 320) h = defH;
    // 主窗现在要放设置/写信两页，旧记忆里的 560×430 太小，抬到最小可用尺寸
    if (defW >= 860) { if (w < 780) w = defW; if (h < 580) h = defH; }
    if (w > wa.right - wa.left) w = wa.right - wa.left;
    if (h > wa.bottom - wa.top) h = wa.bottom - wa.top;
    int x = MailWinGeomGet(kindName, L"X", -100000);
    int y = MailWinGeomGet(kindName, L"Y", -100000);
    if (x < wa.left - w / 2 || x + 200 > wa.right || y < wa.top - 20 || y + 100 > wa.bottom) {
        x = wa.left + ((wa.right - wa.left) - w) / 2;
        y = wa.top + ((wa.bottom - wa.top) - h) / 2;
    }
    if (x > wa.right - 120) x = wa.right - 120;
    if (y > wa.bottom - 100) y = wa.bottom - 100;
    outW = w; outH = h;
    RECT r = { x, y, x + w, y + h };
    return r;
}
static void MailWinRemember(const wchar_t* kindName, HWND hwnd, bool maximized) {
    if (!hwnd || !IsWindow(hwnd)) return;
    MailWinGeomSet(kindName, L"Max", maximized ? 1 : 0);
    if (maximized) return;                     // 最大化时保留还原矩形
    RECT r; GetWindowRect(hwnd, &r);
    MailWinGeomSet(kindName, L"X", r.left);
    MailWinGeomSet(kindName, L"Y", r.top);
    MailWinGeomSet(kindName, L"W", (int)(r.right - r.left));
    MailWinGeomSet(kindName, L"H", (int)(r.bottom - r.top));
}
// 邮箱主窗 / 读信窗共用的无边框毛玻璃窗（三钮自绘；WS_EX_APPWINDOW 只为拿到任务栏按钮）
// 目标矩形优先级：调用方指定 > 上次记忆 > 默认尺寸居中；上次是最大化则直接按工作区建窗，
// 免掉「先建小窗、再撑大、再重绘一次」的多余步骤。
static HWND CreateMailSheetWindow(LPCWSTR title, int defW, int defH, SheetKind kind,
                                  const wchar_t* kindName, RECT& prev, bool& maxFlag,
                                  const RECT* forceRect = nullptr, int maxOverride = -1) {
    int w = defW, h = defH;
    RECT r = MailWinRestoreRect(kindName, defW, defH, w, h);
    if (forceRect && forceRect->right - forceRect->left >= 420 && forceRect->bottom - forceRect->top >= 300) {
        r = *forceRect; w = r.right - r.left; h = r.bottom - r.top;
    }
    int maxMem = (maxOverride >= 0) ? maxOverride : (MailWinGeomGet(kindName, L"Max", 0) ? 1 : 0);
    if (maxMem) {
        RECT wa; WorkAreaPhysical(wa);
        if (prev.right - prev.left < 420 || prev.bottom - prev.top < 300) prev = r;   // 还原矩形留一份有效的
        r = wa; w = r.right - r.left; h = r.bottom - r.top;
    }
    maxFlag = (maxMem != 0);

    HWND wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_APPWINDOW,
        L"DajuSheetWnd", title, WS_POPUP | WS_MINIMIZEBOX | WS_MAXIMIZEBOX,
        r.left, r.top, w, h, NULL, NULL, g_hInst, NULL);
    if (!wnd) return NULL;
    SetSheetKind(wnd, kind);
    g_hoverId = 0;
    RECT cr; GetClientRect(wnd, &cr);
    if (kind == SheetKind::MAILVIEW) { g_mvW = cr.right; g_mvH = cr.bottom; }
    else                             { g_mlW = cr.right; g_mlH = cr.bottom; }
    if (g_hwnd) ShowWindow(g_hwnd, SW_HIDE);           // 抓背景前先藏桌宠，免得把猫捕进底图
    Sleep(60);
    SetPanelBg(wnd, CaptureBlur(r.left, r.top, w, h));
    RenderGlassSheet(wnd);
    ShowWindow(wnd, SW_SHOW);
    SetWindowPos(wnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetForegroundWindow(wnd); SetActiveWindow(wnd); SetFocus(wnd);
    if (g_hwnd) ShowWindow(g_hwnd, SW_SHOW);
    return wnd;
}
static void CreateMailListSheet() {
    if (g_mailListWnd && IsWindow(g_mailListWnd)) {
        g_mailTab = 0;                                   // 再点一次菜单：回到「看邮箱」页
        ShowWindow(g_mailListWnd, SW_SHOW); SetForegroundWindow(g_mailListWnd);
        RenderGlassSheet(g_mailListWnd);
        return;
    }
    MailListLoadCache();                       // 先摆上次拉到的结果，断网也能翻
    g_mailTab = 0;
    MailWinGeomCleanOldKeys();                 // 清掉拼错的旧键，别让它们再影响新键
    g_mailListWnd = CreateMailSheetWindow(L"大橘邮箱", 900, 640, SheetKind::MAILLIST,
                                          L"List", g_mlPrev, g_mlMax);
    g_mailWnd = g_mailListWnd;                 // 后台轮询/状态刷新统一走这个主窗
}
// 读信窗沿用列表窗的矩形与大小态（点开一封邮件不该缩成小窗）
static void CreateMailViewSheet() {
    if (g_mailSel < 0 || g_mailSel >= (int)g_mailItems.size()) { ShowBubble(L"先点一封邮件", 100); return; }
    MailBodyLoad(g_mailSel);
    // 读信窗已经开着再点下一封：就地换正文重绘，不再 DestroyWindow 重建。
    // 原来"点一封就销毁重建"，重建那一瞬分层位图不存在，桌面会透出来闪一下。
    if (g_mailViewWnd && IsWindow(g_mailViewWnd)) {
        RECT cr; GetClientRect(g_mailViewWnd, &cr);
        g_mvW = cr.right; g_mvH = cr.bottom;
        MailRewrap(g_mvW);
        RenderGlassSheet(g_mailViewWnd);
        ShowWindow(g_mailViewWnd, SW_SHOW);
        SetForegroundWindow(g_mailViewWnd);
        return;
    }
    bool hasList = (g_mailListWnd && IsWindow(g_mailListWnd));
    RECT lr = { 0, 0, 0, 0 };
    bool listMax = false;
    if (hasList) {
        GetWindowRect(g_mailListWnd, &lr);
        listMax = g_mlMax;
        if (listMax && g_mlPrev.right - g_mlPrev.left >= 420 && g_mlPrev.bottom - g_mlPrev.top >= 300)
            g_mvPrev = g_mlPrev;                       // 读信窗还原时回到列表窗的还原矩形
        // 关键：先建好看信窗、能看见了，再把列表藏起来。
        // 原来先 SW_HIDE 再建窗，中间那几十毫秒屏幕上什么都没有，就是"点一下闪一下露桌面"。
    }
    g_mailViewWnd = CreateMailSheetWindow(L"大橘邮箱 · 读信", 760, 620, SheetKind::MAILVIEW,
                                          L"View", g_mvPrev, g_mvMax,
                                          hasList ? &lr : nullptr, hasList ? (listMax ? 1 : 0) : -1);
    if (hasList && g_mailListWnd && IsWindow(g_mailListWnd)) {
        ShowWindow(g_mailListWnd, SW_HIDE);            // 读信窗已经盖在上面了，这时候藏列表不会露桌面
        MailWinRemember(L"List", g_mailListWnd, g_mlMax);
    }
    if (hasList) MailWinRemember(L"View", g_mailViewWnd, g_mvMax);
}
// 尺寸变化（窗口创建 / 最大化 / 还原 / 大橘的家切换）后统一收尾：
// 先按当前客户区更新布局尺寸，再整窗重绘一次。
// 这一步不能省：分层窗的位图尺寸只由 UpdateLayeredWindow 决定，改窗口矩形不改位图，
// 多出来的区域会是全透明的（旧版「最大化只看到左上角一块」就是漏了这一步）。
static void SheetRepaintNow(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    SheetKind kind = GetSheetKind(hwnd);
    RECT cr; GetClientRect(hwnd, &cr);
    int nw = cr.right - cr.left, nh = cr.bottom - cr.top;
    if (nw <= 0 || nh <= 0) return;
    if (kind == SheetKind::MAILVIEW)      { g_mvW = nw; g_mvH = nh; MailRewrap(nw); }
    else if (kind == SheetKind::MAILLIST) { g_mlW = nw; g_mlH = nh; }
    else if (kind == SheetKind::HOME)     { g_homeW = nw; g_homeH = nh; }
    else if (kind == SheetKind::SKIN)     { g_skinW = nw; g_skinH = nh; }
    else return;
    RenderGlassSheet(hwnd);
}
// 放大前先按整个工作区抓一张底图，省得重绘时因旧底图不够大而现场重抓
// （这几块面板 alpha 都是 255，底图里带上自己也不影响观感）
static void PrepFullBg(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    RECT wa; WorkAreaPhysical(wa);
    FreePanelBg(hwnd);
    Bitmap* b = CaptureBlur(wa.left, wa.top, wa.right - wa.left, wa.bottom - wa.top);
    if (b) SetPanelBg(hwnd, b);
}
// 皮肤面板 最大化 / 还原：做法与「大橘之家」「大橘邮箱」一致 ——
// 无边框窗不走 SW_MAXIMIZE（125% 缩放下按逻辑像素算会偏到左上），自己按物理工作区一步到位，
// 然后 SheetRepaintNow 按新客户区重排重绘（分层窗的位图尺寸只由 UpdateLayeredWindow 决定）。
static void ApplySkinLayout() {
    if (!g_skinWnd) return;
    RECT wa; WorkAreaPhysical(wa);
    if (wa.right <= wa.left || wa.bottom <= wa.top) { wa.left = 0; wa.top = 0; wa.right = 1920; wa.bottom = 1080; }
    int tw, th, lx, ly;
    if (g_skinMax) {
        tw = wa.right - wa.left; th = wa.bottom - wa.top;
        lx = wa.left; ly = wa.top;
    } else {
        tw = 460; th = 400;
        lx = wa.left + ((wa.right - wa.left) - tw) / 2;
        ly = wa.top + ((wa.bottom - wa.top) - th) / 2;
    }
    RECT cur; GetWindowRect(g_skinWnd, &cur);
    bool sameRect = (cur.left == lx && cur.top == ly && cur.right - cur.left == tw && cur.bottom - cur.top == th);
    if (!sameRect) {
        if (g_skinMax) PrepFullBg(g_skinWnd);        // 放大会盖满工作区，先抓整幅底图
        SetWindowPos(g_skinWnd, NULL, lx, ly, tw, th, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    g_skinW = tw; g_skinH = th;
    SheetRepaintNow(g_skinWnd);
}

// 最大化 / 还原：无边框窗不能走 SW_MAXIMIZE（125% 下按逻辑像素算会偏到左上），
// 一律自己按物理工作区算，一步到位 + 立即重绘，不做逐帧动画。
static void MailToggleMax(HWND hwnd, bool isView) {
    bool& flag = isView ? g_mvMax : g_mlMax;
    RECT& prev = isView ? g_mvPrev : g_mlPrev;
    RECT cur; GetWindowRect(hwnd, &cur);
    RECT t;
    if (!flag) {
        PrepFullBg(hwnd);                               // 只有放大需要整幅工作区底图，缩小时沿用就行
        prev = cur;
        WorkAreaPhysical(t);
        flag = true;
    } else {
        t = prev;
        if (t.right - t.left < 420 || t.bottom - t.top < 300) {
            RECT wa; WorkAreaPhysical(wa);
            int w2 = 760, h2 = 620;
            int lx = wa.left + ((wa.right - wa.left) - w2) / 2;
            int ly = wa.top + ((wa.bottom - wa.top) - h2) / 2;
            t = { lx, ly, lx + w2, ly + h2 };
        }
        flag = false;
    }
    // 关键：先把布局尺寸切到目标尺寸，再让 RenderGlassSheet 按「目标矩形」出整幅位图。
    // 末尾的 UpdateLayeredWindow 本来就同时负责挪窗口、改窗口尺寸、换位图，
    // 所以这里不再调 SetWindowPos —— 原来是「先挪到左上角，下一帧再撑大」，肉眼就是先扑左上角。
    int nw = t.right - t.left, nh = t.bottom - t.top;
    if (isView) { g_mvW = nw; g_mvH = nh; MailRewrap(nw); }
    else        { g_mlW = nw; g_mlH = nh; }
    RenderGlassSheet(hwnd, &t);
    MailWinRemember(isView ? L"View" : L"List", hwnd, flag);
}

// ---------- 设置页点击（主窗「设置」页和旧小窗共用一套逻辑） ----------
// 返回 true = 这个 id 已被处理
static bool MailSettingsClick(HWND hwnd, int id) {
    if (id == IDC_MAIL_ADDR || id == IDC_MAIL_PASS || id == IDC_MAIL_HOST || id == IDC_MAIL_PORT
        || id == IDC_MAIL_SMTP || id == IDC_MAIL_SMTP_PORT) {
        g_editTarget = id; g_focusEdit = hwnd; g_editLen = 0; SetFocus(hwnd);
        if (id == IDC_MAIL_PORT) g_mailPortTxt = std::to_wstring(g_mailPort);
        if (id == IDC_MAIL_SMTP_PORT) g_mailSmtpPortTxt = std::to_wstring(g_mailSmtpPort);
        RenderGlassSheet(hwnd);
        return true;
    }
    if (id == IDC_MAIL_P_QQ || id == IDC_MAIL_P_163 || id == IDC_MAIL_P_126
        || id == IDC_MAIL_P_OL || id == IDC_MAIL_P_GMAIL || id == IDC_MAIL_P_CUSTOM) {
        ApplyMailPreset(id);
        RenderGlassSheet(hwnd);
        return true;
    }
    if (id == IDC_MAIL_TOGGLE) {
        g_mailOn = !g_mailOn;
        TtsRegSet(L"MailOn", g_mailOn ? L"1" : L"0");
        RenderGlassSheet(hwnd);
        return true;
    }
    if (id == IDC_MAIL_SAVE) {
        g_editTarget = 0;
        MailAddrHostCheck(hwnd);           // b20：地址与服务商对不上就提醒一句
        MailSave();
        g_mailStatus = L"已保存（授权码已用 DPAPI 加密）";
        ShowBubble(L"记住啦，以后自动帮你看着信箱", 130);
        RenderGlassSheet(hwnd);
        return true;
    }
    if (id == IDC_MAIL_CHECK) {
        g_editTarget = 0;
        MailAddrHostCheck(hwnd);
        MailSave();                        // 检查前先把页面上的值落盘，避免"填了没点保存就不生效"
        g_mailStatus = L"正在连服务器…";
        RenderGlassSheet(hwnd);
        MailCheck(true);
        return true;
    }
    if (id >= IDC_MAIL_ACC0 && id <= IDC_MAIL_ACC2) {
        int acc = id - IDC_MAIL_ACC0;
        if (acc == g_mailAcc) { ShowBubble(L"现在就是账户" + std::to_wstring(acc + 1) + L"，改完点「保存并记住」", 120); return true; }
        MailSave();                                  // 当前账户改过的内容先落盘
        g_mailAcc = acc;
        g_editTarget = 0;
        g_mailItems.clear(); g_mailSel = 0; g_mailStatus.clear(); g_mailListMsg.clear();
        MailLoad();
        if (MailAccFilled(acc)) g_mailStatus = L"已切到账户" + std::to_wstring(acc + 1) + L"，点「检查新邮件」或回「看邮箱」刷新";
        else g_mailStatus = L"账户" + std::to_wstring(acc + 1) + L"是空的：填地址+授权码，点「保存并记住」就算新建";
        TtsRegSet(L"MailAcc", std::to_wstring(acc).c_str());
        RenderGlassSheet(hwnd);
        return true;
    }
    if (id == IDC_MAIL_ACCDEL) {
        int acc = g_mailAcc;
        // b20：删除是不可撤销的破坏性操作（授权码、缓存一起抹），必须先问一句；
        // 且删前把该账户整组键备份到 Bak*，删完能在同一页点「恢复已删账户」找回来。
        std::wstring addr = MailAccFilled(acc) ? TtsRegStr(acc == 1 ? L"MailAddr1" : (acc == 2 ? L"MailAddr2" : L"MailAddr"), L"") : L"";
        if (addr.empty() && g_mailAddr.empty()) {
            g_mailStatus = L"账户" + std::to_wstring(acc + 1) + L"本来就是空的，没什么可删";
            RenderGlassSheet(hwnd);
            return true;
        }
        if (!addr.empty()) {
            std::wstring msg = L"确定删掉账户" + std::to_wstring(acc + 1) + L"（" + addr + L"）？\n\n"
                               L"会清掉这个账户的地址、授权码和邮件列表缓存。\n"
                               L"删除前会自动备份一份，删错了可以在设置页点「恢复已删账户」找回。";
            if (MessageBoxW(hwnd, msg.c_str(), L"删除邮箱账户", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
                return true;
        }
        MailAccBackup(acc);
        MailAccClear(acc);
        g_mailStatus = L"账户" + std::to_wstring(acc + 1) + L"已删除（地址/授权码/邮件缓存都清了；已备份，可点左下角恢复）";
        if (acc != 0) { g_mailAcc = 0; MailLoad(); TtsRegSet(L"MailAcc", L"0"); }
        ShowBubble(L"这个账户删掉了，能恢复", 120);
        RenderGlassSheet(hwnd);
        return true;
    }
    if (id == IDC_MAIL_ACCREST) {
        if (!MailAccRestore()) {
            ShowBubble(L"还没有可恢复的备份：删过一次账户才会留下", 160);
            return true;
        }
        ShowBubble(L"账户回来了", 120);
        RenderGlassSheet(hwnd);
        return true;
    }
    if (id == IDC_MAIL_SPAM) {
        g_mailSpamOn = !g_mailSpamOn;
        TtsRegSet(L"SpamOn", g_mailSpamOn ? L"1" : L"0");
        g_mailStatus = g_mailSpamOn ? L"广告拦截已开：本地规则先判，命中就收进「广告」里"
                                    : L"广告拦截已关：所有邮件都照常显示";
        RenderGlassSheet(hwnd);
        return true;
    }
    if (id == IDC_MAIL_SPAMAPI) {
        ShowBubble(L"自动拦截现在跑本地规则（发件人/主题/退订密度）；要按语义判得更准得接一个 API（SpamApiUrl/SpamApiKey），接上再开云端判定", 240);
        return true;
    }
    return false;
}

static void CreateMenuSheet(POINT pt) {
    if (g_menuWnd) { SetForegroundWindow(g_menuWnd); return; }
    // 高度 420→460。新增「导入数据」一行（368..398），退出下移到 404..438，下方留 22px 边距。
    // 右列再补「大橘浏览器」一格（368..398），导入/退出整体下移 36px，高度 460→496
    int W = 460, H = 604;   // 网页跳转挪进「大橘的家」，640 → 604
    RECT wa; SystemParametersInfo(SPI_GETWORKAREA, 0, &wa, 0);
    int cx = wa.left + (wa.right - wa.left - W) / 2;   // 固定显示在屏幕中央，不可移动
    int cy = wa.top + (wa.bottom - wa.top - H) / 2;
    HWND wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        L"DajuSheetWnd", L"大橘菜单", WS_POPUP, cx, cy, W, H, NULL, NULL, g_hInst, NULL);
    if (!wnd) return;
    // 菜单同样受那处 DPI 折损影响（设计 460×496 实际只有 368×397，右侧一列按钮被裁）
    // 菜单同样按设计物理 460×496 摆好，避免右侧一列按钮外露出空白
    SheetFitDesign(wnd, W, H, 0);
    SetSheetKind(wnd, SheetKind::MENU);
    if (g_hwnd) ShowWindow(g_hwnd, SW_HIDE);   // 先收起桌宠，再抓背景：否则宠物会被捕进菜单背景形成"鬼影"
    Sleep(80);
    RECT wr; GetWindowRect(wnd, &wr);
    SetPanelBg(wnd, CaptureBlur(wr.left, wr.top, W, H));
    g_menuWnd = wnd;
    RenderGlassSheet(wnd);
    ShowWindow(wnd, SW_SHOW);
    SetWindowPos(wnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetForegroundWindow(wnd); SetActiveWindow(wnd); SetFocus(wnd);
}

// 大面板开着时先把常驻小组件（天气小条、待办浮窗）收起来，免得压在大面板上抢视线；
// 关掉“大橘的家”（或切回小菜单）后自动恢复，只改显示状态，不动注册表里的开关。
static void HideWidgetsForBigPanel() {
    if (g_weatherBarOn && g_weatherBar && IsWindow(g_weatherBar)) ShowWindow(g_weatherBar, SW_HIDE);
    if (g_todoMiniOn && g_todoMiniWnd && IsWindow(g_todoMiniWnd)) ShowWindow(g_todoMiniWnd, SW_HIDE);
}
static void RestoreWidgetsAfterBigPanel() {
    if (g_weatherBarOn && g_weatherBar && IsWindow(g_weatherBar)) { ShowWindow(g_weatherBar, SW_SHOWNOACTIVATE); InvalidateRect(g_weatherBar, NULL, TRUE); }
    if (g_todoMiniOn && g_todoMiniWnd && IsWindow(g_todoMiniWnd)) { ShowWindow(g_todoMiniWnd, SW_SHOWNOACTIVATE); InvalidateRect(g_todoMiniWnd, NULL, TRUE); }
}

// 大面板跟着「大橘现在待的那块屏」走，而不是永远写死主屏。
// 副屏在主屏左边时 rcWork 的 left 会是负数，这里原样使用，不做 0 钳制。
static void TargetWorkArea(RECT& wa) {
    wa.left = 0; wa.top = 0; wa.right = 1280; wa.bottom = 720;
    HMONITOR hm = (g_hwnd && IsWindow(g_hwnd)) ? MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST) : NULL;
    MONITORINFO mi; ZeroMemory(&mi, sizeof(mi)); mi.cbSize = sizeof(mi);
    if (hm && GetMonitorInfoW(hm, &mi)) { wa = mi.rcWork; } else {
        SystemParametersInfo(SPI_GETWORKAREA, 0, &wa, 0);
        if (wa.right <= wa.left || wa.bottom <= wa.top) { wa.left = 0; wa.top = 0; wa.right = 1280; wa.bottom = 720; }
    }
    // TEMPTEST_END
}

static void CreateHomeSheet() {
    if (g_homeWnd) { SetForegroundWindow(g_homeWnd); return; }
    // 打开前以注册表为准再对一次大小态。此前只在启动时读一次，
    // 若本次运行内“最小化”那一下没被识别（点在按钮边缘、或写盘失败），内存里的值就和磁盘不一致，
    // 表现为“明明恢复过小窗口，再点大橘的家又跳成大面板”。
    g_homeMax = IsHomeMaxOn();
    // 贴满屏幕时要用物理工作区（SystemParametersInfo 给的是逻辑值，125% 下差 25%）
    RECT wa; WorkAreaPhysical(wa);
    if (wa.right <= wa.left || wa.bottom <= wa.top) { wa.left = 0; wa.top = 0; wa.right = 1920; wa.bottom = 1080; }
    if (g_homeMax) { g_homeW = wa.right - wa.left; g_homeH = wa.bottom - wa.top; }   // 贴满工作区（不含任务栏）
    else           { g_homeW = 460; g_homeH = 600; }                                 // 小菜单（原尺寸）
    if (g_homeMax) HideWidgetsForBigPanel();
    g_homeWnd = CreateGlassSheet(L"大橘的家", g_homeW, g_homeH, SheetKind::HOME);
}

// 大/小布局切换：大=贴满工作区，小=460×600 居中（和原来的小菜单同位置）
static void ApplyHomeLayout() {
    if (!g_homeWnd) return;
    RECT wa; WorkAreaPhysical(wa);
    if (wa.right <= wa.left || wa.bottom <= wa.top) { wa.left = 0; wa.top = 0; wa.right = 1920; wa.bottom = 1080; }
    int tw = g_homeMax ? (wa.right - wa.left) : 460;
    int th = g_homeMax ? (wa.bottom - wa.top) : 600;
    if (g_homeMax) HideWidgetsForBigPanel(); else RestoreWidgetsAfterBigPanel();
    int lx = wa.left + ((wa.right - wa.left) - tw) / 2;
    int ly = wa.top + ((wa.bottom - wa.top) - th) / 2;
    RECT to = { lx, ly, lx + tw, ly + th };
    RECT cur; GetWindowRect(g_homeWnd, &cur);
    bool sameRect = (cur.left == to.left && cur.top == to.top &&
                     cur.right - cur.left == tw && cur.bottom - cur.top == th);
    if (!sameRect) {
        PrepFullBg(g_homeWnd);                         // 一步到位，不做拉伸动画
        SetWindowPos(g_homeWnd, NULL, to.left, to.top, tw, th, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    g_homeW = tw; g_homeH = th;
    SheetRepaintNow(g_homeWnd);
}

static void CreateFocusSheet() {
    if (g_focusWnd) { SetForegroundWindow(g_focusWnd); return; }
    g_focusWnd = CreateGlassSheet(L"专注模式", 380, 300, SheetKind::FOCUS);
}

static void CreateAlarmSheet() {
    if (g_alarmWnd) { SetForegroundWindow(g_alarmWnd); return; }
    g_alarmWnd = CreateGlassSheet(L"闹钟", 380, 415, SheetKind::ALARM);
}

// 资源看护面板高度：标题 + CPU/温度 + 每块 GPU 一行 + 内存/C盘/网速/NPU + 底部关闭按钮
static int ResourceSheetHeight() { return 276 + 28 * (int)g_gpuRows.size(); }

static void CreateResourceSheet() {
    if (g_resWnd) { SetForegroundWindow(g_resWnd); return; }
    // 高度依赖 GPU 行数，而 GPU 枚举是启动后异步做的：附件还没就绪时先同步补一次，
    // 否则按 0 行算出的高度会让底部“网速/NPU”两行被窗口裁掉。
    if (g_gpuRows.empty()) LoadAdapterNames();
    int H = ResourceSheetHeight();
    HWND wnd = CreateGlassSheet(L"资源看护", 380, H, SheetKind::RESOURCE);
    if (wnd) { g_resWnd = wnd; SetTimer(wnd, 2, 1000, NULL); }   // 每秒刷新数值
}

static void CreateTodoSheet() {
    if (g_todoWnd) { SetForegroundWindow(g_todoWnd); return; }
    LoadTodo();
    // 高度 440→462。原先底栏按钮矩形 404..434 的下沿离面板边只剩 6px，
    // 和菜单「退出」被切是同一类问题（圆角描边贴边显得被裁）；补到 28px 安全边距。
    g_todoWnd = CreateGlassSheet(L"待办提醒", 380, 462, SheetKind::TODO);
    // Ctrl+Alt+T 是「直达待办」：光弹面板还得再点一下输入框才能打字，这里直接把焦点给正文框
    if (g_todoWnd) { g_editTarget = IDC_TODO_TEXT; g_focusEdit = g_todoWnd; g_editLen = 0; SetFocus(g_todoWnd); }
}

// 从 IDC_TODO_ADD 分支抽出来，回车提交与点按钮走同一套逻辑
static void TodoAddFromInput() {
    if (g_todoHour < 0) g_todoHour = 0; if (g_todoHour > 23) g_todoHour = 23;
    if (g_todoMin < 0) g_todoMin = 0; if (g_todoMin > 59) g_todoMin = 59;
    std::wstring content = g_todoText;
    while (!content.empty() && (content.back() == L' ' || content.back() == L'\r' || content.back() == L'\n')) content.pop_back();
    if (content.empty()) { ShowBubble(L"先写待办内容", 120); return; }
    SYSTEMTIME st; GetLocalTime(&st);
    struct tm tt = {};
    tt.tm_year = st.wYear - 1900; tt.tm_mon = st.wMonth - 1; tt.tm_mday = st.wDay;
    tt.tm_hour = g_todoHour; tt.tm_min = g_todoMin; tt.tm_isdst = -1;
    time_t t = mktime(&tt);
    if ((time_t)0 == t) return;                       // mktime 失败就别乱写
    time_t nowt = time(NULL);
    if (t <= nowt) t += 86400;                        // 今天该时刻已过 → 顺延明天
    struct tm* r = localtime(&t);
    if (!r) return;
    wchar_t nb[32];
    swprintf(nb, 32, L"%04d%02d%02d%02d%02d", r->tm_year + 1900, r->tm_mon + 1, r->tm_mday, r->tm_hour, r->tm_min);
    std::wstring nl = L"0";
    nl += L'|'; nl += nb;
    nl += L'|'; nl += (wchar_t)(L'0' + g_todoRepeat); nl += L'|'; nl += content;
    g_todoItems.push_back(nl);
    SaveTodo(); TodoMiniRefresh();
    g_todoText.clear();
    g_todoSel = -1;
    {
        int valid = 0;
        for (size_t qi = 0; qi < g_todoItems.size(); qi++) if (TodoBody(g_todoItems[qi]).size() >= 15) valid++;
        g_todoPage = (valid - 1) / TODO_PAGE_ROWS; if (g_todoPage < 0) g_todoPage = 0;
    }
    ShowBubble(L"已添加待办", 100);
}

// 番茄钟面板（原先只有菜单一个按钮、固定 25 分钟、无统计）
static void CreatePomoSheet() {
    if (g_pomoWnd && IsWindow(g_pomoWnd)) {
        RenderGlassSheet(g_pomoWnd);
        SetForegroundWindow(g_pomoWnd);
        return;
    }
    LoadPomoCfg();
    LoadTodo();
    g_pomoWnd = CreateGlassSheet(L"番茄钟", 400, 380, SheetKind::TOMATO);
}

static void CreateAnnivSheet() {
    if (g_annivWnd) { SetForegroundWindow(g_annivWnd); return; }
    LoadAnniv();
    g_annivWnd = CreateGlassSheet(L"纪念日", 380, 440, SheetKind::ANNIVERSARY);
}

static void CreateWeatherSheet() {
    if (g_weatherWnd) { SetForegroundWindow(g_weatherWnd); return; }
    g_weatherWnd = CreateGlassSheet(L"天气预报", 400, 560, SheetKind::WEATHER);
}

// ---------- 大橘口袋 ----------
// 拖文件进收纳箱 / 列表分页 / 双击打开 / 清理到回收站
#define POCKET_ROWBASE 5001
#define POCKET_ROWMAX  8
#define IDC_PK_PREV    5010
#define IDC_PK_NEXT    5011
#define IDC_PK_OPEN    5012
#define IDC_PK_CLEAN   5013
#define IDC_PK_REFRESH 5014
#define IDC_PK_CLOSE   5015
static std::vector<std::wstring> g_pocketItems;   // 收纳箱里的完整路径
static int g_pocketSel = -1;
static int g_pocketPage = 0;
static HWND g_pocketWnd = NULL;
static int g_pocketRowIdx = -1;                   // 双击判定
static DWORD g_pocketRowTick = 0;

static std::wstring PocketName(const std::wstring& p) {
    size_t s = p.find_last_of(L"\\/");
    return (s == std::wstring::npos) ? p : p.substr(s + 1);
}
static bool PocketExists(const std::wstring& p) {
    DWORD at = GetFileAttributesW(p.c_str());
    return at != INVALID_FILE_ATTRIBUTES;
}
static void LoadPocket() {
    g_pocketItems.clear();
    std::wstring s = ReadUtf8File(DP(L"pocket.dat"));
    size_t p = 0;
    while (p < s.size()) {
        size_t e = s.find(L'\n', p);
        if (e == std::wstring::npos) e = s.size();
        std::wstring line = s.substr(p, e - p);
        while (!line.empty() && (line.back() == L'\r' || line.back() == L'\n')) line.pop_back();
        if (!line.empty()) g_pocketItems.push_back(line);
        p = e + 1;
    }
}
static void SavePocket() {
    std::wstring s;
    for (auto& x : g_pocketItems) { s += x; s += L'\n'; }
    WriteUtf8File(DP(L"pocket.dat"), s);
}
static bool PocketAdd(const std::wstring& path) {
    for (auto& x : g_pocketItems) if (_wcsicmp(x.c_str(), path.c_str()) == 0) return false;
    g_pocketItems.push_back(path);
    return true;
}
static int PocketPageCount() {
    int n = (int)g_pocketItems.size();
    int pages = (n + POCKET_ROWMAX - 1) / POCKET_ROWMAX;
    return pages < 1 ? 1 : pages;
}
static void PocketClamp() {
    int pages = PocketPageCount();
    if (g_pocketPage >= pages) g_pocketPage = pages - 1;
    if (g_pocketPage < 0) g_pocketPage = 0;
}
static const std::vector<GlassCtrl>& PocketControls() {
    static std::vector<GlassCtrl> v;
    v.clear();
    PocketClamp();
    int pages = PocketPageCount();
    v.push_back({GC::LABEL, 0, {20,14,240,38}, L"大橘口袋", NULL});
    std::wstring sub = L"共 " + std::to_wstring(g_pocketItems.size()) + L" 个 · 把文件拖进这里收纳";
    if (pages > 1) sub += L" · 第 " + std::to_wstring(g_pocketPage + 1) + L"/" + std::to_wstring(pages) + L" 页";
    v.push_back({GC::LABEL, 0, {20,44,380,64}, sub, NULL});
    int first = g_pocketPage * POCKET_ROWMAX;
    for (int i = 0; i < POCKET_ROWMAX; i++) {
        int idx = first + i;
        if (idx >= (int)g_pocketItems.size()) break;
        std::wstring name = PocketName(g_pocketItems[idx]);
        if (name.size() > 30) name = name.substr(0, 30) + L"…";
        if (PocketExists(g_pocketItems[idx])) name = L"  " + name; else name = L"⚠ 已不在原处 · " + name;
        if (idx == g_pocketSel) name = L"▶" + name;
        int top = 84 + i * 34;
        v.push_back({GC::BUTTON, POCKET_ROWBASE + i, {20, top, 380, top + 30}, name, NULL});
    }
    v.push_back({GC::BUTTON, IDC_PK_OPEN,  {20,366,140,396}, L"打开选中", NULL});
    v.push_back({GC::BUTTON, IDC_PK_CLEAN, {148,366,296,396}, L"清理到回收站", NULL});
    v.push_back({GC::BUTTON, IDC_PK_CLOSE, {304,366,380,396}, L"关闭", NULL});
    v.push_back({GC::BUTTON, IDC_PK_REFRESH, {20,404,110,432}, L"刷新列表", NULL});
    if (pages > 1) {
        v.push_back({GC::BUTTON, IDC_PK_PREV, {118,404,178,432}, L"上页", NULL});
        v.push_back({GC::BUTTON, IDC_PK_NEXT, {184,404,244,432}, L"下页", NULL});
    }
    return v;
}
static void PocketOpen(const std::wstring& path) {
    if (!PocketExists(path)) { ShowBubble(L"这个文件已经不在原处了喵", 150); return; }
    ShellExecuteW(NULL, L"open", path.c_str(), NULL, NULL, SW_SHOWNORMAL);
}
static void CreatePocketSheet() {
    if (g_pocketWnd) { SetForegroundWindow(g_pocketWnd); return; }
    LoadPocket(); g_pocketSel = -1; g_pocketPage = 0;
    g_pocketWnd = CreateGlassSheet(L"大橘口袋", 400, 440, SheetKind::POCKET);
    if (g_pocketWnd) DragAcceptFiles(g_pocketWnd, TRUE);   // 允许把文件直接拖进面板
}

static void CreateClipSheet() {
    if (g_clipWnd) { SetForegroundWindow(g_clipWnd); return; }
    g_clipSel = -1; g_clipLastSel = -1; g_clipSearch.clear(); g_clipPage = 0;
    // 记住打开面板前的前台窗口，作为「粘贴回上一个窗口」的目标。
    // 若前台是本程序自己的窗口（大橘本体/其它面板），沿用上一次记下的目标。
    HWND fg = GetForegroundWindow();
    wchar_t cls[64] = {0};
    if (fg && GetClassNameW(fg, cls, 64) > 0 && wcsncmp(cls, L"Daju", 4) != 0) g_clipPrevWnd = fg;
    g_clipWnd = CreateGlassSheet(L"剪贴板历史", 400, 480, SheetKind::CLIPBOARD);
}

// 今日总览面板（460×520，一屏看完今天要做什么）
static HWND CreateOverviewSheet() {
    if (g_overviewWnd && IsWindow(g_overviewWnd)) { SetForegroundWindow(g_overviewWnd); return g_overviewWnd; }
    g_overviewWnd = CreateGlassSheet(L"今日总览", 460, 520, SheetKind::OVERVIEW);
    return g_overviewWnd;
}

// ================= 大橘浏览器面板 =================
// 与其它面板的关键差异：这里绝不能走 WS_EX_LAYERED + UpdateLayeredWindow。
// 分层顶层窗口的子窗口不参与合成，WebView2 的 WS_CHILD 宿主会看不见或只剩一块死白底 ——
// 这正是「浏览器顶着一个大白边」的根因。所以浏览器面板用普通窗口：
//   · 背景照样用 CaptureBlur 的模糊桌面 + 白色渐变自绘（观感与玻璃面板一致）
//   · 圆角交给 Win11 的 DWM（DWMWA_WINDOW_CORNER_PREFERENCE=ROUND），Win10 降级为直角
//   · 网页区四周留 12px 玻璃边、顶部 46px 标题栏，全部由本体绘制，网页里不许再画边框
static void RenderBrowserSheet(HWND hwnd);

// Win11 圆角：动态取 DwmSetWindowAttribute，避免为这一条改动链接库
static void ApplyDwmRound(HWND wnd) {
    typedef HRESULT (WINAPI *PFN)(HWND, DWORD, LPCVOID, DWORD);
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (!dwm) return;
    PFN set = (PFN)GetProcAddress(dwm, "DwmSetWindowAttribute");
    if (set) {
        DWORD pref = 2;   // DWMWCP_ROUND
        set(wnd, 33, &pref, sizeof(pref));   // DWMWA_WINDOW_CORNER_PREFERENCE
    }
    FreeLibrary(dwm);
}

// 全屏覆盖：浏览器面板按工作区矩形铺满，四角不做区域裁剪（圆角会在角落透出桌面，
// 与"四角填满"要求冲突）。函数保留为占位，必要时可再按尺寸重设。
static void ApplyRoundRegion(HWND /*wnd*/) {
    // 不调用 SetWindowRgn，保持矩形全透明区内不裁剪。
}

// 浏览器几何：96 DPI 基准常量 → 面板当前 DPI 物理像素（PerMonitor）
static int BrS(int v) { return MulDiv(v, g_brDpi, 96); }
static double BrF() { return (double)g_brDpi / 96.0; }

// ---- 情景模式（build30 · 261203-2）----
// 0 标准 / 1 深度浏览 / 2 GitHub / 3 代码 / 4 夜间 / 5 极简 / 6 跟随系统
// g_brScenePref = 用户选的档位（0-5 固定，6 = 跟随 Windows 深浅色自动在 0/4 之间切）
// g_brScene     = 实际生效档位（永远是 0-5），所有配色函数只认它
// 只改「外壳」的配色与装饰密度，不动网页内容，也不改网页区矩形（避免 WebView2 重排风险）。
static int g_brScene = 0;
static int g_brScenePref = 0;
static const wchar_t* BrSceneName(int s) {
    switch (s) {
        case 1: return L"深度浏览";
        case 2: return L"GitHub";
        case 3: return L"代码";
        case 4: return L"夜间";
        case 5: return L"极简";
        case 6: return L"跟随系统";
        default: return L"标准";
    }
}
// Windows「设置 → 个性化 → 颜色 → 应用模式」的深浅色开关：AppsUseLightTheme 0 = 深色
static bool BrSysDark() {
    HKEY k; DWORD v = 1, sz = sizeof(v);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_READ, &k) == ERROR_SUCCESS) {
        if (RegQueryValueExW(k, L"AppsUseLightTheme", NULL, NULL, (LPBYTE)&v, &sz) != ERROR_SUCCESS) v = 1;
        RegCloseKey(k);
    }
    return v == 0;
}
static int BrSceneResolve(int pref) {
    if (pref == 6) return BrSysDark() ? 4 : 0;      // 跟随系统：深色→夜间档，浅色→标准档
    // 2026-12-04：3（代码）/5（极简）已撤掉菜单入口，但 --scene 3 这类入口还进得来，
    // 进来后菜单里没有任何一档被选中、注册表还被写回 3/5，下轮又得靠 GetReg 折叠。
    // 在解析处一并折叠，撤掉的档位从此不可能"活"在任何一条入口上。
    if (pref == 3) return 2;
    if (pref == 5) return 1;
    return (pref >= 0 && pref <= 5) ? pref : 0;
}
static void BrSceneSync() { g_brScene = BrSceneResolve(g_brScenePref); }
static int BrSceneGetReg() {
    HKEY k; DWORD v = 0, sz = sizeof(v);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        if (RegQueryValueExW(k, L"BrScene", NULL, NULL, (LPBYTE)&v, &sz) != ERROR_SUCCESS) v = 0;
        RegCloseKey(k);
    }
    if (v == 3) v = 2;      // 已撤掉的「代码」档，折叠到 GitHub（两者都是 GitHub 浅色 + 宽字号）
    if (v == 5) v = 1;      // 已撤掉的「极简」档，折叠到深度浏览（都是去装饰纯白）
    return (v <= 6) ? (int)v : 0;
}
static void BrSceneSetReg(int s) {
    if (s == 3) s = 2;                              // 已撤掉的档位永不落库，避免下一轮又从注册表读回来
    if (s == 5) s = 1;
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) == ERROR_SUCCESS) {
        DWORD v = (DWORD)s;
        RegSetValueExW(k, L"BrScene", 0, REG_DWORD, (LPBYTE)&v, sizeof(v)); RegCloseKey(k);
    }
}
// 纯色模式：去掉装饰（卡片描边、星标、工具圆钮、书签栏、橙色强调）
static bool BrSceneBare() { return g_brScene == 1 || g_brScene == 5; }
static bool BrSceneDark() { return g_brScene == 2 || g_brScene == 4; }
static Color BrBg() {
    if (g_brScene == 2) return Color(255, 13, 17, 23);      // GitHub 暗色
    if (g_brScene == 4) return Color(255, 32, 33, 36);      // 夜间
    if (g_brScene == 3) return Color(255, 246, 248, 250);   // 代码（GitHub 浅色）
    return Color(255, 255, 255, 255);                        // 深度浏览 / 极简：纯白
}
static Color BrText() {
    if (g_brScene == 2) return Color(255, 201, 209, 217);
    if (g_brScene == 4) return Color(255, 232, 234, 237);
    if (g_brScene == 3) return Color(255, 36, 41, 46);
    return Color(255, 60, 60, 60);
}
static Color BrSub() {
    if (g_brScene == 2) return Color(255, 139, 148, 158);
    if (g_brScene == 4) return Color(255, 154, 160, 166);
    if (g_brScene == 3) return Color(255, 110, 118, 129);
    return Color(255, 130, 130, 130);
}
static Color BrAccent() {
    if (g_brScene == 2) return Color(255, 35, 134, 54);     // GitHub 绿
    if (g_brScene == 3) return Color(255, 9, 105, 218);     // GitHub 蓝
    if (g_brScene == 4) return Color(255, 138, 180, 248);   // 夜间蓝
    return Color(255, 140, 140, 140);                        // 无彩色强调
}
static Color BrLine() {
    if (g_brScene == 2) return Color(255, 48, 54, 61);
    if (g_brScene == 4) return Color(255, 60, 64, 67);
    if (g_brScene == 3) return Color(255, 208, 215, 222);
    return Color(255, 228, 228, 228);
}
static Color BrCard() {
    if (g_brScene == 2) return Color(255, 22, 27, 34);
    if (g_brScene == 4) return Color(255, 41, 42, 45);
    if (g_brScene == 3) return Color(255, 255, 255, 255);
    return Color(255, 255, 255, 255);
}
static std::wstring BrChromeFont() { return (g_brScene == 3) ? L"Consolas" : L"Microsoft YaHei UI"; }

// 右上角三个窗口钮（0=关闭 1=最大化 2=最小化）：渲染与命中共用同一套 DPI 尺寸与同一行中心线。
// 原来最小化/最大化用裸像素、关闭用 BrS 缩放，高 DPI 下三者高低不齐、叉号也偏出圆环中心。
static RECT BrWinBtnRect(int w, int idx) {
    // 重排：三钮做成等宽独立热区（38×26，间距 3），右留 10，
    // 关闭钮与最大化钮之间不再共用一个大圆底，视觉上更接近 Win11 / Edge 的标题栏按钮。
    int bw = BrS(38), bh = BrS(26), gap = BrS(3), top = BrS(4);
    int right = w - BrS(10);
    int x = right - bw - idx * (bw + gap);
    return { x, top, x + bw, top + bh };
}

// 工具条按钮矩形（idx 0 最右，步长 46）：整排左移一格，把最右让给「…」功能面板钮
static RECT BrToolBtn(int w, int idx) {
    int x = w - BrS(52) - BrS(46) - idx * BrS(46);
    return { x, BrS(35), x + BrS(42), BrS(64) };
}
// 最右侧「…」钮（Edge 式溢出菜单 / 侧边栏入口）
static RECT BrMoreBtn(int w) {
    int x = w - BrS(52);
    return { x, BrS(35), x + BrS(42), BrS(64) };
}

// 地址栏左侧导航钮（0=后退 1=前进 2=回新建标签页 3=刷新）：渲染与命中共用
static RECT BrNavBtnRect(int /*w*/, int idx) {
    int bw = BrS(28), bh = BrS(26), gap = BrS(4);
    int x = BrS(10) + idx * (bw + gap);
    int y = BrS(37);
    return { x, y, x + bw, y + bh };
}
// 地址行可用区间（不含具体输入框）：从导航钮右侧到工具钮左侧
static RECT BrAddrZone(int w) {
    int left = BrS(148);
    int right = w - BrS(300);   // 右侧给 5 个工具钮 + 「…」 钮留位
    int minW = BrS(140);
    if (right < left + minW) right = left + minW;
    int edge = w - BrS(12);
    if (right > edge) right = edge;
    if (right < left) right = left;
    return { left, BrS(35), right, BrS(65) };
}
// 右半：搜索框（关键词搜索，走默认引擎）——先声明，供 BrUrlRect 计算左半右边界
static RECT BrSearchRect(int w);
// 网址框左侧：收藏夹星标钮（点一下把当前页加进收藏夹）
static RECT BrStarRect(int /*w*/) {
    return { BrS(146), BrS(35), BrS(178), BrS(66) };
}
// 左半：网址框（只认网址）
static RECT BrUrlRect(int w) {
    RECT z = BrAddrZone(w);
    RECT s = BrSearchRect(w);
    int left = z.left + BrS(34);   // 给左侧星标钮让位
    int right = s.left - BrS(8);
    if (right < left + BrS(80)) right = left + BrS(80);
    return { left, z.top, right, z.bottom };
}
// 右半：搜索框（关键词搜索，走默认引擎）
static RECT BrSearchRect(int w) {
    RECT z = BrAddrZone(w);
    int span = z.right - z.left;
    int left = z.left + span / 2 + BrS(4);
    int minW = BrS(150);
    if (z.right - left < minW) left = z.right - minW;
    if (left < z.left + BrS(120)) left = z.left + BrS(120);
    if (left > z.right) left = z.right;
    return { left, z.top, z.right, z.bottom };
}

// ---- 标签条几何与操作 ----
static const int TAB_W0 = 176, TAB_H0 = 26, TAB_Y0 = 7, TAB_GAP0 = 6;
static const int LOGO_W0 = 36;

// 标签宽度自适应：标签多了整体收窄，保证标签条永远放得下（原来固定 176，开 8 个就画到面板外被三窗钮压住）
static int PetTabW() {
    int n = (int)g_tabs.size(); if (n < 1) n = 1;
    int gap = BrS(TAB_GAP0), full = BrS(TAB_W0);
    if (!g_tabBarW) return full;
    int avail = g_tabBarW - BrS(LOGO_W0) - BrS(150);   // 右侧给三窗钮留位
    int w = (avail - n * gap) / n;
    if (w > full) w = full;
    if (w < BrS(72)) w = BrS(72);
    return w;
}
static RECT PetTabRect(int i) {
    int tw = PetTabW();
    int x = BrS(LOGO_W0) + i * (tw + BrS(TAB_GAP0));
    return { x, BrS(TAB_Y0), x + tw, BrS(TAB_Y0) + BrS(TAB_H0) };
}
static RECT PetTabCloseRect(const RECT& r) {
    return { r.right - BrS(22), r.top + BrS(4), r.right - BrS(4), r.bottom - BrS(4) };
}
static RECT PetNewTabRect() {
    int tw = PetTabW();
    int x = BrS(LOGO_W0) + (int)g_tabs.size() * (tw + BrS(TAB_GAP0));
    return { x, BrS(TAB_Y0), x + BrS(28), BrS(TAB_Y0) + BrS(TAB_H0) };
}

// ---- 书签栏（地址栏下方常驻一排收藏站点） ----
// 只有“开着书签栏开关 + 至少一条收藏”时才占高度，否则网页区直接回到 66，不多留一条空白
static int BrFavH() {
    return (BrowserFavBarVisible() && BrowserFavCount() > 0) ? BrS(26) : 0;
}
static const int FAV_PILL_W0 = 96, FAV_PILL_H0 = 20, FAV_PILL_GAP0 = 6;
static RECT BrFavPillRect(int idx) {
    int x = BrS(10) + idx * (BrS(FAV_PILL_W0) + BrS(FAV_PILL_GAP0));
    int y = BrS(69);
    return { x, y, x + BrS(FAV_PILL_W0), y + BrS(FAV_PILL_H0) };
}

static void SyncCurTab() {
    if (g_curTab < 0 || g_curTab >= (int)g_tabs.size()) return;
    const wchar_t* u = BrowserSheetUrl();
    const wchar_t* t = BrowserSheetTitle();
    g_tabs[g_curTab].url = (u && u[0]) ? u : L"";
    // 空地址 / about:xxx 就是「还没导航」的起始页，标题必须留「新建标签页」，
    // 不能让首页的 <title>大橘浏览器</title> 反过来把标签名顶掉（用户实测提过）。
    bool homeish = !(u && u[0]) || wcsncmp(u, L"about:", 6) == 0;
    g_tabs[g_curTab].title = (homeish || !(t && t[0])) ? L"新建标签页" : t;
}
static void NavigateTab(const PetTab& t) {
    if (!t.url.empty() && t.url.find(L"://") != std::wstring::npos)
        BrowserNavigate(t.url.c_str());
    else
        BrowserNavigate(L"");
}
// 切标签统一入口：除了告诉浏览器“这张标签要不要无痕”，还要保证 controller 模式对得上。
// 真无痕靠 WebView2 的 InPrivate controller（独立 Cookie/缓存/登录态），一个 controller
// 只能是一种模式，所以普通↔无痕跨模式切换时要重建 controller（外壳拿不到内核内部时序，
// 交给浏览器侧延时重建并自行恢复地址）。
static void ApplyTabMode(const PetTab& t) {
    BrowserSetTabIncognito(t.incognito);
    if (!BrowserControllerModeMatches(t.incognito)) {
        BrowserSwitchIncognito(t.incognito, t.url.c_str());
        return;
    }
    NavigateTab(t);
}
static void AddBrowserTab() {
    if ((int)g_tabs.size() >= TAB_MAX) { ShowBubble(L"标签开太多啦喵，先关几个吧", 150); return; }
    SyncCurTab();
    g_tabs.push_back(PetTab());
    g_curTab = (int)g_tabs.size() - 1;
    ApplyTabMode(g_tabs[g_curTab]);
    if (g_brAddrEdit) { SetFocus(g_brAddrEdit); SendMessageW(g_brAddrEdit, EM_SETSEL, 0, 0); }   // 新标签直接聚焦地址栏（真浏览器习惯）
}
// 无痕标签页：只让*这一张*标签无痕，别的标签照旧（以前是翻全局开关，一开全都变无痕）
static void AddBrowserIncognitoTab() {
    if ((int)g_tabs.size() >= TAB_MAX) { ShowBubble(L"标签开太多啦喵，先关几个吧", 150); return; }
    SyncCurTab();
    PetTab t;
    t.incognito = true;
    t.title = L"无痕标签页";
    g_tabs.push_back(t);
    g_curTab = (int)g_tabs.size() - 1;
    ApplyTabMode(g_tabs[g_curTab]);   // 起始页：不显示最近访问、不读历史；Cookie 走独立 InPrivate
    if (g_brAddrEdit) { SetFocus(g_brAddrEdit); SendMessageW(g_brAddrEdit, EM_SETSEL, 0, 0); }
}
static void AddBrowserTabUrl(const wchar_t* url) {   // 指定地址的新标签（中键点书签等）
    if ((int)g_tabs.size() >= TAB_MAX) { ShowBubble(L"标签开太多啦喵，先关几个吧", 150); return; }
    SyncCurTab();
    g_tabs.push_back(PetTab());
    g_curTab = (int)g_tabs.size() - 1;
    if (url && url[0]) {
        g_tabs[g_curTab].url = url;
        g_tabs[g_curTab].title = url;
        ApplyTabMode(g_tabs[g_curTab]);
    } else {
        BrowserSetTabIncognito(false);
        BrowserNavigate(L"");
        if (g_brAddrEdit) { SetFocus(g_brAddrEdit); SendMessageW(g_brAddrEdit, EM_SETSEL, 0, 0); }
    }
}
static void ActivateBrowserTab(int i) {
    if (i < 0 || i >= (int)g_tabs.size() || i == g_curTab) return;
    SyncCurTab();
    g_curTab = i;
    if (g_tabs[i].sleeping) {         // 休眠标签：唤醒（恢复地址与标题，再重新加载）
        g_tabs[i].sleeping = false;
        g_tabs[i].url = g_tabs[i].sleepUrl;
        g_tabs[i].title = g_tabs[i].sleepTitle.empty() ? L"新建标签页" : g_tabs[i].sleepTitle;
        g_tabs[i].sleepUrl.clear();
        g_tabs[i].sleepTitle.clear();
    }
    ApplyTabMode(g_tabs[i]);   // 含 controller 模式切换：进/出无痕标签都要保证 Cookie 隔离对得上
}

// 休眠标签页：把地址与标题存起来、从活动状态里摘出去（置灰显示），点一下即唤醒恢复。
// 之前只有 sleeping 字段和置灰配色，双击除了变灰什么也没发生，等于没有这个功能。
static void SleepBrowserTab(int i) {
    if (i < 0 || i >= (int)g_tabs.size() || g_tabs[i].sleeping) return;
    if (i == g_curTab) {
        SyncCurTab();
        // 先记下当前页面，再开一张新的首页标签顶上去（只有一张标签时尤其要这样，否则会丢掉页面）
        std::wstring su = g_tabs[i].url, st = g_tabs[i].title;
        g_tabs.push_back(PetTab());
        int ni = (int)g_tabs.size() - 1;
        g_curTab = ni;
        g_tabs[i].sleeping = true;
        g_tabs[i].url.clear();
        g_tabs[i].title = L"休眠的标签页";
        g_tabs[i].sleepUrl = su;
        g_tabs[i].sleepTitle = st;
        BrowserNavigate(L"");
    } else {
        g_tabs[i].sleepUrl = g_tabs[i].url;
        g_tabs[i].sleepTitle = g_tabs[i].title;
        g_tabs[i].url.clear();
        g_tabs[i].title = L"休眠的标签页";
        g_tabs[i].sleeping = true;
    }
}
// 最近关闭的标签（Ctrl+Shift+T 逐个找回；只记真实网页，最多 10 条）
struct ClosedTab { std::wstring url, title; };
static std::vector<ClosedTab> g_closedTabs;
static void PushClosedTab(const PetTab& t) {
    std::wstring u = t.sleeping ? t.sleepUrl : t.url;
    std::wstring ti = t.sleeping ? t.sleepTitle : t.title;
    if (u.find(L"://") == std::wstring::npos) return;      // 空白页/内置页不记
    g_closedTabs.push_back({ u, ti });
    if (g_closedTabs.size() > 10) g_closedTabs.erase(g_closedTabs.begin());
}
static bool ReopenClosedTab() {
    if (g_closedTabs.empty()) { ShowBubble(L"没有可恢复的标签喵", 90); return false; }
    ClosedTab c = g_closedTabs.back(); g_closedTabs.pop_back();
    if ((int)g_tabs.size() >= TAB_MAX) { ShowBubble(L"标签开太多啦喵，先关几个吧", 150); return false; }
    g_tabs.push_back(PetTab());
    g_curTab = (int)g_tabs.size() - 1;
    g_tabs[g_curTab].url = c.url; g_tabs[g_curTab].title = c.title.empty() ? c.url : c.title;
    NavigateTab(g_tabs[g_curTab]);
    ShowBubble(L"已恢复刚关闭的标签", 120);
    return true;
}

// 标签右键菜单：关闭本标签 / 关闭其他 / 关闭右侧 / 复制链接（真浏览器习惯）
static void CloseBrowserTab(int i);
static bool BrTabMenu(HWND hwnd, POINT pt, int idx) {
    if (idx < 0 || idx >= (int)g_tabs.size()) return false;
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, 1290, L"关闭本标签");
    AppendMenuW(m, MF_STRING, 1291, L"关闭其他标签");
    AppendMenuW(m, MF_STRING, 1292, L"关闭右侧标签");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 1293, L"复制本标签链接");
    int cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
                                   pt.x, pt.y, 0, hwnd, nullptr);
    DestroyMenu(m);
    if (!cmd) return true;
    if (cmd == 1293) {                          // 只复制地址，不动标签
        std::wstring u = g_tabs[idx].sleeping ? g_tabs[idx].sleepUrl : g_tabs[idx].url;
        if (u.empty()) { ShowBubble(L"这个标签还没有链接喵", 120); return true; }
        if (OpenClipboard(hwnd)) {
            EmptyClipboard();
            HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, (u.size() + 1) * sizeof(wchar_t));
            if (hg) {
                void* p = GlobalLock(hg);
                if (p) { memcpy(p, u.c_str(), (u.size() + 1) * sizeof(wchar_t)); GlobalUnlock(hg); }
                SetClipboardData(CF_UNICODETEXT, hg);
            }
            CloseClipboard();
        }
        ShowBubble(L"链接已复制", 120);
        return true;
    }
    if (cmd == 1290) {                          // 关闭本标签
        CloseBrowserTab(idx);
    } else {                                    // 关其他 / 关右侧：先记下要关的，再从后往前删
        std::vector<int> kill;
        for (int i = 0; i < (int)g_tabs.size(); ++i) {
            if (i == idx) continue;
            if (cmd == 1291 || i > idx) kill.push_back(i);
        }
        for (int k = (int)kill.size() - 1; k >= 0; --k) PushClosedTab(g_tabs[kill[k]]);
        for (int k = (int)kill.size() - 1; k >= 0; --k) g_tabs.erase(g_tabs.begin() + kill[k]);
        if (g_tabs.size() > 1) g_curTab = 0;
        else g_curTab = 0;
        NavigateTab(g_tabs[0]);
    }
    InvalidateRect(hwnd, nullptr, FALSE);
    UpdateWindow(hwnd);
    return true;
}

static void CloseBrowserTab(int i) {
    if (i < 0 || i >= (int)g_tabs.size()) return;
    PushClosedTab(g_tabs[i]);                               // 关之前先记，Ctrl+Shift+T 能找回来
    g_tabs.erase(g_tabs.begin() + i);
    if (g_tabs.empty()) {
        g_tabs.push_back(PetTab());
        g_curTab = 0;
        BrowserSetTabIncognito(false);
        BrowserNavigate(L"");
    } else {
        g_curTab = (i >= (int)g_tabs.size()) ? (int)g_tabs.size() - 1 : i;
        ApplyTabMode(g_tabs[g_curTab]);   // 关掉无痕标签后，落到的那张标签按它自己的模式走（跨模式会重建 controller）
    }
}

// ---- 工作区（标签总览页）与浏览器模块的数据接口 ----
static std::wstring HtmlEsc(const std::wstring& s) {
    std::wstring o;
    for (wchar_t c : s) {
        if (c == L'&') o += L"&amp;";
        else if (c == L'<') o += L"&lt;";
        else if (c == L'>') o += L"&gt;";
        else if (c == L'"') o += L"&quot;";
        else if (c == L'\'') o += L"&#39;";
        else o += c;
    }
    return o;
}

static std::wstring g_tabRowsBuf;
static const wchar_t* BrTabRowsCb(void*) {
    g_tabRowsBuf.clear();
    for (int i = 0; i < (int)g_tabs.size(); ++i) {
        const PetTab& t = g_tabs[i];
        bool cur = (i == g_curTab);
        std::wstring title = t.sleeping ? (L"休眠 · " + (t.sleepTitle.empty() ? L"标签页" : t.sleepTitle))
                                       : (t.title.empty() ? L"新建标签页" : t.title);
        std::wstring url = t.sleeping ? t.sleepUrl : t.url;
        if (cur) title = L"[当前] " + title;
        std::wstring idx = std::to_wstring(i);
        g_tabRowsBuf += L"<div class=\"row\"><div class=\"txt\"><b>" + HtmlEsc(title) +
                        L"</b><span>" + HtmlEsc(url.empty() ? L"新标签页（无地址）" : url) + L"</span></div>";
        if (!cur) {
            g_tabRowsBuf += L"<button onclick=\"window.chrome.webview.postMessage('tab:switch:" + idx + L"')\">切换</button>";
        }
        g_tabRowsBuf += L"<button onclick=\"window.chrome.webview.postMessage('tab:sleep:" + idx + L"')\">" +
                        std::wstring(t.sleeping ? L"唤醒" : L"休眠") + L"</button>";
        if (g_tabs.size() > 1) {
            g_tabRowsBuf += L"<button onclick=\"window.chrome.webview.postMessage('tab:close:" + idx + L"')\">关闭</button>";
        }
        g_tabRowsBuf += L"</div>";
    }
    return g_tabRowsBuf.c_str();
}

static bool BrTabActCb(const wchar_t* msg, void*) {
    std::wstring m = msg ? msg : L"";
    if (m == L"tab:new") {
        if ((int)g_tabs.size() >= TAB_MAX) { ShowBubble(L"标签开太多啦喵，先关几个吧", 150); return true; }
        AddBrowserTab();                      // 新标签自带空白页，不再把总览页盖回去
        InvalidateRect(FindWindowW(L"DajuSheetWnd", nullptr), nullptr, FALSE);
        return true;
    }
    if (m == L"tab:refresh") { BrowserShowBuiltin(L"workspace"); return true; }
    int idx = -1;
    bool isSwitch = false, isClose = false;
    if (m.rfind(L"tab:switch:", 0) == 0) { idx = _wtoi(m.c_str() + 11); isSwitch = true; }
    else if (m.rfind(L"tab:close:", 0) == 0) { idx = _wtoi(m.c_str() + 10); isClose = true; }
    else if (m.rfind(L"tab:sleep:", 0) == 0) idx = _wtoi(m.c_str() + 10);
    if (idx < 0 || idx >= (int)g_tabs.size()) return true;
    if (isSwitch) {
        ActivateBrowserTab(idx);
        return true;                          // 切换后直接看那个标签的页面，不再把总览页盖上去
    } else if (isClose) {
        CloseBrowserTab(idx);
    } else {
        SleepBrowserTab(idx);                 // 同一个入口：休眠 / 唤醒
    }
    BrowserShowBuiltin(L"workspace");          // 关闭/休眠后刷新总览页
    HWND sheet = FindWindowW(L"DajuSheetWnd", nullptr);
    if (sheet) InvalidateRect(sheet, nullptr, FALSE);
    return true;
}

// 会话记忆：把当前标签串成 "url|title" 多行写回浏览器模块（关闭面板时调用）
static void SaveBrowserSession() {
    if (!BrowserSessionOn()) { BrowserSaveSession(L""); return; }
    std::wstring lines;
    for (const auto& t : g_tabs) {
        std::wstring u = t.sleeping ? t.sleepUrl : t.url;
        std::wstring ti = t.sleeping ? t.sleepTitle : t.title;
        if (u.find(L"://") == std::wstring::npos) continue;   // 空白页/内置页不记
        if (!lines.empty()) lines += L"\n";
        lines += u + L"|" + ti;
    }
    BrowserSaveSession(lines.c_str());
}

// 网页里按快捷键（Ctrl+T/W/L…）时内核把事件回流到这里，外壳照做了再交回页面
static void BrKeyCb(const wchar_t* code, void*) {
    if (!code) return;
    std::wstring c = code;
    HWND w = FindWindowW(L"DajuSheetWnd", L"大橘浏览器");
    if (c == L"tab:new") {
        AddBrowserTab();
        if (w) { InvalidateRect(w, nullptr, FALSE); if (g_brAddrEdit) SetFocus(g_brAddrEdit); }
    } else if (c == L"tab:reopen") {
        ReopenClosedTab();
        if (w) InvalidateRect(w, nullptr, FALSE);
    } else if (c == L"tab:close") {
        if (g_tabs.size() > 1) CloseBrowserTab(g_curTab);
        else if (w) PostMessageW(w, WM_COMMAND, IDC_BR_CLOSE, 0);
        if (w) InvalidateRect(w, nullptr, FALSE);
    } else if (c == L"tab:next") {
        if (!g_tabs.empty()) ActivateBrowserTab((g_curTab + 1) % (int)g_tabs.size());
        if (w) InvalidateRect(w, nullptr, FALSE);
    } else if (c.compare(0, 10, L"tab:index:") == 0) {
        int idx = _wtoi(c.c_str() + 10) - 1;
        if (idx >= 0 && idx < (int)g_tabs.size()) ActivateBrowserTab(idx);
        if (w) InvalidateRect(w, nullptr, FALSE);
    } else if (c == L"addr") {
        if (g_brAddrEdit && w) { SetForegroundWindow(w); SetFocus(g_brAddrEdit); SendMessageW(g_brAddrEdit, EM_SETSEL, 0, -1); }
    } else if (c == L"fav:add") {
        const wchar_t* curl = BrowserSheetUrl();
        if (curl && wcsstr(curl, L"://")) { if (!BrowserAddFavoriteCurrent()) ShowBubble(L"这个页面已经收藏过了喵", 150); }
        else ShowBubble(L"当前页还不能收藏喵", 150);
    }
}

// 页面里点链接要求“新窗口打开”（target=_blank / Ctrl+点击）→ 开新标签页，而不是弹独立窗口
static void BrNewTabCb(const wchar_t* url, void*) {
    if (!url || !url[0]) return;
    if ((int)g_tabs.size() >= TAB_MAX) { ShowBubble(L"标签开太多啦喵，先关几个吧", 150); return; }
    SyncCurTab();
    PetTab t;
    t.url = url;
    t.title = L"新建标签页";
    g_tabs.push_back(t);
    g_curTab = (int)g_tabs.size() - 1;
    BrowserNavigate(url);
    HWND sheet = FindWindowW(L"DajuSheetWnd", nullptr);
    if (sheet) InvalidateRect(sheet, nullptr, FALSE);
}

// 浏览器要“叫一声”（如自动填充询问）→ 播本体内置喵叫；不播人声 TTS。
// 走 PlayMeow() 的主动交互分支：不受“自动猫叫”开关与免打扰时段影响，但仍受全局静音控制。
static void BrMeowCb(void*) {
    PlayMeow();
}

// Agent 授权确认。三种模式里只要判定结果需要用户点头，就弹这块大橘自绘面板：
//   允许一次 / 绝对不允许（记住，同类不再问）/ 取消（这次不放行，也不记）
// 不用系统 MessageBox，保持大橘暖色外观；一眼能看清“谁要对什么动作放行”。
static HWND g_agentAskWnd = nullptr;
static int  g_agentAskAct = -1;
static std::wstring g_agentAskName, g_agentAskDetail;

static int AgentAskBtnAt(POINT pt, int w, int h) {
    int y = h - 62, x = 22;
    RECT a = { x, y, x + 132, y + 36 };                  if (PtInRect(&a, pt)) return 0;   // 允许一次
    RECT b = { x + 144, y, x + 144 + 176, y + 36 };      if (PtInRect(&b, pt)) return 1;   // 绝对不允许（记住）
    RECT c = { x + 332, y, x + 332 + 96, y + 36 };       if (PtInRect(&c, pt)) return 2;   // 取消
    RECT d = { w - 42, 8, w - 10, 38 };                  if (PtInRect(&d, pt)) return 2;   // 右上关闭
    return -1;
}

static void AgentAskFinish(int allow, int remember) {
    if (g_agentAskWnd) { DestroyWindow(g_agentAskWnd); g_agentAskWnd = nullptr; }
    g_agentAskAct = -1;
    BrowserAgentAnswer(allow, remember);
}

static void AgentAskPaint(HWND hwnd, HDC dc) {
    RECT rc; GetClientRect(hwnd, &rc);
    HBRUSH bg = CreateSolidBrush(RGB(255, 250, 244));
    FillRect(dc, &rc, bg);
    DeleteObject(bg);
    SetBkMode(dc, TRANSPARENT);

    HFONT fb = CreateFontW(-17, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    HFONT fn = CreateFontW(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    HFONT old = (HFONT)SelectObject(dc, fb);
    SetTextColor(dc, RGB(45, 35, 24));
    RECT tr = { 22, 14, rc.right - 60, 46 };
    DrawTextW(dc, L"大橘 · Agent 授权", -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    // 关闭叉
    SetTextColor(dc, RGB(150, 130, 110));
    RECT xr = { rc.right - 42, 8, rc.right - 10, 38 };
    DrawTextW(dc, L"✕", -1, &xr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    SelectObject(dc, fn);
    SetTextColor(dc, RGB(120, 100, 82));
    RECT ar = { 22, 50, rc.right - 22, 74 };
    std::wstring line1 = L"动作：" + (g_agentAskName.empty() ? std::wstring(L"操作") : g_agentAskName) +
                        L"　大橘 AI 想现在执行";
    DrawTextW(dc, line1.c_str(), -1, &ar, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    SetTextColor(dc, RGB(60, 48, 36));
    RECT dr = { 22, 78, rc.right - 22, 132 };
    DrawTextW(dc, g_agentAskDetail.c_str(), -1, &dr, DT_LEFT | DT_WORDBREAK | DT_EDITCONTROL);

    SetTextColor(dc, RGB(138, 122, 106));
    RECT nr = { 22, 128, rc.right - 22, rc.bottom - 70 };
    DrawTextW(dc, L"允许一次：这次执行就放行；\n绝对不允许：记住，同类操作以后直接拒；\n取消：这次不执行、也不记。",
              -1, &nr, DT_LEFT | DT_WORDBREAK);

    // 按钮
    int y = rc.bottom - 62, x = 22;
    struct Btn { int id; int left, right; const wchar_t* t; bool primary; };
    Btn bs[3] = {
        { 0, x,           x + 132,        L"允许一次",       true  },
        { 1, x + 144,     x + 144 + 176,  L"绝对不允许并记住", false },
        { 2, x + 332,     x + 332 + 96,   L"取消",           false },
    };
    SelectObject(dc, fn);
    for (int i = 0; i < 3; ++i) {
        RECT br = { bs[i].left, y, bs[i].right, y + 36 };
        HBRUSH bb = CreateSolidBrush(bs[i].primary ? RGB(235, 120, 60) : RGB(246, 238, 228));
        HPEN bp = CreatePen(PS_SOLID, 1, bs[i].primary ? RGB(235, 120, 60) : RGB(232, 216, 198));
        HBRUSH ob = (HBRUSH)SelectObject(dc, bb);
        HPEN op = (HPEN)SelectObject(dc, bp);
        RoundRect(dc, br.left, br.top, br.right, br.bottom, 12, 12);
        SelectObject(dc, ob); SelectObject(dc, op);
        DeleteObject(bb); DeleteObject(bp);
        SetTextColor(dc, bs[i].primary ? RGB(255, 255, 255) : RGB(120, 96, 74));
        DrawTextW(dc, bs[i].t, -1, &br, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    SelectObject(dc, old);
    DeleteObject(fb);
    DeleteObject(fn);
}

static LRESULT CALLBACK AgentAskProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            RECT rc; GetClientRect(hwnd, &rc);
            if (rc.right == 0) { rc.right = 480; rc.bottom = 246; }
            HRGN rgn = CreateRoundRectRgn(0, 0, rc.right + 1, rc.bottom + 1, 18, 18);
            SetWindowRgn(hwnd, rgn, TRUE);
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            AgentAskPaint(hwnd, dc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_LBUTTONUP: {
            POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            RECT rc; GetClientRect(hwnd, &rc);
            int b = AgentAskBtnAt(pt, rc.right, rc.bottom);
            if (b == 0) AgentAskFinish(1, 0);
            else if (b == 1) AgentAskFinish(0, 1);
            else if (b == 2) AgentAskFinish(0, 0);
            return 0;
        }
        case WM_DESTROY:
            if (g_agentAskWnd == hwnd) g_agentAskWnd = nullptr;
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ============================================================
// 首启三屏引导：第一次打开时弹一张 3 页小卡片，讲清怎么用。
// 独立窗口，不动主面板，也不改既有布局；点「开始使用」或「跳过」写注册表标记，之后不再出现。
// ============================================================
static HWND g_guideWnd = nullptr;
static int  g_guidePage = 0;
static bool GuideDoneRead() { return RegGetStrInt(L"GuideDone", 0) != 0; }

static std::wstring GuideBody(int page) {
    switch (page) {
        case 0:
            return L"我是大橘，从今天起住在你的桌面上。\n\n左键拖着我走，右键叫出小菜单；\n摸我的头会呼噜，太久不理我我会自己溜达。\n\n（这一页只出现一次，之后随时能在大面板里找回。）";
        case 1:
            return L"左键点我会展开大面板：上面是待办、番茄钟、天气和便签，\n下面一排是工具，「系统与安全」里有检查更新、清理和备份。\n\n桌面快捷方式里还有一个「大橘菜单」，不点我也能开。";
        default:
            return L"我的数据都在 data 目录，每天第一次启动会自己存一份快照，最多留 3 份。\n想搬去别的电脑：在「系统与安全」里点「导出备份」存成 zip，到新机器点「导入数据」就能恢复。\n\n准备好了，开始用吧。";
    }
}
static const wchar_t* kGuideTitles[3] = { L"第一次见面", L"怎么用我", L"数据与搬家" };

static int GuideBtnAt(int mx, int my, int w, int h, double k) {
    int by = h - (int)(58 * k);
    int bh = (int)(38 * k);
    if (my < by || my > by + bh) return -1;
    if (mx >= (int)(24 * k) && mx <= (int)(24 * k) + (int)(96 * k)) return 0;              // 跳过
    int pr = w - (int)(24 * k), pl = pr - (int)(150 * k);
    if (mx >= pl && mx <= pr) return 1;                                                    // 下一页/开始使用
    return -1;
}

static void GuidePaint(HWND hwnd, HDC dc) {
    RECT rc; GetClientRect(hwnd, &rc);
    double k = (double)GetDpiForWindow(hwnd) / 96.0; if (k <= 0) k = 1.0;
    HBRUSH bg = CreateSolidBrush(RGB(255, 250, 244));
    FillRect(dc, &rc, bg);
    DeleteObject(bg);
    SetBkMode(dc, TRANSPARENT);

    HFONT fb = CreateFontW(-(int)(18 * k), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    HFONT fn = CreateFontW(-(int)(14 * k), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    HFONT old = (HFONT)SelectObject(dc, fb);
    SetTextColor(dc, RGB(45, 35, 24));
    RECT tr = { (int)(24 * k), (int)(16 * k), rc.right - (int)(90 * k), (int)(50 * k) };
    std::wstring title = std::wstring(L"大橘 · ") + kGuideTitles[g_guidePage < 3 ? g_guidePage : 2];
    DrawTextW(dc, title.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    SelectObject(dc, fn);
    SetTextColor(dc, RGB(150, 130, 110));
    wchar_t pg[16]; swprintf(pg, 16, L"%d / 3", g_guidePage + 1);
    RECT pr = { rc.right - (int)(80 * k), (int)(18 * k), rc.right - (int)(24 * k), (int)(48 * k) };
    DrawTextW(dc, pg, -1, &pr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

    SetTextColor(dc, RGB(60, 48, 36));
    RECT br = { (int)(24 * k), (int)(58 * k), rc.right - (int)(24 * k), rc.bottom - (int)(72 * k) };
    DrawTextW(dc, GuideBody(g_guidePage).c_str(), -1, &br, DT_LEFT | DT_WORDBREAK | DT_EDITCONTROL);

    int by = rc.bottom - (int)(58 * k), bh = (int)(38 * k);
    // 跳过（次要）
    RECT sr = { (int)(24 * k), by, (int)(24 * k) + (int)(96 * k), by + bh };
    HBRUSH sb = CreateSolidBrush(RGB(246, 238, 228));
    HPEN sp = CreatePen(PS_SOLID, 1, RGB(232, 216, 198));
    HBRUSH ob = (HBRUSH)SelectObject(dc, sb); HPEN op = (HPEN)SelectObject(dc, sp);
    RoundRect(dc, sr.left, sr.top, sr.right, sr.bottom, (int)(12 * k), (int)(12 * k));
    SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(sb); DeleteObject(sp);
    SetTextColor(dc, RGB(140, 116, 94));
    DrawTextW(dc, L"跳过", -1, &sr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    // 主按钮
    int prr = rc.right - (int)(24 * k), pll = prr - (int)(150 * k);
    RECT nr = { pll, by, prr, by + bh };
    HBRUSH nb = CreateSolidBrush(RGB(235, 120, 60));
    HPEN np = CreatePen(PS_SOLID, 1, RGB(235, 120, 60));
    ob = (HBRUSH)SelectObject(dc, nb); op = (HPEN)SelectObject(dc, np);
    RoundRect(dc, nr.left, nr.top, nr.right, nr.bottom, (int)(12 * k), (int)(12 * k));
    SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(nb); DeleteObject(np);
    SetTextColor(dc, RGB(255, 255, 255));
    DrawTextW(dc, (g_guidePage >= 2) ? L"开始使用" : L"下一页", -1, &nr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    SelectObject(dc, old);
    DeleteObject(fb);
    DeleteObject(fn);
}

static void GuideSetRgn(HWND hwnd) {
    RECT rc; GetClientRect(hwnd, &rc);
    if (rc.right <= 0 || rc.bottom <= 0) return;
    double k = (double)GetDpiForWindow(hwnd) / 96.0; if (k <= 0) k = 1.0;
    int r = (int)(20 * k);
    SetWindowRgn(hwnd, CreateRoundRectRgn(0, 0, rc.right + 1, rc.bottom + 1, r, r), TRUE);
}

static LRESULT CALLBACK GuideProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            RECT rc; GetClientRect(hwnd, &rc);
            if (rc.right == 0) { rc.right = 500; rc.bottom = 330; }
            GuideSetRgn(hwnd);
            return 0;
        }
        // DPI/尺寸变化后圆角区必须按新尺寸重建，否则 150% 缩放下右下角被裁掉
        case WM_SIZE:
        case WM_DPICHANGED:
            GuideSetRgn(hwnd);
            InvalidateRect(hwnd, NULL, TRUE);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd, &ps);
            GuidePaint(hwnd, dc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_LBUTTONUP: {
            RECT rc; GetClientRect(hwnd, &rc);
            double k = (double)GetDpiForWindow(hwnd) / 96.0; if (k <= 0) k = 1.0;
            int b = GuideBtnAt(GET_X_LPARAM(lp), GET_Y_LPARAM(lp), rc.right, rc.bottom, k);
            if (b == 0) {                                     // 跳过：同样写标记，用户明确表示不想看
                RegSetStrInt(L"GuideDone", 1);
                DestroyWindow(hwnd);
            } else if (b == 1) {
                if (g_guidePage >= 2) { RegSetStrInt(L"GuideDone", 1); DestroyWindow(hwnd); }
                else { g_guidePage++; InvalidateRect(hwnd, NULL, TRUE); }
            }
            return 0;
        }
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) { RegSetStrInt(L"GuideDone", 1); DestroyWindow(hwnd); }
            return 0;
        case WM_DESTROY:
            if (g_guideWnd == hwnd) g_guideWnd = nullptr;
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void GuideShow() {
    if (g_guideWnd && IsWindow(g_guideWnd)) return;
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc = { sizeof(wc) };
        wc.lpfnWndProc = GuideProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)GetStockObject(NULL_BRUSH);
        wc.lpszClassName = L"DajuGuideWnd";
        RegisterClassExW(&wc);
        reg = true;
    }
    UINT dpi = g_hwnd ? GetDpiForWindow(g_hwnd) : 96;
    if (!dpi) dpi = 96;
    double k = (double)dpi / 96.0;
    int w = (int)(500 * k), h = (int)(330 * k);
    RECT wa = { 0, 0, 1920, 1080 };
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int cx = wa.left + ((wa.right - wa.left) - w) / 2;
    int cy = wa.top + ((wa.bottom - wa.top) - h) / 2;
    g_guidePage = 0;
    g_guideWnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"DajuGuideWnd", L"大橘 · 第一次见面",
                                 WS_POPUP, cx, cy, w, h, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (g_guideWnd) {
        ShowWindow(g_guideWnd, SW_SHOW);
        SetForegroundWindow(g_guideWnd);
        SetFocus(g_guideWnd);
        LogEvent(L"guide: 首启引导已弹出");
    }
}

static void AgentAskCb(int act, const wchar_t* name, const wchar_t* detail, void*) {
    g_agentAskAct = act;
    g_agentAskName = name ? name : L"操作";
    g_agentAskDetail = detail ? detail : L"";
    PlayMeow();   // 提示音只用内置喵叫
    if (g_agentAskWnd) { HDC dc = NULL; RedrawWindow(g_agentAskWnd, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW); return; }
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc = { sizeof(wc) };
        wc.lpfnWndProc = AgentAskProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)GetStockObject(NULL_BRUSH);
        wc.lpszClassName = L"DajuAgentAskWnd";
        RegisterClassExW(&wc);
        reg = true;
    }
    int w = 480, h = 300;
    RECT fr = { 0, 0, 0, 0 };
    HWND fg = GetForegroundWindow();
    if (fg) GetWindowRect(fg, &fr);
    int cx = (fr.left + fr.right) / 2 - w / 2;
    int cy = (fr.top + fr.bottom) / 2 - h / 2;
    g_agentAskWnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"DajuAgentAskWnd", L"大橘 · Agent 授权",
                                    WS_POPUP, cx, cy, w, h, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (g_agentAskWnd) {
        ShowWindow(g_agentAskWnd, SW_SHOW);
        SetForegroundWindow(g_agentAskWnd);
        RedrawWindow(g_agentAskWnd, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW);
    }
}

// Agent 真实执行结果回流（命令输出 / 读写文件结果）→ 追加到 AI 对话记录
static void AgentExecCb(const wchar_t* result, void*) {
    std::wstring r = result ? result : L"";
    if (r.empty()) return;
    if (r.size() > 4000) r = r.substr(0, 4000) + L"\n…（结果过长已截断）";
    g_aiReply += r + L"\n";
    if (g_aiReply.size() > 12000)                       // 记录上限，防止越积越大拖慢自绘
        g_aiReply = g_aiReply.substr(g_aiReply.size() - 12000);
    PlayMeow();                                         // 提示音只用内置喵叫
    if (g_aiWnd) RenderGlassSheet(g_aiWnd);
}

static void ToggleBrowserMax(HWND hwnd) {
    if (!IsWindow(hwnd)) return;
    RECT wa; SystemParametersInfo(SPI_GETWORKAREA, 0, &wa, 0);
    if (!g_browserMax) {
        GetWindowRect(hwnd, &g_browserPrevRect);
        g_browserMax = true;
        // 注意：浏览器是 WS_THICKFRAME + DWM 管理的窗口，这里 GetWindowRect/SetWindowPos 走的是物理像素，
        // 不要套 SheetSetRect（那套反向放大只适用于 WS_POPUP 面板）。
        SetWindowPos(hwnd, NULL, wa.left, wa.top, wa.right - wa.left, wa.bottom - wa.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    } else {
        g_browserMax = false;
        SetWindowPos(hwnd, NULL, g_browserPrevRect.left, g_browserPrevRect.top,
                     g_browserPrevRect.right - g_browserPrevRect.left,
                     g_browserPrevRect.bottom - g_browserPrevRect.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }
    InvalidateRect(hwnd, nullptr, TRUE);
}

// ---- 地址栏下拉补全：历史 + 收藏里按关键字筛，最多 8 条 ----
static HWND g_brSuggest = NULL;
static std::vector<std::wstring> g_brSuggestUrls;

static void HideBrSuggest() {
    if (g_brSuggest) { ShowWindow(g_brSuggest, SW_HIDE); }
    g_brSuggestUrls.clear();
}

static bool BuildBrSuggest(const std::wstring& q) {
    HWND sheet = GetParent(g_brAddrEdit ? g_brAddrEdit : GetForegroundWindow());
    if (!g_brAddrEdit) return false;
    sheet = GetParent(g_brAddrEdit);
    if (!sheet) return false;

    std::wstring ql = q;
    for (auto& c : ql) c = towlower(c);

    std::vector<std::wstring> names, urls;
    auto tryAdd = [&](const std::wstring& title, const std::wstring& url) {
        if (url.find(L"://") == std::wstring::npos) return;
        for (const auto& u : urls) if (u == url) return;
        std::wstring key = title + L" " + url;
        for (auto& c : key) c = towlower(c);
        if (!ql.empty() && key.find(ql) == std::wstring::npos) return;
        urls.push_back(url);
        names.push_back((title.empty() ? url : title) + L"  ·  " + url);
    };
    for (int i = 0; i < BrowserHistCount() && (int)urls.size() < 8; ++i)
        tryAdd(BrowserHistTitle(i), BrowserHistUrl(i));
    for (int i = 0; i < BrowserFavCount() && (int)urls.size() < 8; ++i)
        tryAdd(BrowserFavName(i), BrowserFavUrl(i));

    if (urls.empty()) { HideBrSuggest(); return false; }

    RECT cr; GetClientRect(sheet, &cr);
    RECT ar = BrUrlRect(cr.right);
    int itemH = BrS(22), n = (int)urls.size();
    int h = itemH * n + BrS(6);
    int maxH = cr.bottom - (ar.bottom + BrS(6)) - BrS(6);
    if (h > maxH) h = maxH;

    if (!g_brSuggest) {
        g_brSuggest = CreateWindowExW(0, L"LISTBOX", L"",
            WS_CHILD | WS_VSCROLL | LBS_NOTIFY | WS_BORDER,
            0, 0, 0, 0, sheet, (HMENU)1501, GetModuleHandleW(NULL), NULL);
        if (!g_brSuggest) return false;
        SendMessageW(g_brSuggest, WM_SETFONT, (WPARAM)g_uiFont, TRUE);
    }
    SetWindowPos(g_brSuggest, HWND_TOP, ar.left, ar.bottom + BrS(4), ar.right - ar.left, h,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SendMessageW(g_brSuggest, LB_RESETCONTENT, 0, 0);
    for (const auto& s : names) SendMessageW(g_brSuggest, LB_ADDSTRING, 0, (LPARAM)s.c_str());
    g_brSuggestUrls = urls;
    if (IsWindow(g_brSuggest)) InvalidateRect(g_brSuggest, nullptr, TRUE);
    return true;
}

// 地址栏 EDIT 子类化：回车投递一次命令；快捷键在地址框焦点时也在此拦截（子控件按键默认不上父窗）
static LRESULT CALLBACK BrAddrEditProc(HWND e, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_KEYDOWN) {
        bool ctrlE = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        bool altE = (GetKeyState(VK_MENU) & 0x8000) != 0;
        if (wp == VK_RETURN) {
            if ((lp & (1 << 30)) != 0) return 0;   // 键盘长按的自动重复键不上报（一次输入会被放大成十几条“打开”）
            HideBrSuggest();
            PostMessage(GetParent(e), WM_COMMAND, IDC_BR_GO, 0);
            return 0;
        }
        if (wp == VK_DOWN) {                        // ↓ 展开历史/收藏下拉
            wchar_t buf[512] = {};
            GetWindowTextW(e, buf, 512);
            BuildBrSuggest(buf);
            return 0;
        }
        if (wp == VK_ESCAPE) { HideBrSuggest(); return 0; }
        if (wp == VK_F5 || (ctrlE && (wp == 'R' || wp == 'r'))) { BrowserReload(); return 0; }
        if (altE && wp == VK_LEFT)  { BrowserGoBack(); return 0; }
        if (altE && wp == VK_RIGHT) { BrowserGoForward(); return 0; }
        if (altE && wp == VK_HOME)  { BrowserGoHome(); return 0; }
        if (ctrlE && (wp == 'F' || wp == 'f')) { BrowserFindStart(); return 0; }
        if (ctrlE && (wp == 'P' || wp == 'p')) { if (!BrowserShowPrint()) ShowBubble(L"这个页面还不能打印喵", 120); return 0; }
        if (ctrlE && (wp == 'L' || wp == 'l')) { SendMessageW(e, EM_SETSEL, 0, -1); return 0; }
        // 地址框有焦点时也要能用浏览器快捷键（否则用户在地址栏里按 Ctrl+T 没反应）
        if (ctrlE && (GetKeyState(VK_SHIFT) & 0x8000) && (wp == 'T' || wp == 't')) {
            ReopenClosedTab(); InvalidateRect(GetParent(e), nullptr, FALSE); return 0;   // Ctrl+Shift+T 先判，别被下面的 Ctrl+T 吃掉
        }
        if (ctrlE && (wp == 'T' || wp == 't')) { AddBrowserTab(); InvalidateRect(GetParent(e), nullptr, FALSE); return 0; }
        if (ctrlE && (wp == 'W' || wp == 'w')) {
            if (g_tabs.size() > 1) { CloseBrowserTab(g_curTab); InvalidateRect(GetParent(e), nullptr, FALSE); }
            else PostMessageW(GetParent(e), WM_COMMAND, IDC_BR_CLOSE, 0);
            return 0;
        }
        if (ctrlE && (wp == 'D' || wp == 'd')) {
            const wchar_t* curl = BrowserSheetUrl();
            if (curl && wcsstr(curl, L"://")) { if (!BrowserAddFavoriteCurrent()) ShowBubble(L"这个页面已经收藏过了喵", 150); }
            else ShowBubble(L"当前页还不能收藏喵", 150);
            return 0;
        }
        if (ctrlE && wp == VK_TAB) {
            if (!g_tabs.empty()) ActivateBrowserTab((g_curTab + 1) % (int)g_tabs.size());
            InvalidateRect(GetParent(e), nullptr, FALSE); return 0;
        }
        if (wp == VK_ESCAPE) { SetFocus(GetParent(e)); return 0; }   // 地址栏 Esc：交还焦点给面板
    }
    // 点进/切进地址框时全选已有网址。真浏览器都是这个行为：单击地址栏即全选，接着敲字是替换而不是拼接。
    // 之前不回填全选，用户点一下再把新网址打进去，结果变成 https://cn.bing.com/https://www.daju.dev/news
    // 这种两串糊在一起的地址（event.log 12-05:56 有记录）。用 PostMessage 而不是直接 EM_SETSEL：
    // WM_SETFOCUS 之后 EDIT 还会自己按鼠标落点摆光标，直接选会被它覆盖，投递到队列末尾才生效。
    if (msg == WM_SETFOCUS) {
        PostMessageW(e, EM_SETSEL, 0, (LPARAM)-1);
    }
    if (msg == WM_CHAR) g_brUserEdit = GetTickCount();          // 用户正在敲字
    if (msg == WM_KEYDOWN && wp == VK_BACK) g_brUserEdit = GetTickCount();
    return CallWindowProc(g_brAddrOrig, e, msg, wp, lp);
}

static void CreateBrAddrEdit(HWND parent, int w) {
    RECT r = BrUrlRect(w);
    RECT er = { r.left + BrS(10), r.top + BrS(4), r.right - BrS(8), r.bottom - BrS(4) };
    g_brAddrEdit = CreateWindowExW(0, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_NOHIDESEL,
        er.left, er.top, er.right - er.left, er.bottom - er.top,
        parent, NULL, g_hInst, NULL);
    // ↑ 子控件 ID 必须为 0（原来误用了 IDC_BR_GO）。EDIT 每改一次文本都会给父窗发
    // WM_COMMAND(LOWORD=控件ID, HIWORD=EN_CHANGE)，用 1138 时每次回显/输入都被当成“点了导航”，
    // 于是 800ms 回显 → EN_CHANGE → 再导航 → 再回显，页面 1 秒刷一次、越刷越卡直到系统弹结束程序窗口。
    if (!g_brAddrEdit) return;
    LogEvent(L"BR_EDIT create=" + std::to_wstring((long long)(LONG_PTR)g_brAddrEdit) +
             L" rect=" + std::to_wstring(er.left) + L"," + std::to_wstring(er.top) +
             L"," + std::to_wstring(er.right) + L"," + std::to_wstring(er.bottom));
    HFONT hf = CreateFontW(-BrS(16), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                           0, 0, 0, 0, L"Microsoft YaHei UI");
    SendMessage(g_brAddrEdit, WM_SETFONT, (WPARAM)hf, TRUE);
    g_brAddrOrig = (WNDPROC)SetWindowLongPtr(g_brAddrEdit, GWLP_WNDPROC, (LONG_PTR)BrAddrEditProc);
}

// 右半搜索框：只做关键词搜索（Enter → 默认搜索引擎）。快捷键与地址框一致，Ctrl+L 跳到网址框。
static LRESULT CALLBACK BrSearchEditProc(HWND e, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_KEYDOWN) {
        bool ctrlE = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (wp == VK_RETURN) {
            if ((lp & (1 << 30)) != 0) return 0;      // 长按自动重复不上报
            wchar_t buf[512] = {};
            GetWindowTextW(e, buf, 512);
            std::wstring q = buf;
            if (q.empty()) return 0;
            if (!BrowserSearchKeyword(q.c_str())) ShowBubble(L"搜索框还是空的喵", 120);
            return 0;
        }
        if (wp == VK_ESCAPE) { SetFocus(GetParent(e)); return 0; }
        if (ctrlE && (wp == 'L' || wp == 'l')) { if (g_brAddrEdit) { SetFocus(g_brAddrEdit); SendMessageW(g_brAddrEdit, EM_SETSEL, 0, -1); } return 0; }
        if (ctrlE && (wp == 'F' || wp == 'f')) { BrowserFindStart(); return 0; }
        if (ctrlE && (wp == 'T' || wp == 't')) { AddBrowserTab(); InvalidateRect(GetParent(e), nullptr, FALSE); return 0; }
        if (ctrlE && (wp == 'W' || wp == 'w')) {
            if (g_tabs.size() > 1) CloseBrowserTab(g_curTab);
            else PostMessageW(GetParent(e), WM_COMMAND, IDC_BR_CLOSE, 0);
            return 0;
        }
        if (wp == VK_F5) { BrowserReload(); return 0; }
    }
    return CallWindowProc(g_brSearchOrig, e, msg, wp, lp);
}

static void CreateBrSearchEdit(HWND parent, int w) {
    if (g_brSearchEdit && IsWindow(g_brSearchEdit)) return;
    RECT r = BrSearchRect(w);
    RECT er = { r.left + BrS(30), r.top + BrS(4), r.right - BrS(10), r.bottom - BrS(4) };
    g_brSearchEdit = CreateWindowExW(0, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_NOHIDESEL,
        er.left, er.top, er.right - er.left, er.bottom - er.top,
        parent, NULL, g_hInst, NULL);
    if (!g_brSearchEdit) return;
    HFONT hf = CreateFontW(-BrS(15), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                           0, 0, 0, 0, L"Microsoft YaHei UI");
    SendMessage(g_brSearchEdit, WM_SETFONT, (WPARAM)hf, TRUE);
    g_brSearchOrig = (WNDPROC)SetWindowLongPtr(g_brSearchEdit, GWLP_WNDPROC, (LONG_PTR)BrSearchEditProc);
}

// 「…」溢出面板（Edge 式）：最右的 … 钮点出，条目尽量对齐 Edge，做不了的明确提示而不是假装能用
// ===== 「…」面板：自绘圆角卡片菜单（替换系统 TrackPopupMenu，风格与浏览器一致）=====
struct BrMoreItem { const wchar_t* label; const wchar_t* key; int id; bool sep; bool dim; };

static BrMoreItem g_mpItems[] = {
    { L"新建标签页",              L"Ctrl+T",       1301, false, false },
    { L"新建窗口",                L"Ctrl+N",       1302, false, false },
    { L"新建无痕标签页",          nullptr,         1303, false, false },
    { nullptr, nullptr, 0, true, false },
    { L"缩小",                    L"Ctrl+-",       1305, false, false },
    { L"实际大小 100%",           L"Ctrl+0",       1306, false, false },
    { L"放大",                    L"Ctrl++",       1304, false, false },
    { nullptr, nullptr, 0, true, false },
    { L"收藏夹",                  L"Ctrl+Shift+O", 1307, false, false },
    { L"历史记录",                L"Ctrl+H",       1308, false, false },
    { L"标签页总览（标签页组）",  nullptr,         1309, false, false },
    { L"下载",                    L"Ctrl+J",       1310, false, false },
    { L"导入书签（Edge/Chrome）", nullptr,         1317, false, false },
    { L"密码",                    nullptr,         1311, false, false },
    { nullptr, nullptr, 0, true, false },
    { L"删除浏览数据…",           nullptr,         1312, false, false },
    { L"打印",                    L"Ctrl+P",       1313, false, false },
    { L"在页面上查找",            L"Ctrl+F",       1314, false, false },
    { L"情景模式…",               nullptr,         1321, false, false },
    { L"翻译此页",                nullptr,         1315, false, false },
    { L"AI 助手",                 nullptr,         1318, false, false },
    { L"AI 设置（多接口）",       nullptr,         1319, false, false },
    { L"截图（存到 browser 目录）", nullptr,   1316, false, false },
    { L"我的截图",                 nullptr,        1320, false, false },
};
static const int g_mpListCount = (int)(sizeof(g_mpItems) / sizeof(g_mpItems[0]));
static BrMoreItem* g_mpList = g_mpItems;                 // 当前弹出的菜单条目（默认「…」面板，可切到情景模式面板）
static int        g_mpUseCount = 0;                       // 0 = 用 g_mpListCount；>0 = 用这个条数
static HWND  g_mpWnd = nullptr;
static int   g_mpHover = -1;
static int   g_mpResult = 0;
static bool  g_mpDone = false;   // 已选中：防止 DestroyWindow 冒出的 WA_INACTIVE 把结果清零
static std::vector<RECT> g_mpRows;   // 每行命中矩形（屏幕前的客户坐标）

static int BrMoreRowH(const BrMoreItem& it) { return it.sep ? BrS(9) : BrS(30); }

static void BrMorePaint(HWND hw, HDC hdc) {
    RECT cr; GetClientRect(hw, &cr);
    int w = cr.right, h = cr.bottom;
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HBITMAP ob = (HBITMAP)SelectObject(mem, bmp);
    {
        Graphics g(mem);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        // 卡片：暖白底 + 细边（与浏览器白玻璃同色系）
        GraphicsPath path; AddRoundRect(path, 0, 0, w, h, BrS(12));
        SolidBrush card(Color(252, 255, 253, 250));
        g.FillPath(&card, &path);
        Pen edge(Color(140, 236, 200, 170), 1.0f);
        g.DrawPath(&edge, &path);

        Font ft(L"Microsoft YaHei UI", 13.0f * BrF(), FontStyleRegular, UnitPixel);
        Font ftk(L"Microsoft YaHei UI", 11.5f * BrF(), FontStyleRegular, UnitPixel);
        StringFormat sfL; sfL.SetAlignment(StringAlignmentNear); sfL.SetLineAlignment(StringAlignmentCenter);
        StringFormat sfR; sfR.SetAlignment(StringAlignmentFar);  sfR.SetLineAlignment(StringAlignmentCenter);
        SolidBrush tx(Color(255, 45, 35, 20)), txDim(Color(200, 178, 168, 158)), txKey(Color(190, 150, 140, 130));
        SolidBrush hov(Color(255, 253, 240, 228));
        Pen sepPen(Color(110, 232, 220, 208), 1.0f);

        int y = BrS(8);
        g_mpRows.clear();
        int n = g_mpUseCount ? g_mpUseCount : g_mpListCount;
        for (int i = 0; i < n; ++i) {
            int rh = BrMoreRowH(g_mpList[i]);
            RECT row = { 0, y, w, y + rh };
            g_mpRows.push_back(row);
            if (g_mpList[i].sep) {
                g.DrawLine(&sepPen, (REAL)BrS(16), (REAL)(y + rh / 2), (REAL)(w - BrS(16)), (REAL)(y + rh / 2));
                y += rh;
                continue;
            }
            if (i == g_mpHover && !g_mpList[i].dim) {
                GraphicsPath hp; AddRoundRect(hp, BrS(6), y + BrS(2), w - BrS(12), rh - BrS(4), BrS(7));
                g.FillPath(&hov, &hp);
            }
            SolidBrush& t = g_mpList[i].dim ? txDim : tx;
            g.DrawString(g_mpList[i].label, -1, &ft,
                RectF((float)BrS(16), (float)y, (float)(w - BrS(110)), (float)rh), &sfL, &t);
            if (g_mpList[i].key) {
                g.DrawString(g_mpList[i].key, -1, &ftk,
                    RectF((float)(w - BrS(110)), (float)y, (float)(BrS(94)), (float)rh), &sfR, &txKey);
            }
            y += rh;
        }
    }
    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, ob); DeleteObject(bmp); DeleteDC(mem);
}

static LRESULT CALLBACK BrMoreProc(HWND hw, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(hw, &ps); BrMorePaint(hw, dc); EndPaint(hw, &ps); return 0; }
        case WM_MOUSEMOVE: {
            int y = GET_Y_LPARAM(lp);
            int hit = -1;
            for (int i = 0; i < (int)g_mpRows.size(); ++i) {
                RECT& r = g_mpRows[i];
                if (!g_mpList[i].sep && y >= r.top && y < r.bottom) { hit = i; break; }
            }
            if (hit != g_mpHover) { g_mpHover = hit; InvalidateRect(hw, nullptr, FALSE); }
            return 0;
        }
        case WM_LBUTTONUP: {
            int y = GET_Y_LPARAM(lp), hit = -1;
            for (int i = 0; i < (int)g_mpRows.size(); ++i) {
                RECT& r = g_mpRows[i];
                if (!g_mpList[i].sep && y >= r.top && y < r.bottom) { hit = i; break; }
            }
            if (hit >= 0) {
                if (!g_mpList[hit].dim) g_mpResult = g_mpList[hit].id;
                else g_mpResult = -g_mpList[hit].id;   // 禁用项：返回负值，由调用方弹提示
            }
            g_mpDone = true;   // 先置位，再销毁（否则 WA_INACTIVE 会把结果清零）
            DestroyWindow(hw);
            return 0;
        }
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) { g_mpResult = 0; g_mpDone = true; DestroyWindow(hw); }
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE) {
                if (!g_mpDone) g_mpResult = 0;   // 点外面关闭：算取消
                g_mpDone = true;
                DestroyWindow(hw);
            }
            return 0;
        case WM_DESTROY: g_mpWnd = nullptr; return 0;
    }
    return DefWindowProcW(hw, msg, wp, lp);
}

static int BrMorePopup(HWND owner, int sx, int sy) {
    static bool inited = false;
    if (!inited) {
        WNDCLASSEXW wc = { sizeof(wc) };
        wc.style = CS_DROPSHADOW;
        wc.lpfnWndProc = BrMoreProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"DajuBrMenuWnd";
        RegisterClassExW(&wc);
        inited = true;
    }
    int wpx = BrS(272), hpx = BrS(16);
    int mpn = g_mpUseCount ? g_mpUseCount : g_mpListCount;
    for (int i = 0; i < mpn; ++i) hpx += BrMoreRowH(g_mpList[i]);
    hpx += BrS(14);
    // 贴屏幕边界时向内收，别被裁掉
    MONITORINFO mi = { sizeof(mi) };
    GetMonitorInfoW(MonitorFromPoint(POINT{ sx, sy }, MONITOR_DEFAULTTONEAREST), &mi);
    if (sx + wpx > mi.rcWork.right) sx = mi.rcWork.right - wpx - 2;
    if (sy + hpx > mi.rcWork.bottom) sy = sy - hpx - BrS(32);
    if (sx < mi.rcWork.left) sx = mi.rcWork.left + 2;
    if (sy < mi.rcWork.top) sy = mi.rcWork.top + 2;

    g_mpResult = 0; g_mpHover = -1; g_mpRows.clear(); g_mpDone = false;
    g_mpWnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"DajuBrMenuWnd", L"", WS_POPUP,
                              sx, sy, wpx, hpx, owner, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!g_mpWnd) {   // 自绘面板建窗失败时退回系统菜单，保证「…」永远能用
        HMENU m = CreatePopupMenu();
        if (!m) return 0;
        int mfb = g_mpUseCount ? g_mpUseCount : g_mpListCount;
        for (int i = 0; i < mfb; ++i) {
            if (g_mpList[i].sep) { AppendMenuW(m, MF_SEPARATOR, 0, nullptr); continue; }
            std::wstring lab = g_mpList[i].label;
            if (g_mpList[i].key) { lab += L"\t"; lab += g_mpList[i].key; }
            AppendMenuW(m, g_mpList[i].dim ? (MF_STRING | MF_GRAYED) : MF_STRING, g_mpList[i].id, lab.c_str());
        }
        int c = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_LEFTALIGN, sx, sy, 0, owner, nullptr);
        DestroyMenu(m);
        return c;
    }
    ShowWindow(g_mpWnd, SW_SHOWNOACTIVATE);
    SetForegroundWindow(g_mpWnd);
    MSG msg;
    while (g_mpWnd && IsWindow(g_mpWnd) && GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (g_mpWnd && IsWindow(g_mpWnd)) DestroyWindow(g_mpWnd);
    return g_mpResult;
}

static void BrSceneMenu(HWND hwnd);        // 情景模式子菜单（定义在后面）
static void BrMoreMenu(HWND hwnd) {
    enum {
        M_NEWTAB = 1301, M_NEWWIN, M_NEWINC, M_ZOOMIN, M_ZOOMOUT, M_ZOOMRST,
        M_FAV, M_HIST, M_TABS, M_DL, M_PASS, M_CLEAR, M_PRINT, M_FIND, M_TRANS, M_SHOT
    };
    RECT cr; GetClientRect(hwnd, &cr);
    RECT mb = BrMoreBtn(cr.right);
    POINT pt = { mb.left, mb.bottom + BrS(2) };
    ClientToScreen(hwnd, &pt);
    int cmd = BrMorePopup(hwnd, pt.x, pt.y);   // 自绘圆角面板
    if (cmd < 0) return;   // 密码/截图都已接上，不再有「暂未支持」的假入口
    switch (cmd) {
        case M_NEWTAB: AddBrowserTab(); InvalidateRect(hwnd, nullptr, FALSE); break;
        case M_NEWWIN:
            ShowBubble(L"大橘浏览器是单窗口，已为你新开一个标签页", 150);
            AddBrowserTab(); InvalidateRect(hwnd, nullptr, FALSE); break;
        case M_NEWINC: AddBrowserIncognitoTab(); InvalidateRect(hwnd, nullptr, FALSE); break;
        case M_ZOOMIN:  BrowserZoomIn();  break;
        case M_ZOOMOUT: BrowserZoomOut(); break;
        case M_ZOOMRST: BrowserZoomReset(); break;
        case M_FAV:  BrowserShowBuiltin(L"favorites"); break;
        case M_HIST: BrowserShowBuiltin(L"history"); break;
        case M_TABS: BrowserShowBuiltin(L"workspace"); break;
        case M_DL:   BrowserShowBuiltin(L"downloads"); break;
        case 1317: {   // 导入书签（Edge/Chrome）
            BrowserFavImport();
            g_favBarShown = (BrowserFavBarVisible() && BrowserFavCount() > 0);
            RECT crI; GetClientRect(hwnd, &crI);
            RECT cntI = { 0, BrS(66) + BrFavH(), crI.right, crI.bottom };
            BrowserLayout(cntI);
            BrowserShowBuiltin(L"favorites");
            InvalidateRect(hwnd, nullptr, TRUE);
            break;
        }
        case M_PASS: BrowserShowPasswords(); break;   // 密码保险箱（主密码 + 哈希校验 + 加密存储）
        case M_SHOT: BrowserCapturePage(); break;     // 截当前页面 → C:\\DesktopPet\\browser
        case 1320: BrowserShowShots(); break;         // 我的截图：内置相册
        case M_CLEAR:
            if (MessageBoxW(hwnd, L"清空收藏、下载记录和全部历史？此操作不可撤销。", L"删除浏览数据",
                            MB_YESNO | MB_ICONWARNING) == IDYES) {
                BrowserClearData();
                g_favBarShown = (BrowserFavBarVisible() && BrowserFavCount() > 0);
                RECT cr2; GetClientRect(hwnd, &cr2);
                RECT content2 = { 0, BrS(66) + BrFavH(), cr2.right, cr2.bottom };
                BrowserLayout(content2);
                InvalidateRect(hwnd, nullptr, TRUE);
                ShowBubble(L"浏览数据已清空", 120);
            }
            break;
        case M_PRINT: if (!BrowserShowPrint()) ShowBubble(L"这个页面还不能打印喵", 120); break;
        case M_FIND:  BrowserFindStart(); break;
        case M_TRANS: BrowserTranslatePage(); break;
        case 1321: BrSceneMenu(hwnd); break;   // 情景模式（标准/深度浏览/GitHub/代码/夜间/极简）
        case 1318:  BrowserAiPanel(); break;   // 页面内 AI 浮窗（本地 / DeepSeek 同一套 ai_engine）
        case 1319:  BrowserAiSettings(); break; // 多份 OpenAI 兼容接口配置（DeepSeek 等）
        default: break;
    }
}

// 情景模式子菜单：复用「…」那套自绘圆角面板，只临时换一份条目表
static void ApplyBrScene(HWND hwnd, int pref, bool quiet);
static void BrSceneMenu(HWND hwnd) {
    static std::wstring labs[5];
    static BrMoreItem items[5];
    // 只留 5 个真正有区别的档：标准 / 深度浏览 / GitHub / 夜间 / 跟随系统。
    // 原先的「代码」「极简」与其它档肉眼差别太小（用户实测：很多模式没用），已撤掉菜单入口；
    // 注册表里残留的 3 / 5 在读取时折叠到最近的档，不会卡在看不见的模式里。
    static const int prefOf[5] = { 0, 1, 2, 4, 6 };
    static const wchar_t* desc[5] = {
        L"标准 · 暖白玻璃 + 橙色点缀",
        L"深度浏览 · 纯白，去装饰、去棕色",
        L"GitHub · 暗色，翻译保护代码与术语",
        L"夜间 · 深灰低亮度",
        L"跟随系统 · 按 Windows 深浅色自动切换（深→夜间 / 浅→标准）"
    };
    for (int i = 0; i < 5; ++i) {
        labs[i] = std::wstring(prefOf[i] == g_brScenePref ? L"● " : L"   ") + desc[i];
        items[i] = BrMoreItem{ labs[i].c_str(), nullptr, 1331 + i, false, false };
    }
    RECT cr; GetClientRect(hwnd, &cr);
    RECT mb = BrMoreBtn(cr.right);
    POINT pt = { mb.left, mb.bottom + BrS(2) };
    ClientToScreen(hwnd, &pt);
    g_mpList = items; g_mpUseCount = 5;
    int cmd = BrMorePopup(hwnd, pt.x, pt.y);
    g_mpList = g_mpItems; g_mpUseCount = 0;
    if (cmd >= 1331 && cmd <= 1335) ApplyBrScene(hwnd, prefOf[cmd - 1331], false);
}

// 窗口最外那一圈由 DWM 画：系统默认按“亮色应用”给了浅色描边，
// 暗色档里就成了黑窗口顶上一条白边（用户截图报的“顶部白条”最可能就是它）。
// 这里把沉浸式深色与描边颜色一起改成当前档位，并把标题栏也交给深色模式。
static void BrApplyDwmFrame(HWND w) {
    static HMODULE dwm = nullptr;
    typedef HRESULT(WINAPI* PFNSet)(HWND, DWORD, LPCVOID, DWORD);
    static PFNSet set = nullptr;
    if (!dwm) {
        dwm = LoadLibraryW(L"dwmapi.dll");
        if (dwm) set = (PFNSet)GetProcAddress(dwm, "DwmSetWindowAttribute");
    }
    if (!set || !w) return;
    BOOL dark = BrSceneDark() ? TRUE : FALSE;
    set(w, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));   // Win10 1903+ 用 19，失败无害
    set(w, 19, &dark, sizeof(dark));
    COLORREF clr = BrSceneDark() ? BrBg().ToCOLORREF() : (COLORREF)0x00FFFFFF;
    set(w, 34 /*DWMWA_BORDER_COLOR*/, &clr, sizeof(clr));
    COLORREF cap = BrBg().ToCOLORREF();
    set(w, 35 /*DWMWA_CAPTION_COLOR*/, &cap, sizeof(cap));
}

static void ApplyBrScene(HWND hwnd, int pref, bool quiet) {
    if (!hwnd || pref < 0 || pref > 6) return;
    if (pref == 3) pref = 2;                        // 已撤掉的档位：入口处就折到最近的在用档，
    if (pref == 5) pref = 1;                        // 注册表里不再出现 3/5（与 BrSceneGetReg 同一套折叠）
    int eff = BrSceneResolve(pref);
    if (pref == g_brScenePref && eff == g_brScene) return;   // 真没变化才提前返回
    int oldEff = g_brScene;
    g_brScenePref = pref;
    g_brScene = eff;
    BrSceneSetReg(pref);
    // 纯色模式连书签栏也收起来（它本身就是一排装饰），网页区上边界跟着重排
    g_favBarShown = !BrSceneBare() && BrowserFavBarVisible() && BrowserFavCount() > 0;
    RECT cr; GetClientRect(hwnd, &cr);
    RECT content = { 0, BrS(66) + BrFavH(), cr.right, cr.bottom };
    BrowserLayout(content);
    BrowserSetScene(g_brScene);          // 让内核侧知道：代码模式不翻译、GitHub 模式保护术语
    BrowserSetScenePref(g_brScenePref);
    {   // 内核里的内置页是生成时按当时档位烤死的：先走即时改色（不重载、不丢状态），
        // 只有改不了（不在内置页/无 webview）且深浅确实翻转时，才退回重开起始页。
        bool live = BrowserApplySceneLive();
        bool wasDark = (oldEff == 2 || oldEff == 4), nowDark = (eff == 2 || eff == 4);
        if (!live && wasDark != nowDark) {
            const wchar_t* u = BrowserSheetUrl();
            if (!u || !u[0] || wcsncmp(u, L"about:", 6) == 0) BrowserGoHome();
        }
    }
    InvalidateRect(hwnd, nullptr, TRUE);
    BrApplyDwmFrame(hwnd);                 // 描边/标题栏颜色跟着档位走，杜绝暗色下的白边
    if (g_brAddrEdit) InvalidateRect(g_brAddrEdit, nullptr, TRUE);   // EDIT 子控件的底色由 WM_CTLCOLOREDIT 现算
    if (g_brSearchEdit) InvalidateRect(g_brSearchEdit, nullptr, TRUE);
    if (!quiet) {
        std::wstring m = std::wstring(L"情景模式：") + BrSceneName(pref);
        if (pref == 6) m += std::wstring(L"（当前") + BrSceneName(eff) + L"）";
        ShowBubble(m.c_str(), 130);
    }
}
// 设置页里点「外壳色调」→ 内核侧把 pref 交回外壳，由外壳统一改档（同一套入口，不另开路径）
static void BrSceneFromPageCb(int pref, void*) {
    HWND w = FindWindowW(L"DajuSheetWnd", L"大橘浏览器");
    if (w) ApplyBrScene(w, pref, false);
}

static void CreateBrowserSheetPanel() {
    if (g_browserWnd && IsWindow(g_browserWnd)) {
        ShowWindow(g_browserWnd, SW_SHOW);
        SetForegroundWindow(g_browserWnd); return;
    }
    g_browserMax = true;
    RECT wa; SystemParametersInfo(SPI_GETWORKAREA, 0, &wa, 0);
    const int W = wa.right - wa.left, H = wa.bottom - wa.top;
    int cx = wa.left, cy = wa.top;
    // 首次打开直接铺满工作区，但“还原”依赖的上次窗口矩形此时还没值，
    // 第一次点还原会摆到左上角 0 尺寸；这里先给一个居中的 3/4 工作区作为初始还原矩形。
    if (g_browserPrevRect.right <= g_browserPrevRect.left || g_browserPrevRect.bottom <= g_browserPrevRect.top) {
        int rw = W * 3 / 4, rh = H * 3 / 4;
        g_browserPrevRect = { wa.left + (W - rw) / 2, wa.top + (H - rh) / 2,
                              wa.left + (W - rw) / 2 + rw, wa.top + (H - rh) / 2 + rh };
    }
    // 无边框窗口 + 自绘三钮：保留 WS_THICKFRAME 让四边可拖动缩放
    HWND wnd = CreateWindowExW(WS_EX_APPWINDOW,
        L"DajuSheetWnd", L"大橘浏览器",
        WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_CLIPCHILDREN,
        cx, cy, W, H, NULL, NULL, g_hInst, NULL);
    if (!wnd) return;
    SetSheetKind(wnd, SheetKind::BROWSER);
    g_browserWnd = wnd;
    g_brDpi = GetDpiForWindow(wnd); if (!g_brDpi) g_brDpi = 96;
    // 情景模式：命令行 --scene 优先，否则读上次的选择；书签栏可见性与情景同步
    g_brScenePref = (g_bootScene >= 0) ? g_bootScene : BrSceneGetReg();
    // 2026-12-04 实测补漏：--scene 3/5 会先被原样写进注册表，再在 ApplyBrScene 里才折叠，
    // 于是注册表长期存着已撤掉的档位（菜单无选中项）。这里读入时就折叠一次，写回也写折叠值。
    if (g_brScenePref == 3) g_brScenePref = 2;
    if (g_brScenePref == 5) g_brScenePref = 1;
    if (g_bootScene >= 0) { BrSceneSetReg(g_brScenePref); g_bootScene = -1; }
    BrSceneSync();
    BrowserSetScene(g_brScene);        // 必须先告诉内核侧，首页/翻译策略才按这个模式生成
    BrowserSetScenePref(g_brScenePref);
    BrowserSetSceneHook(BrSceneFromPageCb, nullptr);
    g_favBarShown = !BrSceneBare() && BrowserFavBarVisible() && BrowserFavCount() > 0;
    {   // 任务栏 / 标题图标改用大橘浏览器专用图标（猫头 + 地球），与本体那只盘腿大橘区分开
        HICON hi = LoadIconW(g_hInst, MAKEINTRESOURCE(IDI_BROWSERICON));
        if (!hi) hi = LoadIconW(g_hInst, MAKEINTRESOURCE(IDI_APPICON));
        SendMessage(wnd, WM_SETICON, ICON_BIG, (LPARAM)hi);
        SendMessage(wnd, WM_SETICON, ICON_SMALL, (LPARAM)hi);
    }
    // 抓一次干净背景前短暂收起本体，抓完立即恢复显示（浏览器面板常驻，本体猫要留在桌面上）
    if (g_hwnd) { ShowWindow(g_hwnd, SW_HIDE); Sleep(16); }   // 只等一帧让隐藏生效，不再阻塞 80ms
    RECT wr; GetWindowRect(wnd, &wr);
    SetPanelBg(wnd, CaptureBlur(wr.left, wr.top, W, H));   // 玻璃底图（模糊桌面）
    // 系统窗口用 DWM 自带的圆角与阴影，不再自己裁 region（会切掉系统标题栏）
    if (g_hwnd) ShowWindow(g_hwnd, SW_SHOW);
    // 启动即按「物理工作区」铺满对齐：WS_POPUP 走系统 SW_MAXIMIZE 时在 125% 缩放下会按逻辑像素再算一遍，
    // 结果是整块面板偏到左上、右边与底部留白。改成和 ToggleBrowserMax 同一套物理坐标，保证启动就是正的。
    ShowWindow(wnd, SW_SHOW);
    SetWindowPos(wnd, HWND_TOP, wa.left, wa.top, W, H, SWP_NOACTIVATE);
    BrApplyDwmFrame(wnd);   // 建窗时先按当前档位设一次描边色
    {
        // 会话恢复：开着“记住标签”且上次有记录 → 按上次的标签重建；否则一个空白标签
        g_tabs.clear();
        g_curTab = 0;
        if (BrowserSessionOn() && BrowserSessionCount() > 0) {
            int n = BrowserSessionCount(); if (n > TAB_MAX) n = TAB_MAX;
            for (int i = 0; i < n; ++i) {
                std::wstring row = BrowserSessionAt(i);
                size_t p = row.find(L'|');
                PetTab t;
                t.url = (p == std::wstring::npos) ? row : row.substr(0, p);
                t.title = (p == std::wstring::npos) ? L"标签页" : row.substr(p + 1);
                if (t.url.find(L"://") == std::wstring::npos) continue;
                g_tabs.push_back(t);
            }
        }
        if (g_tabs.empty()) { g_tabs.push_back(PetTab()); g_curTab = 0; }
    }   // 首标签（必须先于首次绘制）
    RenderBrowserSheet(wnd);
    CreateBrAddrEdit(wnd, W);
    CreateBrSearchEdit(wnd, W);
    // 内容矩形：顶部 66px 为标签条 + 地址工具条（外壳绘制），有书签栏时再让出 26px，其余铺满到窗口四边（全屏覆盖）
    g_favBarShown = BrowserFavBarVisible();
    RECT content = { 0, BrS(66) + BrFavH(), W, H };
    // 面板重开时，controller 必须按「当前标签」的模式建（无痕标签要直接进 InPrivate）
    if (!g_tabs.empty()) {
        int ci = (g_curTab >= 0 && g_curTab < (int)g_tabs.size()) ? g_curTab : 0;
        BrowserSetTabIncognito(g_tabs[ci].incognito);
    }
    HWND host = CreateBrowserSheet(wnd, content);
    BrowserSetTabHost(&BrTabRowsCb, &BrTabActCb, nullptr);   // 工作区总览页的数据来源
    BrowserSetNewTabHook(&BrNewTabCb, nullptr);             // 页面内“新窗口打开”→ 新标签页
    BrowserSetKeyHook(&BrKeyCb, nullptr);                   // 网页获得焦点时的 Ctrl+T/W/L… 回流给外壳
    BrowserSetMeowHook(&BrMeowCb, nullptr);                 // 浏览器内提示音：播内置喵叫（不播人声）
    BrowserSetAgentAskHook(&AgentAskCb, nullptr);           // Agent 授权确认回流外壳
    BrowserSetAgentExecHook(&AgentExecCb, nullptr);         // 命令/文件执行结果回流 AI 对话
    // 会话恢复：首个标签有真实地址就打开它（其余标签等切换时再加载）
    if (!g_tabs.empty() && g_tabs[0].url.find(L"://") != std::wstring::npos) BrowserNavigate(g_tabs[0].url.c_str());
    SetTimer(wnd, IDC_BR_URLTIMER, 800, nullptr);   // 定时把当前网址回显到地址框
    SetForegroundWindow(wnd); SetActiveWindow(wnd); SetFocus(wnd);
}

// 浏览器面板自绘：模糊桌面底 + 白色玻璃渐变 + 标题栏 + 关闭钮
static void RenderBrowserSheet(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    UINT dpi = GetDpiForWindow(hwnd); if (dpi) g_brDpi = dpi;
    RECT cr; GetClientRect(hwnd, &cr);
    int w = cr.right - cr.left, h = cr.bottom - cr.top;
    g_tabBarW = w;   // 标签自适应宽度依赖它（渲染与命中同值）
    // 内存双缓冲：先在离屏 DC 画完整不透明画面，再一次性 BitBlt 上屏，
    // 避免逐元素直接画到屏幕时出现外壳被擦空的中间帧（透出桌面）。
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, w, h);
    HBITMAP oldBmp = (HBITMAP)SelectObject(mem, bmp);
    {
        Graphics g(mem);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        ApplyRoundRegion(hwnd);   // DPI/尺寸变化后重设圆角区域（等价于其它面板每次重绘都要吃的尺寸变化）
        Bitmap* bg = GetPanelBg(hwnd);
        {
            // 情景模式统一底色：标准=暖白玻璃；深度/极简=纯白；GitHub/夜间=实色暗底；
            // 代码=GitHub 浅色。暗色与纯色模式都不再叠桌面模糊图，避免花底影响阅读。
            SolidBrush baseFill(BrBg());
            g.FillRectangle(&baseFill, 0, 0, w, h);
            if (g_brScene == 0 && bg && bg->GetWidth() >= w && bg->GetHeight() >= h) {
                g.DrawImage(bg, Rect(0, 0, w, h), 0, 0, w, h, UnitPixel);
            }
        }
        if (g_brScene == 0) {
            // 与其它面板同一套白玻璃渐变（不透明），保证色调一致、边缘不透桌面
            LinearGradientBrush lg(Rect(0, 0, w, h), Color(255, 255, 255, 255), Color(255, 250, 250, 252), LinearGradientModeVertical);
            g.FillRectangle(&lg, 0, 0, w, h);
        }

        // 全屏矩形：不再画圆角路径描边，四角保持直角填满。
        {
            Pen hp(g_brScene == 0 ? Color(150, 255, 255, 255) : BrLine(), 1.4f);
            g.DrawRectangle(&hp, 0.5f, 0.5f, (float)w - 1.0f, (float)h - 1.0f);
        }

        // 行 1：标签条（Edge 风格）—— 猫图 logo + 标签卡片 + 新建钮
        // 标签条整行铺不透明底色，避免切换/新建时间隙透出后面桌面
        SolidBrush tabBarBg(g_brScene == 2 ? Color(255, 22, 27, 34)
                           : (g_brScene == 4 ? Color(255, 41, 42, 45) : BrBg()));
        g.FillRectangle(&tabBarBg, (REAL)0, (REAL)0, (REAL)w, 34.0f);
        if (g_happy) {
            // 标签条左侧换成浏览器专用图标（猫头 + 地球），不再用本体那只盘腿大橘
            Bitmap* bi = BrowserIconBmp();
            if (bi) g.DrawImage(bi, 10.0f, 8.0f, 24.0f, 24.0f);
            else g.DrawImage(g_happy, 10.0f, 8.0f, 24.0f, 24.0f);
        }        Font ft(BrChromeFont().c_str(), 14.0f, FontStyleRegular, UnitPixel);
        Color colCur(BrText()), colDim(BrSub());
        SolidBrush tbCur(colCur), tbDim(colDim);
        StringFormat sfL; sfL.SetAlignment(StringAlignmentNear); sfL.SetLineAlignment(StringAlignmentCenter);
        for (int i = 0; i < (int)g_tabs.size(); ++i) {
            RECT r = PetTabRect(i);
            bool cur = i == g_curTab;
            bool sl = g_tabs[i].sleeping;
            bool inc = g_tabs[i].incognito;
            // 无痕标签：深色底 + 白字 + ◐，和普通标签一眼区分开（它代表一个独立的无痕会话）
            if (!BrSceneBare()) {          // 深度浏览/极简：标签只留文字，不画卡片与描边
                SolidBrush bg(inc ? (cur ? Color(255, 74, 72, 84) : Color(255, 96, 94, 104))
                                  : (cur ? (BrSceneDark() ? Color(255, 38, 45, 54) : Color(255, 255, 255, 255))
                                         : (sl ? Color(255, 224, 228, 232)
                                               : (BrSceneDark() ? Color(255, 22, 27, 34) : Color(255, 246, 246, 246)))));
                GraphicsPath tp; AddRoundRect(tp, r.left, r.top, r.right - r.left, r.bottom - r.top, 14);
                g.FillPath(&bg, &tp);
                Pen edge(inc ? Color(160, 60, 58, 68) : (cur ? BrAccent() : BrLine()), 1.0f);
                g.DrawPath(&edge, &tp);
            }
            Color txCol = inc ? Color(255, 240, 238, 235) : (sl ? colDim : (cur ? colCur : colDim));
            SolidBrush tx(txCol);
            std::wstring ttl = g_tabs[i].title.empty() ? L"新建标签页" : g_tabs[i].title;
            if (inc) ttl = L"◐ " + ttl;
            g.DrawString(ttl.c_str(), -1, &ft,
                RectF((float)r.left + 10.0f, (float)r.top, (float)(r.right - r.left - 26), (float)(r.bottom - r.top)),
                &sfL, &tx);
            if (g_tabs.size() > 1) {   // 关闭 ×
                RECT xr = PetTabCloseRect(r);
                StringFormat sfX; sfX.SetAlignment(StringAlignmentCenter); sfX.SetLineAlignment(StringAlignmentCenter);
                g.DrawString(L"×", -1, &ft,
                    RectF((float)xr.left, (float)xr.top, (float)(xr.right - xr.left), (float)(xr.bottom - xr.top)),
                    &sfX, inc ? &tx : &tbDim);
            }
        }
        // 新建标签钮
        {
            RECT nr = PetNewTabRect();
            SolidBrush nbg(BrSceneBare() ? BrBg() : (BrSceneDark() ? Color(255, 22, 27, 34) : Color(255, 246, 246, 246)));
            GraphicsPath np; AddRoundRect(np, nr.left, nr.top, nr.right - nr.left, nr.bottom - nr.top, 14);
            g.FillPath(&nbg, &np);
            if (!BrSceneBare()) { Pen nedge(BrLine(), 1.0f); g.DrawPath(&nedge, &np); }
            StringFormat sfX; sfX.SetAlignment(StringAlignmentCenter); sfX.SetLineAlignment(StringAlignmentCenter);
            g.DrawString(L"+", -1, &ft,
                RectF((float)nr.left, (float)nr.top, (float)(nr.right - nr.left), (float)(nr.bottom - nr.top)),
                &sfX, &tbCur);
        }

        // 书签栏：地址工具条下方一排收藏站点（有收藏且开关打开时才画；网页区上边界与 BrFavH() 同源）
        if (g_favBarShown) {
            int y0 = BrS(66), y1 = BrS(66) + BrFavH();
            SolidBrush barBg(BrSceneDark() ? BrCard() : Color(255, 252, 247, 242));
            g.FillRectangle(&barBg, 0, y0, w, y1 - y0);
            Pen hair(BrLine(), 1.0f);
            g.DrawLine(&hair, (REAL)0, (REAL)(y1 - 1), (REAL)w, (REAL)(y1 - 1));
            StringFormat sfC; sfC.SetAlignment(StringAlignmentCenter); sfC.SetLineAlignment(StringAlignmentCenter);
            sfC.SetTrimming(StringTrimmingEllipsisCharacter);
            sfC.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsLineLimit);   // 长书名/多行标题只留一行，超出省略号
            Font ftFav(BrChromeFont().c_str(), 11.0f * BrF(), FontStyleRegular, UnitPixel);  // 书签栏专用小字，避免和标签条字号冲突导致换行
            int nFav = BrowserFavCount();
            for (int i = 0; i < nFav; ++i) {
                RECT fr = BrFavPillRect(i);
                if (fr.right > w) break;                     // 放不下的不画（命中同样跳过）
                GraphicsPath fp; AddRoundRect(fp, fr.left, fr.top, fr.right - fr.left, fr.bottom - fr.top, 9);
                SolidBrush pbg(BrSceneDark() ? Color(255, 22, 27, 34) : Color(255, 255, 255, 255));
                g.FillPath(&pbg, &fp);
                Pen pedge(BrLine(), 1.0f); g.DrawPath(&pedge, &fp);
                SolidBrush ptx(BrText());
                g.DrawString(BrowserFavName(i), -1, &ftFav,
                    RectF((float)fr.left + 4.0f, (float)(fr.top + 1), (float)(fr.right - fr.left) - 8.0f,
                          (float)(fr.bottom - fr.top) - 2.0f), &sfC, &ptx);
            }
            // 末尾的“＋ 收藏本页”小圆角钮（真浏览器书签栏习惯）
            RECT pr = BrFavPillRect(nFav);
            if (pr.right <= w) {
                GraphicsPath fp; AddRoundRect(fp, pr.left, pr.top, pr.right - pr.left, pr.bottom - pr.top, 9);
                SolidBrush pbg(BrSceneDark() ? Color(255, 30, 36, 44) : Color(255, 250, 246, 240)); g.FillPath(&pbg, &fp);
                Pen pedge(BrLine(), 1.0f); g.DrawPath(&pedge, &fp);
                SolidBrush ptx(BrSub());
                g.DrawString(L"＋ 收藏本页", -1, &ft,
                    RectF((float)pr.left + 4.0f, (float)pr.top, (float)(pr.right - pr.left) - 8.0f,
                          (float)(pr.bottom - pr.top)), &sfC, &ptx);
            }
        }

        // 右上角：最小化 / 最大化 / 关闭（无系统标题栏，自绘三钮；渲染与命中同源）
        RECT minR  = BrWinBtnRect(w, 2);
        RECT maxR  = BrWinBtnRect(w, 1);
        RECT closeR = BrWinBtnRect(w, 0);
        {
            int cy = (minR.top + minR.bottom) / 2;
            for (int i = 2; i >= 0; --i) {
                RECT r = BrWinBtnRect(w, i);
                int cx = (r.left + r.right) / 2;
                bool hov = (g_brWinHover == i);
                if (hov) {
                    GraphicsPath bp; AddRoundRect(bp, r.left, r.top, r.right - r.left, r.bottom - r.top, BrS(8));
                    if (i == 0) {                                  // 关闭：悬停红底、白叉（Fluent 习惯）
                        SolidBrush rb(Color(255, 226, 66, 52));
                        g.FillPath(&rb, &bp);
                    } else {                                       // 最小化/最大化：悬停浅底 + 细描边
                        SolidBrush wb(BrSceneDark() ? Color(255, 48, 54, 61) : Color(255, 255, 251, 244));
                        g.FillPath(&wb, &bp);
                        Pen he(BrAccent(), 1.0f);
                        g.DrawPath(&he, &bp);
                    }
                }
                Color ic = (hov && i == 0) ? Color(255, 255, 255, 255) : BrText();
                REAL lw = 1.5f * BrF();
                if (i == 2) {                                      // 最小化：一根细横线
                    Pen line(ic, lw);
                    g.DrawLine(&line, (REAL)(cx - BrS(7)), (REAL)cy + (REAL)BrS(1),
                                       (REAL)(cx + BrS(7)), (REAL)cy + (REAL)BrS(1));
                } else if (i == 1) {                               // 最大化 / 还原：方框 / 双方框
                    Pen box(ic, lw);
                    if (g_browserMax) {
                        g.DrawRectangle(&box, (REAL)(cx - BrS(7)), (REAL)cy - (REAL)BrS(2),
                                        (REAL)BrS(10), (REAL)BrS(7));
                        g.DrawRectangle(&box, (REAL)(cx - BrS(3)), (REAL)cy - (REAL)BrS(7),
                                        (REAL)BrS(10), (REAL)BrS(7));
                    } else {
                        g.DrawRectangle(&box, (REAL)(cx - BrS(6)), (REAL)cy - (REAL)BrS(6),
                                        (REAL)BrS(12), (REAL)BrS(12));
                    }
                } else {                                           // 关闭：两笔斜线
                    Pen xp(ic, lw + 0.2f * BrF());
                    g.DrawLine(&xp, (REAL)(cx - BrS(6)), (REAL)cy - (REAL)BrS(6),
                                     (REAL)(cx + BrS(6)), (REAL)cy + (REAL)BrS(6));
                    g.DrawLine(&xp, (REAL)(cx + BrS(6)), (REAL)cy - (REAL)BrS(6),
                                     (REAL)(cx - BrS(6)), (REAL)cy + (REAL)BrS(6));
                }
            }
        }

        // 地址行（35–66）整行铺实白，保证地址框/工具钮间隙不透桌面
        // 地址行（35–66）整行铺情景底色，保证地址框/工具钮间隙不漏底
        SolidBrush addrRowBg(g_brScene == 2 ? Color(255, 13, 17, 23) : (g_brScene == 4 ? Color(255, 32, 33, 36) : BrBg()));
        g.FillRectangle(&addrRowBg, (REAL)0, (REAL)BrS(35), (REAL)w, (REAL)BrS(31));
        // 网址框左侧星标钮（点一下加入收藏夹）：所有模式都保留，纯色档只去掉彩色底
        {
            RECT star = BrStarRect(w);
            SolidBrush sb(BrSceneBare() ? BrSub() : (BrSceneDark() ? BrAccent() : Color(255, 235, 120, 60)));
            StringFormat sfc; sfc.SetAlignment(StringAlignmentCenter); sfc.SetLineAlignment(StringAlignmentCenter);
            Font fst(L"Segoe UI Symbol", 16.0f * BrF(), FontStyleRegular, UnitPixel);
            g.DrawString(L"\u2605", -1, &fst,
                RectF((float)star.left, (float)star.top, (float)(star.right - star.left), (float)(star.bottom - star.top)),
                &sfc, &sb);
        }
        // 行 2：左半网址框 + 右半搜索框 + 工具按钮（白底与 EDIT 子控件共用同一矩形，杜绝错位）
        RECT addrR = BrUrlRect(w);
        RECT srchR = BrSearchRect(w);
        // 地址栏左侧：后退 / 前进 / 回新建标签页。无历史时对应箭头变暗且不可点。
        {
            bool canBack = BrowserCanGoBack();
            bool canFwd  = BrowserCanGoForward();
            g_brCanBack = canBack; g_brCanFwd = canFwd;   // 同步缓存，定时器据此判断是否需要重绘
            for (int i = 0; i < 4; ++i) {
                RECT b = BrNavBtnRect(w, i);
                bool on = (i == 0) ? canBack : (i == 1 ? canFwd : true);
                SolidBrush bb(BrSceneBare() ? BrBg() : (on ? (BrSceneDark() ? Color(235, 30, 36, 44) : Color(235, 255, 255, 255))
                                                              : (BrSceneDark() ? Color(170, 22, 27, 34) : Color(170, 248, 248, 248))));
                GraphicsPath bp; AddRoundRect(bp, b.left, b.top, b.right - b.left, b.bottom - b.top, 15);
                g.FillPath(&bb, &bp);
                int cx = (b.left + b.right) / 2, cy = (b.top + b.bottom) / 2;
                Pen ap(on ? BrText() : BrSub(), 1.7f * BrF());
                if (i == 0) {          // 后退：向左的折线箭头
                    g.DrawLine(&ap, (REAL)(cx + BrS(4)), (REAL)cy - (REAL)BrS(7),
                                     (REAL)(cx - BrS(3)), (REAL)cy);
                    g.DrawLine(&ap, (REAL)(cx - BrS(3)), (REAL)cy,
                                     (REAL)(cx + BrS(4)), (REAL)cy + (REAL)BrS(7));
                } else if (i == 1) {   // 前进：向右的折线箭头
                    g.DrawLine(&ap, (REAL)(cx - BrS(4)), (REAL)cy - (REAL)BrS(7),
                                     (REAL)(cx + BrS(3)), (REAL)cy);
                    g.DrawLine(&ap, (REAL)(cx + BrS(3)), (REAL)cy,
                                     (REAL)(cx - BrS(4)), (REAL)cy + (REAL)BrS(7));
                } else if (i == 2) {   // 回新建标签页：小房子
                    g.DrawLine(&ap, (REAL)(cx - BrS(7)), (REAL)cy - (REAL)BrS(1),
                                     (REAL)cx, (REAL)cy - (REAL)BrS(8));
                    g.DrawLine(&ap, (REAL)cx, (REAL)cy - (REAL)BrS(8),
                                     (REAL)(cx + BrS(7)), (REAL)cy - (REAL)BrS(1));
                    g.DrawRectangle(&ap, (REAL)(cx - BrS(5)), (REAL)cy - (REAL)BrS(1),
                                    (REAL)BrS(10), (REAL)BrS(7));
                } else if (BrowserIsLoading()) {   // 正在加载：同一个钮变成“停止 ×”
                    Pen xp(BrText(), 1.7f * BrF());
                    g.DrawLine(&xp, (REAL)(cx - BrS(6)), (REAL)(cy - BrS(6)),
                                   (REAL)(cx + BrS(6)), (REAL)(cy + BrS(6)));
                    g.DrawLine(&xp, (REAL)(cx + BrS(6)), (REAL)(cy - BrS(6)),
                                   (REAL)(cx - BrS(6)), (REAL)(cy + BrS(6)));
                } else {               // 刷新：顺时针开口圆弧 + 箭头
                    Pen rp(on ? BrText() : BrSub(), 1.7f * BrF());
                    g.DrawArc(&rp, (REAL)(cx - BrS(7)), (REAL)(cy - BrS(7)),
                              (REAL)BrS(18), (REAL)BrS(18), 40.0f, 265.0f);
                    g.DrawLine(&rp, (REAL)(cx + BrS(6)), (REAL)(cy - BrS(8)),
                                    (REAL)(cx + BrS(1)), (REAL)(cy - BrS(8)));
                    g.DrawLine(&rp, (REAL)(cx + BrS(6)), (REAL)(cy - BrS(8)),
                                    (REAL)(cx + BrS(5)), (REAL)(cy - BrS(2)));
                }
            }
        }
        SolidBrush addrBg(BrSceneDark() ? Color(255, 22, 27, 34) : Color(255, 255, 255, 255));
        GraphicsPath addrPath; AddRoundRect(addrPath, addrR.left, addrR.top,
            addrR.right - addrR.left, addrR.bottom - addrR.top, BrS(18));
        if (BrSceneBare()) {
            // 深度浏览/极简：地址区不套圆角卡片，只保一条细分隔线，减少视觉噪点
            Pen hairLine(BrLine(), 1.0f);
            g.DrawLine(&hairLine, (REAL)addrR.left, (REAL)(addrR.bottom - 1), (REAL)addrR.right, (REAL)(addrR.bottom - 1));
        } else {
            g.FillPath(&addrBg, &addrPath);
            Pen addrPen(BrLine(), 1.0f);
            g.DrawPath(&addrPen, &addrPath);
        }
        Pen addrPen(BrLine(), 1.0f);
        // 右半：搜索框（只走关键词搜索，默认搜索引擎由设置页决定）
        {
            SolidBrush srBg(BrSceneDark() ? Color(255, 22, 27, 34) : Color(255, 255, 255, 255));
            GraphicsPath srPath; AddRoundRect(srPath, srchR.left, srchR.top,
                srchR.right - srchR.left, srchR.bottom - srchR.top, BrS(18));
            if (!BrSceneBare()) {
                g.FillPath(&srBg, &srPath);
                g.DrawPath(&addrPen, &srPath);
            } else {
                g.DrawLine(&addrPen, (REAL)srchR.left, (REAL)(srchR.bottom - 1), (REAL)srchR.right, (REAL)(srchR.bottom - 1));
            }
            int cx = srchR.left + BrS(17), cy = (srchR.top + srchR.bottom) / 2;
            Pen mp(BrSub(), 1.4f * BrF());
            g.DrawEllipse(&mp, (REAL)(cx - BrS(5)), (REAL)(cy - BrS(6)), (REAL)BrS(11), (REAL)BrS(11));
            g.DrawLine(&mp, (REAL)(cx + BrS(4)), (REAL)(cy + BrS(4)),
                             (REAL)(cx + BrS(9)), (REAL)(cy + BrS(9)));
        }
        // 地址栏文字由 EDIT 子控件（g_brAddrEdit）承载，外壳只画白底圆角底
        Font fb(L"Microsoft YaHei UI", 15.0f * BrF(), FontStyleRegular, UnitPixel);
        SolidBrush addrTx(BrText());

        // 工具按钮：收藏夹 / 下载 / 工作区 / 设置（新建标签已由标签条 + 承担）
        // 所有情景（含深度浏览 / 极简）都保留这一排：功能入口不能因为换皮消失（用户实测提过）
        Font fbTool(L"Microsoft YaHei UI", 17.0f * BrF(), FontStyleRegular, UnitPixel);
        const wchar_t* sym[5] = { L"+", L"☆", L"↓", L"▦", L"⚙" };
        for (int i = 0; i < 5; ++i) {
            RECT b = BrToolBtn(w, i);
            if (!BrSceneBare()) {   // 纯色档不画底、不描边，只留图标
                SolidBrush bb(BrSceneDark() ? Color(200, 30, 36, 44) : Color(200, 255, 255, 255));
                GraphicsPath bp; AddRoundRect(bp, b.left, b.top, b.right - b.left, b.bottom - b.top, 15);
                g.FillPath(&bb, &bp);
            }
            StringFormat sfC; sfC.SetAlignment(StringAlignmentCenter); sfC.SetLineAlignment(StringAlignmentCenter);
            g.DrawString(sym[i], -1, &fbTool,
                RectF((float)b.left, (float)b.top, (float)(b.right - b.left), (float)(b.bottom - b.top)),
                &sfC, &addrTx);
        }
        // 最右「…」：Edge 式溢出面板（新建/缩放/收藏/历史/下载/打印/查找…；情景模式也在这里）
        {
            RECT b = BrMoreBtn(w);
            SolidBrush bb(BrSceneBare() ? BrBg() : (BrSceneDark() ? Color(220, 30, 36, 44) : Color(220, 255, 255, 255)));
            GraphicsPath bp; AddRoundRect(bp, b.left, b.top, b.right - b.left, b.bottom - b.top, 15);
            if (!BrSceneBare()) g.FillPath(&bb, &bp);   // 纯色档不铺底，但「…」必须画（否则进不了情景菜单）
            Pen dots(BrText(), 2.0f * BrF());
            int cy = (b.top + b.bottom) / 2, cx = (b.left + b.right) / 2;
            for (int k = -1; k <= 1; ++k) {
                REAL x = (REAL)(cx + k * BrS(7));
                g.DrawLine(&dots, x, (REAL)cy - 1.0f, x + BrS(1), (REAL)cy);
            }
        }
    }
    BitBlt(dc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(hwnd, &ps);
}

// ---------- AI 对话（build17） ----------
struct AiReq { AiConfig cfg; std::wstring user; };   // 拷贝配置，避免后台线程读共享状态
struct AiDetectRes { bool ok; std::wstring addr, model; };   // 探测结果经消息传回主线程应用，避免跨线程写共享状态
struct AiBalReq { AiConfig cfg; };
struct AiBalRes { bool supported, avail; std::wstring text; };   // 云端账户状态（余额为 0 时提前拦住）

// ---------- AI 附件 / 文件解析（文字+图片+Word+Excel 离线解析） ----------
static std::wstring U8W(const std::string& s) {   // UTF-8 字节串 → UTF-16
    int wn = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0);
    if (wn <= 0) return L"";
    std::wstring w((size_t)wn, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], wn);
    return w;
}
static std::wstring XmlUnescape(const std::string& s) {
    std::wstring w = U8W(s);
    struct R { const wchar_t* a; wchar_t b; } reps[] = {
        {L"&lt;",L'<'},{L"&gt;",L'>'},{L"&amp;",L'&'},{L"&quot;",L'"'},{L"&apos;",L'\''},{L"&nbsp;",L' '}
    };
    for (auto& r : reps) {
        std::wstring a(r.a);
        for (size_t p = w.find(a); p != std::wstring::npos; p = w.find(a, p + 1))
            w.replace(p, a.size(), 1, r.b);
    }
    return w;
}
static bool AiLoadReady() {   // 读注册表：本地AI配置是否已就绪
    HKEY k; DWORD v = 0; DWORD sz = sizeof(v);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet\\AI", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        DWORD t = REG_DWORD;
        RegQueryValueExW(k, L"Ready", NULL, &t, (LPBYTE)&v, &sz);
        RegCloseKey(k);
    }
    return v != 0;
}
static void AiSaveReady(bool r) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet\\AI", 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) == ERROR_SUCCESS) {
        DWORD v = r ? 1 : 0;
        RegSetValueExW(k, L"Ready", 0, REG_DWORD, (const BYTE*)&v, sizeof(v));
        RegCloseKey(k);
    }
}
// 读取本地文本文件（txt/md/log/csv）：UTF-8 优先，其次 GBK；返回 UTF-16
static std::wstring AiReadTextFile(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return L"";
    DWORD sz = GetFileSize(h, NULL);
    if (sz == 0 || sz > 8 * 1024 * 1024) { CloseHandle(h); return L""; }
    std::vector<BYTE> buf((size_t)sz);
    DWORD rd = 0;
    ReadFile(h, buf.data(), sz, &rd, NULL);
    CloseHandle(h);
    std::string s((const char*)buf.data(), (size_t)rd);
    if (rd >= 3 && buf[0]==0xEF && buf[1]==0xBB && buf[2]==0xBF) s = s.substr(3);   // 去 UTF-8 BOM
    int wn = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0);
    if (wn > 0) {
        std::wstring w((size_t)wn, 0);
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], wn);
        return w;
    }
    wn = MultiByteToWideChar(936, 0, s.c_str(), (int)s.size(), NULL, 0);   // 回退 GBK
    if (wn > 0) {
        std::wstring w((size_t)wn, 0);
        MultiByteToWideChar(936, 0, s.c_str(), (int)s.size(), &w[0], wn);
        return w;
    }
    return L"";
}
// 从 ZIP（docx/xlsx）读取指定条目并解压为文本（zlib inflate，raw deflate）
static bool ZipReadEntry(const std::wstring& path, const char* entryName, std::string& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD sz = GetFileSize(h, NULL);
    if (sz == 0 || sz > 64 * 1024 * 1024) { CloseHandle(h); return false; }
    std::vector<BYTE> data((size_t)sz);
    DWORD rd = 0;
    ReadFile(h, data.data(), sz, &rd, NULL);
    CloseHandle(h);
    if (rd != sz) return false;
    size_t n = data.size();
    // 定位 EOCD（0x06054b50）
    size_t eocd = (size_t)-1;
    size_t lo = n >= 22 ? n - 22 : 0;
    for (size_t i = lo; i + 22 <= n; i++)
        if (data[i]==0x50 && data[i+1]==0x4b && data[i+2]==0x05 && data[i+3]==0x06) { eocd = i; break; }
    if (eocd == (size_t)-1) return false;
    size_t cdCount = (size_t)data[eocd+10] | ((size_t)data[eocd+11]<<8);
    size_t cdOff = (size_t)data[eocd+16] | ((size_t)data[eocd+17]<<8) | ((size_t)data[eocd+18]<<16) | ((size_t)data[eocd+19]<<24);
    std::string target(entryName);
    size_t p = cdOff;
    for (size_t e = 0; e < cdCount && p + 46 <= n; e++) {
        if (!(data[p]==0x50 && data[p+1]==0x4b && data[p+2]==0x01 && data[p+3]==0x02)) break;
        size_t csize = (size_t)data[p+20] | ((size_t)data[p+21]<<8) | ((size_t)data[p+22]<<16) | ((size_t)data[p+23]<<24);
        size_t usize = (size_t)data[p+24] | ((size_t)data[p+25]<<8) | ((size_t)data[p+26]<<16) | ((size_t)data[p+27]<<24);
        size_t namelen = (size_t)data[p+28] | ((size_t)data[p+29]<<8);
        size_t extralen = (size_t)data[p+30] | ((size_t)data[p+31]<<8);
        size_t commentlen = (size_t)data[p+32] | ((size_t)data[p+33]<<8);
        size_t lho = (size_t)data[p+42] | ((size_t)data[p+43]<<8) | ((size_t)data[p+44]<<16) | ((size_t)data[p+45]<<24);
        std::string name((const char*)&data[p+46], namelen);
        if (name == target) {
            if (lho + 30 > n) return false;
            size_t method = (size_t)data[lho+8] | ((size_t)data[lho+9]<<8);
            size_t lnamelen = (size_t)data[lho+26] | ((size_t)data[lho+27]<<8);
            size_t lextralen = (size_t)data[lho+28] | ((size_t)data[lho+29]<<8);
            size_t ds = lho + 30 + lnamelen + lextralen;
            if (ds + csize > n) return false;
            if (method == 0) { out.assign((const char*)&data[ds], csize); return true; }
            if (method == 8) {
                out.resize(usize);
                z_stream zs; memset(&zs, 0, sizeof(zs));
                if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) return false;
                zs.next_in = (Bytef*)&data[ds]; zs.avail_in = (uInt)csize;
                zs.next_out = (Bytef*)&out[0]; zs.avail_out = (uInt)usize;
                int r = inflate(&zs, Z_FINISH);
                inflateEnd(&zs);
                if (r != Z_STREAM_END) return false;
                out.resize(zs.total_out);
                return true;
            }
            return false;
        }
        p += 46 + namelen + extralen + commentlen;
    }
    return false;
}
// Word(docx)：解 document.xml，收集 <w:t> 文本，段落换行
static std::wstring AiExtractDocx(const std::wstring& path) {
    std::string xml;
    if (!ZipReadEntry(path, "word/document.xml", xml)) return L"";
    std::wstring text;
    size_t i = 0, n = xml.size();
    while (i < n) {
        if (xml.compare(i, 6, "</w:p>") == 0) { text += L"\n"; i += 6; continue; }
        if (xml.compare(i, 4, "<w:t") == 0 || xml.compare(i, 4, "<w:tab") == 0) {
            size_t gt = xml.find('>', i);
            if (xml.compare(i, 4, "<w:tab") == 0) { if (gt != std::string::npos) text += L"\t"; i = (gt==std::string::npos?i+4:gt+1); continue; }
            size_t et = xml.find("</w:t>", gt);
            if (gt != std::string::npos && et != std::string::npos) {
                text += XmlUnescape(xml.substr(gt + 1, et - gt - 1));
                i = et + 6;
                continue;
            }
        }
        i++;
    }
    return text;
}
// Excel(xlsx)：sharedStrings + sheet1 单元格
static std::wstring AiExtractXlsx(const std::wstring& path) {
    std::string ss;
    std::vector<std::wstring> shared;
    if (ZipReadEntry(path, "xl/sharedStrings.xml", ss)) {
        size_t p = 0;
        while ((p = ss.find("<si>", p)) != std::string::npos) {
            size_t e = ss.find("</si>", p);
            if (e == std::string::npos) break;
            std::wstring cell;
            size_t q = p;
            while ((q = ss.find("<t", q)) != std::string::npos && q < e) {
                size_t gt = ss.find('>', q), et = ss.find("</t>", gt);
                if (gt == std::string::npos || et == std::string::npos || et >= e) break;
                cell += XmlUnescape(ss.substr(gt + 1, et - gt - 1));
                q = et + 4;
            }
            shared.push_back(cell);
            p = e + 5;
        }
    }
    std::string sh;
    ZipReadEntry(path, "xl/worksheets/sheet1.xml", sh);
    std::wstring text;
    size_t p = 0;
    while (p < sh.size()) {
        size_t c = sh.find("<c ", p);
        if (c == std::string::npos) break;
        size_t e = sh.find("</c>", c);
        if (e == std::string::npos) { p = c + 1; continue; }
        std::string cellxml = sh.substr(c, e - c);
        bool isS = cellxml.find("t=\"s\"") != std::string::npos;
        bool selfClose = cellxml.find("/>") != std::string::npos;
        size_t v1 = cellxml.find("<v>"), v2 = cellxml.find("</v>");
        std::wstring val;
        if (v1 != std::string::npos && v2 != std::string::npos) {
            std::string v = cellxml.substr(v1 + 3, v2 - v1 - 3);
            if (isS) {
                int idx = 0; for (char ch : v) { if (ch < '0' || ch > '9') break; idx = idx * 10 + (ch - '0'); }
                if (idx >= 0 && idx < (int)shared.size()) val = shared[(size_t)idx];
            } else {
                val = XmlUnescape(v);
            }
        }
        text += val + L"\t";
        p = selfClose ? (e + 4) : (c + 3);
    }
    if (text.empty()) for (auto& s : shared) { text += s + L"\n"; }
    return text;
}
// 按扩展名提取附件内容，返回一段可发送给模型的文本
static std::wstring AiExtractFile(const std::wstring& path) {
    std::wstring fn = path;
    size_t bar = fn.find_last_of(L"\\/");
    if (bar != std::wstring::npos) fn = fn.substr(bar + 1);
    std::wstring ext;
    size_t dot = fn.find_last_of(L'.');
    if (dot != std::wstring::npos) ext = fn.substr(dot);
    std::wstring body;
    if (ext == L".docx") body = AiExtractDocx(path);
    else if (ext == L".xlsx") body = AiExtractXlsx(path);
    else if (ext == L".txt" || ext == L".md" || ext == L".log" || ext == L".csv") body = AiReadTextFile(path);
    else if (ext == L".png" || ext == L".jpg" || ext == L".jpeg" || ext == L".bmp" || ext == L".gif")
        return L"【图片 " + fn + L"】当前本地模型不支持直接看图，已忽略图片内容（可另行用 OCR 识别图中文字）。";
    else return L"【文件 " + fn + L"】不支持的格式，已忽略。";
    if (body.empty()) return L"【文件 " + fn + L"】未能解析出文字内容。";
    return L"【文件 " + fn + L" 内容】\n" + body;
}
// 附件按钮：弹出文件选择（多选，追加到 g_aiAttach）
static void AiPickAttachments() {
    wchar_t buf[MAX_PATH * 24];
    buf[0] = 0;
    OPENFILENAMEW ofn = { sizeof(ofn) };
    ofn.hwndOwner = g_aiWnd;
    ofn.lpstrFilter = L"支持的文件\0*.txt;*.md;*.log;*.csv;*.docx;*.xlsx;*.png;*.jpg;*.jpeg;*.bmp;*.gif\0文字文件\0*.txt;*.md;*.log;*.csv\0Word 文档\0*.docx\0Excel 表格\0*.xlsx\0图片\0*.png;*.jpg;*.jpeg;*.bmp;*.gif\0所有文件\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = sizeof(buf) / sizeof(buf[0]);
    ofn.Flags = OFN_EXPLORER | OFN_ALLOWMULTISELECT | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
    if (!GetOpenFileNameW(&ofn)) return;
    if (buf[ofn.nFileOffset - 1] == 0) {   // 多选：目录 + 文件名列表
        std::wstring dir = buf;
        wchar_t* pp = buf + dir.size() + 1;
        while (*pp) {
            g_aiAttach.push_back(dir + L"\\" + pp);
            pp += wcslen(pp) + 1;
        }
    } else {
        g_aiAttach.push_back(buf);
    }
    if (g_aiWnd) RenderGlassSheet(g_aiWnd);
}

// 本机指令协议 —— 用户侧简写（无需模型，直接执行）
static void AiTrimW(std::wstring& s) {
    size_t b = s.find_first_not_of(L" \t\r\n");
    if (b == std::wstring::npos) { s.clear(); return; }
    size_t e = s.find_last_not_of(L" \t\r\n");
    s = s.substr(b, e - b + 1);
}

// 返回 true：这条输入被当作本机操作处理（不再交给模型）
static bool AiDirectExec(const std::wstring& q) {
    if (q.size() < 2 || q[0] != L'!') return false;
    std::wstring body = q.substr(1);
    AiTrimW(body);
    if (body.empty()) return false;
    size_t sp = body.find(L' ');
    std::wstring verb = (sp == std::wstring::npos) ? body : body.substr(0, sp);
    std::wstring rest = (sp == std::wstring::npos) ? std::wstring() : body.substr(sp + 1);
    AiTrimW(rest);

    if (verb == L"run") {
        if (rest.empty()) { g_aiReply += L"用法：!run 命令（例如 !run ver）\n"; return true; }
        if (!BrowserAgentRunCmd(rest.c_str()))
            g_aiReply += L"（这条命令被大橘拦下了：要么改系统/需提权，要么你在权限页里没放开）\n";
        return true;
    }
    if (verb == L"read") {
        if (rest.empty()) { g_aiReply += L"用法：!read 文件绝对路径\n"; return true; }
        if (!BrowserAgentReadFile(rest.c_str()))
            g_aiReply += L"（读取被大橘拦下了）\n";
        return true;
    }
    if (verb == L"write") {
        size_t sep = rest.find(L" :: ");
        if (sep == std::wstring::npos) {
            g_aiReply += L"用法：!write 文件绝对路径 :: 内容（内容写在 :: 后面，单行）\n";
            return true;
        }
        std::wstring p = rest.substr(0, sep), c = rest.substr(sep + 4);
        if (!BrowserAgentWriteFile(p.c_str(), c.c_str()))
            g_aiReply += L"（写入被大橘拦下了：目标在系统目录，或权限没放开）\n";
        return true;
    }
    return false;   // 不是已知指令，照旧交给模型
}

// 模型回复里的指令块（最多执行 5 条，防止模型狂刷）
static int AiRunReplyBlocks(const std::wstring& reply) {
    int n = 0;
    size_t p = 0;
    while (n < 5) {                                   // <daju-run>命令</daju-run>
        size_t a = reply.find(L"<daju-run>", p);
        if (a == std::wstring::npos) break;
        size_t e = reply.find(L"</daju-run>", a + 10);
        if (e == std::wstring::npos) break;
        std::wstring cmd = reply.substr(a + 10, e - (a + 10));
        AiTrimW(cmd);
        if (!cmd.empty()) BrowserAgentRunCmd(cmd.c_str());
        ++n; p = e + 11;
    }
    p = 0;
    while (n < 5) {                                   // <daju-read path="…"/>
        size_t a = reply.find(L"<daju-read", p);
        if (a == std::wstring::npos) break;
        size_t q1 = reply.find(L"path=\"", a);
        if (q1 == std::wstring::npos) break;
        size_t q2 = reply.find(L"\"", q1 + 6);
        if (q2 == std::wstring::npos) break;
        std::wstring pth = reply.substr(q1 + 6, q2 - (q1 + 6));
        if (!pth.empty()) BrowserAgentReadFile(pth.c_str());
        ++n;
        size_t gt = reply.find(L"/>", q2);
        p = (gt == std::wstring::npos) ? q2 + 1 : gt + 2;
    }
    p = 0;
    while (n < 5) {                                   // <daju-write path="…">内容</daju-write>
        size_t a = reply.find(L"<daju-write", p);
        if (a == std::wstring::npos) break;
        size_t q1 = reply.find(L"path=\"", a);
        if (q1 == std::wstring::npos) break;
        size_t q2 = reply.find(L"\"", q1 + 6);
        if (q2 == std::wstring::npos) break;
        size_t gt = reply.find(L">", q2);
        if (gt == std::wstring::npos) break;
        size_t e = reply.find(L"</daju-write>", gt);
        if (e == std::wstring::npos) break;
        std::wstring pth = reply.substr(q1 + 6, q2 - (q1 + 6));
        std::wstring content = reply.substr(gt + 1, e - (gt + 1));
        if (!pth.empty()) BrowserAgentWriteFile(pth.c_str(), content.c_str());
        ++n; p = e + 13;
    }
    return n;
}

static DWORD WINAPI AiThreadProc(LPVOID p) {
    TracePhase(PH_AI_THREAD);
    AiReq* req = (AiReq*)p;
    std::wstring err;
    std::wstring sysPrompt =
        L"你是大橘，一只桌面宠物猫助手。回答保持简洁、口语化。"
        L"当用户明确要求在本机执行操作时，你可以输出指令块，由大橘在用户授权后执行："
        L"跑命令用 <daju-run>命令</daju-run>；写文件用 <daju-write path=\"文件绝对路径\">文件完整内容</daju-write>；"
        L"读文件用 <daju-read path=\"文件绝对路径\"/>。"
        L"不要臆造路径，不确定就先问用户；修改系统、申请管理员权限这类操作一律不要尝试。";
    std::wstring reply = AiChat(req->cfg, sysPrompt, req->user, err);
    if (reply.empty()) reply = L"出错了：" + err;
    std::wstring* out = new std::wstring(L"大橘AI：" + reply + L"\n");
    delete req;
    if (g_aiWnd) PostMessageW(g_aiWnd, AI_MSG_WM, 1, (LPARAM)out);   // 结果指针交给主线程，主线程负责写 g_aiReply/g_aiBusy
    else delete out;
    return 0;
}
static void AiSend() {
    if (g_aiBusy) return;
    std::wstring q = g_aiInput;
    while (!q.empty() && (q.back() == L' ' || q.back() == L'\r' || q.back() == L'\n')) q.pop_back();
    // 以 ! 开头的本机指令直接执行（!run / !read / !write），不交给模型
    if (!q.empty() && q[0] == L'!') {
        size_t before = g_aiReply.size();
        g_aiReply += L"我：" + q + L"\n";      // 先回显问题，执行结果才会排在它下面
        if (AiDirectExec(q)) {
            g_aiInput.clear();
            if (g_aiWnd) InvalidateRect(g_aiWnd, NULL, TRUE);
            return;
        }
        g_aiReply.resize(before);              // 不认识的 !xxx：回滚，按普通对话交给模型
    }
    // 组装发送给模型的完整消息：用户文字 + 各附件本机解析出的文本
    std::wstring full = q;
    if (!g_aiAttach.empty())
        for (auto& f : g_aiAttach) full += L"\n\n" + AiExtractFile(f);
    if (full.empty()) return;   // 无文字且无附件
    // 云端接口没填 Key 就别发出去 —— 原来会发一个注定 401 的请求，只回一句"出错了"
    if (AiModeIsCloud() && g_aiCfg.apiKey.empty()) {
        g_aiStatus = L"当前接口：" + std::wstring(BrowserAiActiveLabel()) + L"，还没填 API Key（点「换接口」填上再发）";
        g_aiStatusOk = false;
        if (g_aiWnd) InvalidateRect(g_aiWnd, NULL, TRUE);
        return;
    }
    // 账户余额不足就在本地拦下 —— 欠费一律回 402，发出去只多一条注定失败的报错。
    // 输入框不清空，用户充值后可以直接重发这一条。
    if (AiSendDisabled()) {
        std::wstring why = g_aiBalMsg.empty()
            ? L"账户余额不足，去 platform.deepseek.com 充值后再发"
            : g_aiBalMsg;
        // 状态行给一句短结论（面板只有 460 宽，长句会被裁掉尾巴），完整原因落到对话区
        g_aiStatus = L"账户余额不足，发送已暂停（充值后自动恢复）";
        g_aiStatusOk = false;
        bool rechecking = AiRecheckBalanceSoon();   // 也许刚充完值：顺手再核一次（30 秒内不重复查）
        g_aiReply += L"我：" + q + L"\n大橘AI：这条没发出去 —— " + why + L"\n";
        if (rechecking)
            g_aiReply += L"（正在重新核对账户余额：刚充值的话，等 1~2 秒再点一次「发送」就能发出去。）\n";
        AiRecheckBalanceSoon();      // 也许刚充完值：顺手再核一次（30 秒内不重复查）
        if (g_aiWnd) InvalidateRect(g_aiWnd, NULL, TRUE);
        return;
    }
    // 回显到对话记录
    g_aiReply += L"我：" + q + L"\n";
    for (auto& f : g_aiAttach) {
        std::wstring fn = f; size_t bar = fn.find_last_of(L"\\/");
        if (bar != std::wstring::npos) fn = fn.substr(bar + 1);
        g_aiReply += L"📎 " + fn + L"\n";
    }
    g_aiInput.clear();
    g_aiBusy = true;
    AiReq* req = new AiReq; req->cfg = g_aiCfg; req->user = full;
    HANDLE hAi = CreateThread(NULL, 0, AiThreadProc, (LPVOID)req, 0, NULL);
    if (hAi) CloseHandle(hAi);   // 不关会持续泄漏线程句柄
    if (g_aiWnd) InvalidateRect(g_aiWnd, NULL, TRUE);
}
// 本地 AI 自动探测（后台线程：探测 Ollama/llama.cpp，结果经消息传回，成功后自动填地址与模型）
static DWORD WINAPI AiDetectThreadProc(LPVOID) {
    std::wstring addr, model, err;
    bool ok = AiDetectLocal(addr, model, err);
    AiDetectRes* res = new AiDetectRes;
    res->ok = ok; res->addr = addr; res->model = model;
    if (g_aiWnd) PostMessageW(g_aiWnd, AI_MSG_WM, 2, (LPARAM)res);   // 探测结果交主线程应用（写 g_aiCfg/g_aiStatus/g_aiDetecting）
    else delete res;
    return 0;
}
static void AiStartDetect() {
    g_aiDetecting = true;
    g_aiStatus = L"正在检测本地 AI 服务（Ollama 11434 / llama.cpp 8080）…";
    g_aiStatusOk = true;
    HANDLE hDet = CreateThread(NULL, 0, AiDetectThreadProc, NULL, 0, NULL);
    if (hDet) CloseHandle(hDet);
}
// 后台查一次云端账户余额。余额为 0 时 DeepSeek 一律回 402，
// 直接在面板上写明原因，省得用户以为「云端压根用不成」是程序坏了。
static DWORD WINAPI AiBalThreadProc(LPVOID p) {
    AiBalReq* req = (AiBalReq*)p;
    bool sup = false, avail = true;
    std::wstring text;
    sup = AiCloudBalance(req->cfg, avail, text);
    delete req;
    AiBalRes* res = new AiBalRes;
    res->supported = sup; res->avail = avail; res->text = text;
    if (g_aiWnd) PostMessageW(g_aiWnd, AI_MSG_WM, 3, (LPARAM)res);
    else delete res;
    return 0;
}
static void CreateAISheet();   // 前置声明：通道选择面板选完要调它
// 被欠费拦下时顺手再核一次余额 —— 用户可能刚充完值，不能让灰按钮一直卡着。
// 30 秒内不重复查，避免连点发送把接口刷爆。
static bool AiRecheckBalanceSoon() {
    ULONGLONG now = GetTickCount64();
    if (now - g_aiBalCheckedAt < 30000) return false;
    g_aiBalCheckedAt = now;
    AiBalReq* bq = new AiBalReq; bq->cfg = g_aiCfg;
    HANDLE h = CreateThread(NULL, 0, AiBalThreadProc, (LPVOID)bq, 0, NULL);
    if (h) { CloseHandle(h); return true; }
    delete bq;
    return false;
}
// 点「大橘 AI」先开大橘自绘的通道选择面板（云端 / 本地），再进对应对话面板
static void AiOpenWithModeMenu() {
    if (g_aiWnd) { SetForegroundWindow(g_aiWnd); return; }
    if (g_aiModeWnd) { SetForegroundWindow(g_aiModeWnd); return; }
    g_aiModeWnd = CreateGlassSheet(L"AI 通道", 340, 248, SheetKind::AIMODE);
}
static void CreateAISheet() {
    if (g_aiWnd) { SetForegroundWindow(g_aiWnd); return; }
    g_aiCfg = AiLoadConfig();          // 打开面板时载入注册表配置
    bool cloudOk = BrowserAiProfileFill(g_aiCfg);     // 再盖一层：用「浏览器 AI 设置」里选中的那份（两边共用一套接口）
    bool isCloud = AiModeIsCloud();    // 以入口菜单的选择为准
    if (!isCloud) {
        // 本地模式：接口强制指向本机，避免上一次的云端 url/key 混进来
        g_aiCfg.engine = 0;
        g_aiCfg.baseUrl = L"http://127.0.0.1:11434";
        g_aiCfg.model   = L"qwen2.5";
        g_aiCfg.apiKey.clear();
        cloudOk = false;
    }
    g_aiReady = AiLoadReady();         // 已保存过配置 → 直接进对话页；否则进配置页
    g_aiState = g_aiReady ? 1 : 0;
    // 选中的是云端接口就按云端走，不再无条件探测本地。
    // 每次进面板都重算状态，否则上一次「未检测到本地 AI 服务」的红字会残留、把云端挡住。
    g_aiStatus.clear();
    g_aiStatusOk = true;
    g_aiDetecting = false;
    g_aiBalBlocked = false;            // 每次进面板重新核一次，上一次的欠费拦截不残留
    g_aiBalMsg.clear();
    g_aiBalCheckedAt = GetTickCount64();   // 面板打开时本来就会查一次，短时间不必重查
    bool needBal = false;              // 余额结果要投递给 g_aiWnd，必须等窗口建好再启动线程
    if (g_aiState == 1) {
        if (isCloud) {
            g_aiStatus = L"当前接口：" + std::wstring(BrowserAiActiveLabel()) +
                         (cloudOk ? L"，可直接对话" : L"，还没填 API Key（点「换接口」去填）");
            g_aiStatusOk = cloudOk;
            if (cloudOk) needBal = true;   // 有 Key 就顺手查余额，欠费直接在状态行点明
        } else {
            AiStartDetect();               // 只有本地模式才去探 Ollama / llama.cpp
        }
    }
    // 高度 510→528。配置页「关闭」矩形 470..500 离面板边只有 10px，和待办/日历同属一类贴边。
    g_aiWnd = CreateGlassSheet(L"大橘 AI", 460, 528, SheetKind::AI);
    if (g_aiWnd) {
        // AI 面板不依赖浏览器面板也要能跑本机操作 —— 授权框与执行结果两个回调都在这注册
        BrowserSetAgentAskHook(&AgentAskCb, nullptr);
        BrowserSetAgentExecHook(&AgentExecCb, nullptr);
        SetTimer(g_aiWnd, 30, 400, NULL);   // 400ms 定时刷新 → 编辑框光标闪烁
        if (needBal) {                      // 窗口句柄已就绪，这时查余额结果才能投递回来
            AiBalReq* bq = new AiBalReq; bq->cfg = g_aiCfg;
            HANDLE hBal = CreateThread(NULL, 0, AiBalThreadProc, (LPVOID)bq, 0, NULL);
            if (hBal) CloseHandle(hBal); else delete bq;
        }
    }
}

// ---------- Sheet 窗口过程 ----------
static LRESULT CALLBACK SheetWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_GETMINMAXINFO:   // 最大化时不许盖住底部任务栏：按工作区（rcWork）限位
            if (GetSheetKind(hwnd) == SheetKind::BROWSER
                || GetSheetKind(hwnd) == SheetKind::MAILVIEW || GetSheetKind(hwnd) == SheetKind::MAILLIST) {
                MINMAXINFO* mmi = (MINMAXINFO*)lp;
                MONITORINFO mi = { sizeof(mi) };
                GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi);
                int fx = GetSystemMetricsForDpi(SM_CXSIZEFRAME, g_brDpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, g_brDpi);
                int fy = GetSystemMetricsForDpi(SM_CYSIZEFRAME, g_brDpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, g_brDpi);
                mmi->ptMaxPosition.x = mi.rcWork.left - mi.rcMonitor.left - fx;
                mmi->ptMaxPosition.y = mi.rcWork.top - mi.rcMonitor.top - fy;
                mmi->ptMaxSize.x = (mi.rcWork.right - mi.rcWork.left) + fx * 2;
                mmi->ptMaxSize.y = (mi.rcWork.bottom - mi.rcWork.top) + fy * 2;
                if (GetSheetKind(hwnd) != SheetKind::BROWSER) {   // 邮件窗：拖太小会挤烂布局，给个下限
                    mmi->ptMinTrackSize.x = 420;
                    mmi->ptMinTrackSize.y = 300;
                }
                return 0;
            }
            break;
        case WM_APP + 120:   // 自检通道：截图（等价于「…」菜单的截图项）
            if (GetSheetKind(hwnd) == SheetKind::BROWSER) { BrowserCapturePage(); return 0; }
            break;
        case WM_APP + 121:   // 自检通道：密码保险箱页
            if (GetSheetKind(hwnd) == SheetKind::BROWSER) { BrowserShowPasswords(); return 0; }
            break;
        case WM_APP + 122:   // 自检通道：AI 接口设置页
            if (GetSheetKind(hwnd) == SheetKind::BROWSER) { BrowserAiSettings(); return 0; }
            break;
        case WM_APP + 123:   // 自检通道：密码保存确认卡
            if (GetSheetKind(hwnd) == SheetKind::BROWSER) { BrowserPwPromptTest(); return 0; }
            break;
        case WM_APP + 124:   // 自检通道：页面内 AI 浮窗
            if (GetSheetKind(hwnd) == SheetKind::BROWSER) { BrowserAiPanel(); return 0; }
            break;
        case WM_APP + 125:   // 自检通道：我的截图（相册页）
            if (GetSheetKind(hwnd) == SheetKind::BROWSER) { BrowserShowShots(); return 0; }
            break;
        case WM_APP + 126:   // 自检通道：删掉最新一张截图
            if (GetSheetKind(hwnd) == SheetKind::BROWSER) { BrowserShotsDelNewest(); return 0; }
            break;
        case WM_APP + 127:   // 自检通道：证书检查当前站点
            if (GetSheetKind(hwnd) == SheetKind::BROWSER) { BrowserCheckCertCurrent(); return 0; }
            break;
        case WM_APP + 129:   // 自检通道：Agent 权限设置页
            if (GetSheetKind(hwnd) == SheetKind::BROWSER) { BrowserAgentPermPage(); return 0; }
            break;
        case WM_APP + 130:   // 自检通道：本地 AI 模型页
            if (GetSheetKind(hwnd) == SheetKind::BROWSER) { BrowserOpenAiLocal(); return 0; }
            break;
        case WM_APP + 131:   // 自检通道：DeepSeek API 页
            if (GetSheetKind(hwnd) == SheetKind::BROWSER) { BrowserOpenAiDeepSeek(); return 0; }
            break;
        case WM_APP + 132:   // 自检通道：触发一次 Agent 读页面（验证三档权限的放行/弹框）
            if (GetSheetKind(hwnd) == SheetKind::BROWSER) { BrowserAgentReadPage(); return 0; }
            break;
        case WM_APP + 133:   // 自检通道：执行 selftest_js.txt 里的脚本（端到端验内置页交互）
            if (GetSheetKind(hwnd) == SheetKind::BROWSER) { BrowserExecSelftestJs(); return 0; }
            break;
        case WM_APP + 134:   // 自检通道：新建一张无痕标签页（验“独立无痕 + 无最近访问”）
            if (GetSheetKind(hwnd) == SheetKind::BROWSER) { AddBrowserIncognitoTab(); InvalidateRect(hwnd, nullptr, TRUE); return 0; }
            break;
        case WM_APP + 128: { // 自检通道：导航到 %LOCALAPPDATA%\DajuPet\selftest.txt 里写的地址
            if (GetSheetKind(hwnd) == SheetKind::BROWSER) {
                std::wstring p = g_dataDir + L"selftest.txt";
                std::wstring u;
                HANDLE f = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                       FILE_ATTRIBUTE_NORMAL, nullptr);
                if (f != INVALID_HANDLE_VALUE) {
                    char buf[2048] = {}; DWORD rd = 0;
                    if (ReadFile(f, buf, sizeof(buf) - 1, &rd, nullptr)) {
                        int n = MultiByteToWideChar(CP_UTF8, 0, buf, (int)rd, nullptr, 0);
                        if (n > 0) { u.resize(n); MultiByteToWideChar(CP_UTF8, 0, buf, (int)rd, &u[0], n); }
                    }
                    CloseHandle(f);
                }
                while (!u.empty() && (u.back() == L'\n' || u.back() == L'\r' || u.back() == L' ')) u.pop_back();
                if (!u.empty()) BrowserNavSelfTest(u.c_str());
                return 0;
            }
            break;
        }
        case WM_NCCALCSIZE:
            // 浏览器面板：客户区铺满整个窗口，系统边框/标题条一点都不留（缩放热区由 WM_NCHITTEST 提供）
            if (wp && GetSheetKind(hwnd) == SheetKind::BROWSER) return 0;
            break;
        case WM_DPICHANGED:   // 系统缩放比例动态变更 → 按新 DPI 重绘面板内容
            // 缩放从 125% 切到 150% 时，工作区尺寸与卡片布局常量都变了，
            // 原来只重绘不重算，等于还按旧尺寸排版（卡片会互相压住）。大面板直接整块重排。
            if (GetSheetKind(hwnd) == SheetKind::HOME && g_homeMax && hwnd == g_homeWnd) {
                ApplyHomeLayout();
            } else {
                InvalidateRect(hwnd, NULL, TRUE);
            }
            return 0;
        case WM_COMMAND:
            // 地址栏下拉补全：点中一条就打开它
            if (LOWORD(wp) == 1501 && (HIWORD(wp) == LBN_SELCHANGE || HIWORD(wp) == LBN_DBLCLK) && g_brSuggest) {
                int sel = (int)SendMessageW(g_brSuggest, LB_GETCURSEL, 0, 0);
                if (sel >= 0 && sel < (int)g_brSuggestUrls.size()) {
                    std::wstring u = g_brSuggestUrls[sel];
                    HideBrSuggest();
                    if (g_brAddrEdit) SetWindowTextW(g_brAddrEdit, u.c_str());
                    BrowserNavigate(u.c_str());
                }
                return 0;
            }
            // 地址栏回车：子类化 PostMessage 到本面板；面板按钮虽走命中判定，回车必须在此接住执行
            // HIWORD 必须为 0（BN_CLICKED 等显式命令），防止 EDIT/定时器的 EN_CHANGE 通知被误当成导航
            if (LOWORD(wp) == IDC_BR_GO && HIWORD(wp) == 0 && g_brAddrEdit) {
                DWORD nowGo = GetTickCount();
                if (nowGo - g_brLastGo < 400) return 0;   // 400ms 去抖：重复回车/连点只算一次打开
                g_brLastGo = nowGo;
                HideBrSuggest();   // 打开新页就把下拉收起来
                wchar_t ab[1024] = {};
                GetWindowTextW(g_brAddrEdit, ab, 1024);
                LogEvent(L"BR_GO edit=" + std::to_wstring((long long)(LONG_PTR)g_brAddrEdit) +
                         L" len=" + std::to_wstring(wcslen(ab)) + L" txt=" + ab);
                if (!BrowserGotoUrlOnly(ab))
                    ShowBubble(L"网址框只填网址喵。要搜关键词请用右边那个搜索框", 200);
                return 0;
            }
            break;
        case WM_KEYDOWN:
            // 逃生：任何面板按 Esc 直接关掉。皮肤面板曾因最大化铺满工作区 + WS_EX_TOPMOST 把任务栏和
            // 「关闭 / 还原」按钮全压住，用户只能去任务管理器；这里留一个键盘出口。浏览器面板的 Esc 另有用途，不抢。
            if (wp == VK_ESCAPE && GetSheetKind(hwnd) != SheetKind::BROWSER) {
                if (g_focusEdit == hwnd) { g_focusEdit = NULL; g_editTarget = 0; }
                DestroyWindow(hwnd);
                return 0;
            }
            // 邮箱输入格的复制粘贴（Ctrl+C 复制整格、Ctrl+V 粘贴）
            if ((GetSheetKind(hwnd) == SheetKind::MAIL || GetSheetKind(hwnd) == SheetKind::MAILLIST) && g_editTarget
                && g_focusEdit == hwnd && (GetKeyState(VK_CONTROL) & 0x8000)) {
                if (wp == 'C' || wp == 'c') {
                    std::wstring* p = MailEditPtr(g_editTarget);
                    if (p && !p->empty()) CopyClipText(*p) ? ShowBubble(L"已复制这一格的内容", 90)
                                                          : ShowBubble(L"剪贴板被占用，复制失败", 90);
                    return 0;
                }
                if (wp == 'V' || wp == 'v') {
                    std::wstring* p = MailEditPtr(g_editTarget);
                    std::wstring in = ClipGetText();
                    if (p && !in.empty()) {
                        bool isPort = (g_editTarget == IDC_MAIL_PORT || g_editTarget == IDC_MAIL_SMTP_PORT);
                        for (wchar_t c : in) {
                            if (isPort) { if (c >= L'0' && c <= L'9' && p->size() < 5) *p += c; }
                            else if (c >= 32 && c != L'\r' && c != L'\n' && p->size() < 96) *p += c;
                        }
                        if (isPort) MailPortCommit(g_editTarget);
                        RenderGlassSheet(hwnd);
                    }
                    return 0;
                }
            }
            // 浏览器面板快捷键（WebView / 面板焦点时兜底；地址框焦点时由 Edit 子类化再拦一层）
            if (GetSheetKind(hwnd) == SheetKind::BROWSER) {
                bool ctrlB = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                bool altB = (GetKeyState(VK_MENU) & 0x8000) != 0;
                if (wp == VK_F5 || (ctrlB && (wp == 'R' || wp == 'r'))) { BrowserReload(); return 0; }
                if (altB && wp == VK_LEFT)  { BrowserGoBack(); return 0; }
                if (altB && wp == VK_RIGHT) { BrowserGoForward(); return 0; }
                if (ctrlB && (wp == 'L' || wp == 'l')) { if (g_brAddrEdit) SetFocus(g_brAddrEdit); return 0; }
                if (ctrlB && (GetKeyState(VK_SHIFT) & 0x8000) && (wp == 'T' || wp == 't')) {
                    ReopenClosedTab(); InvalidateRect(hwnd, nullptr, FALSE); return 0;   // Ctrl+Shift+T 恢复刚关的标签
                }
                if (ctrlB && (wp == 'T' || wp == 't')) { AddBrowserTab(); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
                if (ctrlB && (wp == 'W' || wp == 'w')) {
                    if (g_tabs.size() > 1) { CloseBrowserTab(g_curTab); InvalidateRect(hwnd, nullptr, FALSE); }
                    else PostMessageW(hwnd, WM_COMMAND, IDC_BR_CLOSE, 0);   // 只剩一个标签时等同于关面板（真浏览器习惯）
                    return 0;
                }
                if (ctrlB && (wp == 'D' || wp == 'd')) {
                    const wchar_t* curl = BrowserSheetUrl();
                    if (curl && wcsstr(curl, L"://")) { if (!BrowserAddFavoriteCurrent()) ShowBubble(L"这个页面已经收藏过了喵", 150); }
                    else ShowBubble(L"当前页还不能收藏喵", 150);
                    return 0;
                }
                if (ctrlB && (wp == 'F' || wp == 'f')) { BrowserFindStart(); return 0; }
                if (ctrlB && (wp == 'P' || wp == 'p')) { if (!BrowserShowPrint()) ShowBubble(L"这个页面还不能打印喵", 120); return 0; }
                if (ctrlB && wp == VK_TAB) {           // Ctrl+Tab 切下一个标签
                    if (!g_tabs.empty()) ActivateBrowserTab((g_curTab + 1) % (int)g_tabs.size());
                    InvalidateRect(hwnd, nullptr, FALSE); return 0;
                }
                if (altB && wp == VK_HOME)  { BrowserGoHome(); return 0; }
                if (ctrlB && (wp == VK_OEM_PLUS || wp == VK_ADD))  { BrowserZoomIn(); return 0; }
                if (ctrlB && (wp == VK_OEM_MINUS || wp == VK_SUBTRACT)) { BrowserZoomOut(); return 0; }
                if (ctrlB && (wp == '0' || wp == VK_NUMPAD0)) { BrowserZoomReset(); return 0; }
                if (wp == VK_ESCAPE) { BrowserStopLoading(); return 0; }
                if (wp == VK_F6) { if (g_brAddrEdit) SetFocus(g_brAddrEdit); return 0; }
                if (ctrlB && wp >= '1' && wp <= '9') {   // Ctrl+1..9 直切第 N 个标签
                    int idx = (int)(wp - '1');
                    if (idx < (int)g_tabs.size()) { ActivateBrowserTab(idx); InvalidateRect(hwnd, nullptr, FALSE); }
                    return 0;
                }
            }
            // 大面板键盘层（只在 HOME 生效，其他面板保持原样）
            if (GetSheetKind(hwnd) == SheetKind::HOME) {
                if (wp == VK_TAB) {
                    KbdMoveFocus(hwnd, (GetKeyState(VK_SHIFT) & 0x8000) ? -1 : 1);
                    return 0;
                }
                if (wp == VK_RETURN || wp == VK_SPACE) { KbdActivate(hwnd); return 0; }
                if (wp >= L'1' && wp <= L'6') {          // 1~6：直接跳到第 N 张卡的首个可点控件
                    const std::vector<GlassCtrl>& v = HomeControls();
                    int want = (int)(wp - L'1'), idx = -1, k = -1;
                    for (size_t i = 0; i < v.size(); i++) {
                        if (v[i].type == GC::CARD) { idx++; continue; }
                        if (idx == want && KbdFocusable(v[i])) { k = v[i].id; break; }
                    }
                    if (k > 0) { g_kbdId = k; RenderGlassSheet(hwnd); }
                    return 0;
                }
            }
            if (GetSheetKind(hwnd) == SheetKind::NOTEBOOK && g_noteFocus) {
                // 笔记本打开就聚焦文本区（5253 行），原来 ESC 只退焦点，
                // 要按第二次面板才关，用起来像关不掉。现在一次 ESC 就收：先落盘再关窗。
                if (wp == VK_ESCAPE) {
                    g_noteFocus = false;
                    SaveNotebook();
                    DestroyWindow(hwnd);
                    return 0;
                }
            }
            else if (g_focusEdit == hwnd && g_editTarget == IDC_AI_INPUT && wp == VK_RETURN) { AiSend(); RenderGlassSheet(hwnd); return 0; }
            // 待办输入框按回车 = 直接提交，不再只是退出编辑
            // （Ctrl+Alt+T 直达待办，打完字按回车却没入库，等于白打）
            else if (g_focusEdit == hwnd && g_editTarget == IDC_TODO_TEXT && wp == VK_RETURN) {
                LogEvent(L"todo: 回车提交，缓冲长度 " + std::to_wstring((long long)g_todoText.size()));
                TodoAddFromInput();
                g_focusEdit = NULL; g_editTarget = 0;
                RenderGlassSheet(hwnd);
                return 0;
            }
            else if (g_focusEdit == hwnd && (wp == VK_ESCAPE || wp == VK_RETURN)) { g_focusEdit = NULL; g_editTarget = 0; RenderGlassSheet(hwnd); return 0; }
            if (wp == VK_ESCAPE) { DestroyWindow(hwnd); return 0; }
            break;
        case WM_DROPFILES:                       // 大橘口袋——把文件拖进面板即收纳
            if (GetSheetKind(hwnd) == SheetKind::POCKET) {
                HDROP hd = (HDROP)wp;
                int n = (int)DragQueryFileW(hd, 0xFFFFFFFF, NULL, 0);
                int added = 0;
                for (int i = 0; i < n; i++) {
                    wchar_t path[MAX_PATH * 2] = {0};
                    if (DragQueryFileW(hd, i, path, MAX_PATH * 2) == 0) continue;
                    if (PocketAdd(path)) added++;
                }
                DragFinish(hd);
                SavePocket();
                ShowBubble(added ? L"已经收进口袋啦喵" : L"这些都在口袋里了", 120);
                RenderGlassSheet(hwnd);
                return 0;
            }
            DragFinish((HDROP)wp);
            break;
        case WM_MOUSEWHEEL:
            // 剪贴板历史翻页，滚轮向下 = 下一页，向上 = 上一页
            if (GetSheetKind(hwnd) == SheetKind::CLIPBOARD) {
                int delta = GET_WHEEL_DELTA_WPARAM(wp);
                if (delta < 0) { if (g_clipPage + 1 < ClipPageCount()) g_clipPage++; }
                else if (delta > 0) { if (g_clipPage > 0) g_clipPage--; }
                RenderGlassSheet(hwnd);
                return 0;
            }
            // 读信窗滚轮翻正文，一格滚 3 行
            if (GetSheetKind(hwnd) == SheetKind::MAILVIEW) {
                int delta = GET_WHEEL_DELTA_WPARAM(wp);
                int step = (delta > 0) ? -3 : 3;
                g_mailScr += step;
                int maxScr = (int)g_mailBodyLines.size() - g_mvRows;
                if (maxScr < 0) maxScr = 0;
                if (g_mailScr < 0) g_mailScr = 0;
                if (g_mailScr > maxScr) g_mailScr = maxScr;
                RenderGlassSheet(hwnd);
                return 0;
            }
            break;
        case WM_ACTIVATE:
            // 点面板/菜单的空白区域（或点到别处）不再自动关闭面板，
            // 只在点中菜单项、点关闭按钮、按 ESC 时关闭。
            break;
        case WM_TIMER:
            if (GetSheetKind(hwnd) == SheetKind::RESOURCE) {
                // 面板开着时 GPU 行数才到齐（异步枚举），按最新行数补高，避免底部行被裁
                int wantH = ResourceSheetHeight();
                // curH 换成物理边界比较，否则逻辑读数与设计值永远不等，定时器会反复重设
                RECT wr; GetWindowRect(hwnd, &wr);
                RECT pr = wr;
                HMODULE dwm = LoadLibraryW(L"dwmapi.dll");     // 动态取，避免为这一条再加链接库
                if (dwm) {
                    typedef HRESULT(WINAPI* PFNGetRect)(HWND, DWORD, PVOID, DWORD);
                    PFNGetRect get = (PFNGetRect)GetProcAddress(dwm, "DwmGetWindowAttribute");
                    if (get) { RECT dr; if (SUCCEEDED(get(hwnd, 9 /*DWMWA_EXTENDED_FRAME_BOUNDS*/, &dr, sizeof(RECT)))) pr = dr; }
                    FreeLibrary(dwm);
                }
                int physW = pr.right - pr.left, physH = pr.bottom - pr.top;
                if (physW > 0 && physH != wantH) {
                    // pr 已是物理像素，直接按物理值下发（进程内 SetWindowPos 是 1:1）
                    SetWindowPos(hwnd, HWND_TOPMOST, pr.left, pr.top, physW, wantH, SWP_NOACTIVATE);
                    FreePanelBg(hwnd);
                    RECT nr; GetWindowRect(hwnd, &nr);
                    SetPanelBg(hwnd, CaptureBlur(nr.left, nr.top, nr.right - nr.left, nr.bottom - nr.top));
                }
                SampleAll(); RenderGlassSheet(hwnd);
            }
            if (GetSheetKind(hwnd) == SheetKind::AI && g_focusEdit == hwnd) RenderGlassSheet(hwnd);   // AI 面板聚焦编辑框 → 光标闪烁
            if (GetSheetKind(hwnd) == SheetKind::BROWSER && wp == IDC_BR_URLTIMER) {
                {   // 诊断：地址栏回显失效排查（30 秒一条，量很小，留作长期观察）
                    static DWORD s_last = 0;
                    DWORD now = GetTickCount();
                    if (now - s_last > 30000) {
                        s_last = now;
                        const wchar_t* du = BrowserSheetUrl();
                        LogEvent(L"BR_URLTICK edit=" + std::to_wstring((long long)(LONG_PTR)g_brAddrEdit) +
                                 L" focus=" + std::to_wstring((long long)(LONG_PTR)GetFocus()) +
                                 L" ueAgo=" + std::to_wstring((unsigned long)(now - g_brUserEdit)) +
                                 L" url=" + std::wstring(du ? du : L"(null)"));
                    }
                }
                if (g_brAddrEdit && GetTickCount() - g_brUserEdit > 1500) {   // 用户刚敲过字的一秒半内不抢字
                    const wchar_t* u = BrowserSheetUrl();
                    wchar_t cur[512] = {};
                    GetWindowTextW(g_brAddrEdit, cur, 512);
                    bool focusIn = (GetFocus() == g_brAddrEdit);
                    if (u && u[0] && wcsstr(u, L"://") != nullptr) {
                        // 焦点在框里但框是空的（刚点书签/前进后退后常见的状态）→ 仍然回填，
                        // 否则会出现“页面已经跳到必应、地址栏却一直空白”；框里已有用户正在编辑的
                        // 文字时不覆盖，避免抢字。
                        if (!focusIn || cur[0] == 0) SetWindowTextW(g_brAddrEdit, u);
                    } else if (!u || !u[0])
                        SetWindowTextW(g_brAddrEdit, L""); // 回到首页（地址为空）就清空地址栏，别残留上一页网址
                }
                // 前进/后退可达性变了才重绘外壳（箭头变暗），没变化就不刷，避免定时器造成闪屏
                bool cb2 = BrowserCanGoBack(), cf2 = BrowserCanGoForward();
                if (cb2 != g_brCanBack || cf2 != g_brCanFwd) {
                    g_brCanBack = cb2; g_brCanFwd = cf2;
                    RECT navAll = { 0, BrS(35), BrS(120), BrS(66) };
                    InvalidateRect(hwnd, &navAll, FALSE);
                }
                // 加载状态变了：刷新钮变“停止 ×”或变回刷新，重绘导航钮区域
                bool ld2 = BrowserIsLoading();
                if (ld2 != g_brLoading) {
                    g_brLoading = ld2;
                    RECT rld = { 0, BrS(35), BrS(150), BrS(66) };
                    InvalidateRect(hwnd, &rld, FALSE);
                }
                // 书签栏出现/消失（收藏增删、设置里开关）→ 网页区上边界跟着变，重排宿主并整面板重绘
                bool fb2 = (BrowserFavBarVisible() && BrowserFavCount() > 0);
                if (fb2 != g_favBarShown) {
                    g_favBarShown = fb2;
                    RECT cr2; GetClientRect(hwnd, &cr2);
                    RECT content2 = { 0, BrS(66) + BrFavH(), cr2.right, cr2.bottom };
                    BrowserLayout(content2);
                    InvalidateRect(hwnd, nullptr, TRUE);
                }
            }
            return 0;
        case WM_APP_WEATHER:
            if (GetSheetKind(hwnd) == SheetKind::WEATHER) RenderGlassSheet(hwnd);   // 天气拉到后刷新面板
            return 0;
        case AI_MSG_WM:
            // AI 后台线程结果统一在主线程应用（消除跨线程写共享 std::wstring 的崩溃）
            if (wp == 1) {                          // 对话回复完成
                std::wstring* out = (std::wstring*)lp;
                if (out) {
                    g_aiReply += *out;
                    // 模型若返回了 <daju-run>/<daju-read>/<daju-write>，在这里落执行
                    int nExec = AiRunReplyBlocks(*out);
                    if (nExec > 0)
                        g_aiReply += L"（大橘已按这条回复处理 " + std::to_wstring(nExec) + L" 条本机操作）\n";
                    delete out;
                }
                g_aiBusy = false;
            } else if (wp == 2) {                   // 本地 AI 探测完成
                AiDetectRes* res = (AiDetectRes*)lp;
                if (res) {
                    if (res->ok) {
                        // 当前选的是云端接口就不回写，否则探测到本地服务会把云端 key 清空、地址顶成本地
                        if (!AiModeIsCloud()) {
                            g_aiCfg.baseUrl = res->addr; g_aiCfg.model = res->model; g_aiCfg.apiKey.clear();
                            std::wstring kind = (res->addr == L"http://127.0.0.1:11434") ? L"Ollama" : L"llama.cpp";
                            g_aiStatus = L"已检测到本地 AI（" + kind + L" " + res->addr + L"），模型 " + res->model + L"，可直接对话";
                            g_aiStatusOk = true;
                        } else {
                            g_aiStatus = L"当前接口：" + std::wstring(BrowserAiActiveLabel()) + L"（云端，无需本地服务）";
                            g_aiStatusOk = true;
                        }
                    } else {
                        g_aiStatus = L"未检测到本地 AI 服务。请先启动 Ollama 或 llama.cpp server，再点「检测本地 AI 服务」重新检测";
                        g_aiStatusOk = false;
                    }
                    delete res;
                }
                g_aiDetecting = false;
            } else if (wp == 3) {                   // 云端账户状态查询完成
                AiBalRes* res = (AiBalRes*)lp;
                if (res) {
                    // 把结果落成「能不能发」的状态，让「发送」跟着置灰 / 恢复。
                    // 之前只在状态行写一行橙字，按钮照样能按，按下去还是 402。
                    bool blocked = res->supported && !res->avail && AiModeIsCloud();
                    g_aiBalBlocked = blocked;
                    g_aiBalMsg = blocked ? res->text : std::wstring();
                    if (blocked) {
                        // 状态行只放一句能一眼看懂的结论（面板 460 宽，长句会被裁掉尾巴），
                        // 详细原因交给对话区空态（多行放得下）
                        g_aiStatus = L"账户余额不足，发送已暂停（充值后自动恢复）";
                        g_aiStatusOk = false;
                    } else if (AiModeIsCloud() && !g_aiCfg.apiKey.empty()) {
                        g_aiStatus = L"当前接口：" + std::wstring(BrowserAiActiveLabel()) + L"，可直接对话";
                        g_aiStatusOk = true;
                    }
                    g_aiBalCheckedAt = GetTickCount64();
                    delete res;
                }
            }
            if (GetSheetKind(hwnd) == SheetKind::AI) RenderGlassSheet(hwnd);        // AI 回复完成刷新
            return 0;
        case WM_SETCURSOR: {                      // 悬停在可点控件上显示手型，点下去有明确预期
            POINT pt; GetCursorPos(&pt); ScreenToClient(hwnd, &pt);
            if (HitGlass(hwnd, pt)) { SetCursor(LoadCursorW(NULL, IDC_HAND)); return TRUE; }
            break;
        }
        case WM_NCHITTEST: {
            POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            ScreenToClient(hwnd, &pt);
            SheetKind nk = GetSheetKind(hwnd);
            if (nk == SheetKind::BROWSER) {
                // 无边框窗口：四边/四角留 5px 热区，鼠标贴边就能拖动缩放；其余区域仍是 HTCLIENT
                RECT cr; GetClientRect(hwnd, &cr);
                int bd = BrS(5); if (bd < 4) bd = 4;
                bool L = pt.x < bd, R = pt.x >= cr.right - bd;
                bool T = pt.y < bd, B = pt.y >= cr.bottom - bd;
                if (T && L) return HTTOPLEFT;
                if (T && R) return HTTOPRIGHT;
                if (B && L) return HTBOTTOMLEFT;
                if (B && R) return HTBOTTOMRIGHT;
                if (T) return HTTOP;
                if (B) return HTBOTTOM;
                if (L) return HTLEFT;
                if (R) return HTRIGHT;
                // 标签条空白处 / 标签条右侧空白：按住可以拖动整窗（标签、新建钮仍可点）
                if (pt.y < BrS(34)) {
                    int wW = cr.right - cr.left;
                    RECT bwC = BrWinBtnRect(wW, 0), bwM = BrWinBtnRect(wW, 1), bwN = BrWinBtnRect(wW, 2);
                    if (PtInRect(&bwC, pt) || PtInRect(&bwM, pt) || PtInRect(&bwN, pt)) return HTCLIENT;
                    RECT nr = PetNewTabRect();
                    if (PtInRect(&nr, pt)) return HTCLIENT;
                    bool onTab = false;
                    for (int i = 0; i < (int)g_tabs.size(); ++i) {
                        RECT tr = PetTabRect(i);
                        if (PtInRect(&tr, pt)) { onTab = true; break; }
                    }
                    if (!onTab) return HTCAPTION;
                }
                // 标签条/地址栏/工具钮都在客户区，必须 HTCLIENT，否则点不动
                return HTCLIENT;
            }
            // 笔记本顶部标题区可拖动；控件区保持可点击
            if (nk == SheetKind::NOTEBOOK) {
                if (HitGlass(hwnd, pt)) return HTCLIENT;
                if (pt.y < 40) return HTCAPTION;
            }
            // 邮件两个窗口：标题条可拖动、三钮可点、控件区可点击
            if (nk == SheetKind::MAILVIEW || nk == SheetKind::MAILLIST) {
                if (HitGlass(hwnd, pt)) return HTCLIENT;
                if (pt.y < 44) return HTCAPTION;
            }
            return HTCLIENT;
        }
        case WM_LBUTTONUP: {
            if (g_mailResizeWnd == hwnd) {
                ReleaseCapture();
                g_mailResizeWnd = NULL; g_mailResizeEdge = 0;
                SheetKind mkR = GetSheetKind(hwnd);
                MailWinRemember(mkR == SheetKind::MAILVIEW ? L"View" : L"List", hwnd,
                                mkR == SheetKind::MAILVIEW ? g_mvMax : g_mlMax);
                return 0;
            }
            break;
        }
        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd, 0 }; TrackMouseEvent(&tme);   // 跟踪鼠标离开，避免 hover 残留粘滞
            if (g_mailResizeWnd == hwnd && g_mailResizeEdge) {
                POINT cu; GetCursorPos(&cu);
                int dx = cu.x - g_mailResizePt.x, dy = cu.y - g_mailResizePt.y;
                RECT r = g_mailResizeRect;
                if (g_mailResizeEdge & 1) { r.left += dx; if (r.right - r.left < 420) r.left = r.right - 420; }
                if (g_mailResizeEdge & 2) { r.right += dx; if (r.right - r.left < 420) r.right = r.left + 420; }
                if (g_mailResizeEdge & 4) { r.top += dy; if (r.bottom - r.top < 300) r.top = r.bottom - 300; }
                if (g_mailResizeEdge & 8) { r.bottom += dy; if (r.bottom - r.top < 300) r.bottom = r.top + 300; }
                SetWindowPos(hwnd, NULL, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER);
                return 0;
            }
            if (GetSheetKind(hwnd) == SheetKind::BROWSER) {
                // 浏览器右上角三钮的悬停高亮：只有进出按钮区才重绘那一小块，不整窗刷新
                POINT hpt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
                RECT cr; GetClientRect(hwnd, &cr);
                int hv = -1;
                for (int i = 0; i < 3; ++i) {
                    RECT r = BrWinBtnRect(cr.right, i);
                    if (PtInRect(&r, hpt)) { hv = i; break; }
                }
                if (hv != g_brWinHover) {
                    RECT dirty = BrWinBtnRect(cr.right, 2);
                    dirty.left = BrWinBtnRect(cr.right, 0).left - BrS(4);
                    dirty.right = cr.right;
                    dirty.top -= BrS(3); dirty.bottom += BrS(3);
                    g_brWinHover = hv;
                    InvalidateRect(hwnd, &dirty, FALSE);
                }
                return 0;
            }   // 浏览器是普通窗口 + WebView2，hover 不走 layered 重绘，避免卡顿
            POINT hpt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            int hid = HitGlass(hwnd, hpt);
            if (hid != g_hoverId) { g_hoverId = hid; RenderGlassSheet(hwnd); }
            return 0;
        }
        case WM_MOUSELEAVE: {   // 鼠标离开面板：清除 hover，防止菜单项高亮粘滞
            if (g_hoverId) { g_hoverId = 0; RenderGlassSheet(hwnd); }
            if (g_brWinHover != -1 && GetSheetKind(hwnd) == SheetKind::BROWSER) {
                RECT cr; GetClientRect(hwnd, &cr);
                RECT dirty = BrWinBtnRect(cr.right, 2);
                dirty.left = BrWinBtnRect(cr.right, 0).left - BrS(4);
                dirty.right = cr.right;
                dirty.top -= BrS(3); dirty.bottom += BrS(3);
                g_brWinHover = -1;
                InvalidateRect(hwnd, &dirty, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONDBLCLK: {
            if (GetSheetKind(hwnd) == SheetKind::BROWSER) {
                POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
                for (int i = 0; i < (int)g_tabs.size(); ++i) {
                    RECT r = PetTabRect(i);
                    if (PtInRect(&r, pt)) {   // 双击标签：休眠 / 唤醒
                        if (g_tabs[i].sleeping) {
                            g_tabs[i].sleeping = false;
                            g_tabs[i].url = g_tabs[i].sleepUrl;
                            g_tabs[i].title = g_tabs[i].sleepTitle.empty() ? L"新建标签页" : g_tabs[i].sleepTitle;
                            g_tabs[i].sleepUrl.clear();
                            g_tabs[i].sleepTitle.clear();
                            if (i == g_curTab) NavigateTab(g_tabs[i]);
                            ShowBubble(L"标签页已唤醒喵", 120);
                        } else {
                            int prevCur = g_curTab;
                            SleepBrowserTab(i);
                            ShowBubble(i == prevCur ? L"标签页已休眠，页面先替你收起来喵"
                                                    : L"标签页已休眠喵", 120);
                        }
                        InvalidateRect(hwnd, nullptr, FALSE);
                        UpdateWindow(hwnd);
                        return 0;
                    }
                }
            }
            break;
        }
        case WM_MBUTTONUP: {   // 中键：点标签＝关标签，点书签＝新标签打开（真浏览器习惯）
            if (GetSheetKind(hwnd) != SheetKind::BROWSER) break;
            POINT cli = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            for (int i = 0; i < (int)g_tabs.size(); ++i) {
                RECT r = PetTabRect(i);
                if (PtInRect(&r, cli)) {
                    if (g_tabs.size() > 1) { CloseBrowserTab(i); InvalidateRect(hwnd, nullptr, FALSE); }
                    return 0;
                }
            }
            if (g_favBarShown) {
                RECT crM; GetClientRect(hwnd, &crM);
                int n = BrowserFavCount();
                for (int i = 0; i < n; ++i) {
                    RECT fr = BrFavPillRect(i);
                    if (fr.right > crM.right) break;
                    if (PtInRect(&fr, cli)) {
                        const wchar_t* u = BrowserFavUrl(i);
                        if (u && u[0]) AddBrowserTabUrl(u);
                        InvalidateRect(hwnd, nullptr, FALSE);
                        return 0;
                    }
                }
            }
            break;
        }
        case WM_RBUTTONUP: {   // 标签条右键菜单（只对 BROWSER 有效，其他面板维持原样）
            if (GetSheetKind(hwnd) == SheetKind::SKIN) {
                // 皮肤面板：右键任一套皮肤 → 改名（内建那套不给改，它不来自皮肤目录）
                // 消息坐标是物理像素，而布局用设计尺寸（小窗 460×400、最大化=工作区），这里换算一次
                POINT cli = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
                { double k = (double)GetDpiForWindow(hwnd) / 96.0;
                  if (k > 1.01) { cli.x = (LONG)(cli.x / k); cli.y = (LONG)(cli.y / k); } }
                SkinLayout L = SkinLayoutCalc();
                RECT cr; GetClientRect(hwnd, &cr);
                int cw = cr.right - cr.left, chh = cr.bottom - cr.top;
                if (cw > 0 && chh > 0 && (cw != L.W || chh != L.H)) {
                    cli.x = (LONG)((double)cli.x * L.W / cw);
                    cli.y = (LONG)((double)cli.y * L.H / chh);
                }
                int slot = -1;
                for (int i = 0; i < L.capacity; ++i) {
                    RECT b = SkinSlotRect(L, i);
                    if (PtInRect(&b, cli)) { slot = i; break; }
                }
                if (slot >= 0) {
                    int item = g_skinPage * L.capacity + slot;
                    if (item >= 1 && item < SkinItemCount()) {
                        POINT sp = cli; ClientToScreen(hwnd, &sp);
                        CreateSkinMenuSheet(g_skinsList[item - 1], sp);
                        return 0;
                    }
                }
                return 0;
            }
            if (GetSheetKind(hwnd) != SheetKind::BROWSER) break;
            POINT cli = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            for (int i = 0; i < (int)g_tabs.size(); ++i) {
                RECT r = PetTabRect(i);
                if (PtInRect(&r, cli)) {
                    POINT pt = cli; ClientToScreen(hwnd, &pt);
                    BrTabMenu(hwnd, pt, i);
                    return 0;
                }
            }
            break;
        }
        case WM_LBUTTONDOWN: {
            POINT raw = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };   // 折算前的原始客户区坐标（皮肤类面板的命中换算用这个）
            POINT pt = raw;
            // 实测（dbg_click.txt）：本进程里面板客户区就是设计尺寸 460x604，鼠标消息坐标也在这个尺度，
            // 不需要任何 DPI 折算。之前那段 ÷GetDpiForWindow/96 会把 y=125（正好落在「大橘的家」116-146）
            // 压成 y=100，落进上一格「投喂食物」80-110 —— 用户点「大橘的家」结果变成抚摸/投喂的就是它。
            SheetKind mk0 = GetSheetKind(hwnd);
            if (mk0 == SheetKind::MAILVIEW || mk0 == SheetKind::MAILLIST) {
                // 无边框窗口：贴边 7px 拖一下就是缩放（自己实现，不依赖系统厚边框）
                RECT cr0; GetClientRect(hwnd, &cr0);
                const int bd = 7;
                int ed = 0;
                if (pt.x < bd) ed |= 1; else if (pt.x >= cr0.right - bd) ed |= 2;
                if (pt.y < bd) ed |= 4; else if (pt.y >= cr0.bottom - bd) ed |= 8;
                if (ed) {
                    g_mailResizeWnd = hwnd; g_mailResizeEdge = ed;
                    GetWindowRect(hwnd, &g_mailResizeRect);
                    GetCursorPos(&g_mailResizePt);
                    SetCapture(hwnd);
                    return 0;
                }
            }
            HideBrSuggest();   // 点面板任何位置都先收起地址栏下拉（点下拉本身走 listbox 自己的消息）
            int id = HitGlass(hwnd, pt);
            SheetKind kind = GetSheetKind(hwnd);
            if (kind == SheetKind::SKIN)     id = SkinPopupHit(hwnd, SkinControls(), raw, g_skinW, g_skinH);
            if (kind == SheetKind::SKNMENU)  id = SkinPopupHit(hwnd, SkinMenuControls(), raw, 260, 170);
            if (kind == SheetKind::SKINNAME) id = SkinPopupHit(hwnd, SkinNameControls(), raw, 320, 150);
            {   // 实测留痕：记下这次点击的客户区尺寸、原始/折算坐标和命中结果，乱套时一眼看出是哪一步错
                RECT cdr; GetClientRect(hwnd, &cdr);
                FILE* df = NULL;
                if (_wfopen_s(&df, L"C:\\DesktopPet\\dbg_click.txt", L"a") == 0 && df) {
                    fprintf(df, "kind=%d cli=%ldx%ld raw=%ld,%ld pt=%ld,%ld id=%d\n",
                            (int)kind, (long)cdr.right, (long)cdr.bottom, (long)raw.x, (long)raw.y, (long)pt.x, (long)pt.y, id);
                    fclose(df);
                }
            }
            if (id == IDC_AL_HOUR || id == IDC_AL_MIN || id == IDC_TODO_HOUR || id == IDC_TODO_MIN || id == IDC_TODO_TEXT || id == IDC_ANNIV_MMDD || id == IDC_ANNIV_TEXT
                || id == IDC_AI_INPUT) {
                g_editTarget = id; g_focusEdit = hwnd; g_editLen = 0; SetFocus(hwnd); RenderGlassSheet(hwnd); return 0;
            }
            g_focusEdit = NULL; g_editTarget = 0;
            if (!id && kind == SheetKind::CALENDAR) {   // 点击日期格 → 选中该日
                if (pt.x >= 20 && pt.x < 380 && pt.y >= 98 && pt.y < 302) {
                    int cw2 = (380 - 20) / 7;
                    int col = (pt.x - 20) / cw2, row = (pt.y - 98) / 34;
                    int w0 = FirstWeekday(g_calYear, g_calMonth);
                    int day = row * 7 + col - w0 + 1;
                    int days = DaysInMonth(g_calYear, g_calMonth);
                    if (day >= 1 && day <= days) { g_selDay = day; g_calNoteEdit = GetCalDayNote(g_calYear, g_calMonth, day); RenderGlassSheet(hwnd); return 0; }
                }
            }
            if (!id && kind == SheetKind::TODO && pt.x >= 20 && pt.x < 360 && pt.y >= 284 && pt.y < 392) {
                // 点击待办列表区 → 选中该行并切换完成状态（行高 18px，与列表绘制一致）
                int row = (pt.y - 284) / 18;
                int validIdx = 0; g_todoSel = -1;
                int wantAbs = g_todoPage * TODO_PAGE_ROWS + row;   // 翻页后行号要换算成绝对下标
                for (size_t i = 0; i < g_todoItems.size(); i++) {
                    std::wstring body = TodoBody(g_todoItems[i]);
                    if (body.size() < 15) continue;
                    if (validIdx == wantAbs) {
                        g_todoSel = (int)i;
                        std::wstring& l = g_todoItems[i];
                        if (TodoDone(l)) TodoSetDone(l, false);   // 已完成 → 取消完成（只改标记，保住时间/周期）
                        else TodoSetDone(l, true);                 // 未完成 → 标记完成
                        SaveTodo(); TodoMiniRefresh();
                        if (g_hwnd) { PlayMeow(true); g_mode = Mode::HAPPY; g_happyT = 40; Redraw(g_hwnd); }  // 完成庆祝
                        break;
                    }
                    validIdx++;
                }
                RenderGlassSheet(hwnd); return 0;
            }
            if (!id && kind == SheetKind::ANNIVERSARY && pt.x >= 20 && pt.x < 360 && pt.y >= 200 && pt.y < 368) {
                // 点击纪念日列表区 → 选中该行
                int row = (pt.y - 200) / 18;
                int absRow = g_annivPage * ANNIV_PAGE_ROWS + row;   // 翻页后要换算绝对下标
                g_annivSel = (absRow >= 0 && absRow < (int)g_annivItems.size()) ? absRow : -1;
                RenderGlassSheet(hwnd); return 0;
            }
            // 剪贴板的点击已改成每根小条都是独立按钮（IDC_CLIP_ROWBASE 起），
            // 原来靠坐标换算 (y-80)/18 命中文本行的那段已经删掉，避免点到条间空隙时算错行。
            if (!id && kind == SheetKind::STICKYHIST && pt.x >= 20 && pt.x < 380 && pt.y >= 46) {
                // 先判每行删除按钮：点击删除区 → 移除该条历史并刷新
                for (size_t i = 0; i < g_stickyHistDelBtns.size(); i++) {
                    const RECT& d = g_stickyHistDelBtns[i];
                    if (pt.x >= d.left && pt.x <= d.right && pt.y >= d.top && pt.y <= d.bottom) {
                        int absIdx = (i < g_stickyHistRowIdx.size()) ? g_stickyHistRowIdx[i] : (int)i;
                        DeleteStickyHistoryRow(absIdx);
                        RenderGlassSheet(hwnd);
                        return 0;
                    }
                }
                RECT cr; GetClientRect(hwnd, &cr);
                int row = (pt.y - 46) / 18;
                std::vector<std::wstring> lines = LoadStickyHistLines();
                int absRow = g_shPage * SH_PAGE_ROWS + row;   // 翻页后屏幕行号要换算成绝对下标
                if (row >= 0 && absRow >= 0 && absRow < (int)lines.size()) {
                    if (g_stickyHistWnd) DestroyWindow(g_stickyHistWnd);   // 关闭历史面板
                    CreateSticky();                          // 打开大橘便签（先读当前 sticky.txt）
                    // 修正（2026-11-10）：历史行是「时间戳 + 两个空格 + 正文」，原来整行塞进便签，
                    // 连 "2026-11-10 13:40" 一起带过来，看起来像正文被污染。这里只取正文部分。
                    std::wstring srow = lines[absRow];
                    size_t sp = srow.find(L"  ");
                    if (sp != std::wstring::npos) srow = srow.substr(sp + 2);
                    g_stickyText = srow;                     // 载入该条历史正文，可编辑/查看
                    if (g_stickyWnd) { InvalidateRect(g_stickyWnd, NULL, TRUE); SetFocus(g_stickyWnd); }
                    return 0;
                }
            }
            // 书签栏命中：点站点名直接打开（在标签条/命令钮之前判，书签栏位置独立不冲突）
            if (kind == SheetKind::BROWSER && g_favBarShown) {
                RECT crF; GetClientRect(hwnd, &crF);
                int n = BrowserFavCount();
                for (int i = 0; i < n; ++i) {
                    RECT fr = BrFavPillRect(i);
                    if (fr.right > crF.right) break;        // 超出面板宽度的不画也不响应
                    if (PtInRect(&fr, pt)) {
                        const wchar_t* u = BrowserFavUrl(i);
                        if (u && u[0]) { BrowserNavigate(u); InvalidateRect(hwnd, nullptr, FALSE); }
                        return 0;
                    }
                }
                RECT pr2 = BrFavPillRect(n);
                if (pr2.right <= crF.right && PtInRect(&pr2, pt)) {   // 末尾“＋”：收藏当前页
                    const wchar_t* u = BrowserSheetUrl();
                    if (u && wcsstr(u, L"://")) { if (!BrowserAddFavoriteCurrent()) ShowBubble(L"这个页面已经收藏过了喵", 150); }
                    else ShowBubble(L"当前页还不能收藏喵", 150);
                    return 0;
                }
            }
            // 标签条命中（优先于右上角命令钮）
            if (kind == SheetKind::BROWSER) {
                for (int i = 0; i < (int)g_tabs.size(); ++i) {
                    RECT r = PetTabRect(i);
                    if (PtInRect(&r, pt)) {
                        if (g_tabs.size() > 1) {
                            RECT xr = PetTabCloseRect(r);
                            if (PtInRect(&xr, pt)) { CloseBrowserTab(i); InvalidateRect(hwnd, nullptr, FALSE); UpdateWindow(hwnd); return 0; }
                        }
                        ActivateBrowserTab(i); InvalidateRect(hwnd, nullptr, FALSE); UpdateWindow(hwnd); return 0;
                    }
                }
                RECT nr = PetNewTabRect();
                if (PtInRect(&nr, pt)) { AddBrowserTab(); InvalidateRect(hwnd, nullptr, FALSE); UpdateWindow(hwnd); return 0; }
            }
            if (!id) return 0;
            if (id == IDC_BR_CLOSE) {   // 关闭钮：先收内核（宿主子窗此时还活着），再拆面板窗口
                KillTimer(hwnd, IDC_BR_URLTIMER);
                SaveBrowserSession();   // 关面板前把标签记下来（仅“记住标签”开启时生效）
                DestroyBrowserSheet();
                g_brAddrEdit = NULL;
                g_brSearchEdit = NULL;
                DestroyWindow(hwnd);
                return 0;
            }
            if (id == IDC_BR_MAX) { ToggleBrowserMax(hwnd); return 0; }  // 最大化 / 还原
            if (id == IDC_BR_MIN) { ShowWindow(hwnd, SW_MINIMIZE); return 0; } // 最小化收任务栏
            if (kind == SheetKind::BROWSER) {
                if (id == IDC_BR_GO && g_brAddrEdit) {   // 网址框回车：只认网址，不做搜索
                    wchar_t buf[1024] = {};
                    GetWindowTextW(g_brAddrEdit, buf, 1024);
                    std::wstring in = buf;
                    if (!BrowserGotoUrlOnly(in.c_str()))
                        ShowBubble(L"网址框只填网址喵。要搜关键词请用右边那个搜索框", 200);
                    return 0;
                }
                if (id == IDC_BR_SEARCH) {                // 点搜索框空白处：聚焦，不触发搜索
                    if (g_brSearchEdit) SetFocus(g_brSearchEdit);
                    return 0;
                }
                if (id == IDC_BR_SEARCHFOCUSURL) {
                    if (g_brAddrEdit) { SetFocus(g_brAddrEdit); SendMessageW(g_brAddrEdit, EM_SETSEL, 0, -1); }
                    return 0;
                }
                if (id == IDC_BR_MORE) { BrMoreMenu(hwnd); return 0; }   // 「…」溢出面板
                if (id == IDC_BR_TAB) { AddBrowserTab(); InvalidateRect(hwnd, nullptr, FALSE); UpdateWindow(hwnd); return 0; }  // 新建标签
                if (id == IDC_BR_STAR) {   // 星标：一键把当前页塞进收藏夹
                    BrowserAddFavoriteCurrent();
                    g_favBarShown = (BrowserFavBarVisible() && BrowserFavCount() > 0);
                    RECT cr3; GetClientRect(hwnd, &cr3);
                    RECT content3 = { 0, BrS(66) + BrFavH(), cr3.right, cr3.bottom };
                    BrowserLayout(content3);
                    InvalidateRect(hwnd, nullptr, TRUE);
                    ShowBubble(L"已加入收藏夹喵", 120);
                    return 0;
                }
                if (id == IDC_BR_FAV) { BrowserShowBuiltin(L"favorites"); return 0; }   // 收藏夹内置视图
                if (id == IDC_BR_DL)  { BrowserShowBuiltin(L"downloads"); return 0; }   // 下载内置视图
                if (id == IDC_BR_WS)  { BrowserShowBuiltin(L"workspace"); return 0; }   // 工作区内置视图
                if (id == IDC_BR_SET) { BrowserOpenSettings(); return 0; }      // 设置
                if (id == IDC_BR_BACK) {        // 后退（无历史时直接忽略，按钮本来就画成变暗）
                    if (BrowserCanGoBack()) { BrowserGoBack(); InvalidateRect(hwnd, nullptr, FALSE); }
                    return 0;
                }
                if (id == IDC_BR_FWD) {         // 前进
                    if (BrowserCanGoForward()) { BrowserGoForward(); InvalidateRect(hwnd, nullptr, FALSE); }
                    return 0;
                }
                if (id == IDC_BR_HOME) {        // 回新建标签页
                    LogEvent(L"BR_CLICK home");
                    BrowserNavigate(L"");
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
                if (id == IDC_BR_RELOAD) {      // 加载中＝停止，加载完＝刷新
                    LogEvent(L"BR_CLICK reload loading=" + std::to_wstring((int)BrowserIsLoading()));
                    if (BrowserIsLoading()) { BrowserStopLoading(); ShowBubble(L"已停止加载", 90); }
                    else BrowserReload();
                    return 0;
                }
                return 0;   // 历史 / 无痕：接口已备，按钮在后续批次接入
            }
            if (kind == SheetKind::HOME) {
                switch (id) {
                    case IDC_SIZE_SMALL:  g_curSize = SIZE_SMALL;  g_sizeTarget = SIZE_SMALL;  break;
                    case IDC_SIZE_MEDIUM: g_curSize = SIZE_MEDIUM; g_sizeTarget = SIZE_MEDIUM; break;
                    case IDC_SIZE_LARGE:  g_curSize = SIZE_LARGE;  g_sizeTarget = SIZE_LARGE;  break;
                    case IDC_BEHAV_FREE:    g_behavior = Behavior::FREE_RANDOM; g_moveToTaskbar = false; break;
                    case IDC_BEHAV_TASKBAR: g_behavior = Behavior::TASKBAR_ONLY; g_moveToTaskbar = true; g_mode = Mode::WALK; break;
                    case IDC_HOME_MAXTGL: g_homeMax = !g_homeMax; SetHomeMaxOn(g_homeMax); ApplyHomeLayout(); return 0;
                    case IDC_HOME_CLOSE: DestroyWindow(hwnd); return 0;
                    case IDC_HOME_AUTOSTART: SetAutoStart(!IsAutoStart()); break;
                    case IDC_HOME_AUTOMEOW: g_autoMeow = !IsAutoMeow(); SetAutoMeow(g_autoMeow); break;
                    // 静音勾选框与"小/中/大"三档统一走 4 档音量，勾静音=0 档，取消=回中等
                    case IDC_HOME_SILENT: SetSilent(!IsSilent()); RenderGlassSheet(hwnd); break;
                    case IDC_HOME_SITREMIND: g_sitRemind = !IsSitRemind(); SetSitRemind(g_sitRemind); break;
                    case IDC_HOME_WATER: g_waterRemind = !IsWaterRemind(); SetWaterRemind(g_waterRemind); break;
                    case IDC_HOME_WEATHERBAR:
                        g_weatherBarOn = !IsWeatherBar(); SetWeatherBar(g_weatherBarOn);
                        if (g_weatherBarOn) { CreateWeatherBar(); } else { DestroyWeatherBar(); }
                        ShowBubble(g_weatherBarOn ? L"天气小条已开" : L"天气小条已关（这里再点一下就能开回来）", 180);
                        RenderGlassSheet(hwnd);
                        break;
                    case IDC_HOME_STICKY:
                        g_stickyOn = !IsSticky(); SetSticky(g_stickyOn);
                        if (g_stickyOn) { CreateSticky(); } else { DestroySticky(); }
                        break;
                    case IDC_HOME_HOTKEY:
                        g_hotKeyOn = !IsHotKey(); SetHotKey(g_hotKeyOn);
                        if (g_hotKeyOn) {
                            if (g_hwnd) RegisterDajuHotkeys(g_hwnd);
                        } else {
                            UnregisterDajuHotkeys(g_hwnd);
                        }
                        break;
                    case IDC_HOME_REMIND: {
                        bool on = !IsRemind();
                        SetRemind(on);
                        if (on) { CreateRemind(); } else { DestroyRemind(); }
                        ShowBubble(on ? L"提醒框已开" : L"提醒框已关（这里再点一下就能开回来）", 180);
                        RenderGlassSheet(hwnd);
                        break;
                    }
                    case IDC_HOME_TODOMINI:
                        g_todoMiniOn = !IsTodoMini(); SetTodoMini(g_todoMiniOn);
                        if (g_todoMiniOn) { CreateTodoMini(); } else { DestroyTodoMini(); }
                        ShowBubble(g_todoMiniOn ? L"待办浮窗已开" : L"待办浮窗已关（这里再点一下就能开回来）", 180);
                        RenderGlassSheet(hwnd);
                        break;
                    case IDC_HOME_TRAYMENU:
                        SetTrayMenuOn(!IsTrayMenuOn());
                        ShowBubble(IsTrayMenuOn() ? L"托盘左键：弹出大橘菜单" : L"托盘左键：唤回大橘本体", 200);
                        break;
                    case IDC_HOME_BUBBLE_SHORT: g_bubbleScale = 60;  SetBubbleScaleReg(60);  ShowBubble(L"气泡停留：短", 120); break;
                    case IDC_HOME_BUBBLE_NORM:  g_bubbleScale = 100; SetBubbleScaleReg(100); ShowBubble(L"气泡停留：标准", 120); break;
                    case IDC_HOME_BUBBLE_LONG:  g_bubbleScale = 150; SetBubbleScaleReg(150); ShowBubble(L"气泡停留：长", 120); break;
                    // 三档音量统一走 ApplyVolLevel（喵叫/呼噜/播报一起生效，并试听一声）
                    case IDC_HOME_MEOW_LO:  ApplyVolLevel(1, true); RenderGlassSheet(hwnd); break;
                    case IDC_HOME_MEOW_MID: ApplyVolLevel(2, true); RenderGlassSheet(hwnd); break;
                    case IDC_HOME_MEOW_HI:  ApplyVolLevel(3, true); RenderGlassSheet(hwnd); break;
                    case IDC_HOME_MEMWARN: {
                        g_memWarnOn = !g_memWarnOn;
                        SetMemWarnOn(g_memWarnOn);
                        ShowBubble(g_memWarnOn ? L"内存告警已开" : L"内存告警已关（降速保护仍在）", 120);
                        break;
                    }
                    // 数据与备份：面板里直接调既有流程（导出走异步气泡、导入自带确认/回滚）
                    case IDM_EXPORT: ExportBackup(); break;
                    case IDM_IMPORT: DoImportBackup(); break;
                    case IDM_GUIDE:  GuideShow(); break;          // 新手引导：再看一次
                    case IDC_HOME_QUIET: {
                        g_quietOn = !g_quietOn;
                        SetQuietOn(g_quietOn);
                        ShowBubble(g_quietOn ? L"夜间免打扰已开（23:00–07:00 不自动叫）" : L"夜间免打扰已关", 120);
                        break;
                    }
                    case IDC_HOME_SAFEMODE: {
                        // 手动安全模式：只写注册表，下次启动生效（本次运行保持现状，免得中途掐掉天气线程）
                        int cur = CrashGetInt(L"Manual", 0);
                        CrashSetInt(L"Manual", cur ? 0 : 1);
                        ShowBubble(cur ? L"下次启动恢复正常模式" : L"下次启动进入安全模式", 200);
                        break;
                    }
                    case IDC_HOME_CLEANDISK:
                        // 打开系统存储管理（可查看 C 盘用量 + 清理临时文件）
                        ShellExecuteW(NULL, L"open", L"ms-settings:storagesense", NULL, NULL, SW_SHOWNORMAL);
                        break;
                    case IDM_CHECKUPDATE:                        // 在线更新（2026-11-30）
                        UpdStartCheck(true);
                        break;
                    case IDM_WEBMODE: {                          // 网页跳转开关（从菜单挪进来）
                        g_webMode = (WebModeGet() == 1) ? 0 : 1;
                        TtsRegSet(L"WebOpenMode", g_webMode ? L"1" : L"0");
                        ShowBubble(g_webMode ? L"邮件/AI 里的网址以后交给系统浏览器打开"
                                             : L"邮件/AI 里的网址以后都在「大橘浏览器」里打开", 160);
                        RenderGlassSheet(hwnd);
                        break;
                    }
                    case IDC_HOME_FEED:
                        if (g_homeMax) g_homeReopenAfterFeed = true;    // 大面板吃完自动回来
                        DestroyWindow(hwnd);
                        PlayMeow(); g_mode = Mode::HAPPY; g_happyT = 250; g_feedT = 240;   // 吃动画约7秒
                        FeedGained();
                        if (g_hwnd) Redraw(g_hwnd);
                        return 0;
                }
                if (g_hwnd) Redraw(g_hwnd);
            } else if (kind == SheetKind::ALARM) {
                switch (id) {
                    case IDC_AL_TODAY:   g_alarm.mode = 0; break;
                    case IDC_AL_WEEKLY:  g_alarm.mode = 1; break;
                    case IDC_AL_WORKDAY: g_alarm.mode = 2; break;
                    case IDC_AL_MON: case IDC_AL_TUE: case IDC_AL_WED: case IDC_AL_THU:
                    case IDC_AL_FRI: case IDC_AL_SAT: case IDC_AL_SUN:
                        g_alarm.weekmask ^= (1 << (id - IDC_AL_MON)); break;
                    case IDC_AL_WD_WORK: g_alarm.workday = true;  break;
                    case IDC_AL_WD_OFF:  g_alarm.workday = false; break;
                    case IDC_AL_OK: {
                        if (g_alarm.hour<0) g_alarm.hour=0; if (g_alarm.hour>23) g_alarm.hour=23;
                        if (g_alarm.minute<0) g_alarm.minute=0; if (g_alarm.minute>59) g_alarm.minute=59;
                        g_alarm.lastDate = 0; g_alarm.lastKey = 0; g_alarm.enabled = true;   // 改时间/重设后当天也要能响
                        SaveAlarmState();            // 保存后写入注册表，重启仍有效
                        DestroyWindow(hwnd); return 0;
                    }
                    case IDC_AL_CANCEL: DestroyWindow(hwnd); return 0;
                    case IDC_AL_TOGGLE: AlarmDisable(); DestroyWindow(hwnd); return 0;
                }
            } else if (kind == SheetKind::CALENDAR) {
                switch (id) {
                    case IDC_CAL_PREVY: if (g_calYear > 1999) g_calYear--; break;
                    case IDC_CAL_PREVM: { int y = g_calYear, m = g_calMonth - 1; if (m < 1) { m = 12; y--; } if (y >= 1999 && y <= 2030) { g_calYear = y; g_calMonth = m; } } break;
                    case IDC_CAL_NEXTM: { int y = g_calYear, m = g_calMonth + 1; if (m > 12) { m = 1; y++; } if (y >= 1999 && y <= 2030) { g_calYear = y; g_calMonth = m; } } break;
                    case IDC_CAL_NEXTY: if (g_calYear < 2030) g_calYear++; break;
                    case IDC_CAL_CLOSE: DestroyWindow(hwnd); return 0;
                    case IDC_CAL_NOTE: g_editTarget = id; g_focusEdit = hwnd; g_editLen = 0; SetFocus(hwnd); break;
                    case IDC_CAL_SAVE: if (g_selDay > 0) SetCalDayNote(g_calYear, g_calMonth, g_selDay, g_calNoteEdit); break;
                    case IDC_CAL_ANNIV: CreateAnnivSheet(); break;
                }
            } else if (kind == SheetKind::NOTEBOOK) {
                switch (id) {
                    case IDC_NOTE_TEXT: g_noteFocus = true; SetFocus(hwnd); break;
                    case IDC_NOTE_SAVE: SaveNotebook(); break;
                    case IDC_NOTE_MAX: {
                        // 最大化按物理工作区；还原回设计尺寸 420×440（不走读回来的值）
                        RECT wa; WorkAreaPhysical(wa);
                        if (!g_noteMax) {
                            GetWindowRect(hwnd, &g_noteNormal);
                            g_noteMax = true;
                            g_noteMaxW = wa.right - wa.left; g_noteMaxH = wa.bottom - wa.top;
                            SetWindowPos(hwnd, NULL, wa.left, wa.top, g_noteMaxW, g_noteMaxH, SWP_NOZORDER);
                        } else {
                            g_noteMax = false;
                            SheetFitDesign(hwnd, 420, 440, SWP_NOZORDER);
                        }
                        RenderGlassSheet(hwnd);
                        break;
                    }
                    case IDC_NOTE_TRANSLATE: {
                        std::wstring* p = new std::wstring(g_noteText);
                        HANDLE hTr = CreateThread(NULL, 0, TranslateThreadProc, (LPVOID)p, 0, NULL);
                        if (hTr) CloseHandle(hTr);
                        ShowBubble(L"正在翻译…", 90);
                        break;
                    }
                    case IDC_NOTE_CLOSE: DestroyWindow(hwnd); return 0;
                }
            } else if (kind == SheetKind::RESOURCE) {
                if (id == IDC_RES_CLOSE) { DestroyWindow(hwnd); return 0; }
            } else if (kind == SheetKind::TOMATO) {
                switch (id) {
                    case IDC_POMO_25:
                    case IDC_POMO_45:
                    case IDC_POMO_60:
                        if (g_pomoActive) { ShowBubble(L"计时中不能换档位", 90); break; }
                        g_pomoMinutes = (id == IDC_POMO_25) ? 25 : (id == IDC_POMO_45 ? 45 : 60);
                        SavePomoCfg();
                        break;
                    case IDC_POMO_ROW0: case IDC_POMO_ROW1:
                    case IDC_POMO_ROW2: case IDC_POMO_ROW3: {
                        if (g_pomoActive) { ShowBubble(L"计时中不能改绑定", 90); break; }
                        int slot = id - IDC_POMO_ROW0, k = 0;
                        for (size_t i = 0; i < g_todoItems.size(); i++) {
                            if (TodoDone(g_todoItems[i])) continue;
                            if (k == slot) {
                                std::wstring body = TodoBody(g_todoItems[i]);
                                if (g_pomoBind == body) g_pomoBind.clear();   // 再点一次即取消绑定
                                else g_pomoBind = body;
                                SavePomoCfg();
                                break;
                            }
                            k++;
                        }
                        break;
                    }
                    case IDC_POMO_UNBIND: g_pomoBind.clear(); SavePomoCfg(); break;
                    case IDC_POMO_TOGGLE: ToggleTomato(); break;
                    case IDC_POMO_CLOSE: DestroyWindow(hwnd); return 0;
                }
            } else if (kind == SheetKind::POCKET) {
                // 大橘口袋
                if (id >= POCKET_ROWBASE && id < POCKET_ROWBASE + POCKET_ROWMAX) {
                    int idx = g_pocketPage * POCKET_ROWMAX + (id - POCKET_ROWBASE);
                    if (idx < (int)g_pocketItems.size()) {
                        DWORD now = GetTickCount();
                        bool dbl = (g_pocketRowIdx == idx && (now - g_pocketRowTick) < 700);
                        g_pocketRowIdx = idx; g_pocketRowTick = now; g_pocketSel = idx;
                        if (dbl) PocketOpen(g_pocketItems[idx]);   // 双击打开
                    }
                } else if (id == IDC_PK_OPEN) {
                    if (g_pocketSel >= 0 && g_pocketSel < (int)g_pocketItems.size()) PocketOpen(g_pocketItems[g_pocketSel]);
                    else ShowBubble(L"先点一条记录再打开", 90);
                } else if (id == IDC_PK_CLEAN) {
                    if (g_pocketSel >= 0 && g_pocketSel < (int)g_pocketItems.size()) {
                        std::wstring path = g_pocketItems[g_pocketSel];
                        if (MessageBoxW(hwnd, L"把这个文件从口袋清掉，并移进回收站吗？", L"大橘口袋", MB_YESNO | MB_ICONQUESTION) == IDYES) {
                            if (PocketExists(path)) MoveToRecycleBin(path);
                            g_pocketItems.erase(g_pocketItems.begin() + g_pocketSel);
                            g_pocketSel = -1; SavePocket();
                            ShowBubble(L"已经清掉啦", 90);
                        }
                    } else ShowBubble(L"先点一条记录再清理", 90);
                } else if (id == IDC_PK_REFRESH) {
                    for (size_t i = 0; i < g_pocketItems.size(); ) {
                        if (PocketExists(g_pocketItems[i])) i++;
                        else g_pocketItems.erase(g_pocketItems.begin() + i);
                    }
                    g_pocketSel = -1; SavePocket();
                    ShowBubble(L"列表已刷新", 90);
                } else if (id == IDC_PK_PREV) {
                    if (g_pocketPage > 0) g_pocketPage--;
                } else if (id == IDC_PK_NEXT) {
                    if (g_pocketPage + 1 < PocketPageCount()) g_pocketPage++;
                } else if (id == IDC_PK_CLOSE) { DestroyWindow(hwnd); return 0; }
                RenderGlassSheet(hwnd);
                return 0;
            } else if (kind == SheetKind::OVERVIEW) {
                // 刷新＝重新取值重画；关闭＝销毁面板
                if (id == IDC_OV_CLOSE) { DestroyWindow(hwnd); return 0; }
                if (id == IDC_OV_REFRESH) { RenderGlassSheet(hwnd); return 0; }
            } else if (kind == SheetKind::TODO) {
                switch (id) {
                    case IDC_TODO_ONCE:   g_todoRepeat = 0; break;
                    case IDC_TODO_DAILY:  g_todoRepeat = 1; break;
                    case IDC_TODO_WEEKLY: g_todoRepeat = 2; break;
                    case IDC_TODO_WORKDAY:g_todoRepeat = 3; break;
                    case IDC_TODO_ADD: {
                        TodoAddFromInput();
                        break;
                    }
                    case IDC_TODO_DEL:
                        if (g_todoSel >= 0 && g_todoSel < (int)g_todoItems.size()) {
                            g_todoItems.erase(g_todoItems.begin() + g_todoSel);
                            g_todoSel = -1;
                            SaveTodo(); TodoMiniRefresh();
                        }
                        break;
                    case IDC_TODO_PREV: if (g_todoPage > 0) g_todoPage--; break;
                    case IDC_TODO_NEXT: {
                        int valid = 0;
                        for (size_t qi = 0; qi < g_todoItems.size(); qi++) if (TodoBody(g_todoItems[qi]).size() >= 15) valid++;
                        int pages = (valid + TODO_PAGE_ROWS - 1) / TODO_PAGE_ROWS; if (pages < 1) pages = 1;
                        if (g_todoPage + 1 < pages) g_todoPage++;
                        break;
                    }
                    case IDC_TODO_CLOSE: DestroyWindow(hwnd); return 0;
                }
                RenderGlassSheet(hwnd);
            } else if (kind == SheetKind::ANNIVERSARY) {
                switch (id) {
                    case IDC_ANNIV_ADD: {
                        int v = 0; bool ok = g_annivMMDD.size() == 4;
                        if (ok) for (wchar_t c : g_annivMMDD) { if (c < L'0' || c > L'9') { ok = false; break; } v = v * 10 + (c - L'0'); }
                        std::wstring name = g_annivText;
                        while (!name.empty() && (name.back() == L' ' || name.back() == L'\r' || name.back() == L'\n')) name.pop_back();
                        if (!ok || v == 0) { ShowBubble(L"日期格式：MMDD（如 1102）", 120); break; }
                        if (name.empty()) { ShowBubble(L"先写名称", 120); break; }
                        g_annivItems.push_back(name + L"|" + g_annivMMDD);
                        SaveAnniv();
                        g_annivMMDD.clear(); g_annivText.clear(); g_annivSel = -1;
                        {   // 新加的排在最后，跳到最后一页才看得见
                            int totalA = (int)g_annivItems.size();
                            g_annivPage = (totalA - 1) / ANNIV_PAGE_ROWS; if (g_annivPage < 0) g_annivPage = 0;
                        }
                        ShowBubble(L"已添加纪念日", 100);
                        break;
                    }
                    case IDC_ANNIV_DEL:
                        if (g_annivSel >= 0 && g_annivSel < (int)g_annivItems.size()) {
                            g_annivItems.erase(g_annivItems.begin() + g_annivSel);
                            g_annivSel = -1;
                            SaveAnniv();
                        }
                        break;
                    case IDC_ANNIV_PREV: if (g_annivPage > 0) g_annivPage--; break;
                    case IDC_ANNIV_NEXT: {
                        int totalA = (int)g_annivItems.size();
                        int pagesA = (totalA + ANNIV_PAGE_ROWS - 1) / ANNIV_PAGE_ROWS; if (pagesA < 1) pagesA = 1;
                        if (g_annivPage + 1 < pagesA) g_annivPage++;
                        break;
                    }
                    case IDC_ANNIV_CLOSE: DestroyWindow(hwnd); return 0;
                }
                RenderGlassSheet(hwnd);
            } else if (kind == SheetKind::WEATHER) {
                if (id == IDC_WTH_REFRESH) StartWeatherFetch();
                else if (id == IDC_WTH_CLOSE) { DestroyWindow(hwnd); return 0; }
            } else if (kind == SheetKind::STICKYHIST) {
                if (id == IDC_SH_CLOSE) { DestroyWindow(hwnd); return 0; }
                else if (id == IDC_SH_PREV) { if (g_shPage > 0) g_shPage--; RenderGlassSheet(hwnd); return 0; }
                else if (id == IDC_SH_NEXT) {
                    int total = (int)LoadStickyHistLines().size();
                    int pages = (total + SH_PAGE_ROWS - 1) / SH_PAGE_ROWS; if (pages < 1) pages = 1;
                    if (g_shPage + 1 < pages) g_shPage++;
                    RenderGlassSheet(hwnd); return 0;
                }
                else if (id == IDC_SH_CLEAR) {
                    if (MessageBoxW(hwnd, L"确定要清空所有便签历史吗？该操作不可恢复。", L"大橘便签", MB_YESNO | MB_ICONWARNING) == IDYES) {
                        CreateDirectoryW(g_dataDir.c_str(), NULL);
                        WriteUtf8File(DP(L"sticky_history.txt"), L"");
                        g_shPage = 0;
                        RenderGlassSheet(hwnd);
                    }
                    return 0;
                }
            } else if (kind == SheetKind::SKIN) {
                // 皮肤面板：点一行（列表）或一块磁贴（磁贴视图）即切换，成功才落注册表
                bool isRow  = (id >= IDC_SKIN_ROW0 && id < IDC_SKIN_ROW0 + IDC_SKIN_ROWMAX);
                bool isTile = (id >= IDC_SKIN_TILE0 && id < IDC_SKIN_TILE0 + IDC_SKIN_TILEMAX);
                if (isRow || isTile) {
                    SkinLayout L = SkinLayoutCalc();
                    int slot = isRow ? (id - IDC_SKIN_ROW0) : (id - IDC_SKIN_TILE0);
                    int item = g_skinPage * L.capacity + slot;
                    if (item < 0 || item >= SkinItemCount()) { RenderGlassSheet(hwnd); return 0; }
                    std::wstring target = (item == 0) ? std::wstring() : g_skinsList[item - 1];
                    std::wstring err;
                    if (ApplySkin(target, err)) {
                        LogEvent(target.empty() ? L"皮肤：切回大橘原皮" : (L"皮肤：切换到 " + target));
                        ShowBubble(target.empty() ? L"换回大橘原皮啦" : L"换好皮肤啦，看看合不合身", 120);
                        SkinShowPetOverPanel();          // 本体必须当场可见，否则用户以为没换
                        if (g_skinTile) FreeSkinThumbs();     // 换了皮肤，磁贴标记要重画（缩略图本身不变，留着更快）
                    } else {
                        MessageBoxW(hwnd, err.c_str(), L"大橘皮肤", MB_OK | MB_ICONWARNING);
                    }
                    RenderGlassSheet(hwnd);
                    return 0;
                }
                if (id == IDC_SKIN_MAXTGL) {
                    // 和「大橘之家」「大橘邮箱」同一套放大：记下当前矩形 → 按物理工作区一步到位 → 重排重绘
                    RECT cur; GetWindowRect(hwnd, &cur);
                    if (!g_skinMax) { g_skinPrevRect = cur; g_skinMax = true; }
                    else            { g_skinMax = false; }
                    TtsRegSet(L"SkinMax", g_skinMax ? L"1" : L"0");     // 下次打开还按这个大小态
                    ApplySkinLayout();
                    SkinShowPetOverPanel();          // 最大化后面板铺满工作区，本体重提一次才不被压住
                    return 0;
                }
                if (id == IDC_SKIN_TILE) {
                    g_skinTile = !g_skinTile;
                    g_skinPage = 0;                                   // 换视图回到第一页，免得页码越界
                    TtsRegSet(L"SkinTile", g_skinTile ? L"1" : L"0");
                    RenderGlassSheet(hwnd);
                    SkinShowPetOverPanel();
                    return 0;
                }
                if (id == IDC_SKIN_PREV || id == IDC_SKIN_NEXT) {
                    int pc = SkinPageCount();
                    g_skinPage += (id == IDC_SKIN_NEXT) ? 1 : -1;
                    if (g_skinPage < 0) g_skinPage = 0;
                    if (g_skinPage > pc - 1) g_skinPage = (pc > 0 ? pc - 1 : 0);
                    RenderGlassSheet(hwnd);
                    return 0;
                }
                if (id == IDC_SKIN_IMPORT) {
                    if (ImportSkinPack(hwnd)) {
                        SkinList(g_skinsList);
                        FreeSkinThumbs();
                        g_skinPage = 0;
                        ShowBubble(L"皮肤包导进来了，点它的名字就能换", 130);
                    }
                    RenderGlassSheet(hwnd);
                    return 0;
                }
                if (id == IDC_SKIN_DIR) {
                    CreateDirectoryW(SkinRoot().c_str(), NULL);
                    ShellExecuteW(hwnd, L"open", SkinRoot().c_str(), NULL, NULL, SW_SHOWNORMAL);
                    return 0;
                }
                if (id == IDC_SKIN_CLOSE) { DestroyWindow(hwnd); return 0; }
                return 0;
            } else if (kind == SheetKind::SKINNAME) {
                // 皮肤改名小窗：确定=存自定义名（空则清掉自定义名回到文件设定名）
                if (id == IDC_SKN_EDIT) {
                    g_editTarget = IDC_SKN_EDIT; g_focusEdit = hwnd; g_editLen = 0; SetFocus(hwnd);
                    RenderGlassSheet(hwnd); return 0;
                }
                if (id == IDC_SKN_OK) {
                    std::wstring t = g_sknDirty ? g_sknText : std::wstring();
                    size_t a = t.find_first_not_of(L" \t　");
                    size_t b = t.find_last_not_of(L" \t　");
                    t = (a == std::wstring::npos) ? std::wstring() : t.substr(a, b - a + 1);
                    SkinCommitName(g_sknDir, t);
                    if (g_skinWnd) RenderGlassSheet(g_skinWnd);      // 面板上的名字/缩略图立刻跟着变
                    if (t.empty()) ShowBubble(L"名字改回改名前那个了", 120);
                    else ShowBubble(L"改好了：" + t, 120);
                    DestroyWindow(hwnd); return 0;
                }
                if (id == IDC_SKN_DEF) {
                    SkinCommitName(g_sknDir, L"");         // 回到改名前文件里那个名字
                    if (g_skinWnd) RenderGlassSheet(g_skinWnd);
                    ShowBubble(L"名字改回改名前那个了", 120);
                    DestroyWindow(hwnd); return 0;
                }
                if (id == IDC_SKN_CLOSE) { DestroyWindow(hwnd); return 0; }
                return 0;
            } else if (kind == SheetKind::SKNMENU) {
                // 右键小菜单：重命名 / 删除（删除按两次才执行）
                if (id == IDC_SKNM_RENAME) {
                    std::wstring dir = g_sknMenuDir;
                    g_sknMenuDir.clear();
                    if (g_sknMenuWnd) { HWND h2 = g_sknMenuWnd; g_sknMenuWnd = NULL; DestroyWindow(h2); }
                    CreateSkinNameSheet(dir);
                    return 0;
                }
                if (id == IDC_SKNM_DEL) {
                    if (!g_sknDelArm) { g_sknDelArm = true; RenderGlassSheet(hwnd); return 0; }
                    std::wstring dir = g_sknMenuDir;
                    std::wstring path = SkinRoot() + dir + L"\\";
                    bool wasCur = (g_skinName == dir);
                    RemoveDirTree(path);                  // 真删：整个皮肤目录端掉
                    SkinSetCustomName(dir, L"");          // 名字记录一并清掉，别留孤值
                    SkinList(g_skinsList);
                    FreeSkinThumbs();
                    g_sknMenuDir.clear();
                    if (g_sknMenuWnd == hwnd) g_sknMenuWnd = NULL;
                    DestroyWindow(hwnd);
                    if (g_skinWnd) {
                        if (g_skinPage >= SkinPageCount()) g_skinPage = SkinPageCount() - 1;
                        if (g_skinPage < 0) g_skinPage = 0;
                        RenderGlassSheet(g_skinWnd);
                    }
                    if (wasCur) {                         // 删掉的正是身上这套 → 退回内建大橘
                        std::wstring err;
                        ApplySkin(L"", err);
                        ShowBubble(L"删掉了，先给你换回大橘原皮", 140);
                    } else {
                        ShowBubble(L"删掉了：" + dir, 140);
                    }
                    Redraw(g_hwnd);
                    return 0;
                }
                if (id == IDC_SKNM_CLOSE) { DestroyWindow(hwnd); return 0; }
                return 0;
            } else if (kind == SheetKind::VOL) {
                // 音量小窗。点档位即时生效（并试听一声），窗口留着方便继续换
                if (id >= IDC_VOL_ROW0 && id <= IDC_VOL_ROW3) {
                    int lv = id - IDC_VOL_ROW0;
                    ApplyVolLevel(lv, true);
                    std::wstring msg = std::wstring(L"音量：") + VolLevelName(lv);
                    msg += (lv == 0) ? L"（一点声音都不出）" : L"（喵叫和呼噜都按这档）";
                    ShowBubble(msg.c_str(), 110);
                    RenderGlassSheet(hwnd);
                    return 0;
                }
                if (id == IDC_VOL_CLOSE) { DestroyWindow(hwnd); return 0; }
                return 0;
            } else if (kind == SheetKind::VOICE) {
                // 人声播报小窗。改完立即生效，音色/音调改动用一句试听当场听到
                if (id == IDC_VOICE_TOGGLE) {
                    g_ttsOn = !g_ttsOn;
                    TtsApplyVoice();
                    if (g_ttsOn) SpeakSay(L"人声播报开好了", true);
                    else PlaySoundW(NULL, NULL, 0);            // 关掉时打断正在念的那句
                    RenderGlassSheet(hwnd);
                    return 0;
                }
                if (id >= IDC_VOICE_ROW0 && id <= IDC_VOICE_ROW4) {
                    TtsEnsure();
                    int idx = id - IDC_VOICE_ROW0;
                    if (idx < (int)g_ttsVoiceNames.size()) {
                        g_ttsVoiceIdx = idx;
                        TtsApplyVoice();
                        SpeakSay(L"我是大橘，这样说话好听吗", true);
                    }
                    RenderGlassSheet(hwnd);
                    return 0;
                }
                if (id == IDC_VOICE_PITCH_LO || id == IDC_VOICE_PITCH_MID || id == IDC_VOICE_PITCH_HI) {
                    g_ttsPitch = (id == IDC_VOICE_PITCH_LO) ? -3 : (id == IDC_VOICE_PITCH_MID ? 2 : 8);
                    TtsApplyVoice();
                    SpeakSay(L"这个音调听着舒服吗", true);
                    RenderGlassSheet(hwnd);
                    return 0;
                }
                if (id == IDC_VOICE_RATE_LO || id == IDC_VOICE_RATE_MID || id == IDC_VOICE_RATE_HI) {
                    g_ttsRate = (id == IDC_VOICE_RATE_LO) ? -3 : (id == IDC_VOICE_RATE_MID ? 0 : 3);
                    TtsApplyVoice();
                    SpeakSay(L"这个语速可以吗", true);
                    RenderGlassSheet(hwnd);
                    return 0;
                }
                if (id == IDC_VOICE_PREVIEW) { SpeakSay(L"提醒你，闹钟还有十分钟就到点了", true); return 0; }
                if (id == IDC_VOICE_CLOSE) { DestroyWindow(hwnd); return 0; }
                return 0;
            } else if (kind == SheetKind::MAIL) {
                MailSettingsClick(hwnd, id);      // 旧小窗路径：逻辑已搬到共用函数
                return 0;
            } else if (kind == SheetKind::MAILLIST) {
                // 主窗三页签 + 三钮 + 列表行
                if (id == IDC_ML_MIN) { MailWinRemember(L"List", hwnd, g_mlMax); ShowWindow(hwnd, SW_MINIMIZE); return 0; }
                if (id == IDC_ML_MAX) { MailToggleMax(hwnd, false); return 0; }
                if (id == IDC_ML_CLOSE) { MailWinRemember(L"List", hwnd, g_mlMax); DestroyWindow(hwnd); return 0; }
                if (id == IDC_MAILTAB_LIST || id == IDC_MAILTAB_COMP || id == IDC_MAILTAB_SET) {
                    g_mailTab = (id == IDC_MAILTAB_SET) ? 1 : 0;   // 两个页签：邮箱 / 设置
                    g_editTarget = 0;
                    if (g_mailTab == 0) { MailListLoadCache(); if (g_mlPage >= MailPageCount()) g_mlPage = 0; }
                    RenderGlassSheet(hwnd);
                    return 0;
                }
                if (g_mailTab == 0) {                 // 邮箱页右侧的写信区
                    if (id == IDC_MC_TO || id == IDC_MC_SUBJ || id == IDC_MC_BODY) {
                        g_editTarget = id; g_focusEdit = hwnd; g_editLen = 0; SetFocus(hwnd);
                        RenderGlassSheet(hwnd);
                        return 0;
                    }
                    if (id == IDC_MC_SEND) {
                        g_editTarget = 0;
                        MailJob* j = new MailJob;
                        j->kind = 3;
                        j->addr = g_mailAddr; j->pass = g_mailPass;
                        j->smtpHost = g_mailSmtpHost; j->smtpPort = g_mailSmtpPort;
                        j->to = g_mcTo; j->subj = g_mcSubj; j->body = g_mcBody;
                        if (!MailJobStart(j)) {
                            g_mcStatus = L"上一件邮件的事还没做完，稍等一下";
                            RenderGlassSheet(hwnd);
                            return 0;
                        }
                        g_mcStatus = L"正在后台发送…（窗口可以继续用）";
                        RenderGlassSheet(hwnd);
                        return 0;
                    }
                }
                if (MailSettingsClick(hwnd, id)) return 0;   // 设置页的所有格子
                if (g_mailTab == 0 && id == IDC_ML_SPAMSHOW) {
                    g_mailSpamHide = !g_mailSpamHide;
                    TtsRegSet(L"SpamHide", g_mailSpamHide ? L"1" : L"0");
                    RenderGlassSheet(hwnd);
                    return 0;
                }
                if (g_mailTab == 0 && (id == IDC_ML_PREV || id == IDC_ML_NEXT)) {
                    int pages = MailPageCount();
                    if (id == IDC_ML_PREV) { if (g_mlPage + 1 < pages) g_mlPage++; }
                    else                   { if (g_mlPage > 0) g_mlPage--; }
                    RenderGlassSheet(hwnd);
                    return 0;
                }
                if (g_mailTab == 0 && id >= IDC_ML_ROW0 && id < IDC_ML_ROW0 + IDC_ML_ROWMAX2) {
                    int slot = id - IDC_ML_ROW0;
                    int row = g_mlPage * (g_mlRows > 0 ? g_mlRows : IDC_ML_ROWMAX) + slot;
                    std::vector<int> vis = MailVisibleIdx();
                    if (row >= (int)vis.size()) { ShowBubble(L"这一行还没有邮件，点「刷新」收一次", 110); return 0; }
                    g_mailSel = vis[(size_t)row];       // 行号 → 真实邮件下标（广告会被跳过）
                    CreateMailViewSheet();
                    return 0;
                }
                if (g_mailTab == 0 && id == IDC_ML_REFRESH) { MailListRefresh(true); return 0; }
                return 0;
            } else if (kind == SheetKind::MAILVIEW) {
                if (id == IDC_MV_MIN) { MailWinRemember(L"View", hwnd, g_mvMax); ShowWindow(hwnd, SW_MINIMIZE); return 0; }
                if (id == IDC_MV_MAX) { MailToggleMax(hwnd, true); return 0; }
                if (id == IDC_MV_TRANS) {
                    if (g_mailTransBusy) { ShowBubble(L"正在翻译，等它回来", 90); return 0; }
                    if (!g_mailTransRaw.empty()) {           // 已经有译文：在原文 / 译文之间来回切
                        g_mailShowTrans = !g_mailShowTrans;
                        g_mailScr = 0;
                        MailRewrap(g_mvW);
                        RenderGlassSheet(hwnd);
                        ShowBubble(g_mailShowTrans ? L"现在看的是译文" : L"现在看的是原文", 100);
                        return 0;
                    }
                    MailTranslateStart();
                    RenderGlassSheet(hwnd);
                    ShowBubble(L"正在翻译这封…（返回列表后也不会中断）", 140);
                    return 0;
                }
                if (id >= IDC_MV_LINK0 && id <= IDC_MV_LINK2) {
                    int li = id - IDC_MV_LINK0;
                    if (li < (int)g_mailLinks.size()) {
                        std::wstring u = g_mailLinks[(size_t)li];
                        // 邮件里的链接最容易成钓鱼入口：先把完整地址和站点摆出来，默认按钮是"不打开"
                        std::wstring msg = L"这封邮件里的链接：\n\n" + u +
                                           L"\n\n站点：" + MailDomainOf(u) +
                                           L"\n\n不认识的站点就别点。要打开吗？";
                        if (MessageBoxW(hwnd, msg.c_str(), L"确认打开链接",
                                        MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return 0;
                        OpenWebUrl(u);          // 按「网页跳转」设置走：默认在大橘浏览器里打开
                        ShowBubble(L"正在打开：" + MailClipText(u, 40), 120);
                    }
                    return 0;
                }
                if (id == IDC_MV_UP) {
                    if (g_mailScr > 0) g_mailScr -= g_mvRows;
                    if (g_mailScr < 0) g_mailScr = 0;
                    RenderGlassSheet(hwnd); return 0;
                }
                if (id == IDC_MV_DOWN) {
                    int maxScr = (int)g_mailBodyLines.size() - g_mvRows;
                    if (maxScr < 0) maxScr = 0;
                    if (g_mailScr < maxScr) g_mailScr += g_mvRows;
                    if (g_mailScr > maxScr) g_mailScr = maxScr;
                    RenderGlassSheet(hwnd); return 0;
                }
                if (id == IDC_MV_COPY) {
                    std::wstring all;
                    for (size_t i = 0; i < g_mailBodyLines.size(); ++i) { if (i) all += L"\n"; all += g_mailBodyLines[i]; }
                    if (CopyClipText(all)) ShowBubble(L"正文已复制到剪贴板", 100);
                    else ShowBubble(L"剪贴板正被别的程序占用，复制失败", 100);
                    return 0;
                }
                if (id == IDC_MV_BACK) {
                    MailWinRemember(L"View", hwnd, g_mvMax);
                    // 先把列表放出来（盖在同一块区域），再销毁读信窗，中间不留空档
                    if (g_mailListWnd && IsWindow(g_mailListWnd)) { ShowWindow(g_mailListWnd, SW_SHOW); SetForegroundWindow(g_mailListWnd); }
                    DestroyWindow(hwnd);
                    if (g_mailListWnd && IsWindow(g_mailListWnd)) RenderGlassSheet(g_mailListWnd);
                    return 0;
                }
                if (id == IDC_MV_CLOSE) {
                    MailWinRemember(L"View", hwnd, g_mvMax);
                    if (g_mailListWnd && IsWindow(g_mailListWnd)) ShowWindow(g_mailListWnd, SW_SHOW);
                    DestroyWindow(hwnd);
                    if (g_mailListWnd && IsWindow(g_mailListWnd)) RenderGlassSheet(g_mailListWnd);
                    return 0;
                }
                return 0;
            } else if (kind == SheetKind::QUICKNOTE) {
                // 回车存便签；也可以点一下改成存待办
                if (id == IDC_QUICK_TEXT) {
                    g_editTarget = IDC_QUICK_TEXT; g_focusEdit = hwnd; g_editLen = 0; SetFocus(hwnd);
                    RenderGlassSheet(hwnd);
                    return 0;
                }
                if (id == IDC_QUICK_STICKY) { QuickSaveAsSticky(); DestroyWindow(hwnd); return 0; }
                if (id == IDC_QUICK_TODO)   { QuickSaveAsTodo();   DestroyWindow(hwnd); return 0; }
                if (id == IDC_QUICK_CLOSE)  { DestroyWindow(hwnd); return 0; }
                return 0;
            } else if (kind == SheetKind::CLIPBOARD) {
                // 每根小条就是一个按钮，点它立刻把该条写回系统剪贴板
                // 单击=复制，双击=复制并粘贴回上一个窗口
                if (id == IDC_CLIP_TAB_TEXT || id == IDC_CLIP_TAB_IMG) {
                    // 切页签只改显示，两边数据互不影响；翻页位置各自回到第 1 页
                    g_clipTab = (id == IDC_CLIP_TAB_IMG) ? 1 : 0;
                    RegSetStrInt(L"ClipTab", g_clipTab);
                    g_clipPage = 0;
                    RenderGlassSheet(hwnd);
                    return 0;
                } else if (id == IDC_CLIP_IMGON) {
                    ClipSetImgOn(!g_clipImgOn);
                    ShowBubble(g_clipImgOn ? L"开始记录复制的图片" : L"不再记录图片，文字照常记", 110);
                    RenderGlassSheet(hwnd);
                    return 0;
                } else if (id >= IDC_CLIP_ROWBASE && id < IDC_CLIP_ROWBASE + IDC_CLIP_ROWMAX) {
                    int row = id - IDC_CLIP_ROWBASE;
                    DWORD now = GetTickCount();
                    if (g_clipTab == 1) {
                        int idx = ClipImgVisAt(g_clipPage * ClipPageSize() + row);
                        if (idx >= 0) {
                            std::wstring file = g_clipImg[idx].file;
                            bool dbl = (g_clipImgCopiedRow == idx && (now - g_clipImgCopiedTick) < 700);
                            g_clipImgSel = idx; g_clipImgCopiedRow = idx; g_clipImgCopiedTick = now;
                            if (dbl) ClipPasteToPrevImage(file);
                            else if (CopyClipImage(file)) ShowBubble(L"已复制图片到剪贴板", 90);
                            else ShowBubble(L"复制图片失败，剪贴板可能被别的程序占用", 90);
                        }
                    } else {
                        int idx = ClipVisAt(g_clipPage * ClipPageSize() + row);   // 过滤/收藏置顶后的真实下标
                        if (idx >= 0) {
                            std::wstring body = ClipBody(g_clip[idx]);
                            bool dbl = (g_clipRowIdx == idx && (now - g_clipRowTick) < 700);
                            g_clipRowIdx = idx; g_clipRowTick = now; g_clipLastSel = idx;
                            if (dbl) {
                                ClipPasteToPrev(body);
                            } else if (CopyClipText(body)) {
                                g_clipSel = idx; g_clipCopiedRow = idx; g_clipCopiedTick = now;
                                ShowBubble(L"已复制到剪贴板", 90);
                            } else {
                                ShowBubble(L"剪贴板正被别的程序占用，复制失败，再来一次", 90);
                            }
                        }
                    }
                } else if (id == IDC_CLIP_SEARCH) {
                    g_editTarget = IDC_CLIP_SEARCH; g_focusEdit = hwnd; g_editLen = 0; SetFocus(hwnd);
                } else if (id == IDC_CLIP_FAV) {
                    if (g_clipTab == 1) {
                        if (g_clipImgSel >= 0 && g_clipImgSel < (int)g_clipImg.size()) {
                            g_clipImg[g_clipImgSel].fav = !g_clipImg[g_clipImgSel].fav;
                            SaveClipImg();
                            ShowBubble(g_clipImg[g_clipImgSel].fav ? L"已收藏，置顶显示" : L"已取消收藏", 90);
                        } else ShowBubble(L"先点一张图片再收藏", 90);
                    } else if (g_clipLastSel >= 0 && g_clipLastSel < g_clipCount) {
                        std::wstring body = ClipBody(g_clip[g_clipLastSel]);
                        if (ClipFav(g_clip[g_clipLastSel])) g_clip[g_clipLastSel] = body;
                        else g_clip[g_clipLastSel] = std::wstring(1, L'\x01') + body;
                        SaveClip();
                        ShowBubble(ClipFav(g_clip[g_clipLastSel]) ? L"已收藏，置顶显示" : L"已取消收藏", 90);
                    } else ShowBubble(L"先点一条记录再收藏", 90);
                } else if (id == IDC_CLIP_PASTE) {
                    if (g_clipTab == 1) {
                        if (g_clipImgSel >= 0 && g_clipImgSel < (int)g_clipImg.size())
                            ClipPasteToPrevImage(g_clipImg[g_clipImgSel].file);
                        else ShowBubble(L"先点一张图片再粘贴", 90);
                    } else if (g_clipLastSel >= 0 && g_clipLastSel < g_clipCount)
                        ClipPasteToPrev(ClipBody(g_clip[g_clipLastSel]));
                    else ShowBubble(L"先点一条记录再粘贴", 90);
                } else if (id == IDC_CLIP_PREV) {
                    if (g_clipPage > 0) g_clipPage--;
                } else if (id == IDC_CLIP_NEXT) {
                    if (g_clipPage + 1 < ClipPageCount()) g_clipPage++;
                } else if (id == IDC_CLIP_PAUSE) {
                    ClipSetPaused(!g_clipPaused);
                    g_clipPauseUntil = 0;   // 手动切换就取消限时暂停
                    ShowBubble(g_clipPaused ? L"剪贴板记录已暂停，恢复点同一个按钮" : L"继续记录剪贴板", 110);
                    RenderGlassSheet(hwnd);
                    return 0;
                } else if (id == IDC_CLIP_PAUSE30) {   // 暂停 30 分钟，到期自己恢复
                    g_clipPauseUntil = (long long)time(NULL) + 30 * 60;
                    ClipSetPaused(true);
                    LogEvent(L"clip: pause30 started");
                    ShowBubble(L"这 30 分钟不记剪贴板，到点自动恢复", 140);
                    RenderGlassSheet(hwnd);
                    return 0;
                } else if (id == IDC_CLIP_CLEAR) {
                    // 文字与图片一起清，clipimg 下的原图和缩略图一并删掉，不留孤儿文件
                    bool any = (g_clipCount > 0 || !g_clipImg.empty());
                    if (any && MessageBoxW(hwnd, L"确定清空全部剪贴板历史吗？图片文件会一起删除，该操作不可恢复。", L"大橘剪贴板", MB_YESNO | MB_ICONWARNING) == IDYES) {
                        g_clipCount = 0; g_clipSel = -1; g_clipCopiedRow = -1; g_clipPage = 0;
                        g_clipLastSel = -1; g_clipSearch.clear(); SaveClip();
                        ClipImgClearAll();
                        LogEvent(L"clip: clear text+images");
                    }
                } else if (id == IDC_CLIP_CLOSE) { DestroyWindow(hwnd); return 0; }
                RenderGlassSheet(hwnd);   // 立即刷新：小条上出现「✓ 已复制」、统计数字跟着变
                return 0;
            } else if (kind == SheetKind::MENU) {
                // 先把目标面板/动作做掉，再关菜单。原来先 DestroyWindow 会触发
                // “所有面板都关了 → 恢复桌宠”，于是开二级面板的瞬间桌宠又被放出来闪一下；
                // 现在二级面板先建立（它会把桌宠收起来），最后关菜单时 g_homeWnd 等已非空，不会误恢复。
                if (g_hwnd) {
                    switch (id) {
                        case IDM_TOGGLE_WALK:
                            if (g_userStopped) { g_userStopped = false; g_mode = Mode::WALK; }
                            else {
                                g_userStopped = true;
                                g_feedMove = false; g_feedTimeout = 0; g_feedPath.clear();   // 取消投喂走向
                                g_moveToTaskbar = false;
                                g_mode = Mode::IDLE; g_sitAnim = 0; g_sitTick = 0;
                            }
                            Redraw(g_hwnd); break;
                        // 音量入口 → 弹出独立小窗，窗内 4 档任选
                        case IDM_VOLUME: CreateVolSheet(); break;
                        case IDM_VOICE:  CreateVoiceSheet(); break;
                        case IDM_MAIL:   CreateMailSheet(); break;    // 大橘邮箱
                        case IDM_VOL0: case IDM_VOL1: case IDM_VOL2: case IDM_VOL3: {   // 兼容旧 ID
                            int lv = (id == IDM_VOL0) ? 0 : (id == IDM_VOL1 ? 1 : (id == IDM_VOL2 ? 2 : 3));
                            ApplyVolLevel(lv, true);
                            break;
                        }
                        case IDM_SILENT: {   // 兼容旧入口（任何残留调用都按"切静音"处理）
                            ApplyVolLevel(IsSilent() ? 2 : 0, false);
                            break;
                        }
                        case IDM_SKIN: CreateSkinSheet(); break;   // 皮肤面板
                        case IDM_FEED:
                            g_feedMove = false; g_feedTimeout = 0; g_feedPath.clear();   // 取消残留投喂
                            PlayMeow(); g_mode = Mode::HAPPY; g_happyT = 75; g_feedT = 75; Redraw(g_hwnd); FeedGained(); break;
                        case IDM_HOME: CreateHomeSheet(); break;
                        case IDM_CALENDAR: CreateCalendarSheet(); break;
                        case IDM_ALARM: CreateAlarmSheet(); break;
                        case IDM_NOTEBOOK: CreateNotebookSheet(); break;
                        case IDM_STICKY: CreateStickyHistorySheet(); break;
                        case IDM_RESOURCE: CreateResourceSheet(); break;
                        case IDM_WEATHER: CreateWeatherSheet(); StartWeatherFetch(); break;
                        case IDM_TOMATO: CreatePomoSheet(); break;
                        case IDM_TODO: CreateTodoSheet(); break;
                        case IDM_CLIPBOARD: CreateClipSheet(); break;
                        case IDM_AI: if (IsAIEntryEnabled()) AiOpenWithModeMenu(); break;
                        case IDM_AFFECTION: ShowAffection(); break;
                        // 今日小结（气泡 + 存一条便签）；大橘口袋（收纳箱面板）
                        case IDM_SUMMARY: ShowTodaySummary(); break;
                        case IDM_EXPORT: ExportBackup(); break;      // 真备份
                        case IDM_POCKET: CreatePocketSheet(); break;
                        case IDM_OVERVIEW: CreateOverviewSheet(); break;   // 今日总览
                        case IDM_BROWSER: CreateBrowserSheetPanel(); break;   // 大橘浏览器
                        case IDM_IMPORT: DoImportBackup(); break;          // 导入数据（含校验/备份/回滚）
                        case IDM_FOCUS: CreateFocusSheet(); break;   // 打开三档选择面板，不再循环切换
                        case IDM_EXIT: {   // 菜单里的「退出」先确认一次。原来点一下就 PostMessage 收尾，
                            // 任何误点/外部注入的点击落在这格，进程都会无声消失、连 boot.log 都不留一行。
                            BootMark(L"menu_exit_ask");
                            if (MessageBoxW(hwnd, L"要把大橘关掉吗？关掉后走动、提醒和剪贴板记录都会停。",
                                            L"大橘", MB_YESNO | MB_ICONQUESTION) == IDYES) {
                                BootMark(L"menu_exit_yes");
                                PostMessageW(g_hwnd, WM_APP_QUIT, 0, 0);   // 交给主窗口统一彻底收尾
                            } else {
                                BootMark(L"menu_exit_cancel");
                            }
                            break;
                        }
                    }
                }
                DestroyWindow(hwnd);           // 目标面板已建立（或动作已执行）→ 最后再关掉菜单面板
                return 0;
            }
            if (kind == SheetKind::AI) {
                switch (id) {
                    case IDC_AI_DETECT:   // 配置页：检测本地 AI 服务
                        AiStartDetect();
                        break;
                    case IDC_AI_AGENTPERM:   // 配置页：本地 Agent 权限设置（放到浏览器里配）
                        DestroyWindow(hwnd);
                        BrowserOpenAgentPerm();
                        CreateBrowserSheetPanel();
                        return 0;
                    case IDC_AI_LOCALM:      // 配置页：本地 AI 模型设置（放到浏览器里配）
                        DestroyWindow(hwnd);
                        BrowserOpenAiLocal();
                        CreateBrowserSheetPanel();
                        return 0;
                    case IDC_AI_DSAAPI:      // 配置页：DeepSeek API 接口配置
                        DestroyWindow(hwnd);
                        BrowserOpenAiDeepSeek();
                        CreateBrowserSheetPanel();
                        return 0;
                    case IDC_AI_SAVE: {   // 配置页：保存配置（云端接口或本地模型至少有一个可用）
                        if (g_aiCfg.baseUrl.empty() || g_aiCfg.model.empty()) {
                            g_aiStatus = L"还没有可用接口：点「云端 AI 服务」添加一份（填接口地址、模型名、API Key），"
                                         L"或启动本地 Ollama 后点「检测本地 AI 服务」。";
                            g_aiStatusOk = false;
                            break;
                        }
                        AiSaveConfig(g_aiCfg);
                        AiSaveReady(true);
                        g_aiReady = true; g_aiState = 1;
                        if (g_aiWnd) { ShowBubble(L"AI 配置已保存，已进入对话页", 200); RenderGlassSheet(g_aiWnd); }
                        break;
                    }
                    case IDC_AI_ATTACH:   // 对话页：添加附件（图片/Word/Excel/文字）
                        AiPickAttachments();
                        break;
                    case IDC_AI_RESET: {  // 对话页：重置配置，回到配置页
                        AiSaveReady(false); g_aiReady = false; g_aiState = 0;
                        g_aiReply.clear(); g_aiStatus.clear(); g_aiAttach.clear();
                        if (g_aiWnd) RenderGlassSheet(g_aiWnd);
                        break;
                    }
                    case IDC_AI_SEND: AiSend(); break;
                    case IDC_AI_CLEAR: g_aiReply.clear(); break;
                    case IDC_AI_SWITCH:   // 换接口 —— 打开多接口配置页（云端想加几个加几个）
                        DestroyWindow(hwnd);
                        BrowserOpenAiDeepSeek();
                        CreateBrowserSheetPanel();
                        return 0;
                    case IDC_AI_CLOSE: DestroyWindow(hwnd); return 0;
                }
            }
            if (kind == SheetKind::AIMODE) {   // 选通道 → 关掉小面板 → 开对应 AI 面板
                switch (id) {
                    case IDC_AI_DSAAPI: g_aiForceMode = 1; break;
                    case IDC_AI_LOCALM: g_aiForceMode = 0; break;
                    case IDC_AI_CLOSE: DestroyWindow(hwnd); g_aiModeWnd = NULL; return 0;
                }
                if (id == IDC_AI_DSAAPI || id == IDC_AI_LOCALM) {
                    DestroyWindow(hwnd); g_aiModeWnd = NULL;
                    CreateAISheet();
                    return 0;
                }
            }
            if (kind == SheetKind::FOCUS) {
                switch (id) {
                    case IDM_FOCUS_AUTO: case IDM_FOCUS_ON: case IDM_FOCUS_OFF: {
                        int mode = (id == IDM_FOCUS_AUTO) ? 0 : (id == IDM_FOCUS_ON ? 1 : 2);
                        g_focusMode = mode;
                        g_focusManualOff = false;      // 用户重新选了档位，解除"手动暂停"
                        g_focusSnooze = 0;
                        SetFocusModeReg(mode);
                        if (mode == 1) { if (!g_focusActive) EnterFocus(g_hwnd); }   // 先收起来，再关面板，避免闪一下
                        else LeaveFocus(g_hwnd);
                        DestroyWindow(hwnd);
                        return 0;
                    }
                    case IDM_FOCUS_CLOSE: DestroyWindow(hwnd); return 0;
                }
            }
            RenderGlassSheet(hwnd);
            return 0;
        }
        case WM_IME_CHAR:   // 输入法上屏的字符走这里（关了输入法时是 WM_CHAR）
        case WM_CHAR: {
            SheetKind k = GetSheetKind(hwnd);
            if (k == SheetKind::NOTEBOOK && g_noteFocus) {   // 笔记本多行输入
                wchar_t ch = (wchar_t)wp;
                if (ch == 8) { if (!g_noteText.empty()) g_noteText.pop_back(); }
                else if (ch == 13) g_noteText += L'\n';
                else if (ch >= 32) g_noteText += ch;
                RenderGlassSheet(hwnd); return 0;
            }
            if (k == SheetKind::SKINNAME) {   // 皮肤改名：回车=确定，Esc 关窗走通用处理
                wchar_t ch = (wchar_t)wp;
                if (ch == 8) {
                    if (!g_sknDirty) { g_sknText.clear(); g_sknDirty = true; }   // 预填的文件名，退格一下就整段清掉
                    else if (!g_sknText.empty()) g_sknText.pop_back();
                }
                else if (ch == 13) {
                    std::wstring t = g_sknDirty ? g_sknText : std::wstring();
                    size_t a = t.find_first_not_of(L" \t　");
                    size_t b = t.find_last_not_of(L" \t　");
                    t = (a == std::wstring::npos) ? std::wstring() : t.substr(a, b - a + 1);
                    SkinCommitName(g_sknDir, t);
                    if (g_skinWnd) RenderGlassSheet(g_skinWnd);
                    ShowBubble(t.empty() ? L"名字改回改名前那个了" : L"改好了：" + t, 120);
                    DestroyWindow(hwnd); return 0;
                }
                else if (ch >= 32 && g_sknText.size() < 40) {
                    if (!g_sknDirty) { g_sknText.clear(); g_sknDirty = true; }   // 第一次打字就把预填的文件名顶掉
                    g_sknText += ch;
                }
                RenderGlassSheet(hwnd); return 0;
            }
            if (k == SheetKind::QUICKNOTE) {   // 速记窗只有一个输入格，不依赖 g_editTarget（它可能被别的定时逻辑清掉）
                // 一句话速记。回车 = 存进便签并关窗（Esc 由通用处理关窗）
                wchar_t ch = (wchar_t)wp;
                if (ch == 8) { if (!g_quickText.empty()) g_quickText.pop_back(); }
                else if (ch == 13) { QuickSaveAsSticky(); DestroyWindow(hwnd); return 0; }
                else if (ch >= 32 && g_quickText.size() < 200) g_quickText += ch;
                RenderGlassSheet(hwnd); return 0;
            }
            if ((k == SheetKind::MAIL || k == SheetKind::MAILLIST) && g_focusEdit == hwnd
                && (g_editTarget == IDC_MAIL_ADDR || g_editTarget == IDC_MAIL_PASS
                    || g_editTarget == IDC_MAIL_HOST || g_editTarget == IDC_MAIL_PORT
                    || g_editTarget == IDC_MAIL_SMTP || g_editTarget == IDC_MAIL_SMTP_PORT)) {
                // 邮箱输入格的键盘输入（含发信 SMTP 两格）
                wchar_t ch = (wchar_t)wp;
                if (ch == 13) {   // 回车：地址框按所选服务商把 @域名 补上，其它框当作收尾
                    if (g_editTarget == IDC_MAIL_ADDR) {
                        const wchar_t* suf = MailSuffix();
                        if (suf && !g_mailAddr.empty() && g_mailAddr.find(L'@') == std::wstring::npos
                            && g_mailAddr.size() + wcslen(suf) + 1 < 96) {
                            // 有人习惯把点写成 "@" 的位置（如 13800000000.163.com），这里把尾巴上的域名修成 @域名
                            std::wstring tail = std::wstring(L".") + suf;
                            if (g_mailAddr.size() > tail.size()
                                && g_mailAddr.compare(g_mailAddr.size() - tail.size(), tail.size(), tail) == 0) {
                                g_mailAddr = g_mailAddr.substr(0, g_mailAddr.size() - tail.size()) + L"@" + suf;
                            } else {
                                g_mailAddr += L'@'; g_mailAddr += suf;
                            }
                            ShowBubble(std::wstring(L"补成 ") + g_mailAddr, 120);
                        }
                    }
                    RenderGlassSheet(hwnd); return 0;
                }
                if (g_editTarget == IDC_MAIL_PORT || g_editTarget == IDC_MAIL_SMTP_PORT) {
                    std::wstring& buf = (g_editTarget == IDC_MAIL_PORT) ? g_mailPortTxt : g_mailSmtpPortTxt;
                    if (ch == 8) { if (!buf.empty()) buf.pop_back(); }
                    else if (ch >= L'0' && ch <= L'9') { if (buf.size() < 5) buf += ch; }
                    MailPortCommit(g_editTarget);
                } else {
                    std::wstring* dst = (g_editTarget == IDC_MAIL_ADDR) ? &g_mailAddr
                                      : (g_editTarget == IDC_MAIL_PASS) ? &g_mailPass
                                      : (g_editTarget == IDC_MAIL_HOST) ? &g_mailHost : &g_mailSmtpHost;
                    if (ch == 8) { if (!dst->empty()) dst->pop_back(); }
                    else if (ch >= 32 && dst->size() < 96) *dst += ch;
                }
                RenderGlassSheet(hwnd); return 0;
            }
            // 发邮件页三个输入框（正文里回车当换行）
            if (k == SheetKind::MAILLIST && g_focusEdit == hwnd
                && (g_editTarget == IDC_MC_TO || g_editTarget == IDC_MC_SUBJ || g_editTarget == IDC_MC_BODY)) {
                wchar_t ch = (wchar_t)wp;
                std::wstring* dst = (g_editTarget == IDC_MC_TO) ? &g_mcTo
                                  : (g_editTarget == IDC_MC_SUBJ) ? &g_mcSubj : &g_mcBody;
                if (ch == 13) { if (g_editTarget == IDC_MC_BODY) *dst += L'\n'; }   // 正文可换行，其它两格回车只收尾
                else if (ch == 8) { if (!dst->empty()) dst->pop_back(); }
                else if (ch >= 32) { if (dst->size() < (g_editTarget == IDC_MC_BODY ? 2000u : 120u)) *dst += ch; }
                RenderGlassSheet(hwnd); return 0;
            }
            if (g_editTarget == IDC_CAL_NOTE) {              // 日历备注输入
                wchar_t ch = (wchar_t)wp;
                if (ch == 8) { if (!g_calNoteEdit.empty()) g_calNoteEdit.pop_back(); }
                else if (ch >= 32) g_calNoteEdit += ch;
                RenderGlassSheet(hwnd); return 0;
            }
            if (g_editTarget == IDC_AI_INPUT) {
                // AI 对话输入框（单行）
                wchar_t ch = (wchar_t)wp;
                if (ch == 8) { if (!g_aiInput.empty()) g_aiInput.pop_back(); }
                else if (ch >= 32) { if (g_aiInput.size() < 512) g_aiInput += ch; }
                RenderGlassSheet(hwnd); return 0;
            }
            if (g_editTarget == IDC_TODO_TEXT) {             // 待办内容输入（单行）
                wchar_t ch = (wchar_t)wp;
                if (ch == 8) { if (!g_todoText.empty()) g_todoText.pop_back(); }
                else if (ch >= 32) g_todoText += ch;
                RenderGlassSheet(hwnd); return 0;
            }
            if (g_editTarget == IDC_CLIP_SEARCH) {           // 剪贴板关键词筛选
                wchar_t ch = (wchar_t)wp;
                if (ch == 8) { if (!g_clipSearch.empty()) g_clipSearch.pop_back(); }
                else if (ch >= 32) { if (g_clipSearch.size() < 40) g_clipSearch += ch; }
                g_clipPage = 0;                              // 关键词变了回第 1 页
                RenderGlassSheet(hwnd); return 0;
            }
            if (g_editTarget == IDC_ANNIV_MMDD) {            // 纪念日日期输入（仅数字，最多4位）
                wchar_t ch = (wchar_t)wp;
                if (ch == 8) { if (!g_annivMMDD.empty()) g_annivMMDD.pop_back(); }
                else if (ch >= L'0' && ch <= L'9') { if (g_annivMMDD.size() < 4) g_annivMMDD += ch; }
                RenderGlassSheet(hwnd); return 0;
            }
            if (g_editTarget == IDC_ANNIV_TEXT) {            // 纪念日名称输入（单行）
                wchar_t ch = (wchar_t)wp;
                if (ch == 8) { if (!g_annivText.empty()) g_annivText.pop_back(); }
                else if (ch >= 32) g_annivText += ch;
                RenderGlassSheet(hwnd); return 0;
            }
            if (g_focusEdit == hwnd && g_editTarget && wp >= '0' && wp <= '9') {
                int d = wp - '0';
                if (g_editTarget == IDC_AL_HOUR || g_editTarget == IDC_TODO_HOUR) {
                    int& hv = (g_editTarget == IDC_AL_HOUR) ? g_alarm.hour : g_todoHour;
                    if (g_editLen == 0) hv = d;
                    else hv = hv * 10 + d;
                    if (hv > 23) { hv = d; g_editLen = 1; }
                    else if (++g_editLen > 2) { hv = d; g_editLen = 1; }
                } else if (g_editTarget == IDC_AL_MIN || g_editTarget == IDC_TODO_MIN) {
                    int& mv = (g_editTarget == IDC_AL_MIN) ? g_alarm.minute : g_todoMin;
                    if (g_editLen == 0) mv = d;
                    else mv = mv * 10 + d;
                    if (mv > 59) { mv = d; g_editLen = 1; }
                    else if (++g_editLen > 2) { mv = d; g_editLen = 1; }
                }
                RenderGlassSheet(hwnd);
                return 0;
            }
            break;
        }
        case WM_IME_COMPOSITION: {
            // 速记窗的中文输入。自绘窗口不在输入法候选框里出字，
            // 只能等组字结束拿 GCS_RESULTSTR 整段补进去（composition 预览不画，先保证能上屏）。
            SheetKind k = GetSheetKind(hwnd);
            if (k == SheetKind::QUICKNOTE && (lp & GCS_RESULTSTR)) {
                HIMC hc = ImmGetContext(hwnd);
                if (hc) {
                    long n = ImmGetCompositionStringW(hc, GCS_RESULTSTR, NULL, 0);
                    if (n > 0) {
                        std::wstring buf((size_t)n / sizeof(wchar_t), L'\0');
                        ImmGetCompositionStringW(hc, GCS_RESULTSTR, &buf[0], (DWORD)n);
                        for (wchar_t c : buf) {
                            if (c >= 32 && c != 0x3000 && g_quickText.size() < 200) g_quickText += c;
                        }
                    }
                    ImmReleaseContext(hwnd, hc);
                }
                RenderGlassSheet(hwnd);
            }
            break;
        }
        case WM_SIZE:
            // 邮箱列表 / 读信窗：按新客户区重排控件（正文按新宽度重新折行）并重绘
            if (GetSheetKind(hwnd) == SheetKind::MAILLIST || GetSheetKind(hwnd) == SheetKind::MAILVIEW) {
                SheetRepaintNow(hwnd);
                return 0;
            }
            // 浏览器面板缩放 / 最大化后：按新客户区重排网页子窗口，外壳交给 WM_PAINT 重绘
            if (GetSheetKind(hwnd) == SheetKind::BROWSER) {
                RECT cr; GetClientRect(hwnd, &cr);
                // 内容上边界必须和 CreateBrowserSheet 同一算法（含书签栏占位），
                // 否则缩放后网页区会盖住书签栏 / 或书签栏被网页顶掉。
                RECT content = { 0, BrS(66) + BrFavH(), cr.right, cr.bottom };
                BrowserLayout(content);
                if (g_brAddrEdit) {
                    // 输入框几何只能有一个来源（BrUrlRect / BrSearchRect）。原来这里手写 BrS(58)，
                    // 缩放一次就会把输入框推到导航钮底下，表现为“顶部搜索框显示不全”。
                    RECT ar = BrUrlRect(cr.right);
                    RECT aer = { ar.left + BrS(10), ar.top + BrS(4), ar.right - BrS(8), ar.bottom - BrS(4) };
                    SetWindowPos(g_brAddrEdit, NULL, aer.left, aer.top, aer.right - aer.left, aer.bottom - aer.top, SWP_NOZORDER);
                }
                if (g_brSearchEdit) {
                    RECT s2 = BrSearchRect(cr.right);
                    RECT ser = { s2.left + BrS(30), s2.top + BrS(4), s2.right - BrS(10), s2.bottom - BrS(4) };
                    SetWindowPos(g_brSearchEdit, NULL, ser.left, ser.top, ser.right - ser.left, ser.bottom - ser.top, SWP_NOZORDER);
                }
                InvalidateRect(hwnd, nullptr, TRUE);
                return 0;
            }
            break;
        case WM_PAINT:
            // 只有浏览器面板是普通窗口（要装 WebView2 子窗口），它走这里自绘；
            // 其它面板都是 WS_EX_LAYERED + UpdateLayeredWindow，不会有 WM_PAINT 绘制需求。
            if (GetSheetKind(hwnd) == SheetKind::BROWSER) { RenderBrowserSheet(hwnd); return 0; }
            break;
        case WM_ERASEBKGND:
            if (GetSheetKind(hwnd) == SheetKind::BROWSER) return 1;   // 防闪白
            break;
        case WM_SETTINGCHANGE:
            // Windows 深浅色切换会广播 ImmersiveColorSet：「跟随系统」档要立刻跟着变，
            // 否则用户切系统主题后外壳还停在上一档，又回到上暗下白的样子。
            if (GetSheetKind(hwnd) == SheetKind::BROWSER && g_brScenePref == 6 && lp) {
                if (wcsstr((const wchar_t*)lp, L"ImmersiveColorSet")) ApplyBrScene(hwnd, 6, true);
            }
            break;
        case WM_CTLCOLOREDIT:
            if (GetSheetKind(hwnd) == SheetKind::BROWSER) {
                // 地址框 / 搜索框是真正的 EDIT 子控件，情景模式变暗时它必须跟着暗，
                // 否则就是两个刺眼白块（GitHub / 夜间模式下实拍过）。
                static HBRUSH s_darkEdit = nullptr, s_whiteEdit = nullptr;
                if (BrSceneDark()) {
                    if (!s_darkEdit) s_darkEdit = CreateSolidBrush(RGB(22, 27, 34));
                    SetTextColor((HDC)wp, RGB(201, 209, 217));
                    SetBkColor((HDC)wp, RGB(22, 27, 34));
                    return (LRESULT)s_darkEdit;
                }
                SetTextColor((HDC)wp, RGB(60, 60, 60));
                SetBkColor((HDC)wp, RGB(255, 255, 255));
                if (!s_whiteEdit) s_whiteEdit = (HBRUSH)GetStockObject(WHITE_BRUSH);
                return (LRESULT)s_whiteEdit;
            }
            break;
        case WM_CLOSE:
            // 原来 WM_CLOSE 和 WM_DESTROY 共用一个 case，而且两条路径都只做清理、不销毁窗口。
            // 后果是 Alt+F4 / 系统关窗 / 脚本发 0x10 都关不掉，窗口一直活着，而 g_xxxWnd 已被清空 ——
            // 再打开一次就多一个同类的重复窗口，计时器也还在往死窗口里发消息。这里必须先销毁窗口。
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            if (GetSheetKind(hwnd) == SheetKind::BROWSER) {
                KillTimer(hwnd, IDC_BR_URLTIMER);
                if (g_brSuggest) { DestroyWindow(g_brSuggest); g_brSuggest = NULL; }
                SaveBrowserSession(); DestroyBrowserSheet(); g_brAddrEdit = NULL; g_brSearchEdit = NULL;
            }   // 先收 WebView，再拆窗口
            if (g_hoverId) g_hoverId = 0;   // 面板关闭时清除残留 hover，避免下次打开仍高亮旧项
            if (g_homeWnd == hwnd)  { g_homeWnd = NULL; SetHomeMaxOn(g_homeMax); RestoreWidgetsAfterBigPanel(); }   // 大面板关闭 → 记下大小态；天气小条/待办浮窗自动恢复
            if (g_alarmWnd == hwnd) g_alarmWnd = NULL;
            if (g_calWnd == hwnd)   g_calWnd = NULL;
            if (g_noteWnd == hwnd)  {
                g_noteWnd = NULL; SaveNotebook();
            }   // 关笔记本一律落盘，原来只有点「保存」才写 notebook.txt，打完字直接关就丢
            if (g_menuWnd == hwnd)  g_menuWnd = NULL;
            if (g_resWnd == hwnd)   { g_resWnd = NULL; KillTimer(hwnd, 2); }
            if (g_weatherWnd == hwnd) g_weatherWnd = NULL;
            if (g_todoWnd == hwnd)  g_todoWnd = NULL;
            if (g_pomoWnd == hwnd)  g_pomoWnd = NULL;
            if (g_annivWnd == hwnd) g_annivWnd = NULL;
            if (g_stickyHistWnd == hwnd) g_stickyHistWnd = NULL;
            if (g_clipWnd == hwnd)  g_clipWnd = NULL;
            if (g_pocketWnd == hwnd) g_pocketWnd = NULL;
            if (g_overviewWnd == hwnd) g_overviewWnd = NULL;
            if (g_skinWnd == hwnd)  { g_skinWnd = NULL; FreeSkinThumbs(); }
            if (g_sknWnd == hwnd)   { g_sknWnd = NULL; if (g_editTarget == IDC_SKN_EDIT) { g_editTarget = 0; g_focusEdit = NULL; } }
            if (g_sknMenuWnd == hwnd) { g_sknMenuWnd = NULL; g_sknDelArm = false; }
            if (g_volWnd == hwnd)   g_volWnd = NULL;
            if (g_ttsWnd == hwnd)   g_ttsWnd = NULL;    // 语音小窗
            if (g_mailWnd == hwnd)  { g_mailWnd = NULL; g_editTarget = 0; }   // 邮箱小窗
            if (g_quickWnd == hwnd) { g_quickWnd = NULL; g_editTarget = 0; }   // 速记小窗
            if (g_mailListWnd == hwnd) g_mailListWnd = NULL;   // 邮件列表窗
            if (g_mailViewWnd == hwnd) g_mailViewWnd = NULL;
            if (g_mailResizeWnd == hwnd) { g_mailResizeWnd = NULL; g_mailResizeEdge = 0; }
            if (g_aiWnd == hwnd)    { g_aiWnd = NULL; KillTimer(hwnd, 30); }
            if (g_focusWnd == hwnd) g_focusWnd = NULL;
            if (g_browserWnd == hwnd) g_browserWnd = NULL;
            if (g_focusEdit == hwnd) g_focusEdit = NULL;
            FreePanelBg(hwnd);   // 该面板销毁，释放它自己的静态背景
            if (g_hwnd && !g_focusActive && !g_homeWnd && !g_alarmWnd && !g_calWnd && !g_noteWnd && !g_menuWnd && !g_resWnd && !g_weatherWnd && !g_todoWnd && !g_annivWnd && !g_stickyHistWnd && !g_clipWnd && !g_aiWnd && !g_focusWnd && !g_overviewWnd && !g_browserWnd && !g_skinWnd) {   // 所有面板关闭后恢复桌宠（收缩态例外）
                ShowWindow(g_hwnd, SW_SHOW);
                Redraw(g_hwnd);
            }
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------- 右键一级菜单（毛玻璃面板；不再用系统弹出菜单） ----------
static void ShowMenu(HWND hwnd) {
    g_dragging = false; ReleaseCapture();
    POINT pt; GetCursorPos(&pt);
    CreateMenuSheet(pt);
}

// ---------- / 内存水位守护 ----------
// 只在“机器真的没内存了”或“大橘自己吃爆了”时降速，而且能自己回来。
// 修三处：
//   1) 不再用 dwMemoryLoad>=90 判定。这台 4GB 机器浏览器一开占用常态 93%，
//      大橘自己才 24MB，却会被永久锁在 90ms（11 帧），看起来就是“一直卡”。
//   2) 恢复条件加迟滞（降到 150MB 进、回到 400MB 出），并给降速设 10 分钟上限，不再一降到底。
//   3) 定时器统一由 ApplyAnimTimer 按当前状态算间隔，不再和专注模式收缩态的 1000ms 心跳互相覆盖。
#define MEM_SELF_HARD  150                       // 自身工作集超 150MB 视为异常膨胀
#define MEM_AVAIL_LOW  150                       // 可用物理内存低于 150MB 才算真的没内存
#define MEM_AVAIL_OK   400                       // 回升到 400MB 才退出降速（迟滞，避免来回抖）
#define MEM_LOW_MAX_MS (10ULL * 60ULL * 1000ULL) // 一次降速最长 10 分钟

static ULONGLONG g_memGuardSince = 0;            // 本次降速开始时刻
static ULONGLONG g_memGuardSuspend = 0;          // 强制恢复后的静默期，避免 30 秒一轮反复降速

static void ApplyAnimTimer(HWND hwnd) {
    int ms = TIMER_MS;
    if (g_focusActive)      ms = 1000;            // 收缩态：只跑提醒，不跑动画
    else if (g_memGuardLow) ms = TIMER_MS * 3;    // 真吃紧：11 帧
    KillTimer(hwnd, TIMER_ID);
    SetTimer(hwnd, TIMER_ID, ms, NULL);
}

static void CheckMemoryGuard(HWND hwnd) {
    MEMORYSTATUSEX ms; ms.dwLength = sizeof(ms);
    if (!GlobalMemoryStatusEx(&ms) || ms.ullTotalPhys == 0) return;
    ULONGLONG availMb = ms.ullAvailPhys / (1024ULL * 1024ULL);
    double availRatio = (double)ms.ullAvailPhys / (double)ms.ullTotalPhys;

    ULONGLONG selfMb = 0;
    PROCESS_MEMORY_COUNTERS pmc = {};
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc)))
        selfMb = pmc.WorkingSetSize / (1024ULL * 1024ULL);

    // 强制恢复后的静默期：不再判定，先把帧率放回去
    if (g_memGuardSuspend && GetTickCount64() < g_memGuardSuspend) {
        if (g_memGuardLow) { g_memGuardLow = false; g_memGuardSince = 0; ApplyAnimTimer(hwnd); }
        return;
    }

    bool tight = (availMb < MEM_AVAIL_LOW) || (availRatio < 0.04) || (selfMb > MEM_SELF_HARD);

    if (g_memGuardLow) {
        bool longEnough  = (GetTickCount64() - g_memGuardSince) > MEM_LOW_MAX_MS;
        bool healthy     = (availMb >= MEM_AVAIL_OK);
        bool selfHealthy = (selfMb <= MEM_SELF_HARD);
        if (!longEnough && !healthy && tight) return;         // 还紧且没超时：继续降速
        g_memGuardLow = false; g_memGuardSince = 0;
        if (longEnough) g_memGuardSuspend = GetTickCount64() + MEM_LOW_MAX_MS;   // 超时强制恢复后静默 10 分钟
        ApplyAnimTimer(hwnd);
        if (g_memWarnOn && (healthy || longEnough))
            ShowBubble(L"内存缓过来了，大橘恢复正常帧率", 160);
        return;
    }
    if (!tight) return;
    g_memGuardLow = true; g_memGuardSince = GetTickCount64();
    ApplyAnimTimer(hwnd);
    if (g_memWarnOn && GetTickCount64() - g_memGuardLast > 600000ULL) {      // 10 分钟内最多提醒一次
        g_memGuardLast = GetTickCount64();
        ShowBubble(L"内存紧张，大橘先降到 11 帧省点资源，缓过来自动恢复", 240);
    }
}

// ============================================================
// v7.0 专注模式（三档）+ 迷你悬浮按钮
//  档位 0=自动（检测到全屏程序就收缩）1=始终开启 2=始终关闭
//  收缩态不销毁主窗口，只隐藏本体、显示 24×24 悬浮钮；
//  番茄钟 / 闹钟 / 待办照常运行；右键悬浮钮立刻恢复大橘。
// ============================================================
static HWND g_miniWnd = NULL;
static int  g_miniOffX = 0, g_miniOffY = 0;
static bool g_miniDrag = false;

static int GetFocusModeReg() {
    HKEY k; DWORD v = 0, sz = sizeof(v);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        if (RegQueryValueExW(k, L"FocusMode", NULL, NULL, (LPBYTE)&v, &sz) != ERROR_SUCCESS) v = 0;
        RegCloseKey(k);
    }
    return (v <= 2) ? (int)v : 0;
}
static void SetFocusModeReg(int mode) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) == ERROR_SUCCESS) {
        DWORD v = (DWORD)mode;
        RegSetValueExW(k, L"FocusMode", 0, REG_DWORD, (LPBYTE)&v, sizeof(v)); RegCloseKey(k);
    }
}
static std::wstring FocusModeText() {
    if (g_focusMode == 1) return L"专注模式：始终开启";
    if (g_focusMode == 2) return L"专注模式：始终关闭";
    return L"专注模式：自动收缩";
}
// 前台是否处于"真正的全屏"场景（游戏 / 视频 / 演示）
// 先问系统通知状态：只有 QUNS_BUSY(2) / QUNS_RUNNING_D3D_FULL_SCREEN(3) / QUNS_PRESENTATION_MODE(4)
// 才算全屏；最大化但仍带标题栏的普通窗口（浏览器、豆包客户端）不算。build18 首版正是因为
// 只比矩形尺寸，把最大化的普通窗口也判成全屏，才出现"猫一恢复就被吞回去"。
static bool IsForegroundFullscreen() {
    typedef HRESULT (WINAPI* PFN_QUNS)(int*);
    static PFN_QUNS fn = NULL;
    static bool tried = false;
    if (!tried) {
        tried = true;
        HMODULE s = GetModuleHandleW(L"shell32.dll");
        if (s) fn = (PFN_QUNS)GetProcAddress(s, "SHQueryUserNotificationState");
    }
    if (fn) {
        int state = 0;
        if (SUCCEEDED(fn(&state))) return (state == 2 || state == 3 || state == 4);
    }
    HWND fg = GetForegroundWindow();
    if (!fg || fg == g_hwnd || fg == g_miniWnd) return false;
    if (!IsWindowVisible(fg)) return false;
    if (GetWindowLongW(fg, GWL_STYLE) & WS_CAPTION) return false;   // 带标题栏 = 最大化，不是全屏
    wchar_t cls[64] = {0};
    GetClassNameW(fg, cls, 64);
    if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW") || !wcscmp(cls, L"Shell_TrayWnd")) return false;
    RECT r;
    if (!GetWindowRect(fg, &r)) return false;
    HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi; mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) return false;
    int w = r.right - r.left, h = r.bottom - r.top;
    int aw = mi.rcMonitor.right - mi.rcMonitor.left, ah = mi.rcMonitor.bottom - mi.rcMonitor.top;
    return (w >= aw - 2 && h >= ah - 2);
}
static void LeaveFocus(HWND hwnd);      // 前置声明：MiniProc 右键恢复要用

static LRESULT CALLBACK MiniProc(HWND hwnd, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
        case WM_LBUTTONDOWN: {
            g_miniDrag = true; SetCapture(hwnd);
            POINT p; GetCursorPos(&p);
            RECT r; GetWindowRect(hwnd, &r);
            g_miniOffX = p.x - r.left; g_miniOffY = p.y - r.top;
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (g_miniDrag) {
                POINT p; GetCursorPos(&p);
                SetWindowPos(hwnd, HWND_TOPMOST, p.x - g_miniOffX, p.y - g_miniOffY, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
            }
            return 0;
        }
        case WM_LBUTTONUP: { g_miniDrag = false; ReleaseCapture(); return 0; }
        case WM_RBUTTONUP: {   // 右键：把猫放回桌面，并把档位明确切成"始终关闭"（菜单文字同步、重启后保持）
            // 旧做法只做"本次运行内暂停"，菜单却仍写着"始终开启"，看着像切换没生效。
            g_focusMode = 2;
            g_focusManualOff = false;
            g_focusSnooze = 0;
            SetFocusModeReg(2);
            LeaveFocus(g_hwnd);
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps; HDC dc = BeginPaint(hwnd, &ps);
            RECT rc; GetClientRect(hwnd, &rc);
            int W = rc.right, H = rc.bottom;
            HBRUSH bg = CreateSolidBrush(RGB(0, 0, 0));       // 纯黑 = 透明色键
            FillRect(dc, &rc, bg); DeleteObject(bg);
            SetBkMode(dc, TRANSPARENT);
            // ---- 收缩态小橘猫头：耳朵 → 脸 → 条纹 → 眼睛 → 鼻子/胡须 ----
            HBRUSH body = CreateSolidBrush(RGB(246, 152, 60));
            HBRUSH ob = (HBRUSH)SelectObject(dc, body);
            POINT earL[3] = { {W * 13 / 100, H * 38 / 100}, {W * 22 / 100, H * 4 / 100}, {W * 41 / 100, H * 27 / 100} };
            POINT earR[3] = { {W * 87 / 100, H * 38 / 100}, {W * 78 / 100, H * 4 / 100}, {W * 59 / 100, H * 27 / 100} };
            Polygon(dc, earL, 3); Polygon(dc, earR, 3);
            Ellipse(dc, W * 8 / 100, H * 17 / 100, W * 92 / 100, H * 95 / 100);
            SelectObject(dc, ob); DeleteObject(body);
            HBRUSH inner = CreateSolidBrush(RGB(252, 196, 150));
            SelectObject(dc, inner);
            POINT ipL[3] = { {W * 20 / 100, H * 33 / 100}, {W * 24 / 100, H * 17 / 100}, {W * 34 / 100, H * 28 / 100} };
            POINT ipR[3] = { {W * 80 / 100, H * 33 / 100}, {W * 76 / 100, H * 17 / 100}, {W * 66 / 100, H * 28 / 100} };
            Polygon(dc, ipL, 3); Polygon(dc, ipR, 3);
            SelectObject(dc, ob); DeleteObject(inner);
            HPEN sp = CreatePen(PS_SOLID, 1, RGB(212, 118, 42));
            HGDIOBJ op = SelectObject(dc, sp);
            MoveToEx(dc, W * 38 / 100, H * 19 / 100, NULL); LineTo(dc, W * 38 / 100, H * 31 / 100);
            MoveToEx(dc, W * 50 / 100, H * 17 / 100, NULL); LineTo(dc, W * 50 / 100, H * 31 / 100);
            MoveToEx(dc, W * 62 / 100, H * 19 / 100, NULL); LineTo(dc, W * 62 / 100, H * 31 / 100);
            SelectObject(dc, op); DeleteObject(sp);
            HBRUSH ew = CreateSolidBrush(RGB(255, 250, 242));
            SelectObject(dc, ew);
            Ellipse(dc, W * 22 / 100, H * 45 / 100, W * 42 / 100, H * 67 / 100);
            Ellipse(dc, W * 58 / 100, H * 45 / 100, W * 78 / 100, H * 67 / 100);
            SelectObject(dc, ob);
            HBRUSH pup = CreateSolidBrush(RGB(38, 26, 16));
            SelectObject(dc, pup);
            Ellipse(dc, W * 29 / 100, H * 49 / 100, W * 41 / 100, H * 63 / 100);
            Ellipse(dc, W * 59 / 100, H * 49 / 100, W * 71 / 100, H * 63 / 100);
            HBRUSH hl = CreateSolidBrush(RGB(255, 255, 255));
            SelectObject(dc, hl);
            Ellipse(dc, W * 32 / 100, H * 50 / 100, W * 36 / 100, H * 55 / 100);
            Ellipse(dc, W * 62 / 100, H * 50 / 100, W * 66 / 100, H * 55 / 100);
            SelectObject(dc, ob); DeleteObject(hl); DeleteObject(pup); DeleteObject(ew);
            HBRUSH nose = CreateSolidBrush(RGB(214, 108, 70));
            SelectObject(dc, nose);
            POINT nz[3] = { {W * 45 / 100, H * 70 / 100}, {W * 55 / 100, H * 70 / 100}, {W * 50 / 100, H * 77 / 100} };
            Polygon(dc, nz, 3);
            SelectObject(dc, ob); DeleteObject(nose);
            HPEN mp = CreatePen(PS_SOLID, 1, RGB(132, 78, 44));
            SelectObject(dc, mp);
            Arc(dc, W * 37 / 100, H * 72 / 100, W * 51 / 100, H * 87 / 100, W * 50 / 100, H * 77 / 100, W * 37 / 100, H * 85 / 100);
            Arc(dc, W * 49 / 100, H * 72 / 100, W * 63 / 100, H * 87 / 100, W * 63 / 100, H * 85 / 100, W * 50 / 100, H * 77 / 100);
            MoveToEx(dc, W * 6 / 100, H * 70 / 100, NULL); LineTo(dc, W * 26 / 100, H * 74 / 100);
            MoveToEx(dc, W * 6 / 100, H * 81 / 100, NULL); LineTo(dc, W * 26 / 100, H * 81 / 100);
            MoveToEx(dc, W * 94 / 100, H * 70 / 100, NULL); LineTo(dc, W * 74 / 100, H * 74 / 100);
            MoveToEx(dc, W * 94 / 100, H * 81 / 100, NULL); LineTo(dc, W * 74 / 100, H * 81 / 100);
            SelectObject(dc, op); DeleteObject(mp);
            EndPaint(hwnd, &ps); return 0;
        }
        case WM_DESTROY: { g_miniWnd = NULL; return 0; }
    }
    return DefWindowProcW(hwnd, m, wp, lp);
}
static bool CreateMiniButton() {
    if (g_miniWnd && IsWindow(g_miniWnd)) return true;
    WNDCLASSEXW wc = {0};
    wc.cbSize = sizeof(wc); wc.lpfnWndProc = MiniProc; wc.hInstance = g_hInst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW); wc.lpszClassName = L"DajuMiniWnd";
    RegisterClassExW(&wc);
    HWND w = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        L"DajuMiniWnd", L"大橘", WS_POPUP, (int)g_x, (int)g_y, 40, 40, NULL, NULL, g_hInst, NULL);
    if (!w) return false;                 // 创建失败 → 放弃收缩，绝不让猫凭空消失
    g_miniWnd = w;
    SetLayeredWindowAttributes(w, RGB(0, 0, 0), 0, LWA_COLORKEY);
    ShowWindow(w, SW_SHOWNOACTIVATE);
    return true;
}
static void DestroyMiniButton() {
    if (g_miniWnd && IsWindow(g_miniWnd)) DestroyWindow(g_miniWnd);
    g_miniWnd = NULL;
}
static void EnterFocus(HWND hwnd) {
    if (g_focusActive) return;
    if (!CreateMiniButton()) return;
    g_focusActive = true;
    ShowWindow(hwnd, SW_HIDE);
    ApplyAnimTimer(hwnd);                    // 统一按状态算心跳，别硬写 1000
}
static void LeaveFocus(HWND hwnd) {
    if (!g_focusActive) return;
    g_focusActive = false;
    DestroyMiniButton();
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    ApplyAnimTimer(hwnd);                    // 退出收缩态时若仍在内存降速，回 90ms 而不是 30ms
}
static void CheckFocusMode(HWND hwnd) {
    if (g_focusMode == 2) { LeaveFocus(hwnd); return; }
    // 用户右键手动恢复过：本次运行内不再收缩，三个月内（1800000ms）同样不收缩，
    // 且不改动档位——想恢复自动收缩，从菜单再切一次专注模式即可。
    if (g_focusManualOff) return;
    if (GetTickCount64() < g_focusSnooze) return;
    if (g_focusMode == 1) { if (!g_focusActive) EnterFocus(hwnd); return; }
    if (IsForegroundFullscreen()) { if (!g_focusActive) EnterFocus(hwnd); }
    else if (g_focusActive) LeaveFocus(hwnd);
}

// ---------- 主窗口过程 ----------
static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    // 把休眠/唤醒、锁屏/解锁这类"看不见的时机事件"记一行到 data\event.log，
    // 否则这类功能只能靠"感觉像没提醒"，没法验收。
    static auto EventMark = [](const wchar_t* what) { LogEvent(what); };
    // 资源管理器重启（explorer 崩溃或重新登录）会把托盘区清空，收到 TaskbarCreated 就把图标加回去
    if (g_wmTaskbarCreated && msg == g_wmTaskbarCreated) { g_trayAdded = false; TrayAdd(hwnd); return 0; }
    switch (msg) {
        case WM_POWERBROADCAST:                // 合盖休眠 / 唤醒感知
            if (wp == PBT_APMSUSPEND) {
                g_sessionLocked = true;        // 挂起：久坐/喝水停止累加
                EventMark(L"power: suspend");
                return TRUE;
            }
            if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND || wp == PBT_APMRESUMECRITICAL) {
                g_sessionLocked = false;
                g_lastWakeTick = GetTickCount64();
                g_sitRemindT = 0; g_waterRemindT = 0;   // 休眠时长不算久坐，回来后重新计时
                EventMark(L"power: resume");
                ShowBubble(L"我醒了喵，计时重新开始", 120);
                if (g_hwnd) Redraw(g_hwnd);
                g_pomoLastSec = -1;                     // 番茄钟按绝对时间算，唤醒后强制刷新一次显示
                // g_barLast 是 GetTickCount64 节流（不随休眠前进）：不归零的话，合盖一夜回来
                // 天气条还要再等满 30 分钟才刷新，一直显示睡前那份。这里让唤醒后立即重取。
                g_barLast = 0;
                if (g_weatherBarOn) StartWeatherBar();
                FlushHeldReminders();                    // 休眠期间攒下的提醒，醒来补一条
                return TRUE;
            }
            return TRUE;
        case WM_WTSSESSION_CHANGE:             // 锁屏 / 解锁 / 切换用户
            if (wp == WTS_SESSION_LOCK || wp == WTS_SESSION_REMOTE_CONTROL) {
                g_sessionLocked = true;            // 人不在：暂停久坐与喝水累计
                EventMark(L"session: lock");
                return 0;
            }
            if (wp == WTS_SESSION_UNLOCK) {
                g_sessionLocked = false;
                g_lastWakeTick = GetTickCount64();
                g_sitRemindT = 0; g_waterRemindT = 0;
                EventMark(L"session: unlock");
                ShowBubble(L"欢迎回来喵", 120);
                g_pomoLastSec = -1;
                FlushHeldReminders();                    // 锁屏期间到点的提醒，解锁后补一条汇总
                return 0;
            }
            return 0;
        case WM_APP_NPU: {                     // NPU 探测线程回填（仅主线程写全局串）
            std::wstring* s = (std::wstring*)lp;
            if (s) { g_npuName = *s; delete s; }
            BootMark(L"npu_done");
            return 0;
        }
        case WM_APP_BOOTDEFER: {               // 消息循环起来之后才做的启动项
            if (g_bootDeferDone) return 0;
            g_bootDeferDone = true;
            BootMark(L"defer_begin");
            // --browse 冷启动时面板要第一个建出来。WebView2 的子进程在后台启动，
            // 后面的天气小条 / 便签 / 待办创建（实测约 830 ms）就能和内核启动并行，
            // 否则面板排在这些之后才建，点快捷方式后会先有近一秒「什么都没出现」的空窗。
            if (g_bootBrowse) { g_bootBrowse = false; CreateBrowserSheetPanel(); }
            g_weatherBarOn = IsWeatherBar();
            if (g_weatherBarOn && !g_safeMode) CreateWeatherBar();   // 常驻天气小条（默认开；安全模式下先不启外网线程）
            CheckAlarmCatchUp();                                      // 补上关机/休眠期间错过的闹钟
            BootMark(L"defer_weatherbar");
            g_stickyOn = IsSticky(); LoadStickyPos();
            if (g_stickyOn) CreateSticky();           // 桌面便签（默认开）
            g_todoMiniOn = IsTodoMini();
            // 浮窗布局改过一次（待办下移、顶部新增提醒框），旧记忆位置一次性作废，避免沿用旧坐标
            if (RegGetStrInt(L"WidgetLayout9", 0) == 0) { g_todoMiniY = -1; g_remindY = -1; }
            LoadTodoMiniPos();
            if (g_todoMiniOn) CreateTodoMini();       // 待办迷你浮窗（默认开）
            LoadRemindPos();
            if (IsRemind()) CreateRemind();            // 提醒浮框（默认开，显示最近闹钟/待办倒计时）
            RegSetStrInt(L"WidgetLayout9", 1);
            BootMark(L"defer_widgets");
            HANDLE hN = CreateThread(NULL, 0, NpuThreadProc, NULL, 0, NULL);   // NPU 枚举搬到后台
            if (hN) { SetThreadPriority(hN, THREAD_PRIORITY_BELOW_NORMAL); CloseHandle(hN); }
            if (!g_bootFeedPath.empty()) { DoFeed(g_bootFeedPath); g_bootFeedPath.clear(); }
            if (g_bootCrashTest) {
                // 崩溃埋点自检：5 秒后故意往空指针写，用来验证 .dmp 与调用栈是否真能落盘。
                CreateThread(NULL, 0, +[](LPVOID)->DWORD {
                    Sleep(5000);
                    volatile int* p = (volatile int*)0;
                    *p = 1;
                    return 0;
                }, NULL, 0, NULL);
            }
            DoDailyGreeting();               // 启动问候 + 当日节日祝福（若为节日）
            // 待办/闹钟数据是在延后段里读的，浮窗建得比它早，这里统一补刷一次，
            // 否则待办浮窗和提醒框会一直停在「剩 0 条 / 暂无提醒」直到下一个 30 秒定时器
            LoadTodo();
            TodoMiniRefresh();
            if (g_remindWnd && IsWindow(g_remindWnd)) { RemindCompute(); PaintRemind(g_remindWnd); }
            BootMark(L"defer_done");
            // 首次启动弹三屏引导（自检/带参数启动时跳过，免得挡截图）
            if (g_bootGuide) PostMessageW(hwnd, WM_APP_GUIDE, 0, 0);
            if (g_selfLeakTest) {              // 50 次开关：每次由界面线程做完，线程才发下一次
                g_leakOut = L"step state  WS GDI USER HANDLE\r\n";
                CreateThread(NULL, 0, +[](LPVOID)->DWORD {
                    Sleep(600);                // 等首屏画完，基线才有意义
                    for (int i = 0; i < 100; i++) {
                        PostMessageW(g_hwnd, WM_APP_LEAK, 0, 0);
                        for (int w = 0; w < 150 && g_leakSteps < i + 1; w++) Sleep(20);   // 最多等 3 秒
                    }
                    WriteUtf8File(DP(L"leak_test.txt"), g_leakOut);
                    LogEvent(L"selftest: leak-test 完成，结果见 data/leak_test.txt");
                    PostMessageW(g_hwnd, WM_APP_QUIT, 0, 0);
                    return 0;
                }, NULL, 0, NULL);
            }
            if (g_selfHomeTest) {
                CreateHomeSheet();
                // 小菜单默认态下点一次「最大化」，强制进大面板，便于截图核对整卡布局
                if (g_homeWnd) PostMessageW(g_homeWnd, WM_LBUTTONDOWN, 0, MAKELPARAM(332, 29));
                // --upd-ui：面板起来 2.5 秒后由程序自己触发一次手动检查。
                // 存在的理由：面板是 TOPMOST 分层窗，外部合成鼠标点击（mouse_event）打不进它的控件，
                // 想验收「点检查更新 → 面板出现结论」这条链路，只能让程序自己去点。
                if (g_selfUpdUi) {
                    CreateThread(NULL, 0, +[](LPVOID)->DWORD {
                        Sleep(2500);
                        PostMessageW(g_hwnd, WM_APP_UPDUI, 0, 0);
                        return 0;
                    }, NULL, 0, NULL);
                }
                CreateThread(NULL, 0, +[](LPVOID)->DWORD {
                    Sleep(15000);
                    PostMessageW(g_hwnd, WM_APP_QUIT, 0, 0);
                    return 0;
                }, NULL, 0, NULL);
            }
            return 0;
        }
        case WM_DPICHANGED:   // 系统缩放比例动态变更 → 重绘本体动画，避免旧 DPI 图像残留/错位
            InvalidateRect(hwnd, NULL, TRUE);
            return 0;
        case WM_DISPLAYCHANGE:   // 分辨率/显示模式切换后分层窗口表面可能失效 → 主动重推一帧
            BootMark(L"display_change");
            ApplyAnimTimer(hwnd);
            Redraw(hwnd);
            return 0;
        case WM_CREATE: SetTimer(hwnd, TIMER_ID, TIMER_MS, NULL); SetTimer(hwnd, TIMER_MEM, 30000, NULL); SetTimer(hwnd, TIMER_FOCUS, 2000, NULL); return 0;
        case WM_TIMER:
            // 序列号兜底 —— 系统把多条剪贴板通知合并/丢弃时（弹窗、忙时常见），内容也不会漏记
            if (g_clipRetry || GetClipboardSequenceNumber() != g_clipSeqSeen) PollClipboard();
            if (wp == kTrayRetryId) {          // 托盘图标加不上时 8 秒重试，直到成功
                if (!g_trayAdded) TrayAdd(hwnd);
                return 0;
            }
            if (wp == TIMER_TOUCH) {
                KillTimer(hwnd, TIMER_TOUCH); g_touchDown = false;
                g_dragMoved = true;            // 防弹菜单后手指抬起触发"单击喵叫"
                CreateMenuSheet({0, 0});   // 触摸长按弹出右键菜单
                return 0;
            }
            if (wp == TIMER_MEM) {
                CheckMemoryGuard(hwnd);
                // 自身资源曲线改为挂在独立的 30 秒定时器上。
                // 原来寄生在动画 tick 里，专注收缩态那条分支直接跳过 OnTick，采样根本不会跑（mem.log 一直不生成）。
                if ((g_memLogT += 30) >= 300) { g_memLogT = 0; AppendMemLog(); }
                return 0;
            }
            if (wp == TIMER_FOCUS) { CheckFocusMode(hwnd); return 0; }
            MailTick();   // 邮箱按 5 分钟节流自动看一眼（未配置时直接返回）
            BriefTick();  // 每天第一次说话时读一句当天情况
            // 全屏 / 演示结束：把攒下的提醒补发（锁屏由解锁消息负责，这里只兜全屏）
            if (!g_heldReminders.empty() && !g_sessionLocked && !IsFullscreenForeground()) FlushHeldReminders();
            if (g_focusActive) { CheckAlarm(hwnd); CheckTodo(); return 0; }   // 收缩态：只跑提醒，不跑动画
            OnTick(hwnd); CheckAlarm(hwnd); CheckTodo(); return 0;
        // 触摸长按 = 右键菜单（Windows 触屏长按默认转右键，在分层/工具窗口上不可靠，这里显式检测）
        case WM_POINTERDOWN: {
            uint32_t pid_ = GET_POINTERID_WPARAM(wp);
            POINTER_INFO pi;
            if (GetPointerInfo(pid_, &pi) && pi.pointerType == PT_TOUCH) {
                g_touchDown = true;
                g_touchPt.x = GET_X_LPARAM(lp); g_touchPt.y = GET_Y_LPARAM(lp);
                SetTimer(hwnd, TIMER_TOUCH, 800, NULL);
            }
            return 0;
        }
        case WM_POINTERUPDATE:
            if (g_touchDown) {
                POINT p; p.x = GET_X_LPARAM(lp); p.y = GET_Y_LPARAM(lp);
                if (abs(p.x - g_touchPt.x) > 24 || abs(p.y - g_touchPt.y) > 24)
                    KillTimer(hwnd, TIMER_TOUCH);   // 手指按住会抖，阈值 8px 太紧（误判成拖拽），放宽到 24px
            }
            return 0;
        case WM_POINTERUP:
            if (g_touchDown) { g_touchDown = false; KillTimer(hwnd, TIMER_TOUCH); }
            return 0;
        case WM_APP_WTHPACK: {
            TracePhase(PH_WTH_APPLY);
            WthPack* pk = (WthPack*)lp;
            if (pk) {
                if (pk->desc.empty()) {
                    // 失败包不动已有数据（避免把昨天/上次的成功值清成"—"），60 秒后自动重取
                    g_wthFailAt = GetTickCount64();
                    if (!g_wthFailNotified) { g_wthFailNotified = true; ShowBubble(pk->summary, 150); }
                } else {
                    g_wthFailAt = 0;  g_wthFailNotified = false;
                    g_wthDesc = pk->desc;  g_wthTemp = pk->temp;  g_wthFeels = pk->feels;
                    g_wthHum  = pk->hum;   g_wthWind = pk->wind;  g_wthWindLv = pk->windLv;
                    g_wthRain = pk->rain;  g_wthUV   = pk->uv;    g_wthPres = pk->pres;
                    g_wthSunR = pk->sunR;  g_wthSunS = pk->sunS;  g_wthMoon = pk->moon;
                    g_wthTime = pk->time;
                    if (!pk->summary.empty()) { g_weatherText = pk->summary; ShowBubble(g_weatherText, 150); }
                }
                delete pk;
            }
            if (g_weatherWnd && IsWindow(g_weatherWnd)) InvalidateRect(g_weatherWnd, NULL, TRUE);
            if (g_weatherBar && IsWindow(g_weatherBar)) InvalidateRect(g_weatherBar, NULL, TRUE);
            return 0;
        }
        case WM_APP_BARPACK: {
            TracePhase(PH_BAR_APPLY);
            BarPack* pk = (BarPack*)lp;
            bool barFail = false;
            if (pk) { barFail = (pk->temp == L"--");
                       if (!barFail) {   // 失败时保留上一次的温度曲线，不要清成"加载中"
                           g_barTemp = pk->temp; g_barHum = pk->hum; g_barUV = pk->uv; g_barDesc = pk->desc;
                           g_barHours = pk->hourOfDay; g_barTemps = pk->temps;   // 折线数据随包落地
                           // 面板的每个字段都从这同一份快照写过去，两个界面不可能再打架
                           g_wthDesc = pk->desc; g_wthTemp = pk->panelTemp; g_wthFeels = pk->feels;
                           g_wthHum = pk->hum;  g_wthWind = pk->wind;  g_wthWindLv = pk->windLv;
                           g_wthRain = pk->rain; g_wthUV = pk->uvPanel; g_wthPres = pk->pres;
                           g_wthSunR = pk->sunR; g_wthSunS = pk->sunS;  g_wthMoon = pk->moon;
                           g_wthTime = pk->time;
                           if (!pk->summary.empty()) g_weatherText = pk->summary;   // 整点播报用，不弹气泡
                       }
                       delete pk; }
            if (barFail) g_barLast = (GetTickCount64() > 1740000ULL) ? (GetTickCount64() - 1740000ULL) : 0ULL;   // 失败后 60 秒再取，别等 30 分钟
            if (g_weatherBar && IsWindow(g_weatherBar)) InvalidateRect(g_weatherBar, NULL, TRUE);
            if (g_weatherWnd && IsWindow(g_weatherWnd)) InvalidateRect(g_weatherWnd, NULL, TRUE);
            return 0;
        }
        case WM_APP_WEATHER: {
            std::wstring* r = (std::wstring*)lp;
            if (r) { g_weatherText = *r; delete r; ShowBubble(g_weatherText, 150); }
            return 0;
        }
        case WM_APP_WEATHERBAR:
            if (g_weatherBar && IsWindow(g_weatherBar)) { InvalidateRect(g_weatherBar, NULL, TRUE); }
            return 0;
        case WM_APP_TRANSLATE: {
            std::wstring* r = (std::wstring*)lp;
            if (r) {
                std::wstring trans = *r; delete r;
                if (!g_noteText.empty() && g_noteText.back() != L'\n') g_noteText += L'\n';
                g_noteText += L"---- 翻译(EN) ----\n";
                g_noteText += trans;
                SaveNotebook();                                  // 永久保存到 notebook.txt
                if (g_noteWnd && IsWindow(g_noteWnd)) RenderGlassSheet(g_noteWnd);
                ShowBubble(L"翻译完成，已保存", 90);
            }
            return 0;
        }
        case WM_APP_MAILJOB: {                 // 邮件后台任务完成：结果在这里落地，界面线程独写全局
            MailJob* j = (MailJob*)lp;
            if (j) MailJobDone(j);
            return 0;
        }
        case WM_APP_UPDATE: {                  // 在线更新：检查结果（wp=1 手动触发，lp=UpdMeta*）
            UpdMeta* m = (UpdMeta*)lp;
            if (m) {                           // 界面线程统一落地，工作线程那份随即销毁
                g_updRemoteBuild = m->build;
                g_updRemoteName  = m->name;
                g_updRemoteSeq   = m->seq;
                g_updExeUrl      = m->exeUrl;
                g_updExeSha      = m->exeSha;
                g_updFullUrl     = m->fullUrl;
                g_updNotes       = m->notes;
                delete m;
            }
            UpdOnResult(wp != 0);
            return 0;
        }
        case WM_APP_UPDDONE:                   // 在线更新：下载+校验完成（wp=1 成功）
            UpdOnDownloaded(wp != 0);
            return 0;
        case WM_APP_GUIDE:
            GuideShow();
            return 0;                          // 原来这里漏了 return，会直落进下面的 WM_APP_BUBBLE：
                                               // 它把 wp 当 std::wstring* 去 delete。现在调用方传 0 侥幸没炸，
                                               // 将来任何一次带参数就变成删野指针。
            return 0;
        case WM_APP_BUBBLE: {                  // 工作线程的提醒气泡：字符串在这里落地，保证只有界面线程写
            std::wstring* heap = (std::wstring*)wp;
            if (heap) { g_bubbleText = *heap; delete heap; g_bubbleT = (int)lp; }
            return 0;
        }
        case WM_APP_LEAK: {                    // 自检：开关一次大面板，当场采一次资源
            bool opening = !(g_homeWnd && IsWindow(g_homeWnd));
            if (opening) {
                CreateHomeSheet();
                if (g_homeWnd && IsWindow(g_homeWnd)) SheetRepaintNow(g_homeWnd);
            } else {
                DestroyWindow(g_homeWnd);       // WM_DESTROY 里会把 g_homeWnd 置空并恢复小部件
            }
            PROCESS_MEMORY_COUNTERS pmc; ZeroMemory(&pmc, sizeof(pmc)); pmc.cb = sizeof(pmc);
            unsigned long ws = 0;
            if (K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) ws = (unsigned long)(pmc.WorkingSetSize / 1024);
            DWORD gdi = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
            DWORD usr = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
            DWORD hd = 0; GetProcessHandleCount(GetCurrentProcess(), &hd);
            wchar_t line[160];
            swprintf(line, 160, L"%02ld %s  WS=%luKB  GDI=%lu  USER=%lu  HANDLE=%lu\r\n",
                     (long)InterlockedIncrement(&g_leakSteps), opening ? L"open " : L"close",
                     ws, gdi, usr, hd);
            g_leakOut += line;
            return 0;
        }
        case WM_APP_UPDUI:                     // 自检：模拟用户点了「检查更新」
            UpdStartCheck(true);
            return 0;
        case WM_APP_MAILTRANS: {               // 邮件翻译完成：只在这里写 g_mailTransRaw，避免跨线程写串
            std::wstring* out = (std::wstring*)lp;
            g_mailTransBusy = false;
            if (out) {
                if (wp == 1) {
                    g_mailTransRaw = *out;
                    g_mailShowTrans = true;
                    g_mailScr = 0;
                    MailRewrap(g_mvW);
                    ShowBubble(L"译文好了，点按钮可以在原文/译文之间切", 150);
                } else {
                    ShowBubble(L"翻译没成：" + *out, 300);
                }
                delete out;
            }
            if (g_mailViewWnd && IsWindow(g_mailViewWnd)) RenderGlassSheet(g_mailViewWnd);
            return 0;
        }
        case WM_APP_MENU:
            CreateMenuSheet({0, 0});   // 桌面"大橘菜单"快捷方式：已有实例收到后弹出右键菜单
            return 0;
        case WM_APP_CLIP:
            CreateClipSheet();         // --clip 快捷方式：直接打开剪贴板历史
            return 0;
        case WM_APP_SUMMARY:
            ShowTodaySummary();        // --summary 快捷方式：生成今日小结
            return 0;
        case WM_APP_POCKET:
            CreatePocketSheet();       // --pocket 快捷方式：打开大橘口袋
            return 0;
        case WM_APP_OVERVIEW:
            WriteUtf8File(DP(L"overview.txt"), BuildOverviewText());   // 自检用文本
            CreateOverviewSheet();
            return 0;
        case WM_APP_BROWSE:
            CreateBrowserSheetPanel();   // 桌面"大橘浏览器"快捷方式（--browse）
            return 0;
        case WM_APP_TRAY: {
            static bool firstTray = true;
            if (firstTray) { firstTray = false; BootMark(L"first_tray_msg"); }   // 验证启动黑洞是否消除
            UINT ev = (UINT)LOWORD(lp);
            if (ev == WM_RBUTTONUP || ev == WM_CONTEXTMENU) {
                SetForegroundWindow(hwnd);
                CreateMenuSheet({0, 0});              // 托盘右键 = 大橘菜单（固定居中显示）
            } else if (ev == WM_LBUTTONUP) {
                // 左键行为可配置。默认唤回本体（被藏起来时也能拎回桌面），
                // 勾选"托盘左键弹菜单"后直接弹出大橘菜单。
                if (IsTrayMenuOn()) { SetForegroundWindow(hwnd); CreateMenuSheet({0, 0}); }
                else if (!g_focusActive) {                 // 专注模式下猫是故意藏起来的，别把它拽出来
                    ShowWindow(hwnd, SW_SHOW); SetForegroundWindow(hwnd); Redraw(hwnd);
                }
            } else if (ev == WM_LBUTTONDBLCLK) {
                ShowWindow(hwnd, SW_SHOW);            // 双击托盘：猫被藏起来时拎回桌面
                SetForegroundWindow(hwnd);
                Redraw(hwnd);
            }
            return 0;
        }
        case WM_APP_QUIT:
            QuitDajuFully();                          // 面板里点"退出"统一走这条，保证彻底停
            return 0;
        case WM_APP_VISHEAL:                          // 面板全关但主窗还藏着的兜底恢复
            if (g_hwnd && !IsWindowVisible(g_hwnd) && !g_focusActive && !g_homeWnd && !g_alarmWnd
                && !g_calWnd && !g_noteWnd && !g_menuWnd && !g_resWnd && !g_weatherWnd && !g_todoWnd
                && !g_annivWnd && !g_stickyHistWnd && !g_clipWnd && !g_aiWnd && !g_focusWnd) {
                BootMark(L"vis_heal PetWindow auto-shown");
                ShowWindow(g_hwnd, SW_SHOW);
                Redraw(g_hwnd);
            }
            return 0;
        case WM_COPYDATA: {
            COPYDATASTRUCT* cds = (COPYDATASTRUCT*)lp;
            if (cds && cds->dwData == 1 && cds->lpData && cds->cbData >= 2) {
                std::wstring path((wchar_t*)cds->lpData, cds->cbData / 2);
                if (!path.empty()) { DoFeed(path); SetForegroundWindow(hwnd); }
                return 1;
            }
            if (cds && cds->dwData == 2 && cds->lpData && cds->cbData >= 2) {   // --import 转发
                std::wstring path((wchar_t*)cds->lpData, cds->cbData / 2);
                if (!path.empty()) ImportCore(path, false);
                return 1;
            }
            return 0;
        }
        case WM_LBUTTONDOWN:
            if (g_hangOn) {                        // 3.3：挂边时点一下先脱离，自然落下
                g_hangOn = false; g_hangSide = 0;
                PhysBegin(0.0, 60.0);
                PlayMeow();
                Redraw(hwnd);
                return 0;
            }
            g_physOn = false; g_velX = 0; g_velY = 0; g_squashT = 0;   // 半空/滑行中按住 = 改由拖拽接管
            g_dragging = true; g_dragMoved = false; SetCapture(hwnd);
            g_dragPt.x = GET_X_LPARAM(lp); g_dragPt.y = GET_Y_LPARAM(lp);
            ClientToScreen(hwnd, &g_dragPt);
            g_winAtDown[0] = g_x; g_winAtDown[1] = g_y;
            g_velPt = g_dragPt; g_velT = GetTickCount64(); g_dragVX = 0.0; g_dragVY = 0.0;
            // 触摸被系统"提升"成鼠标消息时不会走 WM_POINTER 分支，长按菜单收不到，
            // 这里按 MI_WP_SIGNATURE 识别触摸来源兜底；手指按住不动 800ms 弹菜单。
            if (IsTouchInput()) {
                g_touchDown = true;
                g_touchPt.x = GET_X_LPARAM(lp); g_touchPt.y = GET_Y_LPARAM(lp);
                SetTimer(hwnd, TIMER_TOUCH, 800, NULL);
            }
            return 0;
        case WM_MOUSEMOVE:
            // 没按住时把滑动统计成抚摸；按住就是拖拽，两者互斥
            if (!g_dragging && g_mode != Mode::HAPPY) PetTrackMouse(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            if (g_dragging) {
                POINT s; s.x = GET_X_LPARAM(lp); s.y = GET_Y_LPARAM(lp);
                ClientToScreen(hwnd, &s);
                if (abs(s.x - g_dragPt.x) > 4 || abs(s.y - g_dragPt.y) > 4) g_dragMoved = true;
                // 触摸长按中手指滑出 24px，按拖拽处理并取消长按（坐标一律用客户区，别和屏幕坐标混用）
                if (g_touchDown && (abs(GET_X_LPARAM(lp) - g_touchPt.x) > 24 ||
                                    abs(GET_Y_LPARAM(lp) - g_touchPt.y) > 24)) {
                    g_touchDown = false; KillTimer(hwnd, TIMER_TOUCH);
                }
                g_x = g_winAtDown[0] + (s.x - g_dragPt.x);
                g_y = g_winAtDown[1] + (s.y - g_dragPt.y);
                // 3.3：顺便估算拖动速度（给松手初速度用），快速划动才甩得出去
                ULONGLONG nowT = GetTickCount64();
                double dt = (double)(nowT - g_velT) / 1000.0;
                if (dt < 0.004) dt = 0.004;
                if (dt > 0.20)  dt = 0.20;
                double vx = (double)(s.x - g_velPt.x) / dt;
                double vy = (double)(s.y - g_velPt.y) / dt;
                g_dragVX = g_dragVX * 0.65 + vx * 0.35;
                g_dragVY = g_dragVY * 0.65 + vy * 0.35;
                g_velPt = s; g_velT = nowT;
                RECT wa; SystemParametersInfo(SPI_GETWORKAREA, 0, &wa, 0);
                int sz = g_curSize;
                if (g_x < wa.left) g_x = (double)wa.left;
                if (g_x + sz > wa.right) g_x = (double)wa.right - sz;
                if (g_y < wa.top) g_y = (double)wa.top;
                if (g_y + sz > wa.bottom) g_y = (double)wa.bottom - sz;
                Redraw(hwnd);
            }
            return 0;
        case WM_LBUTTONUP:
            if (g_dragging) {
                g_dragging = false; ReleaseCapture();
                if (g_touchDown) { g_touchDown = false; KillTimer(hwnd, TIMER_TOUCH); }   // 触摸抬起，撤掉长按计时
                if (!g_dragMoved) {
                    PlayMeow();                 // 喵叫
                    g_faceUserT = 16;           // 回头看我一眼（转头面向用户）
                    g_mode = Mode::WALK;        // 继续保持走动，不停下
                    g_userStopped = false;      // 不保持停止，转头结束后继续走
                    // 40 点解锁「歪头卖萌」——点一下多一个眯眼歪头表现
                    if (AffUnlockCount() >= 2) { g_petRegion = 0; g_petUntil = GetTickCount64() + 1300; g_petJitUntil = 0; }
                } else {
                    // 3.3：松手 → 按拖动速度给初速度；贴着左右边缘 40px 内则挂边悬挂
                    RECT wa; SystemParametersInfo(SPI_GETWORKAREA, 0, &wa, 0);
                    int sz = (int)g_animSize; if (sz <= 0) sz = g_curSize;
                    double vx = g_dragVX, vy = g_dragVY;
                    if (vx >  DRAG_VX_MAX) vx =  DRAG_VX_MAX;
                    if (vx < -DRAG_VX_MAX) vx = -DRAG_VX_MAX;
                    if (vy >  DRAG_VY_MAX) vy =  DRAG_VY_MAX;
                    if (vy < -DRAG_VY_MAX) vy = -DRAG_VY_MAX;
                    g_hangOn = false; g_hangSide = 0;
                    if (g_x - wa.left <= (double)PHYS_HANG_EDGE) {
                        g_hangOn = true; g_hangSide = -1; g_x = (double)wa.left;
                    } else if (wa.right - (g_x + sz) <= (double)PHYS_HANG_EDGE) {
                        g_hangOn = true; g_hangSide = 1; g_x = (double)wa.right - sz;
                    }
                    if (g_y + sz > wa.bottom) g_y = (double)wa.bottom - sz;
                    if (g_y < wa.top) g_y = (double)wa.top;
                    if (g_hangOn) { ShowBubble(L"在这儿挂着歇会儿喵", 80); LogEvent(L"拖拽：进入挂边悬挂（点一下会脱离）"); }
                    else          PhysBegin(vx, vy);
                    Redraw(hwnd);
                }
            }
            return 0;
        case WM_RBUTTONUP: ShowMenu(hwnd); return 0;
        case WM_HOTKEY:
            if (wp == 1) {
                static bool firstHot = true;
                if (firstHot) { firstHot = false; BootMark(L"first_hotkey"); }   // 热键响应时间取证
                // 大面板开着时再按热键只把面板提到前台，不再叠一层菜单。
                if (g_homeWnd && IsWindow(g_homeWnd) && IsWindowVisible(g_homeWnd)) {
                    SetForegroundWindow(g_homeWnd);
                } else {
                    CreateMenuSheet({0, 0});            // Ctrl+Alt+D：呼出大橘菜单
                }
            } else if (wp == 2) {                   // Ctrl+Alt+Space：停止/开始走动
                if (g_userStopped) { g_userStopped = false; g_mode = Mode::WALK; }
                else {
                    g_userStopped = true;
                    g_feedMove = false; g_feedTimeout = 0; g_feedPath.clear();
                    g_moveToTaskbar = false;
                    g_mode = Mode::IDLE; g_sitAnim = 0; g_sitTick = 0;
                }
            } else if (wp == 3) {                   // Ctrl+Alt+N 直达便签，省掉菜单那一跳
                // 修正（2026-11-12）：原来绑的是 CreateNotebookSheet（笔记本），而缺口清单 ④
                // 要的是「直达便签」，两回事：便签是桌面贴纸窗口，笔记本是 700×520 的大编辑面板。
                CreateSticky();
            } else if (wp == 4) {                   // Ctrl+Alt+T 直达待办输入
                CreateTodoSheet();
            } else if (wp == 5) {                   // Ctrl+Alt+Q 一句话速记
                CreateQuickNoteSheet();
            }
            return 0;
        case WM_NCHITTEST: return OnHitTest(hwnd, lp);
        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case IDM_TOGGLE_WALK:
                    if (g_userStopped) {
                        g_userStopped = false; g_mode = Mode::WALK;   // 开始走动
                    } else {
                        g_userStopped = true;
                        g_feedMove = false; g_feedTimeout = 0; g_feedPath.clear();   // 取消投喂走向
                        g_moveToTaskbar = false;
                        g_mode = Mode::IDLE; g_sitAnim = 0; g_sitTick = 0;   // 停止走动
                    }
                    break;
                case IDM_HOME: CreateHomeSheet(); break;
                case IDM_CALENDAR: CreateCalendarSheet(); break;
                case IDM_ALARM: CreateAlarmSheet(); break;
                case IDM_NOTEBOOK: CreateNotebookSheet(); break;
                case IDM_STICKY: CreateStickyHistorySheet(); break;
                case IDM_RESOURCE: CreateResourceSheet(); break;
                case IDM_WEATHER: CreateWeatherSheet(); StartWeatherFetch(); break;
                case IDM_TOMATO: CreatePomoSheet(); break;
                case IDM_TODO: CreateTodoSheet(); break;
                case IDM_CLIPBOARD: CreateClipSheet(); break;
                case IDM_AI: if (IsAIEntryEnabled()) AiOpenWithModeMenu(); break;
                case IDM_AFFECTION: ShowAffection(); break;
                case IDM_SUMMARY: ShowTodaySummary(); break;      // 今日小结
                case IDM_EXPORT: ExportBackup(); break;           // 真备份
                case IDM_POCKET: CreatePocketSheet(); break;      // 大橘口袋
                case IDM_OVERVIEW: CreateOverviewSheet(); break;   // 今日总览
                case IDM_BROWSER: CreateBrowserSheetPanel(); break;   // 大橘浏览器
                case IDM_IMPORT: DoImportBackup(); break;          // 导入数据（校验/备份/回滚）
                case IDM_CHECKUPDATE: UpdStartCheck(true); break;   // 在线更新（手动）
                case IDM_GUIDE: GuideShow(); break;                 // 新手引导：再看一次
                        case IDM_FOCUS: CreateFocusSheet(); break;   // 打开三档选择面板，不再循环切换
                case IDM_FEED:
                    PlayMeow(); g_mode = Mode::HAPPY; g_happyT = 75; g_feedT = 75;
                    break;
                case IDM_EXIT: BootMark(L"tray_exit"); QuitDajuFully(); return 0;
            }
            Redraw(hwnd);
            return 0;
        case WM_DESTROY: TrayRemove(); KillTimer(hwnd, TIMER_ID); KillTimer(hwnd, TIMER_TOUCH); KillTimer(hwnd, TIMER_MEM); KillTimer(hwnd, TIMER_FOCUS); KillTimer(hwnd, TIMER_TRAY); DestroyMiniButton(); SavePetPos((int)g_x, (int)g_y); DestroyRemind(); DestroyWeatherBar(); DestroySticky(); SaveClip(); RemoveClipboardFormatListener(hwnd); BrowserFlushAll(); if (g_tempQuit) SetEvent(g_tempQuit); PostQuitMessage(0); return 0;
        case WM_CLOSE: DestroyWindow(hwnd); return 0;
        case WM_CLIPBOARDUPDATE: PollClipboard(); return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------- 入口 ----------
// ---------- 崩溃转储（build18 崩溃取证重构，第三轮） ----------
// 两轮实测的结论，写在这里避免以后再走回头路：
//  1) SetUnhandledExceptionFilter 在 MinGW 静态 CRT 下不会被调用（最小程序验证：
//     同样写法 VEH 写出了探针文件，UEF 一个字节都没有）。所以主钩子必须是 VEH。
//  2) VEH 在异常分发第一时间一定会被调用（实测 hit.txt 里拿到了 code=0xC0000005），
//     但处理器里只要碰到 wsprintfW / _wfopen / LoadLibrary 这类要拿锁的东西，
//     就会卡死在这里，最后什么都没写出来 —— 这正是旧版 .dmp 恒 0 字节的真因。
//  3) 因此落盘线程只用三重保险：纯栈缓冲 + 自写字符串拼接 + CreateFileW/WriteFile。
//     文本日志先写，minidump 后写，保证即使 dbghelp 卡住也已经有栈和相位。
static HANDLE  g_crashDoneEvt = NULL;
static EXCEPTION_POINTERS* g_crashEp = NULL;
static void*   g_crashFrames[32] = {0};
static USHORT  g_crashFrameN = 0;
static LONG    g_inCrash = 0;
static DWORD   g_crashTid = 0;

// ---------- 崩溃上下文只能用的字符串工具（纯栈、无锁、无堆） ----------
static void wch(wchar_t* d, wchar_t c) { while (*d) d++; *d++ = c; *d = 0; }
static void wcat(wchar_t* d, const wchar_t* s) {
    if (!d || !s) return;
    while (*d) d++;
    while (s && *s) *d++ = *s++;
    *d = 0;
}
static void whex(wchar_t* d, unsigned long long v) {
    wcat(d, L"0x");
    wchar_t tmp[20]; int n = 0;
    if (v == 0) tmp[n++] = L'0';
    while (v) { unsigned long long dig = v & 0xFULL; tmp[n++] = (wchar_t)(dig < 10 ? (L'0' + dig) : (L'A' + dig - 10)); v >>= 4; }
    for (int i = n - 1; i >= 0; i--) wch(d, tmp[i]);
}
static void wdec(wchar_t* d, unsigned v) {
    wchar_t tmp[12]; int n = 0;
    if (v == 0) tmp[n++] = L'0';
    while (v) { tmp[n++] = (wchar_t)(L'0' + (v % 10)); v /= 10; }
    for (int i = n - 1; i >= 0; i--) wch(d, tmp[i]);
}
static void wpad2(wchar_t* d, unsigned v) { if (v < 10) wch(d, L'0'); wdec(d, v); }

static size_t wcslen0(const wchar_t* s) { size_t n = 0; while (s && s[n]) n++; return n; }

static void WLine(HANDLE hf, const wchar_t* s) {
    if (hf == NULL || hf == INVALID_HANDLE_VALUE || !s) return;
    size_t n = 0;
    while (s[n] && n < 1020) n++;              // 手写长度，不用 wcslen
    wchar_t buf[1024];
    for (size_t i = 0; i < n; i++) buf[i] = s[i];
    buf[n] = L'\r'; buf[n + 1] = L'\n';
    DWORD wr = 0;
    WriteFile(hf, buf, (DWORD)((n + 2) * sizeof(wchar_t)), &wr, NULL);
}

// 逐行追加落盘：每行独立 打开-写-关闭，即使中途崩掉，已经写下的行一定在磁盘上
static void WLineFile(const wchar_t* path, const wchar_t* s) {
    if (!path || !s || !path[0]) return;
    HANDLE h = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ, NULL,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    size_t n = wcslen0(s);
    wchar_t buf[1024];
    if (n > 1020) n = 1020;
    for (size_t i = 0; i < n; i++) buf[i] = s[i];
    buf[n] = L'\r'; buf[n + 1] = L'\n';
    DWORD wr = 0;
    WriteFile(h, buf, (DWORD)((n + 2) * sizeof(wchar_t)), &wr, NULL);
    CloseHandle(h);
}

// 老位置 crash.log 原来只写 eip 和「减掉自己基址」的 rva。
// 一旦崩在系统 DLL 里（例如 ntdll），减出来就是 0x6940C49E6 这种天文数字，
// 看日志的人根本判断不出是谁的问题。这里按模块表查真实归属：模块名 + 模块内偏移。
static bool CrashModOf(unsigned long long a, std::wstring& modName, unsigned long long& off) {
    HMODULE mods[512]; DWORD need = 0;
    if (!EnumProcessModules(GetCurrentProcess(), mods, (DWORD)sizeof(mods), &need)) return false;
    DWORD n = need / (DWORD)sizeof(HMODULE);
    if (n > 512) n = 512;
    for (DWORD i = 0; i < n; i++) {
        MODULEINFO mi;
        if (!GetModuleInformation(GetCurrentProcess(), mods[i], &mi, (DWORD)sizeof(mi))) continue;
        unsigned long long b = (unsigned long long)(unsigned char*)mi.lpBaseOfDll;
        if (a >= b && a < b + (unsigned long long)mi.SizeOfImage) {
            wchar_t full[MAX_PATH] = {0};
            GetModuleFileNameW(mods[i], full, MAX_PATH);
            modName = full;
            size_t bs = modName.find_last_of(L'\\');
            if (bs != std::wstring::npos) modName = modName.substr(bs + 1);
            off = a - b;
            return true;
        }
    }
    return false;
}

static DWORD WINAPI CrashWriterThread(LPVOID) {
    DWORD code = (g_crashEp && g_crashEp->ExceptionRecord) ? g_crashEp->ExceptionRecord->ExceptionCode : 0;

    // 目录自己算：GetModuleFileNameW 不依赖任何启动阶段写过的东西。
    // 这是本轮实测的结论——依赖 g_crashDir 的那版，writer 起来了却一行没写出来。
    wchar_t dir[MAX_PATH]; dir[0] = 0;
    GetModuleFileNameW(NULL, dir, MAX_PATH - 40);
    size_t dn = wcslen0(dir);
    while (dn > 0 && dir[dn - 1] != L'\\') dn--;
    dir[dn] = 0;
    wcat(dir, L"data\\crash\\");
    CreateDirectoryW(dir, NULL);

    wchar_t exe[MAX_PATH]; exe[0] = 0;
    GetModuleFileNameW(NULL, exe, MAX_PATH);

    SYSTEMTIME st; GetLocalTime(&st);
    unsigned long long base = (unsigned long long)(unsigned char*)GetModuleHandleW(NULL);
    unsigned long long addr = (g_crashEp && g_crashEp->ExceptionRecord)
        ? (unsigned long long)(unsigned char*)g_crashEp->ExceptionRecord->ExceptionAddress : 0;

    wchar_t name[MAX_PATH]; name[0] = 0;
    wcat(name, dir); wcat(name, L"crash_");
    wdec(name, st.wYear); wpad2(name, st.wMonth); wpad2(name, st.wDay);
    wch(name, L'_'); wpad2(name, st.wHour); wpad2(name, st.wMinute); wpad2(name, st.wSecond);
    wcat(name, L"_pid"); wdec(name, (unsigned)GetCurrentProcessId()); wcat(name, L".log");

    wchar_t line[1024];

    line[0] = 0; wcat(line, L"Daju Desktop Pet crash log"); WLineFile(name, line);
    line[0] = 0; wcat(line, L"version="); wcat(line, kAppVerStr); wcat(line, L" ("); wcat(line, kBuildTag); wcat(line, L")"); WLineFile(name, line);

    line[0] = 0;
    wcat(line, L"time="); wdec(line, st.wYear); wch(line, L'-');
    wpad2(line, st.wMonth); wch(line, L'-'); wpad2(line, st.wDay);
    wch(line, L' '); wpad2(line, st.wHour); wch(line, L':');
    wpad2(line, st.wMinute); wch(line, L':'); wpad2(line, st.wSecond);
    WLineFile(name, line);

    line[0] = 0; wcat(line, L"pid="); wdec(line, (unsigned)GetCurrentProcessId());
    wcat(line, L" uptime_ms="); wdec(line, (unsigned)(GetTickCount() - (DWORD)g_procStartTick));
    wcat(line, L" crash_thread="); wdec(line, (unsigned)g_crashTid);
    WLineFile(name, line);

    line[0] = 0; wcat(line, L"exe="); wcat(line, exe); WLineFile(name, line);

    line[0] = 0; wcat(line, L"exception_code="); whex(line, code); WLineFile(name, line);

    line[0] = 0; wcat(line, L"exception_address="); whex(line, addr);
    wcat(line, L"  exe_base="); whex(line, base);
    WLineFile(name, line);

    line[0] = 0; wcat(line, L"exe_rva="); whex(line, (unsigned long long)(addr - base));
    wcat(line, L"  in_exe="); wdec(line, (addr >= base && addr < base + 0x400000) ? 1u : 0u);
    WLineFile(name, line);

    // 崩在系统 DLL 里时 exe_rva 是没有意义的（等于 地址-自己基址，能得出 0x6940C49E6 这种值）。
    // 单独记一份「归属模块 + 模块内偏移」，安全模式的“同点位连崩”才有可比的键。
    std::wstring fmod; unsigned long long foff = 0;
    bool haveFmod = CrashModOf(addr, fmod, foff);
    line[0] = 0; wcat(line, L"fault_mod=");
    wcat(line, haveFmod ? fmod.c_str() : L"?");
    WLineFile(name, line);
    line[0] = 0; wcat(line, L"fault_off="); whex(line, foff);
    WLineFile(name, line);

    if (code == 0xC0000005 && g_crashEp && g_crashEp->ExceptionRecord->NumberParameters >= 2) {
        unsigned long long kind = (unsigned long long)g_crashEp->ExceptionRecord->ExceptionInformation[0];
        unsigned long long bad  = (unsigned long long)g_crashEp->ExceptionRecord->ExceptionInformation[1];
        line[0] = 0; wcat(line, L"access_violation=");
        wcat(line, kind == 0 ? L"read" : (kind == 1 ? L"write" : L"execute"));
        wcat(line, L" fault_address="); whex(line, bad);
        WLineFile(name, line);
    }

    line[0] = 0; wcat(line, L"stack_frames="); wdec(line, (unsigned)g_crashFrameN);
    WLineFile(name, line);

    for (USHORT i = 0; i < g_crashFrameN; i++) {
        unsigned long long a2 = (unsigned long long)(unsigned char*)g_crashFrames[i];
        line[0] = 0; wcat(line, L"  #"); wpad2(line, (unsigned)i);
        wch(line, L' '); whex(line, a2);
        wcat(line, L" rva="); whex(line, (unsigned long long)(a2 - base));
        wcat(line, (a2 >= base && a2 < base + 0x400000) ? L" [Daju]" : L" [sys]");
        WLineFile(name, line);
    }

    WLineFile(name, L"phase_trace_tail:");
    LONG seq = g_phaseSeq;
    LONG from = (seq - 31 < 0) ? 0 : seq - 31;
    for (LONG i = from; i <= seq; i++) {
        LONG ph = g_phaseRing[i & 31];
        if (!ph) continue;
        line[0] = 0; wch(line, L' '); wch(line, L' ');
        wdec(line, (unsigned)i); wch(line, L':');
        wcat(line, PhaseName(ph));
        WLineFile(name, line);
    }

    // 老位置 crash.log 也追加一行，兼容以前的排查习惯；带模块名 + 模块内偏移，系统 DLL 崩溃也能判断归属
    wchar_t legacy[MAX_PATH]; legacy[0] = 0;
    wcat(legacy, dir); wcat(legacy, L"..\\crash.log");
    std::wstring cmod; unsigned long long coff = 0;
    bool haveMod = CrashModOf(addr, cmod, coff);
    line[0] = 0; wch(line, L'['); wdec(line, (unsigned)GetTickCount()); wch(line, L']');
    wcat(line, L" crash code="); whex(line, code);
    wcat(line, L" eip="); whex(line, addr);
    if (haveMod) {
        wcat(line, L" mod="); wcat(line, cmod.c_str());
        wcat(line, L" off="); whex(line, coff);
        if (cmod == L"Daju.exe") wcat(line, L" (本程序)");
    } else {
        wcat(line, L" mod=?");
    }
    WLineFile(legacy, line);

    // minidump 放最后：dbghelp 在崩溃现场可能拿不到锁，卡住也只损失 dump
    if (g_crashEp) {
        wchar_t dmp[MAX_PATH]; dmp[0] = 0;
        wcat(dmp, name);
        size_t n2 = wcslen0(dmp);
        while (n2 > 0 && dmp[n2 - 1] != L'.') n2--;
        if (n2 > 0) { dmp[n2 - 1] = 0; wcat(dmp, L".dmp"); }

        HMODULE dbg = LoadLibraryW(L"dbghelp.dll");
        if (dbg) {
            typedef BOOL (WINAPI* PFN_MDWD)(HANDLE, DWORD, HANDLE, int, void*, void*, void*);
            PFN_MDWD fn = (PFN_MDWD)GetProcAddress(dbg, "MiniDumpWriteDump");
            if (!fn) WLineFile(name, L"minidump=no_proc");
            if (fn) {
                wchar_t tmp[MAX_PATH]; tmp[0] = 0;
                wcat(tmp, dmp); wcat(tmp, L".tmp");
                HANDLE hm = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                                        FILE_ATTRIBUTE_NORMAL, NULL);
                if (hm != INVALID_HANDLE_VALUE) {
                    // Normal | WithUnloadedModules | WithIndirectlyReferencedMemory | WithThreadInfo
                    BOOL ok = fn(GetCurrentProcess(), GetCurrentProcessId(), hm,
                                 (int)(0x00000020 | 0x00001000),
                                 (void*)g_crashEp, NULL, NULL);
                    DWORD derr = GetLastError();
                    CloseHandle(hm);
                    if (ok) {
                        MoveFileExW(tmp, dmp, MOVEFILE_REPLACE_EXISTING);
                        WLineFile(name, L"minidump=ok");
                    } else {
                        DeleteFileW(tmp);
                        line[0] = 0; wcat(line, L"minidump=write_failed err="); wdec(line, (unsigned)derr);
                        WLineFile(name, line);
                    }
                } else {
                    WLineFile(name, L"minidump=create_failed");
                }
            }
            FreeLibrary(dbg);
        } else {
            WLineFile(name, L"minidump=no_dbghelp");
        }
    }

    if (g_crashDoneEvt) SetEvent(g_crashDoneEvt);
    return 0;
}

// VEH 与 UEF 共用核心。allowAll=false 时只处理致命码（VEH），true 记录一切顶层异常（UEF）。
static LONG WINAPI CrashCore(EXCEPTION_POINTERS* ep, bool allowAll, const wchar_t* who) {
    DWORD code = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionCode : 0;
    if (!allowAll) {
        switch (code) {
            case 0xC0000005:   // ACCESS_VIOLATION
            case 0xC0000409:   // STACK_BUFFER_OVERRUN / fastfail
            case 0xC00000FD:   // STACK_OVERFLOW
            case 0xC000001D:   // ILLEGAL_INSTRUCTION
            case 0xC0000374:   // HEAP_CORRUPTION
            case 0x80000003:   // BREAKPOINT
                break;
            default:
                return EXCEPTION_CONTINUE_SEARCH;   // C++/COM 的正常异常一律不拦
        }
    }
    if (InterlockedCompareExchange(&g_inCrash, 1, 0) != 0) return EXCEPTION_CONTINUE_SEARCH;
    g_crashEp = ep;
    g_crashTid = GetCurrentThreadId();
    // 本线程栈只能在崩溃线程上抓；trace 只记地址，模块换算交给 writer
    g_crashFrameN = CaptureStackBackTrace(0, 32, g_crashFrames, NULL);
    if (!g_crashDoneEvt) g_crashDoneEvt = CreateEventW(NULL, TRUE, FALSE, NULL);
    HANDLE th = CreateThread(NULL, 0, CrashWriterThread, NULL, 0, NULL);
    if (th) {
        // 只等文本日志落地（实测 1 秒内完成），然后放手让异常继续向上分发：
        // 进程真正"未处理"退出后，WER 会按 HKCU\...\LocalDumps 里配的 DumpType=2
        // 往同一个 data\crash 目录写系统级 minidump。自己调 dbghelp 在本进程内扫栈
        // 会拿 ERROR_NOACCESS(998)，三次实测都写不出来，所以 dump 交给系统。
        if (g_crashDoneEvt) WaitForSingleObject(g_crashDoneEvt, 4000);
        CloseHandle(th);
    } else {
        CrashWriterThread(NULL);
    }
    return EXCEPTION_CONTINUE_SEARCH;   // 交回后续处理器，WER 还能再抓一份系统 dump
}

static LONG WINAPI DajuVeh(EXCEPTION_POINTERS* p) {
    // 不再写 hit.txt：日志里的 exception_code 本身就出自这一路，探针已完成使命。
    // 目录一律由 writer 线程按 exe 位置自己算，不写死 C:\DesktopPet。
    return CrashCore(p, false, L"veh");
}
static LONG WINAPI DajuUef(EXCEPTION_POINTERS* ep) {
    // MinGW 静态 CRT 下实测根本不会被调用，留着只是给别处 CRT 兜一层，不指望它。
    return CrashCore(ep, true, L"uef");
}

// ============================================================
// 崩点自愈
//  启动时读 data\crash 里最新的一份日志：认出上回崩在哪个位点、崩了多久；
//  若“启动后 5 分钟内就崩”且连崩两次同一位点，本次启动进安全模式（不启外网线程、不做备份）。
// ============================================================
static int CrashGetInt(const wchar_t* name, int def) {
    HKEY k; DWORD v = 0, sz = sizeof(DWORD);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet\\CrashGuard", 0, KEY_READ, &k) != ERROR_SUCCESS) return def;
    if (RegQueryValueExW(k, name, NULL, NULL, (LPBYTE)&v, &sz) != ERROR_SUCCESS) { RegCloseKey(k); return def; }
    RegCloseKey(k);
    return (int)v;
}
static void CrashSetInt(const wchar_t* name, int value) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet\\CrashGuard", 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) != ERROR_SUCCESS) return;
    DWORD v = (DWORD)value;
    RegSetValueExW(k, name, 0, REG_DWORD, (LPBYTE)&v, sizeof(v));
    RegCloseKey(k);
}
static std::wstring CrashGetStr(const wchar_t* name) {
    wchar_t buf[64] = {0}; DWORD sz = sizeof(buf) - 2; HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet\\CrashGuard", 0, KEY_READ, &k) != ERROR_SUCCESS) return L"";
    if (RegQueryValueExW(k, name, NULL, NULL, (LPBYTE)buf, &sz) != ERROR_SUCCESS) { RegCloseKey(k); return L""; }
    RegCloseKey(k);
    return buf;
}
static void CrashSetStr(const wchar_t* name, const std::wstring& s) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet\\CrashGuard", 0, NULL, 0, KEY_WRITE, NULL, &k, NULL) != ERROR_SUCCESS) return;
    RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)s.c_str(), (DWORD)((s.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
}
static void CrashGuardCheck() {
    g_appStartTick = GetTickCount64();
    if (CrashGetInt(L"Manual", 0) == 1) { g_safeMode = true; g_safeManual = true; }   // 手动安全模式：家面板开关写入，优先于崩点判定
    std::wstring dir = DP(L"crash\\");
    // 1) 找最新一份 crash_*.log
    WIN32_FIND_DATAW fd; FILETIME bt; ZeroMemory(&bt, sizeof(bt));
    std::wstring bestName;
    HANDLE hf = FindFirstFileW((dir + L"crash_*.log").c_str(), &fd);
    if (hf == INVALID_HANDLE_VALUE) { CrashSetInt(L"Hits", 0); return; }
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (CompareFileTime(&fd.ftLastWriteTime, &bt) > 0) { bt = fd.ftLastWriteTime; bestName = fd.cFileName; }
    } while (FindNextFileW(hf, &fd));
    FindClose(hf);
    if (bestName.empty()) { CrashSetInt(L"Hits", 0); return; }
    // 2) 读文本（UTF-16LE）
    HANDLE f = CreateFileW((dir + bestName).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    char buf[8192]; ZeroMemory(buf, sizeof(buf));
    DWORD got = 0;
    ReadFile(f, buf, sizeof(buf) - 2, &got, NULL);
    CloseHandle(f);
    std::wstring text((const wchar_t*)buf, got / 2);
    auto field = [&](const wchar_t* key) -> std::wstring {
        size_t p = text.find(key);
        if (p == std::wstring::npos) return L"";
        p += wcslen(key);
        size_t q = p;
        while (q < text.size() && text[q] != L'\r' && text[q] != L'\n') q++;
        return text.substr(p, q - p);
    };
    std::wstring up   = field(L"uptime_ms=");
    std::wstring rva  = field(L"exe_rva=");
    std::wstring code = field(L"exception_code=");
    std::wstring tmS  = field(L"time=");
    // 有归属模块就用「模块:偏移」当点位键，否则退回 exe_rva。
    // 崩在 ntdll 时 exe_rva 是「地址-自己基址」的假值，拿它当键会把两个不同点位误判成同一处。
    std::wstring fmod = field(L"fault_mod=");
    std::wstring foff = field(L"fault_off=");
    std::wstring pointKey = rva;
    std::wstring pointShow = rva;
    if (!fmod.empty() && foff.empty() == false) {
        pointKey = fmod + L"+" + foff;
        pointShow = fmod + L"+" + foff;
    } else if (!fmod.empty()) {
        pointKey = fmod;
        pointShow = fmod;
    }
    long long upms = 0;
    for (size_t i = 0; i < up.size(); i++) {
        wchar_t c = up[i];
        if (c >= L'0' && c <= L'9') upms = upms * 10 + (c - L'0');
        else if (upms > 0) break;
    }
    std::wstring tmShort = (tmS.size() >= 16) ? tmS.substr(5, 11) : tmS;
    // 3) 判“短命崩溃”：跑不到 5 分钟就崩，且同码同位点连续两次 → 安全模式
    std::wstring lastLog = CrashGetStr(L"LastLog");   // 上次启动已经处理过的日志文件名
    // 这份日志如果是「已经处理过的旧日志」，就不要再弹恢复气泡。
    // 原来只要目录里有一份 crash 日志，每次启动都播一次「上次崩在 …」，看起来像每编译一次就崩一次。
    bool freshLog = (lastLog != bestName);
    if (upms > 0 && upms < 300000) {
        if (lastLog == bestName) {
            // 同一份旧日志：已经处理过一次，不再重复累加（否则清空 Hits 后每启动一次就 +1，凭空凑出"连崩两次"）
            g_crashHits = CrashGetInt(L"Hits", 0);
        } else {
            bool same = (pointKey == CrashGetStr(L"LastRva")) && (code == CrashGetStr(L"LastCode")) && !pointKey.empty();
            int hits = (same ? CrashGetInt(L"Hits", 0) : 0) + 1;
            CrashSetStr(L"LastRva", pointKey);
            CrashSetStr(L"LastCode", code);
            CrashSetInt(L"Hits", hits);
            CrashSetStr(L"LastLog", bestName);
            g_crashHits = hits;
            if (hits >= 2) g_safeMode = true;
        }
    } else {
        CrashSetInt(L"Hits", 0);      // 上一轮活过了 5 分钟，清零，不升级为安全模式
        CrashSetStr(L"LastLog", bestName);
        g_crashHits = 0;
    }
    // 4) 组启动气泡文案（原来这里算了个 wb 却从没用上，崩溃恢复气泡里一直没有位点信息）
    //    只有「这次真正是新崩出来的日志」才播，旧日志安静躺平
    if (g_safeMode)
        g_crashRecall = g_safeManual ? L"已进入安全模式（你手动开的）" : L"同一点连崩 2 次，已进安全模式";
    else if (!tmS.empty() && freshLog)
        g_crashRecall = L"上次崩在 " + tmShort + L"（" + pointShow + L"），已恢复";
}
// ============================================================
// 崩溃守护：一个只 WaitForSingleObject 的伴生进程。父进程被异常终止（退出码是异常码）时
// 拉起一次；正常退出（0，含用户点退出）不动。连续崩到 3 层就停手，免得无限重启。
// 进程被任务管理器结束一般拿到 code 1，不属于崩溃码，不会自动复活。
// ============================================================
static int DajuGuardMain(DWORD pid, int depth) {
    HANDLE hp = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_INFORMATION, FALSE, pid);
    if (!hp) return 0;
    WaitForSingleObject(hp, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(hp, &code);
    CloseHandle(hp);
    if (code == 0) return 0;
    switch (code) {
        case 0xC0000005: case 0xC0000409: case 0xC00000FD:
        case 0xC000001D: case 0xC0000374: case 0xC0000006:
            break;
        default:
            return 0;
    }
    if (depth >= 3) {
        LogEvent(L"guard: 连续崩溃已达上限，不再自动拉起");
        // 停手这件事必须让用户知道。原来只写 event.log，用户侧看到的现象是「大橘突然消失、
        // 再也不回来」，以为是坏了。留个一行标记，下次手动启动时由主进程说一句。
        SYSTEMTIME st = {0}; GetLocalTime(&st);
        wchar_t ts[64] = {0};
        swprintf(ts, 64, L"%04u-%02u-%02u %02u:%02u:%02u",
                 st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        WriteAnsiFile(DP(L"update\\guard_stop.txt"), std::wstring(ts) + L"\r\n");
        return 0;
    }
    wchar_t exe[MAX_PATH] = {0};
    if (!GetModuleFileNameW(NULL, exe, MAX_PATH)) return 0;
    std::wstring cmd = L"\"" + std::wstring(exe) + L"\" --iguard " + std::to_wstring(depth + 1);
    STARTUPINFOW si = {0};
    si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi = {0};
    if (CreateProcessW(exe, const_cast<LPWSTR>(cmd.c_str()), NULL, NULL, FALSE,
                       CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        LogEvent(L"guard: 检测到异常退出，已重新拉起大橘");
    }
    return 0;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nShow) {
    // 守护分支最先处理：不建窗口、不加载素材，只等父进程
    std::wstring cmdAll = GetCommandLineW();
    size_t gp = cmdAll.find(L"--guard ");
    if (gp != std::wstring::npos) {
        DWORD pid = 0; int dep = 1;
        swscanf(cmdAll.c_str() + gp, L"--guard %lu %d", &pid, &dep);
        InitBasePath();
        return DajuGuardMain(pid, dep);
    }
    int guardDepth = 1;                                        // 由守护拉起时带下来的层数
    size_t ig = cmdAll.find(L"--iguard ");
    if (ig != std::wstring::npos) swscanf(cmdAll.c_str() + ig, L"--iguard %d", &guardDepth);
    // 系统通知左侧一直是默认「i」图标。实测这条通道上 NIIF_USER + hBalloonIcon
    // 会被 Shell_NotifyIconW 拒收（返回 FALSE，只能退回 NIIF_NONE），所以换成给进程一个
    // AppUserModelID —— Win10/11 把气球转 toast 时按 AUMID 取发送方图标，未注册才画 i。
    // 动态取地址，取不到就算了，不影响其它功能。
    {
        HMODULE sh = LoadLibraryW(L"shell32.dll");
        if (sh) {
            typedef HRESULT (WINAPI *PFnSetAumid)(LPCWSTR);
            PFnSetAumid f = (PFnSetAumid)GetProcAddress(sh, "SetCurrentProcessExplicitAppUserModelID");
            if (f) f(L"Daju.DesktopPet.v8");
        }
    }
    // 声明 DPI 感知：优先 PER_MONITOR_AWARE_V2，失败则退回 system-aware（SetProcessDPIAware）。
    // 必须保证进程进入 DPI 感知状态，否则系统会按缩放比转换鼠标消息坐标（lParam 变逻辑值），
    // 与分层窗口用逻辑坐标绘制的按钮区域错位，导致点“番茄钟”实际命中“退出”。
    HMODULE ud = GetModuleHandleW(L"user32.dll");
    if (ud) {
        FARPROC setDpi = GetProcAddress(ud, "SetProcessDpiAwarenessContext");
        BOOL dpiOk = FALSE;
        if (setDpi) dpiOk = ((BOOL(WINAPI*)(void*))setDpi)((void*)-4);   // PerMonitorV2
        if (!dpiOk) {
            FARPROC setA = GetProcAddress(ud, "SetProcessDPIAware");
            if (setA) ((BOOL(WINAPI*)())setA)();
        }
    }
    g_hInst = hInst;
    g_procStartTick = GetTickCount();                          // 崩溃日志用进程存活时长判定连崩
    // 堆一旦被踩坏（无效块、二次释放）立即就地终止，而不是让损坏的元数据
    // 潜伏几十分钟后再崩进 ntdll 的锁等待里。崩点前移到真正的破坏点，才可能定位。
    HeapSetInformation(NULL, HeapEnableTerminationOnCorruption, NULL, 0);
    InitBasePath();                                            // 先定数据目录，后面一切读文件都靠它
    BootMark(L"base_path");                                    // 启动性能取样点
    BootMark(kBuildTag);                                       // 版本只在日志里现形（界面上不显示 Build 号）
    TracePhase(PH_BOOT);
    PruneCrashDumps();                                         // 崩溃转储只留最近 5 份
    CrashGuardCheck();                                         // 崩点自愈（读上回崩溃日志）
    if (!g_safeMode) DailyBackup();                             // 每日首启快照 data，留 3 份
    g_focusMode = GetFocusModeReg();                           // 专注模式档位（0 自动 / 1 常开 / 2 常关）
    // 双重钩子。VEH 在异常分发第一时间必定被调用（哪怕异常会被 SEH 吃掉），
    // 但只处理致命码；UEF 兜住一切走到顶层的未处理异常。g_inCrash 保证一次崩溃只落一次盘。
    AddVectoredExceptionHandler(1, DajuVeh);
    SetUnhandledExceptionFilter(DajuUef);
    g_crashDoneEvt = CreateEventW(NULL, TRUE, FALSE, NULL);
    // COM：UI 线程走 STA。WebView2 的环境/控制器必须在 STA 线程创建，主线程若是 MTA，
    // EnsureEnvironment 再 CoInitializeEx(STA) 会返回 RPC_E_CHANGED_MODE(0x80010106)，内核起不来。
    // WMI 温度采样不占 UI 线程：独立温度线程 TempThreadProc 自带 MTA 套间（见 985 行）。
    HRESULT hrCo = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    bool coOwner = (hrCo == S_OK || hrCo == S_FALSE);
    // 起一条独立的温度采样线程（自带 MTA 套间），UI 线程永不再碰 WMI
    g_tempQuit = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (g_tempQuit) {
        g_tempThread = CreateThread(NULL, 0, TempThreadProc, NULL, 0, NULL);
        if (g_tempThread) SetThreadPriority(g_tempThread, THREAD_PRIORITY_BELOW_NORMAL);
    }
    g_autoMeow = IsAutoMeow();                                 // 读取自动猫叫开关（默认开）
    // 人声播报设置（默认开、音调偏高、语速标准）
    g_ttsOn    = RegGetStrInt(L"TtsOn", 1) != 0;
    g_ttsPitch = RegGetStrInt(L"TtsPitch", 4);
    g_ttsRate  = RegGetStrInt(L"TtsRate", 0);
    if (g_ttsPitch < -10) g_ttsPitch = -10; if (g_ttsPitch > 10) g_ttsPitch = 10;
    if (g_ttsRate  < -10) g_ttsRate  = -10; if (g_ttsRate  > 10) g_ttsRate  = 10;
    MailLoad();                                                // 读邮箱账号（授权码走 DPAPI 解密）
    g_bubbleScale = GetBubbleScaleReg();                       // 读取气泡停留倍率（默认标准）
    // 音量改成 4 档（0 静音 / 1 小 / 2 中 / 3 大），喵叫 + 呼噜 + 播报统一走这一档
    // 注意：这里还在素材加载之前，只读档位，缩放副本等音效加载完再建（见 LoadPurr 之后那段）
    g_volLevel = GetVolLevelReg();
    g_meowVol  = VolPercent(g_volLevel);
    g_silent   = (g_volLevel == 0);
    g_memWarnOn = IsMemWarnOn();                               // 读取内存告警气泡开关
    AppendMemLogIfMissing();                                   // 资源曲线基线行（验证通道通路）
    g_quietOn = IsQuietOn();                                   // 夜间免打扰
    g_hotKeyOn = IsHotKey();                                   // 读取全局热键开关（默认开）
    g_autoMeowT = 300 + (rand() % 300);                        // 启动后约 9~18 秒才开始第一次自动喵叫
    // g_silent 已在上面随音量档一起置好，这里不再单独读静音键
    g_sitRemind = IsSitRemind();                               // 读取久坐提醒（默认关）
    g_waterRemind = IsWaterRemind();                           // 读取喝水提醒（默认开）
    // 解析 --feed "路径" 投喂参数
    std::wstring feedPath;
    std::wstring argline = GetCommandLineW();
    size_t ff = argline.find(L"--feed");
    if (ff != std::wstring::npos) {
        size_t q1 = argline.find(L'"', ff);
        size_t q2 = argline.find(L'"', q1 + 1);
        if (q1 != std::wstring::npos && q2 != std::wstring::npos) feedPath = argline.substr(q1 + 1, q2 - q1 - 1);
    }
    // --menu：桌面"大橘菜单"快捷方式，直接弹出右键菜单面板（不用点到大橘本体）
    bool wantMenu = (argline.find(L"--menu") != std::wstring::npos);
    bool wantClip = (argline.find(L"--clip") != std::wstring::npos);   // 直接打开剪贴板历史
    bool wantSummary = (argline.find(L"--summary") != std::wstring::npos);   // 直接生成今日小结
    bool wantPocket = (argline.find(L"--pocket") != std::wstring::npos);     // 直接打开大橘口袋
    bool wantExport = (argline.find(L"--export") != std::wstring::npos);     // 直接导出真备份
    bool wantOverview = (argline.find(L"--overview") != std::wstring::npos); // 今日总览（并 dump 一份文本便于自检）
    bool wantBrowse = (argline.find(L"--browse") != std::wstring::npos);     // 直接开大橘浏览器（桌面快捷方式）
    bool wantUpdTest = (argline.find(L"--upd-test") != std::wstring::npos);  // 在线更新自检：写 upd_test.txt 后退出
    bool wantUpdDl   = (argline.find(L"--upd-dl-test") != std::wstring::npos); // 下载+校验自检：写 upd_dl_test.txt 后退出
    bool wantUpdApply = (argline.find(L"--upd-apply-test") != std::wstring::npos); // 替换+重启自检：拿本体副本当新版走一遍 bat
    bool wantHomeTest = (argline.find(L"--home-test") != std::wstring::npos);   // 大面板自检：开面板停留 9 秒后退出，供截图核对
    g_selfHomeTest = wantHomeTest;
    g_selfUpdUi = (argline.find(L"--upd-ui") != std::wstring::npos);   // 配合 --home-test：自动走一遍检查更新
    g_selfLeakTest = (argline.find(L"--leak-test") != std::wstring::npos);  // 反复开关大面板，采资源曲线
    // --import "包路径" 直接导入（跳过选文件对话框，命令行/自检用）
    std::wstring importPath;
    size_t ip = argline.find(L"--import");
    if (ip != std::wstring::npos) {
        size_t p2 = ip + 8;
        while (p2 < argline.size() && argline[p2] == L' ') p2++;
        if (p2 < argline.size() && argline[p2] == L'"') {          // 带引号：取到下一个引号
            size_t q2 = argline.find(L'"', p2 + 1);
            if (q2 != std::wstring::npos) importPath = argline.substr(p2 + 1, q2 - p2 - 1);
        } else {                                                   // 不带引号：取到下一个空格
            size_t e2 = argline.find(L' ', p2);
            if (e2 == std::wstring::npos) e2 = argline.size();
            if (e2 > p2) importPath = argline.substr(p2, e2 - p2);
        }
    }
    // --skin-import "包路径" 静默导入皮肤包（不弹框，命令行/自检用）
    std::wstring skinImportPath;
    size_t sp = argline.find(L"--skin-import");
    if (sp != std::wstring::npos) {
        size_t p3 = sp + 13;
        while (p3 < argline.size() && argline[p3] == L' ') p3++;
        if (p3 < argline.size() && argline[p3] == L'"') {
            size_t q3 = argline.find(L'"', p3 + 1);
            if (q3 != std::wstring::npos) skinImportPath = argline.substr(p3 + 1, q3 - p3 - 1);
        } else {
            size_t e3 = argline.find(L' ', p3);
            if (e3 == std::wstring::npos) e3 = argline.size();
            if (e3 > p3) skinImportPath = argline.substr(p3, e3 - p3);
        }
    }
    // --crash-test：崩溃埋点自检开关（只对带此参数的启动生效，正常使用绝不触发）
    bool crashTest = (argline.find(L"--crash-test") != std::wstring::npos);
    // --scene N：启动即切到指定情景模式（0 标准 1 深度浏览 2 GitHub 3 代码 4 夜间 5 极简）
    {
        size_t scp = argline.find(L"--scene ");
        if (scp != std::wstring::npos) {
            int v = -1;
            swscanf(argline.c_str() + scp, L"--scene %d", &v);
            if (v >= 0 && v <= 6) g_bootScene = v;
        }
    }
    g_bootFeedPath = feedPath;                 // 交给消息循环起来之后的延期段
    g_bootCrashTest = crashTest;
    g_bootGuide = !GuideDoneRead() && !crashTest && !wantUpdTest && !wantUpdDl && !wantUpdApply
                  && !wantHomeTest && !g_selfLeakTest && importPath.empty() && skinImportPath.empty() && !wantMenu && !wantClip
                  && !wantSummary && !wantPocket && !wantOverview && !wantBrowse;
    g_bootBrowse = wantBrowse;                 // --browse 首次启动也开浏览器面板
    // 单实例互斥：全局命名互斥，已有实例则把本次请求转交给它并退出，
    // 保证桌面永远只有一只大橘，番茄钟/投喂等状态天然一致
    HANDLE hSingleton = CreateMutexW(NULL, TRUE, L"Global\\DajuDesktopPet_Singleton");
    bool already = (hSingleton != NULL && GetLastError() == ERROR_ALREADY_EXISTS);
    if (hSingleton == NULL) {   // 无全局权限（极端情况）回退到本会话互斥
        hSingleton = CreateMutexW(NULL, TRUE, L"Local\\DajuDesktopPet_Singleton");
        already = (hSingleton != NULL && GetLastError() == ERROR_ALREADY_EXISTS);
    }
    if (already) {
        // 自检入口没法转交给已运行的大橘（它不会替我们写 upd_test.txt 之类的文件），
        // 于是只能安静退出，结果「自检跑了但结果文件没变」，看着像功能坏了（实测踩过）。
        // 现在明确写一条 skip 说明，而不是留个空文件让人猜。
        if (wantUpdTest || wantUpdDl || wantUpdApply || wantHomeTest || g_selfLeakTest) {
            WriteUtf8File(DP(L"upd_test.txt"), L"skip=另一个大橘正在运行，自检没执行；先退出大橘（托盘右键退出）再跑一次\r\n");
            LogEvent(L"selftest: 另一个大橘在运行，自检跳过（不是失败）");
            if (hSingleton) CloseHandle(hSingleton);
            return 0;
        }
        HWND ex = FindWindowW(L"DajuDesktopPetWnd", NULL);
        if (ex) {
            if (wantMenu) {
                PostMessageW(ex, WM_APP_MENU, 0, 0);   // 让运行中的大橘弹出右键菜单
            } else if (wantClip) {
                PostMessageW(ex, WM_APP_CLIP, 0, 0);   // 让运行中的大橘弹出剪贴板历史
            } else if (wantSummary) {
                PostMessageW(ex, WM_APP_SUMMARY, 0, 0);
            } else if (wantPocket) {
                PostMessageW(ex, WM_APP_POCKET, 0, 0);
            } else if (wantOverview) {
                PostMessageW(ex, WM_APP_OVERVIEW, 0, 0);
            } else if (wantBrowse) {
                PostMessageW(ex, WM_APP_BROWSE, 0, 0);     // --browse 让运行中的大橘开浏览器
            } else if (!importPath.empty()) {
                std::wstring p = importPath;
                COPYDATASTRUCT cds; cds.dwData = 2; cds.cbData = (int)((p.size() + 1) * 2); cds.lpData = (void*)p.c_str();
                SendMessageTimeoutW(ex, WM_COPYDATA, 0, (LPARAM)&cds, SMTO_ABORTIFHUNG, 5000, NULL);
            } else if (!feedPath.empty()) {
                std::wstring p = feedPath;
                COPYDATASTRUCT cds; cds.dwData = 1; cds.cbData = (int)((p.size() + 1) * 2); cds.lpData = (void*)p.c_str();
                SendMessageTimeoutW(ex, WM_COPYDATA, 0, (LPARAM)&cds, SMTO_ABORTIFHUNG, 3000, NULL);
            } else {
                ShowWindow(ex, SW_SHOW);
                SetForegroundWindow(ex);
            }
        }
        if (hSingleton) CloseHandle(hSingleton);
        return 0;
    }
    // 本实例即唯一实例：互斥句柄保持到进程结束（进程退出时系统自动释放）
    srand((unsigned)time(NULL));
    // 起伴生守护进程（自检模式不起，免得自检崩溃被自动拉起搅乱结果）
    if (!wantUpdTest && !wantUpdDl && !wantUpdApply && !crashTest && !wantHomeTest) {
        wchar_t exe[MAX_PATH] = {0};
        if (GetModuleFileNameW(NULL, exe, MAX_PATH)) {
            std::wstring cmd = L"\"" + std::wstring(exe) + L"\" --guard " +
                               std::to_wstring(GetCurrentProcessId()) + L" " + std::to_wstring(guardDepth);
            STARTUPINFOW si = {0};
            si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
            PROCESS_INFORMATION pi = {0};
            if (CreateProcessW(exe, const_cast<LPWSTR>(cmd.c_str()), NULL, NULL, FALSE,
                               CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
                CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
            }
        }
    }
    GdiplusStartupInput gsi;
    if (GdiplusStartup(&g_gdiplusToken, &gsi, NULL) != Ok) return 1;
    if (!LoadAllAssets()) { MessageBoxW(NULL, L"素材加载失败，请重新安装。", L"大橘", MB_OK|MB_ICONERROR); GdiplusShutdown(g_gdiplusToken); return 1; }
    LoadMeow();
    LoadPurr();           // 抚摸反应呼噜音效
    // 音量档必须在音效加载之后应用，否则缩放副本拿到的是空指针（等于没调音量）
    g_volLevel = GetVolLevelReg();
    g_meowVol  = VolPercent(g_volLevel);
    g_silent   = (g_volLevel == 0);
    BuildMeowVolume();
    BuildPurrVolume();
    {   // 恢复上次选的皮肤；皮肤目录不存在/缺帧时静默回落到内建，不弹框打断启动
        std::wstring sk = SkinGetSaved();
        if (!sk.empty()) {
            std::wstring err;
            if (ApplySkin(sk, err)) BootMark(L"skin_loaded");
            else { std::wstring lg = L"皮肤加载失败，回落到内建："; lg += err; LogEvent(lg); ApplySkin(L"", err); }
        } else g_skinName.clear();
    }
    g_affSeen = AffUnlockCount();   // 启动时把已达成的档位记为"已见"，不补发历史提示
    LoadPomoCfg();        // 先读番茄钟配置（档位/累计），LoadTomatoState 要靠档位反推起点
    LoadSummaryStat();    // 今日小结的喝水/久坐次数（跨天自动清零）
    LoadTomatoState();   // 恢复上次未结束的番茄钟
    LoadAlarmState();    // 恢复上次保存的闹钟设置
    BootMark(L"assets_loaded");                                // 素材解码耗时

    WNDCLASSEXW wc = { sizeof(WNDCLASSEXW) };
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCE(IDI_APPICON));
    wc.hIconSm = LoadIconW(hInst, MAKEINTRESOURCE(IDI_APPICON));
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = L"DajuDesktopPetWnd";
    if (!RegisterClassExW(&wc)) { GdiplusShutdown(g_gdiplusToken); return 1; }

    WNDCLASSEXW sh = { sizeof(WNDCLASSEXW) };
    sh.lpfnWndProc = SheetWndProc;
    sh.style = CS_DBLCLKS;
    sh.hInstance = hInst;
    sh.hIcon = LoadIconW(hInst, MAKEINTRESOURCE(IDI_HOUSEICON));
    sh.hIconSm = LoadIconW(hInst, MAKEINTRESOURCE(IDI_HOUSEICON));
    sh.hCursor = LoadCursor(NULL, IDC_ARROW);
    sh.hbrBackground = CreateSolidBrush(RGB(1, 1, 1));   // 非纯黑背景，供 DWM 亚克力识别
    sh.lpszClassName = L"DajuSheetWnd";
    RegisterClassExW(&sh);

    WNDCLASSEXW wb = { sizeof(WNDCLASSEXW) };
    wb.lpfnWndProc = WeatherBarProc;
    wb.hInstance = hInst;
    wb.hCursor = LoadCursor(NULL, IDC_ARROW);
    wb.lpszClassName = L"DajuWeatherBarWnd";
    RegisterClassExW(&wb);

    WNDCLASSEXW sc = { sizeof(WNDCLASSEXW) };
    sc.lpfnWndProc = StickyProc;
    sc.hInstance = hInst;
    sc.hCursor = LoadCursor(NULL, IDC_ARROW);
    sc.lpszClassName = L"DajuStickyWnd";
    RegisterClassExW(&sc);

    RECT wa;
    SystemParametersInfo(SPI_GETWORKAREA, 0, &wa, 0);
    // 位置记忆：优先恢复到上次位置（正数即恢复，越界则钳制），否则右下角默认位置
    int px = -1, py = -1;
    LoadPetPos(px, py);
    int szInit = (int)g_curSize;
    if (px >= 0 && py >= 0) {
        g_x = (double)px; g_y = (double)py;
        if (g_x > wa.right - 40)  g_x = (double)(wa.right - 40);      // 保持大橘可见
        if (g_y > wa.bottom - 40) g_y = (double)(wa.bottom - 40);
        if (g_x < wa.left - szInit + 40) g_x = (double)(wa.left - szInit + 40);
        if (g_y < wa.top - szInit + 40)  g_y = (double)(wa.top - szInit + 40);
    } else {
        g_x = (double)(wa.right - g_curSize - 20);
        g_y = (double)(wa.bottom - g_curSize - 8);
    }

    DWORD ex = WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW;
    HWND hwnd = CreateWindowExW(ex, L"DajuDesktopPetWnd", L"大橘桌面宠物",
                                WS_POPUP, (int)g_x, (int)g_y, g_curSize, g_curSize,
                                NULL, NULL, hInst, NULL);
    if (!hwnd) { GdiplusShutdown(g_gdiplusToken); return 1; }
    g_hwnd = hwnd;
    Redraw(hwnd);
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);
    AddClipboardFormatListener(hwnd);
    g_wmTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    TrayAdd(hwnd);                     // 托盘常驻图标：右键弹大橘菜单，退出即彻底停止
    BootMark(L"window+tray");                                  // 窗口可见、托盘已注册
    if (g_hotKeyOn) RegisterDajuHotkeys(hwnd);   // 全局热键：D 菜单 / Space 停走 / N 便签 / T 待办
    LoadClip();
    RegisterShellMenu();
    // 记录用户最近一次右键位置用于投喂定位：只挂"弹出菜单出现"的 WinEvent，不挂全局鼠标钩子
    g_menuEvtHook = SetWinEventHook(EVENT_SYSTEM_MENUPOPUPSTART, EVENT_SYSTEM_MENUPOPUPSTART,
                                    NULL, MenuPopupEvtProc, 0, 0, WINEVENT_OUTOFCONTEXT);
    WTSRegisterSessionNotification(hwnd, NOTIFY_FOR_THIS_SESSION);   // 锁屏/解锁通知（失败不致命）
    g_homeMax = IsHomeMaxOn();         // 沿用上次“大橘的家”是大面板还是小菜单
    BootMark(L"hotkey+hook ready");
    // 从这里往下原本全是同步启动项（NPU 枚举、天气小条、便签、待办、问候气泡），
    // 全跑在「窗口已显示、托盘已注册、但消息循环还没起来」的空档里，
    // 于是这段时间点托盘/按热键完全没响应。现在一律延后到消息循环起来后按消息处理。
    if (wantMenu) CreateMenuSheet({0, 0});   // "大橘菜单"快捷方式：启动后直接弹出右键菜单
    if (wantClip) CreateClipSheet();
    if (wantPocket) CreatePocketSheet();     // --pocket 直接打开口袋
    if (wantOverview) {                      // --overview 打开今日总览，并 dump 一份文本自检
        LoadTodo(); LoadAnniv();
        WriteUtf8File(DP(L"overview.txt"), BuildOverviewText());
        CreateOverviewSheet();
    }
    if (!importPath.empty()) ImportCore(importPath, false);   // --import 直接导入指定包
    if (!skinImportPath.empty()) ImportSkinPackFile(NULL, skinImportPath, true);   // 静默导入皮肤包
    if (wantExport) ExportBackup();                           // --export 命令行直接导出（原来只解析不执行）
    if (argline.find(L"--alarm-off") != std::wstring::npos) AlarmDisable();   // 自检入口：命令行停用闹钟
    // 待办是延后加载的（WM_APP_BOOTDEFER 里才 LoadTodo），这里先补读一次，否则待办统计会算成 0/0
    if (wantSummary) { LoadTodo(); ShowTodaySummary(); }   // --summary 直接生成今日小结
    BootMark(L"pump_start");
    // 延后段从这里排进队列——消息循环一开始就处理它，托盘消息自然排在后面
    PostMessageW(hwnd, WM_APP_BOOTDEFER, 0, 0);
    if (wantUpdTest || wantUpdDl || wantUpdApply) g_updTestMode = 1;
    if (wantUpdApply) {   // 用本体副本冒充“下载完成的新版”，跑一遍替换脚本
        std::wstring dir = DP(L"update\\");
        CreateDirectoryW(dir.c_str(), NULL);
        std::wstring neu = dir + L"Daju_new.exe";
        if (argline.find(L"--upd-apply-test-nonew") == std::wstring::npos) {   // nonew：故意不放新包，测回滚
            CopyFileW(SelfExe().c_str(), neu.c_str(), FALSE);
            LogEvent(L"update: 自检，用本体副本模拟新版本");
        } else {
            DeleteFileW(neu.c_str());
            LogEvent(L"update: 自检回滚路径（不放新包）");
        }
        HANDLE th = CreateThread(NULL, 0, [](LPVOID) -> DWORD { Sleep(2000); UpdApplyAndRestart(); return 0; }, NULL, 0, NULL);
        if (th) CloseHandle(th);
    }
    {   // 在线更新：启动 40 秒后自动查一次（只打气泡，不弹窗；手动点才问是否下载）
        HANDLE th = CreateThread(NULL, 0, UpdAutoProc, NULL, 0, NULL);
        if (th) CloseHandle(th);
    }
    if (wantUpdDl) {
        HANDLE th = CreateThread(NULL, 0, UpdDlTestProc, NULL, 0, NULL);
        if (th) CloseHandle(th);
    }
    if (wantUpdTest) {   // 自检：立刻跑一次取元数据，写文件后退出
        HANDLE th = CreateThread(NULL, 0, UpdTestProc, NULL, 0, NULL);
        if (th) CloseHandle(th);
    }

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    TrayRemove();
    if (g_menuEvtHook) { UnhookWinEvent(g_menuEvtHook); g_menuEvtHook = NULL; }   // 与 SetWinEventHook 配对，别留悬空钩子
    if (g_uiFont) DeleteObject(g_uiFont);
    if (g_meow) delete[] g_meow;
    if (coOwner) CoUninitialize();          // 与成功的 CoInitializeEx 配对
    if (g_crashDoneEvt) CloseHandle(g_crashDoneEvt);
    // 修复：退出期在 ntdll 收尾链里稳定崩（0xC0000005 write 0x24，两次同址，
    // 栈为 mainCRTStartup -> exit -> ntdll）。数据（位置/便签/剪贴板/番茄）在前面都已落盘，
    // 这里直接终止进程，跳过 CRT 全局析构与 DLL 卸载链，退出干净且不再产生假崩溃记录。
    GdiplusShutdown(g_gdiplusToken);
    TerminateProcess(GetCurrentProcess(), 0);
    return (int)msg.wParam;
}





