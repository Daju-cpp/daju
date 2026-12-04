// ============================================================================
//  大橘浏览器 · 对外接口（面板模块）
//  ---------------------------------------------------------------------------
//  说明：浏览器不是独立程序，也不是独立窗口。
//  本体（main.cpp）在自己的面板窗口里画好标题栏 / 圆角 / 阴影 / 关闭按钮，
//  然后把「留给网页的那块矩形」交给本模块。本模块只做三件事：
//     1. 在该矩形上创建一个普通子窗口当 WebView2 宿主（分层父窗口下也能正常渲染）
//     2. 懒加载 CoreWebView2Environment，异步初始化，绝不阻塞 UI 线程
//     3. 负责导航 / 内网地址识别 / 错误页 / 首页
//
//  本体用法：
//     HWND host = CreateBrowserSheet(panelHwnd, contentRect);   // 面板弹出时
//     DestroyBrowserSheet();                                    // 面板关闭时
//     BrowserNavigate(L"192.168.1.1");                          // 需要时（可选）
//
//  版本串由本体统一管理，这里只返回模块自己的标识。
// ============================================================================
#pragma once
#include <windows.h>

// 在 parent 的内容矩形 contentRect（相对 parent 客户区）上创建浏览器宿主窗口。
// 返回宿主子窗口句柄；失败返回 nullptr。重复调用会先销毁旧的。
HWND CreateBrowserSheet(HWND parent, RECT contentRect);

// 销毁浏览器面板：立即释放 Controller / WebView，不做缓存。
void DestroyBrowserSheet();

// 面板是否存在（宿主窗口还活着）
bool BrowserSheetAlive();

// 父窗缩放 / 最大化后，按新的内容矩形重排宿主子窗口
void BrowserLayout(RECT contentRect);

// 让浏览器导航到指定地址（支持内网形态；空串 = 回首页）—— 外壳地址栏：只当网址，不兜底搜索
bool BrowserNavigate(const wchar_t* url);

// 按当前所选引擎搜索关键词（首页内搜索框专用，不走网址/内网判断）
bool BrowserSearch(const wchar_t* query);

// 网址框（左半）专用：只按网址处理，不像网址时返回 false，外壳据此提示“这里只填网址”，
// 绝不静默变成搜索（搜索请走右侧搜索框 BrowserSearchKeyword）
bool BrowserGotoUrlOnly(const wchar_t* input);

// 搜索框（右半）专用：始终按关键词走“设置里的默认搜索引擎”，不当网址解释
bool BrowserSearchKeyword(const wchar_t* kw);

// 打开内置设置页（引擎 / 外观 / 快捷方式 / 清空）
void BrowserOpenSettings();

// 打开内置视图占位页：favorites / downloads / history / incognito / workspace
void BrowserShowBuiltin(const wchar_t* kind);

// 导航控制（外壳面板快捷键调用）：后退 / 前进 / 刷新 / 回首页
void BrowserGoBack();
void BrowserGoForward();
void BrowserReload();
void BrowserGoHome();

// 历史可达性（外壳箭头钮据此判断“可点 / 变暗”）
bool BrowserCanGoBack();
bool BrowserCanGoForward();

// 内核是否已就绪（用于本体决定是否画"加载中"）
bool BrowserSheetReady();

// 页面是否正在加载（外壳据此把“刷新”图标换成“停止”）
bool BrowserIsLoading();

// 打印当前页（Ctrl+P）：内核打印预览，可选打印机或另存为 PDF
bool BrowserShowPrint();

// 页内查找（Ctrl+F）：注入一个浮层查找条，不污染页面导航
bool BrowserFindStart();

// 翻译当前页（走本体 ai_engine / DeepSeek）：只翻译正文文字，跳过 code/pre 代码块
bool BrowserTranslatePage();
void BrowserAiPanel();      // 页面内 AI 浮窗（复用本体 ai_engine：本地/DeepSeek 皆可）
// 情景模式（0 标准 / 1 深度浏览 / 2 GitHub / 3 代码 / 4 夜间 / 5 极简）：
// 代码模式不再翻译；GitHub 模式翻译时跳过代码块，并把 fork / commit / pull request 这类术语保原文。
void BrowserSetScene(int scene);
int  BrowserGetScene();
// 记忆档位（0-5 固定，6=跟随系统）只用于设置页高亮，不参与配色判断
void BrowserSetScenePref(int pref);
// 设置页里点「外壳色调」→ 交回外壳统一改档（外壳再回头通知 BrowserSetScene）
typedef void (*BrSceneHookFn)(int pref, void* ctx);
void BrowserSetSceneHook(BrSceneHookFn fn, void* ctx);
// 切档后让“正显示的内置页”立刻改色（不重新导航、不丢滚动与输入）；不在内置页时返回 false
bool BrowserApplySceneLive();
bool BrowserCapturePage();
std::wstring BrowserShotDir();   // 截图目录（C:\\DesktopPet\\browser，不可写时退回 LocalAppData）
void BrowserShowShots();

// ---- build26：安全 / 联网搜索 / 本地 Agent ----
void BrowserCheckCertCurrent();
void BrowserOpenAgentPerm();
void BrowserOpenAiLocal();          // AI 面板子入口：本地 AI 模型（Ollama / llama.cpp）
void BrowserOpenAiDeepSeek();       // AI 面板子入口：DeepSeek API 接口配置

// build26.5：Agent 授权确认（始终询问 / 自动询问模式下由外壳弹确认，用户选完回调）
typedef void (*BrAgentAskFn)(int act, const wchar_t* name, const wchar_t* detail, void* ctx);
void BrowserSetAgentAskHook(BrAgentAskFn fn, void* ctx);
void BrowserAgentAnswer(int allow, int remember);   // allow=1 允许 0 拒绝；remember=1 写入记忆
void BrowserNavSelfTest(const wchar_t* url);          // 检查当前站点证书（WinINet 真连一次，系统证书库判定）
void BrowserExecSelftestJs();                          // 自检：执行 %LOCALAPPDATA%\DajuPet\selftest_js.txt 里的脚本（端到端验页面交互）
bool BrowserWebSearch(const wchar_t* query, std::wstring& out);   // 给大橘 AI 的联网搜索：标题+摘要+链接
void BrowserAgentPermPage();             // Agent 权限设置页（读页面/点击/填表/打开/截图）
bool BrowserAgentClickText(const wchar_t* text);                  // 按可见文字点页面元素
bool BrowserAgentTypeText(const wchar_t* label, const wchar_t* text);   // 按提示文字填输入框
bool BrowserAgentOpenUrl(const wchar_t* url);                     // 让 AI 打开网址（仍过证书/明文检查）
bool BrowserAgentReadPage();             // 取当前页正文（异步，结果由 BrowserAgentPageText 读）
std::wstring BrowserAgentPageText();
void BrowserShotsDelNewest();         // 我的截图：内置相册页

void BrowserPwPromptTest();   // 自检：直接弹一次「要保存密码吗」卡片  // 截当前页面为 PNG（图片\大橘截图）
// 密码保险箱
void BrowserShowPasswords();
void BrowserAiSettings();   // 多份 API 配置（OpenAI 兼容，含 DeepSeek）
struct AiConfig;
// 把「浏览器 AI 设置」里选中的那份接口盖到 cfg 上（大橘菜单 AI 与侧边栏 AI 共用同一套配置）
bool BrowserAiProfileFill(AiConfig& cfg);

// build26.6：本体 AI 面板用 —— 当前选中的接口标签（"云端 · DeepSeek / deepseek-chat"）
// 以及它是不是云端接口（本地 = 127.0.0.1 / localhost，不触发本地探测）
const wchar_t* BrowserAiActiveLabel();
bool BrowserAiIsCloud();
bool BrowserVaultHasMaster();
bool BrowserVaultUnlocked();
void BrowserVaultSetup(const std::wstring& pw, const std::wstring& q, const std::wstring& a);
bool BrowserVaultUnlock(const std::wstring& pw);
void BrowserVaultLock();
void BrowserVaultAdd(const std::wstring& site, const std::wstring& user, const std::wstring& pass);
void BrowserVaultDel(int idx);
int  BrowserVaultCount();
std::wstring BrowserVaultSite(int i);
std::wstring BrowserVaultUser(int i);
std::wstring BrowserVaultPass(int i);

// 网页获得焦点时的快捷键回流：内核拦到 Ctrl+F/T/W/L 等，转给外壳处理
typedef void (*BrKeyFn)(const wchar_t* code, void* ctx);
void BrowserSetKeyHook(BrKeyFn fn, void* ctx);

// 当前页面标题
const wchar_t* BrowserSheetTitle();

// 当前页面地址
const wchar_t* BrowserSheetUrl();

// 把当前页加入收藏（外壳 Ctrl+D 调用）；返回是否真的新增了一条
bool BrowserAddFavoriteCurrent();
bool BrowserFavImport();    // 从 Edge/Chrome Bookmarks 一键导入书签

// 清空浏览数据：收藏 / 下载记录 / 历史全部清掉（「…」面板里的“删除浏览数据”）
void BrowserClearData();

// 无痕模式开关（外壳可读；写：true=开启）
bool BrowserIncognitoOn();
void BrowserSetIncognito(bool on);
// 每标签无痕：外壳切标签时告诉浏览器“当前这张标签要不要无痕”
void BrowserSetTabIncognito(bool on);
// 真无痕（Cookie / 缓存 / 登录态隔离）：WebView2 一个 controller 只能是一种 profile 模式，
// 在无痕与普通之间切换必须重建 controller。外壳切标签时先查 Matches，不一致再 Switch。
bool BrowserControllerModeMatches(bool incognito);
void BrowserSwitchIncognito(bool on, const wchar_t* url);   // url 为空=重建后回起始页

// 标签总览页（工作区）的数据来源：标签模型住在外壳里，由外壳注入取数/操作回调
typedef const wchar_t* (*BrTabRowsFn)(void* ctx);                    // 返回行 HTML
typedef bool (*BrTabActFn)(const wchar_t* msg, void* ctx);           // 处理 tab:xxx 消息
void BrowserSetTabHost(BrTabRowsFn rows, BrTabActFn act, void* ctx);

// 零件缩放：放大 / 缩小 / 复位（1.0 为 100%）
void BrowserZoomIn();
void BrowserZoomOut();
void BrowserZoomReset();

// 停止当前加载（地址栏右侧“×” / Esc）
void BrowserStopLoading();

// 页面内的新窗口请求（target=_blank / 按住 Ctrl 点链接）交回外壳开新标签页
typedef void (*BrNewTabFn)(const wchar_t* url, void* ctx);
void BrowserSetNewTabHook(BrNewTabFn fn, void* ctx);

// 浏览器要“叫一声”→ 交回本体播内置喵声（不播人声；音量/静音门控沿用本体 PlayMeow）
typedef void (*BrMeowFn)(void* ctx);
void BrowserSetMeowHook(BrMeowFn fn, void* ctx);

// 退出前固化：把保险箱（主密码哈希/密保/条目）和浏览器配置落盘，正常关掉大橘不丢密码
void BrowserFlushAll();

// 收藏夹数据（外壳画“书签栏”用）：条数 / 名称 / 地址 / 是否显示书签栏
int  BrowserFavCount();
const wchar_t* BrowserFavName(int i);
const wchar_t* BrowserFavUrl(int i);
bool BrowserFavBarVisible();
void BrowserSetFavBar(bool on);

// 历史只读窗口（i=0 为最近一条），供地址栏下拉补全使用
int BrowserHistCount();
const wchar_t* BrowserHistUrl(int i);
const wchar_t* BrowserHistTitle(int i);

// 会话恢复（标签记忆）：外壳关面板时把标签串成 "url|title" 多行存进来，下次打开按需恢复
bool BrowserSessionOn();
void BrowserSetSessionOn(bool on);
void BrowserSaveSession(const wchar_t* lines);   // 每行 url|title；空串=清空
int  BrowserSessionCount();
const wchar_t* BrowserSessionAt(int i);

// 模块版本串：browser v1.0
const wchar_t* BrowserVersion();

// ---- build26.6：Agent 真实执行入口（改本地文件 / 跑 cmd·PowerShell / 读文件）----
// 全部经三档授权：AA_SYS 恒拒，AA_SHELL / AA_FS_WRITE 危险级，AA_FS_READ 常规级。
// 返回值：true=已提交（可能已执行完，也可能挂起等用户在授权框点允许）；false=直接拒绝。
// 真正的执行结果（含命令输出）通过下面的回调交回外壳，外壳负责显示到 AI 对话里。
typedef void (*BrAgentExecFn)(const wchar_t* result, void* ctx);
void BrowserSetAgentExecHook(BrAgentExecFn fn, void* ctx);
bool BrowserAgentRunCmd(const wchar_t* cmd);
bool BrowserAgentWriteFile(const wchar_t* path, const wchar_t* content);
bool BrowserAgentReadFile(const wchar_t* path);
