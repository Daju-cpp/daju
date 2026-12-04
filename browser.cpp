// ============================================================================
//  大橘浏览器 · 面板模块实现
//  ---------------------------------------------------------------------------
//  形态：本体面板里的一个普通子窗口，内部跑 WebView2（Chromium 内核）。
//       不含 wWinMain / WinMain，不创建顶层窗口，不画标题栏和边框 ——
//       那些都由本体（main.cpp 的 RenderGlassSheet）负责。
//
//  三条硬指标：
//   1) 内网网址能打开：地址输入自动识别内网形态（纯 IP / localhost / 单标签
//      主机名 / xxx.local / 带端口 / 私网段）直接走 http://；域名先试 https，
//      失败自动回退 http（内网自签证书站点常见）。
//   2) 不会卡住：环境与控制器全程异步，UI 线程不阻塞；8 秒未就绪画提示 +
//      点击重试；导航失败走内置错误页，绝不白屏。
//   3) 单文件分发：WebView2Loader.dll 内嵌在 exe 资源里，运行时解到
//      %LOCALAPPDATA%\DajuPet\BrowserData，dist 目录只有 Daju.exe。
// ============================================================================
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
// 注意：InputMethod 相关的修复不在宿主层做（见 kPwJs 里的注释），所以这里不再需要 imm.h。
#include <objbase.h>
#include <shlobj.h>
#include <shellapi.h>
#include <winhttp.h>   // build26：证书探测（能取到自签证书，WinINet 拿不到）
#include <wincrypt.h>  // build26：证书链校验 / 名称解析
#include <string>
#include <vector>
#include <cwctype>
#include <cwchar>
#include <map>
#include <set>
#include <algorithm>
#include <cstdio>
#include <cstdarg>
#include <cwchar>
#include <thread>
#include <atomic>
#include <functional>
#include <cwctype>
#include "WebView2.h"
#include "browser.h"
#include "ai_engine.h"

// 翻译相关实现放在文件后段，这里先声明（WebMessage 回调与宿主窗口过程都要用）
static void StartTranslate(const std::wstring& payload);
static int g_scene = 0;                        // 情景模式（0 标准 1 深度浏览 2 GitHub 3 代码 4 夜间 5 极简）
static int g_scenePref = 0;                    // 记忆档位（6=跟随系统），只用于设置页高亮
static BrSceneHookFn g_sceneHook = nullptr;    // 设置页改色调 → 交回外壳统一改档
static void* g_sceneHookCtx = nullptr;
// 网页区默认底色（内核自己刷的那层）：跟着情景走，暗色档不能是白的
static COREWEBVIEW2_COLOR SceneBgColor() {
    if (g_scene == 2) return COREWEBVIEW2_COLOR{ 255, 13, 17, 23 };
    if (g_scene == 4) return COREWEBVIEW2_COLOR{ 255, 32, 33, 36 };
    if (g_scene == 3) return COREWEBVIEW2_COLOR{ 255, 246, 248, 250 };
    return COREWEBVIEW2_COLOR{ 255, 255, 255, 255 };
}
static std::vector<std::wstring> g_trGloss;    // GitHub 术语占位表
static int g_trGlossScene = 0;                 // 本次翻译生效的情景
static std::wstring GhRestoreText(const std::wstring& in);
static std::wstring JsQuote(const std::wstring& s);
static void AutoTranslateIfEnglish();

// ---- build26：安全层 / 联网搜索 / 本地 Agent（定义在文件末尾）----
static bool SecAllowNav(const std::wstring& u);
static bool HostIsLocalOrLan(const std::wstring& u);   // build28：本机/回环/内网段判定（明文豁免与降级门禁共用）
static void SecWarnPage(const std::wstring& u);
static bool CertGate(const std::wstring& u);
// ---- 内核证书错误自管（ICoreWebView2_14 · ServerCertificateErrorDetected）----
// 返回 0=交给内核默认处理，1=ALWAYS_ALLOW（用户点过「确定访问」），2=CANCEL 并由大橘警告页接管
static int CertKernelDecide(const std::wstring& uri);
static void CertShowPendingWarn();
static bool CertErrFallback(const std::wstring& url);
static std::wstring g_pendingBuiltin;
static std::wstring g_certPending, g_certPendingKey;
static std::set<std::wstring> g_certAllow;   // 已点「确定访问」的 host:port#证书指纹
static bool g_certLoaded = false;            // 是否已从注册表读过放行名单（避免每次导航都读盘）
static void CertAllowLoad();                 // HKCU\Software\DajuPet\CertAllow → g_certAllow
static void CertAllowSave(const std::wstring& key);
static void CertAllowClearAll();
static int CertAllowCount();
static std::wstring CertAllowSummary();      // 设置页里那一行「已放行」摘要
static bool HttpGetBody(const std::wstring& url, std::wstring& body);
// ---- build26.5：Agent 三档权限（定义在文件末尾，MsgEv 要用到其中几个）----
#define AGM_ASK   0u   // 始终询问
#define AGM_ALLOW 1u   // 始终同意
#define AGM_AUTO  2u   // 自动询问（危险才问 + 记忆）
static void AgentSaveMode(DWORD m);
static void AgentMemSaveLines(const std::vector<std::wstring>& lines);
static void AgentSavePerm(DWORD mask);
static std::wstring g_agentPageText;
static std::wstring g_secPending, g_secOkUrl;
static std::atomic<bool> g_trBusy(false);
static std::wstring g_trOut, g_trErr;
static HWND g_trHost = nullptr;
static std::thread g_trThread;

// 浏览器内置 AI（复用大橘本体 ai_engine：本地 Ollama/llama.cpp 或 DeepSeek 云端）
static void StartAiAsk(const std::wstring& q);
void BrowserAiPanel();                 // 注入页面内的 AI 输入浮窗（给外壳菜单调用）
static std::atomic<bool> g_aiBusy(false);
static std::wstring g_aiOut, g_aiErr;
static std::thread g_aiThread;
struct AiProf { std::wstring name, url, key, model; };
static std::vector<AiProf> g_aiProf;
static bool g_aiLegacyPlain = false;    // 读到过明文 Key：用于读完自动迁移成 DPAPI
static void AiLocalPage();             // build26.5：本地 AI 模型页（AI 面板副菜单）
static int g_aiActive = 0;
static std::wstring AiCfgPath();
static void AiCfgLoad();
static void AiCfgSave();
// 密码自动填充：从保险箱点“打开并填充”后，等页面加载完再注进去
static std::wstring g_fillUser, g_fillPass;
static int g_fillIdx = -1;    // 自动填充询问时命中的保险箱条目下标
static bool g_justAutofilled = false;   // 刚执行过“打开并填充”，跳过紧接着那次 djhost 询问
static std::wstring g_fillAskHost;      // 上次弹「是否填充」的站点，避免每翻一页都弹
static DWORD g_fillAskTick = 0;
static std::wstring g_fillAskNoHost;    // 用户点过「不填」的站点，本次运行内不再打扰
static bool g_qaOk = false;              // 密保答案验证通过，允许重设主密码（一次性，进程内）
static bool BrowserVaultQaMatch(const std::wstring& a);   // 密保答案校验（定义在后）
static bool BrowserVaultResetMaster(const std::wstring& newpw);  // 用新主密码重置（清空旧条目）
// build26：改主密码 / 改密保（都要旧主密码复核，定义在后）
static bool VaultVerifyOld(const std::wstring& oldpw);
static int  BrowserVaultChangeMaster(const std::wstring& oldpw, const std::wstring& newpw);
static bool BrowserVaultChangeQa(const std::wstring& oldpw, const std::wstring& q, const std::wstring& a);
static void AutoFillIfPending();
static HRESULT MapShotHost(const std::wstring& dir);   // 截图相册虚拟主机（ICoreWebView2_3）
// 保险箱改密 / 自动填充询问（问的时候由本体喵一声，不播人声）
static std::wstring SiteHost(const std::wstring& s);
static int FindVaultByHost(const std::wstring& host);
static void BrowserVaultEdit(int idx, const std::wstring& site, const std::wstring& user, const std::wstring& pass);
// 智能识别：页面里输入过密码 → 弹“要不要保存”
static std::wstring g_detSite, g_detUser, g_detPass;

// 页面侧脚本：监听密码框改动/表单提交，把站点+账号+密码抛给外壳
static const wchar_t* kPwJs = LR"JS(
(function(){
  // 每次导航后上报当前页 hostname，供宿主判断有没有已保存的密码。
  // 只在页面真的存在密码框时才上报：起始页、目录列表、纯文章页不该弹「要不要填密码」。
  // 注意：不能用 'nav:' 前缀——宿主 MsgEv 有 StartsWith("nav:") 分支，会把 'nav:host:xx' 截成 'host:xx' 当网址导航，形成死循环
  function djReportHost(){
    try {
      if (document.querySelector('input[type=password]')) chrome.webview.postMessage('djhost:' + location.hostname);
    } catch(e) {}
  }
  djReportHost();
  if (document.readyState !== 'complete') document.addEventListener('DOMContentLoaded', djReportHost, { once: true });
  if (window.__djPwHooked) return; window.__djPwHooked = true;
  function userFor(pw){
    var n = pw, i = 0;
    while (n && i < 8) { n = n.previousElementSibling; i++;
      if (n && n.tagName === 'INPUT') { var t = (n.type||'text').toLowerCase();
        if (t === 'text' || t === 'email') return n; } }
    var f = pw.closest ? pw.closest('form') : null;
    if (f) { var q = f.querySelector('input[type=text],input[type=email]'); if (q) return q; }
    return null;
  }
  function report(pw){
    if (!pw || !pw.value || pw.value.length < 3) return;
    // 内置页（保险箱/设置/收藏夹等）不是真网站，别在那里问「要不要存密码」
    if (!/^https?:/.test(location.protocol)) return;
    var u = userFor(pw);
    try { chrome.webview.postMessage('pw:detect:' + location.hostname + '|' + (u ? u.value : '') + '|' + pw.value); } catch(e) {}
  }
  document.addEventListener('change', function(e){
    var t = e.target; if (t && t.tagName === 'INPUT' && t.type === 'password') report(t);
  }, true);
  document.addEventListener('submit', function(e){
    var ps = e.target.querySelectorAll ? e.target.querySelectorAll('input[type=password]') : [];
    if (ps.length) report(ps[0]);
  }, true);
  // 密码框只管英文。别指望宿主侧的 ImmAssociateContext：Chromium/WebView2 走 TSF 输入管线，
  // IMM32 的 HIMC 对它没有约束力（实测 ImmGetContext 恒为 0），只能在网页层拦。
  // 三层拦法：beforeinput 拦组字 / input 后剥非 ASCII / 粘贴也清洗。检索框、评论框不受影响。
  // 全角 -> 半角；被拦下的字符必须给用户看得见的提示，否则表现为“打字没反应”。
  window.__djFw = function(s){
    var o = '';
    for (var i = 0; i < s.length; i++) {
      var c = s.charCodeAt(i);
      if (c >= 0xFF01 && c <= 0xFF5E) o += String.fromCharCode(c - 0xFEE0);
      else if (c === 0x3000) o += ' ';
      else if (c >= 0x20 && c <= 0x7E) o += s.charAt(i);
    }
    return o;
  };
  window.__djIns = function(el, s){
    try { el.setRangeText(s, el.selectionStart, el.selectionEnd, 'end');
          el.dispatchEvent(new Event('input', {bubbles:true})); } catch(e) {}
  };
  window.__djTip = function(msg){
    if (!document.body) return;
    var t = document.getElementById('__djTipBox');
    if (!t) {
      t = document.createElement('div'); t.id = '__djTipBox';
      t.style.cssText = 'position:fixed;right:18px;bottom:18px;z-index:2147483647;' +
        'background:#f08a2e;color:#fff;font-size:14px;line-height:1.6;' +
        'padding:8px 14px;border-radius:12px;box-shadow:0 6px 18px rgba(0,0,0,.25);' +
        'opacity:0;transition:opacity .25s;pointer-events:none;max-width:340px';
      document.body.appendChild(t);
    }
    t.textContent = msg; t.style.opacity = '1';
    clearTimeout(window.__djTipT);
    window.__djTipT = setTimeout(function(){ t.style.opacity = '0'; }, 2600);
  };
  window.__djAscii = function(el){
    if (!el || el.__djAsciiHooked) return; el.__djAsciiHooked = true;
    // 一格一个字符的验证码/OTP 框（maxlength 1~2）不挂改写逻辑：
    // 这里一旦用 setRangeText 往里插字符串，就会把多个字符挤进同一格，反而毁掉用户的输入。
    if (el.maxLength > 0 && el.maxLength <= 2) return;
    try { el.setAttribute('inputmode', 'latin'); el.setAttribute('autocapitalize', 'off');
          el.setAttribute('spellcheck', 'false'); el.setAttribute('autocomplete', 'off'); } catch(e) {}
    // 密码框只认大橘自带输入：26 个字母 + 数字 + 常见符号（本地判定，不发任何东西出去）。
    // 输入法的「组字」键在 Chromium 里表现为 key === 'Process'，直接吞掉，中文根本进不来。
    el.addEventListener('keydown', function(e){
      if (e.ctrlKey || e.metaKey || e.altKey) return;
      if (e.key === 'Process' || e.isComposing) {
        e.preventDefault(); window.__djTip('密码框只认英文字母、数字和符号喵（把输入法切到英文再打）'); return;
      }
      if (e.key && e.key.length === 1 && !/[\x20-\x7E]/.test(e.key)) {
        e.preventDefault();
        var f = window.__djFw(e.key);
        if (f) window.__djIns(el, f);
        else window.__djTip('密码框只认英文字母、数字和符号喵（把输入法切到英文再打）');
        return;
      }
    }, true);
    el.addEventListener('beforeinput', function(e){
      if (e.isComposing || e.inputType === 'insertCompositionText') { e.preventDefault(); return; }
      if (e.data && /[^\x20-\x7E]/.test(e.data)) e.preventDefault();
    }, true);
    el.addEventListener('compositionend', function(){ clean(el); }, true);
    el.addEventListener('input', function(){ clean(el); }, true);
    el.addEventListener('paste', function(e){
      var dt = e.clipboardData || window.clipboardData;
      var t = dt ? (dt.getData('text') || '') : '';
      if (!/[^\x20-\x7E]/.test(t)) return;
      e.preventDefault();
      var s = window.__djFw(t);
      var p = el.selectionStart, q = el.selectionEnd;
      el.value = el.value.slice(0, p) + s + el.value.slice(q);
      try { el.setSelectionRange(p + s.length, p + s.length); } catch(err) {}
      el.dispatchEvent(new Event('input', {bubbles:true}));
    }, true);
  };
  function clean(el){
    if (!/[^\x20-\x7E]/.test(el.value)) return;
    var pos = el.selectionStart;
    el.value = el.value.replace(/[^\x20-\x7E]/g, '');
    try { el.setSelectionRange(pos, pos); } catch(e) {}
  }
  function scanPw(){
    document.querySelectorAll('input[type=password]').forEach(function(el){ window.__djAscii(el); });
  }
  scanPw();
  // 登录框常在页面加载后才插进来，用 MutationObserver 兜住
  try { new MutationObserver(scanPw).observe(document.documentElement,
        {childList:true, subtree:true, attributes:true, attributeFilter:['type']}); } catch(e) {}
  // 卡片挂载：写进 body。刚加载完的页面 body 可能还没建出来（宿主在 NavigationCompleted 就注入脚本），
  // 这时直接 appendChild 会抛错、卡片静默不出现——所以要等一两百毫秒重试，直到 body 就绪。
  window.__djMount = function(d, bind, n){
    var host = document.body || document.documentElement;
    if (!host) { if ((n||0) < 15) setTimeout(function(){ window.__djMount(d, bind, (n||0)+1); }, 200); return; }
    host.appendChild(d);
    try { bind(); } catch(e) {}
  };
  // 保存密码询问：由大橘本喵出面问（橙色「大橘：…」气泡 + 猫叫），不是浏览器那种小窗
  window.__djPwAsk = function(site, user){
    var old = document.getElementById('djPwBar'); if (old) old.remove();
    var d = document.createElement('div'); d.id = 'djPwBar';
    d.style.cssText = 'position:fixed;right:20px;bottom:20px;z-index:2147483100;background:#fffdfa;border:2px solid #eb783c;border-radius:14px;box-shadow:0 8px 26px rgba(90,60,30,.25);padding:14px 16px;font:14px "Microsoft YaHei UI","Microsoft YaHei",sans-serif;color:#2d2318;max-width:340px';
    d.innerHTML = '<div style="font-weight:700;color:#eb783c;margin-bottom:6px">大橘：这个网站的密码要存进保险箱吗？</div>' +
      '<div style="color:#8a7a6a;font-size:12px;word-break:break-all">' + site + (user ? '　账号 ' + user : '') + '</div>' +
      '<div style="margin-top:10px;display:flex;gap:8px;justify-content:flex-end">' +
      '<button id="djPwY" style="border:0;border-radius:8px;background:#eb783c;color:#fff;padding:7px 16px;cursor:pointer;font-weight:600">存起来</button>' +
      '<button id="djPwN" style="border:1px solid #e0d0bc;border-radius:8px;background:#fff;color:#7c6650;padding:7px 16px;cursor:pointer">不存</button></div>';
    window.__djMount(d, function(){
      document.getElementById('djPwY').onclick = function(){ try{ chrome.webview.postMessage('pw:saveok'); }catch(e){} d.remove(); };
      document.getElementById('djPwN').onclick = function(){ try{ chrome.webview.postMessage('pw:cancel'); }catch(e){} d.remove(); };
    });
  };
  // 自动填充询问：页面右下角「轻轻提醒」一下（白底细边、低对比、不抢页面注意力），点「填充/不填」
  window.__djFillAsk = function(site, user, unlocked){
    var old = document.getElementById('djFillBar'); if (old) old.remove();
    var d = document.createElement('div'); d.id = 'djFillBar';
    d.style.cssText = 'position:fixed;right:18px;bottom:18px;z-index:2147483100;background:#fffdfa;border:1px solid #e6d8c8;border-radius:12px;box-shadow:0 4px 14px rgba(90,60,30,.12);padding:11px 14px;font:13px "Microsoft YaHei UI","Microsoft YaHei",sans-serif;color:#4a3d30;max-width:320px';
    {
      var t = unlocked ? '大橘：要帮你填上这个站的密码吗？' : '大橘：保险箱里存着这个站的密码，先解锁就能填';
      var b1 = unlocked ? '填充' : '去解锁';
      d.innerHTML = '<div style="color:#b4622f;margin-bottom:4px">' + t + '</div>' +
        '<div style="color:#9b8b7a;font-size:12px;word-break:break-all">' + site + (user ? '　' + user : '') + '</div>' +
        '<div style="margin-top:9px;display:flex;gap:8px;justify-content:flex-end">' +
        '<button id="djFillY" style="border:0;border-radius:7px;background:#eb783c;color:#fff;padding:5px 13px;cursor:pointer;font-size:12px">' + b1 + '</button>' +
        '<button id="djFillN" style="border:1px solid #e2d6c8;border-radius:7px;background:transparent;color:#8d7c6a;padding:5px 13px;cursor:pointer;font-size:12px">不填</button></div>';
    }
    window.__djMount(d, function(){
      document.getElementById('djFillY').onclick = function(){
        try{ chrome.webview.postMessage(unlocked ? 'fill:yes' : 'fill:unlock'); }catch(e){} d.remove(); };
      document.getElementById('djFillN').onclick = function(){
        try{ chrome.webview.postMessage('fill:no'); }catch(e){} d.remove(); };
    });
    // 25 秒没人理就自己收起来，别一直挂着
    setTimeout(function(){ var n=document.getElementById('djFillBar'); if(n) n.remove(); }, 25000);
  };
})();
)JS";

// 自动填充引擎（build28.6-hotfix）：从保险箱「打开并填充」或右下角卡片点「填充」时注入。
// 旧实现只认第一个 input[type=password]、只往兄弟节点里找账号框、只试一次，所以搜索引擎/框架站点基本填不上。
// 这里改成：可见性过滤 + 同源 iframe / shadow DOM 递归 + 框架友好的原生 value setter +
// 分格验证码识别（maxlength<=2 一律不硬塞，避免整串密码挤进一格）+ 多次延迟重试（应对登录框后渲染）。
// 结果用 pw:filled:* 上报宿主，由宿主给出人话提示。
static const wchar_t* kAutoFillJs = LR"JS(
window.__djAutoFill = function(u,p){
  function vis(el){
    if(!el||el.disabled||el.readOnly) return false;
    try{
      var r=el.getBoundingClientRect();
      if(r.width<3||r.height<3) return false;
      var cs=getComputedStyle(el);
      if(cs.visibility==='hidden'||cs.display==='none'||parseFloat(cs.opacity)===0) return false;
    }catch(e){}
    return true;
  }
  function isOtp(el){
    var ml=el.maxLength;
    if(ml>0&&ml<=2) return true;                       // 一格一个字符的验证码
    var im=(el.getAttribute('inputmode')||'').toLowerCase();
    if(im==='numeric'&&el.type!=='password'&&ml>0&&ml<=6) return true;
    return false;
  }
  function setv(el,v){
    try{
      var d=Object.getOwnPropertyDescriptor(Object.getPrototypeOf(el),'value');
      if(d&&d.set) d.set.call(el,v); else el.value=v;   // React/Vue 受控组件只认原生 setter
    }catch(e){ try{ el.value=v; }catch(e2){} }
    try{ el.dispatchEvent(new Event('input',{bubbles:true})); }catch(e){}
    try{ el.dispatchEvent(new Event('change',{bubbles:true})); }catch(e){}
    try{ el.dispatchEvent(new KeyboardEvent('keyup',{bubbles:true,key:'a'})); }catch(e){}
    try{ el.blur(); el.focus(); }catch(e){}
  }
  function walk(root,out,sel){
    try{ root.querySelectorAll(sel).forEach(function(el){ out.push(el); }); }catch(e){}
    try{
      root.querySelectorAll('iframe').forEach(function(f){
        var d=null; try{ d=f.contentDocument; }catch(e){}   // 跨域 iframe 拿不到，属硬限制
        if(d) walk(d,out,sel);
      });
    }catch(e){}
    try{
      root.querySelectorAll('*').forEach(function(el){
        if(el.shadowRoot) walk(el.shadowRoot,out,sel);
      });
    }catch(e){}
  }
  function pwList(){ var o=[]; walk(document,o,'input[type=password]'); return o.filter(function(el){ return vis(el)&&!isOtp(el); }); }
  function otpList(){ var o=[]; walk(document,o,'input[type=password]'); return o.filter(function(el){ return vis(el)&&isOtp(el); }); }
  function userCands(){
    var o=[]; walk(document,o,'input');
    var keep=[];
    o.forEach(function(el){
      var t=(el.type||'text').toLowerCase();
      if(t!=='text'&&t!=='email'&&t!=='tel'&&t!=='') return;
      if(!vis(el)||isOtp(el)) return;
      var ac=(el.getAttribute('autocomplete')||'').toLowerCase();
      var key=((el.name||'')+'|'+(el.id||'')+'|'+(el.getAttribute('placeholder')||'')+'|'+(el.getAttribute('aria-label')||'')).toLowerCase();
      var sc=0;
      if(ac.indexOf('username')>=0||ac.indexOf('email')>=0) sc+=12;
      if(/user|email|account|login|phone|mobile|账号|邮箱|手机|用户名/.test(key)) sc+=7;
      if(t==='email') sc+=3;
      if(sc>0) keep.push({el:el,sc:sc});
    });
    keep.sort(function(a,b){ return b.sc-a.sc; });
    return keep.length?keep.map(function(x){return x.el;}):[];
  }
  var tries=0;
  function report(msg){ try{ chrome.webview.postMessage(msg); }catch(e){} }
  function attempt(){
    tries++;
    var pws=pwList();
    if(pws.length){
      var pw=pws[0];
      var form=null; try{ form=pw.closest?pw.closest('form'):null; }catch(e){}
      var cands=userCands();
      var uEl=null;
      for(var i=0;i<cands.length;i++){ if(cands[i]!==pw){ uEl=cands[i]; break; } }
      if(uEl&&u){ setv(uEl,u); }
      setv(pw,p);
      report('pw:filled:ok');
      return;
    }
    if(tries===1){
      var otp=otpList();
      if(otp.length){ report('pw:filled:fail:otp'); return; }
      var us=userCands();                       // 两步登录：这页只有账号框，先填账号
      if(us.length){
        if(u) setv(us[0],u);
        report(us.length&&u?'pw:filled:useronly':'pw:filled:fail:none');
        return;
      }
    }
    if(tries<6){ setTimeout(attempt, tries<=2?400:900); return; }
    if(otpList().length) report('pw:filled:fail:otp');
    else report('pw:filled:fail:none');
  }
  attempt();
};
)JS";

// 保险箱「修改密码」行内编辑脚本（已解锁态才有数据，配合 window.__vault 使用）
static const wchar_t* kVaultEditJs = LR"JS(
function editVault(i){
  var v = window.__vault[i]; if (!v) return;
  var row = document.getElementById('vr'+i);
  row.style.display = 'block';
  row.innerHTML = '<div style="width:100%">'
    + '<input id="ve_s" placeholder="网址">'
    + '<input id="ve_u" placeholder="用户名">'
    + '<input id="ve_p" type="password" placeholder="密码">'
    + '<div><button onclick="saveVault('+i+')">保存</button> <button class="ghost" onclick="cancelVault()">取消</button></div></div>';
  document.getElementById('ve_s').value = v[0];
  document.getElementById('ve_u').value = v[1];
  document.getElementById('ve_p').value = v[2];
}
function saveVault(i){
  var s = document.getElementById('ve_s').value.trim(),
      u = document.getElementById('ve_u').value,
      p = document.getElementById('ve_p').value;
  if (!s || !p) { alert('网址和密码必填'); return; }
  chrome.webview.postMessage('pw:update:' + i + '|' + s + '|' + u + '|' + p);
}
function cancelVault(){ chrome.webview.postMessage('pw:show'); }
)JS";

// ---------------------------------------------------------------- 基础工具
static std::wstring g_exeDir;

static std::wstring ExeDir() {
    if (!g_exeDir.empty()) return g_exeDir;
    wchar_t p[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    wchar_t* s = wcsrchr(p, L'\\');
    if (s) *s = 0;
    g_exeDir = p;
    return g_exeDir;
}

static std::string W2A(const std::wstring& w) {   // 统一 UTF-8：原来用 CP_ACP，日志里的中文全是乱码
    char buf[2048] = {};
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, buf, 2048, nullptr, nullptr);
    return std::string(buf);
}

// 长文本用这个：W2A 只有 2048 字节缓冲，写整页 HTML 会被截断（截断处还会留下半个 UTF-8 字符）
static std::string W2AAll(const std::wstring& w) {
    if (w.empty()) return std::string();
    int need = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (need <= 0) return std::string();
    std::string out;
    out.resize((size_t)need);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), out.data(), need, nullptr, nullptr);
    return out;
}

// 轻量日志：%LOCALAPPDATA%\DajuPet\browser.log（出问题时有据可查，不刷屏）
static void Blog(const char* fmt, ...) {
    static char pathA[MAX_PATH * 2] = {};
    if (!pathA[0]) {
        std::wstring base;
        wchar_t lad[MAX_PATH] = {};
        if (GetEnvironmentVariableW(L"LOCALAPPDATA", lad, MAX_PATH) && lad[0]) base = lad;
        else base = ExeDir();
        CreateDirectoryW((base + L"\\DajuPet").c_str(), nullptr);
        std::wstring full = base + L"\\DajuPet\\browser.log";
        WideCharToMultiByte(CP_ACP, 0, full.c_str(), -1, pathA, MAX_PATH * 2, nullptr, nullptr);
    }
    FILE* f = fopen(pathA, "a");
    if (!f) return;
    SYSTEMTIME st; GetLocalTime(&st);
    // 2026-11-30 巡检：原格式只有 [HH:MM:SS]，跨天巡检时同一时刻的记录无法区分是哪天
    // （实测 11-26 与 11-29 都出现过 12:15、12:27 这类同分同秒的段落）。补上日期，不影响其它字段。
    fprintf(f, "[%04d-%02d-%02d %02d:%02d:%02d] ", st.wYear, st.wMonth, st.wDay,
            st.wHour, st.wMinute, st.wSecond);
    va_list ap; va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fprintf(f, "\n");
    fclose(f);
}

// 用户数据目录：必须可写，否则 WebView2 直接起不来（"打开就卡住"的头号原因）
static std::wstring DataDir() {
    std::wstring base;
    wchar_t lad[MAX_PATH] = {};
    // 用 shell32 的老接口取 LOCALAPPDATA：不引入 FOLDERID_* GUID，
    // 这样 build.ps1 不用为此增加 -luuid（链接选项保持原样）。
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, lad)) && lad[0]) {
        base = lad;
    } else {
        wchar_t tmp[MAX_PATH] = {};
        GetTempPathW(MAX_PATH, tmp);
        base = tmp;
    }
    CreateDirectoryW((base + L"\\DajuPet").c_str(), nullptr);
    std::wstring dir = base + L"\\DajuPet\\BrowserData";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

// ---------------------------------------------------------------- 浏览器配置（第 1 批地基）
static std::wstring Trim(const std::wstring& s);   // 前向声明（工具函数在下方定义）

// 只保留可见字符：剥掉 C0（0x00–0x1F）和 C1（0x7F–0x9F）控制码，避免二进制垃圾被当成文字存盘
static std::wstring CleanVisible(const std::wstring& s) {
    std::wstring r;
    r.reserve(s.size());
    for (wchar_t c : s) {
        if (c < 0x20 || (c >= 0x7F && c <= 0x9F)) continue;
        r.push_back(c);
    }
    return r;
}

struct ShortcutItem { std::wstring name; std::wstring url; };
struct BrConfig {
    std::wstring engine = L"bing";        // bing / baidu / sogou / custom
    std::wstring engineurl;                // engine=custom 时的搜索模板（含 {q} 占位）
    std::wstring startpage = L"newtab";  // newtab / bing / custom：新建标签页默认起始页
    std::wstring starturl;               // startpage=custom 时使用的自定义起始网址
    std::wstring wallpaper = L"preset1"; // preset1 / preset2 / preset3 / solid
    std::wstring solid = L"#FAFAFC";      // 纯色壁纸（wallpaper=solid 时用）
    std::wstring toolbar = L"#F2D6B2";    // 工具栏配色（预留，后续本体外壳读取）
    std::vector<ShortcutItem> shortcuts;
    std::vector<ShortcutItem> favs;      // 收藏：name|url
    std::vector<std::wstring> dls;       // 下载记录：name|path|时间戳（毫秒）
    std::vector<std::wstring> hist;      // 历史记录：url|title|时间戳（毫秒）
    bool incognito = false;              // 无痕模式：不写浏览历史（下载记录照常记，文件要能找到）
    double zoom = 1.0;                   // 页面缩放（跨启动记忆）
    bool favbar = true;                  // 地址栏下方“书签栏”是否显示
    bool sessionOn = false;              // 关面板时记住标签，下次打开接着用（默认关，避免意外恢复）
    bool hideText = false;               // 精简文字：首页与启动页的说明文字全部不画（只留搜索与卡片）
    std::vector<std::wstring> sess;      // 上次的标签：url|title
};
static BrConfig g_cfg;
// 当前页地址/标题（供“收藏当前页”等内置页使用；Sheet 结构定义在本文件更后面，不能提前引用）
static std::wstring g_curPageUrl, g_curPageTitle;
// 标签总览页取数回调（标签模型在外壳 main.cpp，这里只借它的数据）
static BrTabRowsFn g_tabRowsFn = nullptr;
static BrTabActFn  g_tabActFn  = nullptr;
static void*       g_tabCtx    = nullptr;
// 页面里“新窗口打开”回调（外壳据此开新标签页）
static BrNewTabFn  g_newTabFn  = nullptr;
static void*       g_newTabCtx = nullptr;
// 喵声回调（浏览器要“叫一声”时交回本体播内置喵叫，不播人声）
static BrMeowFn    g_meowFn    = nullptr;
static void*       g_meowCtx   = nullptr;
static double      g_zoom      = 1.0;    // 当前缩放（会话内记忆）
// 当前标签是否无痕（由外壳按标签切换进来）。和上面 g_cfg.incognito 那个全局开关分开：
// 全局开关是"所有标签都无痕"，这里是"只有这一张标签无痕"。
static bool        g_tabIncognito = false;
// build29.x：真无痕（Cookie / 缓存 / 登录态隔离）必须由 WebView2 的 InPrivate controller 提供，
// 一个 controller 只能有一种模式，所以切到无痕标签时要重建 controller（见 BrowserSwitchIncognito）。
static bool        g_ctlIncognito = false;      // 当前 controller 实际跑在 InPrivate 里
static bool        g_ctlWantIncognito = false;  // 本次创建请求的目标模式（CtlHandler 完成后回写上面那个）
static bool        g_inPrivateUnsupported = false;  // 内核太旧、拿不到 Environment10：只能退回行为层隔离
static bool        g_switching = false;   // 正在重建 controller：旧 webview 关闭会甩出 about:blank 的
                                          // SourceChanged / TitleChanged，别让它把标签标题与地址串了
static void*       g_keyCtx    = nullptr;   // 网页内快捷键回流给外壳
static void      (*g_keyFn)(const wchar_t*, void*) = nullptr;static std::wstring g_curKind;           // 当前打开的内置页种类（空 = 真实网页）
static bool g_cfgLoaded = false;

static std::vector<ShortcutItem> DefaultShortcuts() {
    return {};   // 默认不预置快捷方式，由用户在设置页自行添加
}

// 引擎搜索模板（前缀，后面拼 UrlEncode 后的关键词）；custom 返回用户模板（含 {q}）
static std::wstring EnginePrefix(const std::wstring& key) {
    if (key == L"baidu")  return L"https://www.baidu.com/s?wd=";
    if (key == L"sogou")  return L"https://www.sogou.com/web?query=";
    if (key == L"custom") return g_cfg.engineurl;
    return L"https://cn.bing.com/search?q=";
}

static std::wstring ConfigPath() {
    std::wstring base;
    wchar_t lad[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, lad)) && lad[0])
        base = lad;
    else base = ExeDir();
    CreateDirectoryW((base + L"\\DajuPet").c_str(), nullptr);
    return base + L"\\DajuPet\\browser.ini";
}

static std::vector<std::wstring> SplitW(const std::wstring& s, wchar_t sep) {
    std::vector<std::wstring> o;
    size_t start = 0;
    for (size_t i = 0; i <= s.size(); ++i) {
        if (i == s.size() || s[i] == sep) {
            o.push_back(s.substr(start, i - start));
            start = i + 1;
        }
    }
    return o;
}

static void LoadConfig() {
    if (g_cfgLoaded) return;
    g_cfgLoaded = true;
    g_cfg.shortcuts = DefaultShortcuts();
    std::wstring path = ConfigPath();
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD sz = GetFileSize(h, nullptr);
    std::string bytes(sz > 0 ? sz : 0, '\0');
    DWORD rd = 0;
    if (sz > 0) ReadFile(h, &bytes[0], sz, &rd, nullptr);
    CloseHandle(h);
    std::wstring all;
    bool bom8 = false, bom16 = false;
    if (bytes.size() >= 3 && (unsigned char)bytes[0] == 0xEF && (unsigned char)bytes[1] == 0xBB &&
        (unsigned char)bytes[2] == 0xBF) bom8 = true;
    else if (bytes.size() >= 2 && (unsigned char)bytes[0] == 0xFF && (unsigned char)bytes[1] == 0xFE) bom16 = true;
    if (bom16) {                                   // UTF-16LE（旧版本/系统记事本另存）
        int cnt = ((int)bytes.size() - 2) / 2;
        const wchar_t* pw = (const wchar_t*)(bytes.data() + 2);
        all.assign(pw, pw + cnt);
    } else {
        const char* p = bytes.data(); int len = (int)bytes.size();
        if (bom8) { p += 3; len -= 3; }
        // 先按 UTF-8 严格解码（记事本、VSCode、本程序新版写的都是 UTF-8）；
        // 解不了再退回 ANSI/GBK，兼容 build25.5 及更早写出的老配置。这样中文收藏名不再乱码。
        int wn = MultiByteToWideChar(CP_UTF8, bom8 ? 0 : MB_ERR_INVALID_CHARS, p, len, nullptr, 0);
        if (wn > 0) {
            all.resize(wn);
            MultiByteToWideChar(CP_UTF8, 0, p, len, &all[0], wn);
        } else if (!bom8) {
            wn = MultiByteToWideChar(CP_ACP, 0, p, len, nullptr, 0);
            if (wn > 0) {
                all.resize(wn);
                MultiByteToWideChar(CP_ACP, 0, p, len, &all[0], wn);
            }
        }
    }
    bool haveSc = false;
    for (const std::wstring& ln0 : SplitW(all, L'\n')) {
        std::wstring ln = Trim(ln0);
        if (ln.empty()) continue;
        size_t eq = ln.find(L'=');
        if (eq == std::wstring::npos) continue;
        std::wstring key = Trim(ln.substr(0, eq)), val = Trim(ln.substr(eq + 1));
        if (key == L"engine") g_cfg.engine = val;
        else if (key == L"engineurl") g_cfg.engineurl = val;
        else if (key == L"startpage") g_cfg.startpage = val;
        else if (key == L"starturl") g_cfg.starturl = val;
        else if (key == L"wallpaper") g_cfg.wallpaper = val;
        else if (key == L"solid") g_cfg.solid = val;
        else if (key == L"toolbar") g_cfg.toolbar = val;
        else if (key == L"shortcut") {
            auto parts = SplitW(val, L'|');
            if (parts.size() >= 2 && !parts[0].empty()) {
                if (!haveSc) { g_cfg.shortcuts.clear(); haveSc = true; }  // ini 有记录则整体替换默认，不叠加
                g_cfg.shortcuts.push_back({ parts[0], parts[1] });
            }
        }
        else if (key == L"fav") {
            auto parts = SplitW(val, L'|');
            if (parts.size() >= 2 && !parts[1].empty()) g_cfg.favs.push_back({ parts[0], parts[1] });
        }
        else if (key == L"dl") {
            if (val.find(L'|') != std::wstring::npos) g_cfg.dls.push_back(val);
        }
        else if (key == L"hist") {
            if (val.find(L'|') != std::wstring::npos) g_cfg.hist.push_back(val);
        }
        else if (key == L"incognito") {
            g_cfg.incognito = (val == L"1");
        }
        else if (key == L"zoom") {
            double z = _wtof(val.c_str());
            if (z >= 0.25 && z <= 3.0) { g_cfg.zoom = z; g_zoom = z; }
        }
        else if (key == L"favbar") {
            g_cfg.favbar = (val != L"0");
        }
        else if (key == L"hidetext") {
            g_cfg.hideText = (val == L"1");
        }
        else if (key == L"sessionon") {
            g_cfg.sessionOn = (val == L"1");
        }
        else if (key == L"sess") {
            if (val.find(L'|') != std::wstring::npos) g_cfg.sess.push_back(val);
        }
    }
    // 按网址去重（防历史重复写入累积）
    std::vector<ShortcutItem> dedup;
    for (const auto& sc : g_cfg.shortcuts) {
        bool dup = false;
        for (const auto& d : dedup) if (d.url == sc.url) { dup = true; break; }
        if (!dup) dedup.push_back(sc);
    }
    g_cfg.shortcuts = dedup;
    Blog("cfg loaded favs=%d shortcuts=%d hist=%d", (int)g_cfg.favs.size(), (int)g_cfg.shortcuts.size(),
         (int)g_cfg.hist.size());   // 书签栏/设置页排查用：能一眼看出收藏有没有读进来
}

static void SaveConfig() {
    // 配置没从磁盘读过时，g_cfg 里全是默认值（收藏/历史均为空），此时写回等于把磁盘上的数据抹掉。
    // 2026-11-20 实测复现：只启动大橘、不开浏览器面板直接退出，ini 里的 fav/hist 就被清空，只剩 .bak 里还有。
    if (!g_cfgLoaded) { Blog("cfg save skipped: config never loaded"); return; }
    std::wstring out;
    out += L"engine=" + g_cfg.engine + L"\r\n";
    out += L"engineurl=" + g_cfg.engineurl + L"\r\n";
    out += L"startpage=" + g_cfg.startpage + L"\r\n";
    out += L"starturl=" + g_cfg.starturl + L"\r\n";
    out += L"wallpaper=" + g_cfg.wallpaper + L"\r\n";
    out += L"solid=" + g_cfg.solid + L"\r\n";
    out += L"toolbar=" + g_cfg.toolbar + L"\r\n";
    for (const auto& sc : g_cfg.shortcuts)
        out += L"shortcut=" + sc.name + L"|" + sc.url + L"\r\n";
    for (const auto& fv : g_cfg.favs)
        out += L"fav=" + fv.name + L"|" + fv.url + L"\r\n";
    for (const auto& d : g_cfg.dls)
        out += L"dl=" + d + L"\r\n";
    for (const auto& hh : g_cfg.hist)
        out += L"hist=" + hh + L"\r\n";
    out += L"incognito=" + std::wstring(g_cfg.incognito ? L"1" : L"0") + L"\r\n";
    out += L"zoom=" + std::to_wstring(g_cfg.zoom) + L"\r\n";
    out += L"favbar=" + std::wstring(g_cfg.favbar ? L"1" : L"0") + L"\r\n";
    out += L"sessionon=" + std::wstring(g_cfg.sessionOn ? L"1" : L"0") + L"\r\n";
    out += L"hidetext=" + std::wstring(g_cfg.hideText ? L"1" : L"0") + L"\r\n";
    for (const auto& se : g_cfg.sess) out += L"sess=" + se + L"\r\n";
    std::string bytes;
    int n = WideCharToMultiByte(CP_UTF8, 0, out.c_str(), (int)out.size(), nullptr, 0, nullptr, nullptr);
    if (n > 0) {
        bytes.resize(n + 3);
        bytes[0] = (char)0xEF; bytes[1] = (char)0xBB; bytes[2] = (char)0xBF;   // UTF-8 BOM：记事本能正确识别中文
        WideCharToMultiByte(CP_UTF8, 0, out.c_str(), (int)out.size(), &bytes[3], n, nullptr, nullptr);
    }
    // 原子写 + 留一份 .bak：整文件覆盖一旦在内存未完整加载时发生，收藏/历史会被静默抹掉且无法恢复。
    // 2026-11-17 实测就出现过：13:05 那次启动读到 favs=0/hist=0，随后保存把 ini 里的 fav/hist 行永久覆盖。
    std::wstring path = ConfigPath();
    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD wr = 0;
    if (!bytes.empty()) WriteFile(h, bytes.data(), (DWORD)bytes.size(), &wr, nullptr);
    CloseHandle(h);
    std::wstring bak = path + L".bak";
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES)
        CopyFileW(path.c_str(), bak.c_str(), FALSE);   // 上一版留底，可在 ini 损坏时手工回滚
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmp.c_str());
        Blog("cfg save failed: replace denied");
        return;
    }
    Blog("cfg saved favs=%d hist=%d", (int)g_cfg.favs.size(), (int)g_cfg.hist.size());
}

// ---------------------------------------------------------------- COM 回调基类
template <class T>
struct Cb : public T {
    LONG ref = 1;
    STDMETHODIMP QueryInterface(REFIID, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = static_cast<T*>(this);
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&ref); }
    STDMETHODIMP_(ULONG) Release() override {
        LONG r = InterlockedDecrement(&ref);
        if (r == 0) delete this;
        return (ULONG)r;
    }
};

// 自实现 EnvironmentOptions：仅在系统真有代理时才用（见 HasSystemProxy）
struct EnvOptions : ICoreWebView2EnvironmentOptions {
    LONG ref = 1;
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_ICoreWebView2EnvironmentOptions) {
            *ppv = static_cast<ICoreWebView2EnvironmentOptions*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&ref); }
    STDMETHODIMP_(ULONG) Release() override {
        LONG r = InterlockedDecrement(&ref);
        if (r == 0) delete this;
        return (ULONG)r;
    }
    STDMETHODIMP get_AdditionalBrowserArguments(LPWSTR* v) override {
        if (!v) return E_POINTER;
        // 证书不再交给 Chromium 开关（WebView2 里 --ignore-certificate-errors 基本无效，
        // 反而会漏出微软原生 ERR_CERT_* 错误页）：改为自管 ServerCertificateErrorDetected
        const wchar_t* s = L"--no-proxy-server";
        size_t n = wcslen(s) + 1;
        *v = (LPWSTR)CoTaskMemAlloc(n * sizeof(wchar_t));
        if (!*v) return E_OUTOFMEMORY;
        wcscpy(*v, s);
        return S_OK;
    }
    STDMETHODIMP put_AdditionalBrowserArguments(LPCWSTR) override { return S_OK; }
    STDMETHODIMP get_Language(LPWSTR* v) override { if (v) *v = nullptr; return S_OK; }
    STDMETHODIMP put_Language(LPCWSTR) override { return S_OK; }
    STDMETHODIMP get_TargetCompatibleBrowserVersion(LPWSTR* v) override { if (v) *v = nullptr; return S_OK; }
    STDMETHODIMP put_TargetCompatibleBrowserVersion(LPCWSTR) override { return S_OK; }
    STDMETHODIMP get_AllowSingleSignOnUsingOSPrimaryAccount(BOOL* v) override { if (v) *v = FALSE; return S_OK; }
    STDMETHODIMP put_AllowSingleSignOnUsingOSPrimaryAccount(BOOL) override { return S_OK; }
};

// ---------------------------------------------------------------- 动态加载内核
typedef HRESULT(STDAPICALLTYPE* PFN_CreateEnv)(PCWSTR, PCWSTR, ICoreWebView2EnvironmentOptions*,
                                               ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*);
// build26.8 补丁：直接问系统「装没装 WebView2 运行时」。
// 以前只靠 CreateEnv 的 HRESULT 反推原因，0x80070002 被当成「数据目录不可写」，
// 用户按提示点一百次重试也不会好 —— 真正原因是系统里没有运行时。
typedef HRESULT(STDAPICALLTYPE* PFN_GetVer)(LPCWSTR, LPWSTR*);
static PFN_CreateEnv g_pCreateEnv = nullptr;
static PFN_GetVer g_pGetVer = nullptr;
static HMODULE g_hLoader = nullptr;

// loader 优先取 exe 同目录，其次从内嵌 RCDATA 资源解出（保证 dist 只有 Daju.exe）
static HMODULE LoadLoader() {
    if (g_hLoader) return g_hLoader;
    std::wstring beside = ExeDir() + L"\\WebView2Loader.dll";
    g_hLoader = LoadLibraryW(beside.c_str());
    if (g_hLoader) { Blog("loader: exe dir"); return g_hLoader; }

    HRSRC hr = FindResourceW(GetModuleHandleW(nullptr), L"WEBVIEW2LOADER", RT_RCDATA);
    if (!hr) {
        Blog("loader: no resource, try system path");
        g_hLoader = LoadLibraryW(L"WebView2Loader.dll");
        return g_hLoader;
    }
    DWORD resSize = SizeofResource(GetModuleHandleW(nullptr), hr);
    HGLOBAL hg = LoadResource(GetModuleHandleW(nullptr), hr);
    void* data = hg ? LockResource(hg) : nullptr;
    if (!data || !resSize) { Blog("loader: resource empty"); return nullptr; }

    std::wstring out = DataDir() + L"\\WebView2Loader.dll";
    bool needWrite = true;
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (GetFileAttributesExW(out.c_str(), GetFileExInfoStandard, &fad)) {
        if (fad.nFileSizeLow == resSize) needWrite = false;   // 已是同版本
    }
    if (needWrite) {
        HANDLE f = CreateFileW(out.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f != INVALID_HANDLE_VALUE) {
            DWORD wrote = 0;
            WriteFile(f, data, resSize, &wrote, nullptr);
            CloseHandle(f);
            Blog("loader: extracted %lu/%lu bytes", (unsigned long)wrote, (unsigned long)resSize);
        } else {
            Blog("loader: extract failed");
        }
    }
    g_hLoader = LoadLibraryW(out.c_str());
    Blog("loader: from data dir handle=%p path=%s", (void*)g_hLoader, W2A(out).c_str());
    return g_hLoader;
}

static bool HasSystemProxy() {
    HKEY k;
    bool has = false;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings",
                      0, KEY_READ, &k) == ERROR_SUCCESS) {
        DWORD en = 0, sz = sizeof(en), type = 0;
        if (RegQueryValueExW(k, L"ProxyEnable", nullptr, &type, (BYTE*)&en, &sz) == ERROR_SUCCESS && en) has = true;
        wchar_t pac[512] = {};
        DWORD psz = sizeof(pac);
        if (RegQueryValueExW(k, L"AutoConfigURL", nullptr, &type, (BYTE*)pac, &psz) == ERROR_SUCCESS && pac[0]) has = true;
        RegCloseKey(k);
    }
    return has;
}

// ---------------------------------------------------------------- 地址解析
static std::wstring Trim(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return L"";
    size_t b = s.find_last_not_of(L" \t\r\n");
    return s.substr(a, b - a + 1);
}
static std::wstring Lower(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}
static bool StartsWith(const std::wstring& s, const wchar_t* p) {
    size_t n = wcslen(p);
    return s.size() >= n && _wcsicmp(s.substr(0, n).c_str(), p) == 0;
}
static std::wstring UrlEncode(const std::wstring& s) {
    std::wstring out;
    for (size_t i = 0; i < s.size(); ++i) {
        wchar_t c = s[i];
        if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') ||
            c == L'-' || c == L'_' || c == L'.' || c == L'~') {
            out += c;
        } else if (c == L' ') {
            out += L'+';
        } else {
            // build28：代理对（emoji / 增补平面字）必须两个 wchar_t 一起转，
            // 原来只传一个 &c 去 WideCharToMultiByte，半截代理换不出字 → 搜索词里的 emoji 变乱码。
            int cn = 1;
            if (c >= 0xD800 && c <= 0xDBFF && i + 1 < s.size()) {
                wchar_t lo = s[i + 1];
                if (lo >= 0xDC00 && lo <= 0xDFFF) cn = 2;
            }
            char utf8[8] = {};
            int n = WideCharToMultiByte(CP_UTF8, 0, &s[i], cn, utf8, sizeof(utf8), nullptr, nullptr);
            for (int k = 0; k < n; ++k) {
                wchar_t buf[8];
                swprintf(buf, 8, L"%%%02X", (unsigned char)utf8[k]);
                out += buf;
            }
            i += (size_t)(cn - 1);
        }
    }
    return out;
}

// 是否像「内网 / 本机主机」——这些千万不要先套 https，否则必然先撞一次白屏
static bool LooksLikeIntranetHost(const std::wstring& host) {
    std::wstring h = Lower(host);
    if (h.empty()) return false;
    if (h == L"localhost" || h == L"127.0.0.1" || h == L"0.0.0.0") return true;
    if (h.size() > 6 && h.substr(h.size() - 6) == L".local") return true;
    if (h.size() > 4 && h.substr(h.size() - 4) == L".lan") return true;
    int dots = 0, digits = 0;
    bool ipv4 = true;
    for (wchar_t c : h) {
        if (c == L'.') dots++;
        else if (c >= L'0' && c <= L'9') digits++;
        else { ipv4 = false; break; }
    }
    if (ipv4 && dots == 3 && digits >= 4) return true;
    if (h[0] == L'[') return true;      // [IPv6]
    if (StartsWith(h, L"192.168.") || StartsWith(h, L"10.") || StartsWith(h, L"127.") ||
        StartsWith(h, L"169.254.")) return true;
    if (StartsWith(h, L"172.")) {
        int second = _wtoi(h.c_str() + 4);
        if (second >= 16 && second <= 31) return true;
    }
    // 单标签主机名（无点无空格，且只含字母数字横杠：nas / router / fileserver）；
    // 含中文或其它字符的普通词不当主机名，落到搜索引擎。
    if (h.find(L'.') == std::wstring::npos && h.find(L' ') == std::wstring::npos) {
        bool alnum = true;
        for (wchar_t c : h) {
            if (!((c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') || c == L'-')) { alnum = false; break; }
        }
        return alnum;
    }
    return false;
}

// 按当前所选引擎生成搜索地址
static std::wstring SearchUrl(const std::wstring& in) {
    std::wstring tpl = EnginePrefix(g_cfg.engine);
    if (g_cfg.engine == L"custom" && !tpl.empty()) {
        std::wstring q = UrlEncode(in);
        size_t p = tpl.find(L"{q}");
        if (p != std::wstring::npos) tpl.replace(p, 3, q); else tpl += q;
        return tpl;
    }
    return tpl + UrlEncode(in);
}

// 地址归一化 + 协议白名单（网络安全与健壮性）：
// 1) 剥掉控制字符（防复制粘贴带入换行/制表符做请求头注入），反斜杠转正斜杠；
// 2) 协议相对地址 //host 补成 https:；
// 3) 协议后多余的斜杠全部吃掉后再统一补 //，杜绝实测出现的 https:///cn.bing.com 这类
//    空主机畸形地址——内核会把它解析成空 host，直接报“连接被中断”，随后被重试放大成刷屏；
// 4) 只放行 http / https / about，javascript: / data: / file: 等一律拦掉（源码注入与本地文件读风险）。
static std::wstring NormalizeUrl(const std::wstring& in) {
    std::wstring s;
    s.reserve(in.size());
    for (wchar_t c : in) {
        if ((unsigned)c < 0x20 || c == 0x7F) continue;
        s.push_back(c == L'\\' ? L'/' : c);
    }
    s = Trim(s);
    if (s.empty()) return L"";
    // build28：IPv6 字面地址（[::1] / [::1]:8080 / [fe80::1]:80）不是协议头。
    // 下面按「冒号前是协议名」解析时，'[' 属于非法协议字符 → 整串被判非法、地址栏直接拒绝，
    // 而 LooksLikeIntranetHost / ParseUrlParts 其实都认 IPv6，只有这一处把它断掉了。
    if (s[0] == L'[') return s;
    if (s.size() >= 2 && s[0] == L'/' && s[1] == L'/') s = L"https:" + s;   // 协议相对
    size_t colon = std::wstring::npos;
    for (size_t i = 0; i < s.size(); ++i) {
        wchar_t c = s[i];
        if (c == L':' && i > 0) { colon = i; break; }
        if (c == L'/' || c == L'?' || c == L'#' || c == L' ') break;
    }
    if (colon == std::wstring::npos) return s;      // 没有协议头：交给调用方按内网/公网补
    std::wstring scheme = Lower(s.substr(0, colon));
    for (wchar_t c : scheme) {
        if (!((c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') || c == L'+' || c == L'-' || c == L'.'))
            return L"";                             // 冒号前不像协议名：当非法输入
    }
    std::wstring rest = s.substr(colon + 1);
    size_t k = 0;
    while (k < rest.size() && (rest[k] == L'/' || rest[k] == L' ')) ++k;   // 吃掉多余斜杠
    rest = rest.substr(k);
    if (scheme == L"http" || scheme == L"https") {
        if (rest.empty()) return L"";
        return scheme + L"://" + rest;
    }
    if (scheme == L"about") return rest.empty() ? L"" : (L"about:" + rest);
    // build27：冒号前不是已知协议、且冒号后紧跟数字（端口）→ 这其实是 host:port，
    // 不是 scheme。"127.0.0.1:8080" / "localhost:8080" 原来会被当成协议名拦掉，
    // 结果地址栏输内网 IP:端口 直接变成一次搜索，内网设备根本打不开。
    if (!rest.empty() && rest[0] >= L'0' && rest[0] <= L'9') {
        Blog("treat as host:port: %s", W2A(s).c_str());
        return s;
    }
    Blog("blocked scheme: %s", W2A(scheme).c_str());
    return L"";
}

// 2026-11-29 巡检：地址栏里出现两个协议头，说明是两次输入拼在了一起。
// 实测证据：browser.log 11-26 12:15:32 "https://cn.bing.com/http://127.0.0.1:8899/"、
// 11-26 12:15:55 更乱的 "https://cn.bing.com/http://127http://127.0.0.1:8899/.0.0.1:8899/"、
// 11-29 12:07:58 复测 "https://cn.bing.comhttp://127.0.0.1:8899/"。
// 这类串会被整段当成 host 去解析，内核只能报「域名解析不到」，用户会误以为 DNS / 网络坏了。
// 只在 ? / # 之前找第二个 "://"：查询串里带 http:// 是合法写法（有些登录跳转就这么传参）。
static bool LooksLikeTwoUrls(const std::wstring& s) {
    size_t cut = s.find_first_of(L"?#");
    std::wstring head = (cut == std::wstring::npos) ? s : s.substr(0, cut);
    size_t p1 = head.find(L"://");
    if (p1 == std::wstring::npos) return false;
    return head.find(L"://", p1 + 3) != std::wstring::npos;
}

// 外壳地址栏：只当网址处理，不兜底搜索引擎。内网 → http，公网域名 → https（失败回退 http）；
// 不像网址（空格 / 中文词 / 无点单词）返回空，由调用方提示，不擅自拼搜索引擎。
static std::wstring ResolveUrlInput(const std::wstring& rawIn, std::wstring* fallback) {
    LoadConfig();
    std::wstring in = NormalizeUrl(rawIn);
    if (fallback) fallback->clear();
    if (in.empty()) return L"";
    // 没有协议头但以斜杠开头（"/cn.bing.com"）：补协议时会变成 https:///cn.bing.com 空主机畸形地址
    while (!in.empty() && in[0] == L'/') in.erase(0, 1);
    in = Trim(in);
    if (in.empty()) return L"";
    std::wstring low = Lower(in);
    if (StartsWith(low, L"http://") || StartsWith(low, L"https://") || StartsWith(low, L"about:")) {
        return in;
    }
    if (in.find(L' ') != std::wstring::npos) return L"";   // 带空格是搜索词，不当网址
    std::wstring host = in;
    size_t slash = host.find_first_of(L"/?#");
    if (slash != std::wstring::npos) host = host.substr(0, slash);
    std::wstring hostOnly = host;
    if (hostOnly.rfind(L':') != std::wstring::npos && hostOnly.find(L']') == std::wstring::npos)
        hostOnly = hostOnly.substr(0, hostOnly.rfind(L':'));
    if (LooksLikeIntranetHost(hostOnly)) return L"http://" + in;
    if (in.find(L'.') != std::wstring::npos) {
        if (fallback) *fallback = L"http://" + in;   // https 打不开就回退 http
        return L"https://" + in;
    }
    return L"";   // 单词 / 中文等不像域名：不拼搜索引擎
}

// 首页内搜索框：只走当前所选引擎，固定为搜索词，不做内网/直连判断。
static std::wstring ResolveSearchInput(const std::wstring& rawIn) {
    LoadConfig();
    std::wstring in = Trim(rawIn);
    if (in.empty()) return L"";
    return SearchUrl(in);
}

static std::wstring WhyText(COREWEBVIEW2_WEB_ERROR_STATUS st) {
    switch (st) {
        case COREWEBVIEW2_WEB_ERROR_STATUS_DISCONNECTED: return L"网络断开了";
        case COREWEBVIEW2_WEB_ERROR_STATUS_CANNOT_CONNECT: return L"连不上这个地址（服务没开 / 端口不对 / 不在同一网段）";
        case COREWEBVIEW2_WEB_ERROR_STATUS_HOST_NAME_NOT_RESOLVED: return L"域名解析不到（DNS 查不到这台主机）";
        case COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_IS_INVALID: return L"网站证书无效（内网自签证书常见，可改用 http://）";
        case COREWEBVIEW2_WEB_ERROR_STATUS_TIMEOUT: return L"等太久没响应";
        case COREWEBVIEW2_WEB_ERROR_STATUS_SERVER_UNREACHABLE: return L"服务器不可达";
        case COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED: return L"请求被取消";
        case COREWEBVIEW2_WEB_ERROR_STATUS_REDIRECT_FAILED: return L"跳转失败";
        case COREWEBVIEW2_WEB_ERROR_STATUS_UNEXPECTED_ERROR: return L"未知错误";
        case COREWEBVIEW2_WEB_ERROR_STATUS_CONNECTION_ABORTED: return L"连接被中断（服务没响应 / 端口没开）";
        case COREWEBVIEW2_WEB_ERROR_STATUS_VALID_AUTHENTICATION_CREDENTIALS_REQUIRED: return L"这个页面需要登录凭据";
        case COREWEBVIEW2_WEB_ERROR_STATUS_ERROR_HTTP_INVALID_SERVER_RESPONSE: return L"服务器返回了无效响应";
        default: return L"加载失败（服务没开 / 端口不对 / 网络不通）";
    }
}

// ---------------------------------------------------------------- 页面（首页 / 错误页）
// 视觉与大橘本体一致：浅色玻璃底、微软雅黑、深灰字、橘色只做点缀。
static std::wstring EscapeHtml(const std::wstring& s);
static std::wstring WallpaperBg();
static std::wstring ShortHost(const std::wstring& u);
static void ReplaceAll(std::wstring& s, const std::wstring& from, const std::wstring& to);
// 暗色规则定义在文件后部（SceneDarkCssText），这里先声明，首页/列表页共用同一份
static std::wstring SceneDarkCssText();
static std::wstring HomeHtml() {
    LoadConfig();
    std::wstring h = LR"HTML(<!doctype html><html lang="zh-CN"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>大橘浏览器</title>
<style>
html,body{margin:0;padding:0;overflow:hidden}
*{box-sizing:border-box}
body{height:100vh;background:__BG__;
font-family:"Microsoft YaHei UI","Microsoft YaHei",system-ui,sans-serif;color:#3C3C3C;
display:flex;align-items:center;justify-content:center;padding:28px}
.wrap{width:100%;max-width:720px}
.hero{display:flex;align-items:center;gap:14px;margin-bottom:14px}
.logo{width:56px;height:56px;border-radius:22px;background:#FFFFFF;border:1px solid rgba(0,0,0,.06);
box-shadow:0 6px 18px rgba(0,0,0,.08);display:flex;align-items:center;justify-content:center;flex:none;overflow:hidden}
.logo img{width:100%;height:100%;object-fit:cover;border-radius:21px;display:block}
h1{margin:0;font-size:22px;font-weight:700;color:#462D14;letter-spacing:.3px}
.hint{margin:0 0 14px 4px;font-size:12px;color:#9B8C7C}
.gobar{display:flex;gap:8px;align-items:center;margin:0 0 22px}
.gobar input{flex:1;height:42px;border-radius:999px;border:1px solid rgba(235,140,70,.45);
background:rgba(255,255,255,.95);padding:0 18px;font-size:14px;color:#3C3C3C;outline:0;
box-shadow:0 4px 14px rgba(0,0,0,.05)}
.gobar input:focus{border-color:#EB783C;box-shadow:0 6px 18px rgba(235,120,60,.18)}
.gobar button{height:42px;padding:0 20px;border:0;border-radius:999px;background:#EB783C;color:#fff;
font-size:14px;cursor:pointer}
.gobar button:hover{background:#D9672C}
.grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(150px,1fr));gap:10px}
a.card{display:block;padding:14px 16px;border-radius:18px;background:rgba(255,255,255,.9);
border:1px solid rgba(235,140,70,.35);text-decoration:none;color:#3C3C3C;transition:.16s}
a.card:hover{transform:translateY(-2px);border-color:#EB783C;box-shadow:0 10px 22px rgba(0,0,0,.08)}
a.card b{display:block;font-size:14px;color:#462D14}
a.card span{display:block;font-size:11px;color:#8E8E8E;margin-top:3px}
.rsec{margin-top:22px}
.rtitle{font-size:12px;color:#9B8C7C;margin:0 0 8px 2px}
.rrow{display:flex;flex-wrap:wrap;gap:8px}
a.rc{font-size:12px;padding:6px 12px;border-radius:999px;background:rgba(255,255,255,.86);
border:1px solid rgba(235,140,70,.28);color:#6B4A2E;text-decoration:none;
max-width:180px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
a.rc:hover{border-color:#EB783C;color:#B4562A}
</style></head><body><div class="wrap">
<div class="hero"><div class="logo">
<img src="data:image/png;base64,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" alt="大橘">
</div><div><h1>大橘浏览器</h1></div></div>
<p class="hint">输入关键词，回车就能搜</p>
<div class="gobar"><input id="gq" placeholder="输入关键词，回车搜索"><button id="gb">搜索</button></div>
<div class="grid">
__CARDS__
</div>
__RECENT__
</div>
<script>
(function(){var q=document.getElementById('gq'),b=document.getElementById('gb');
function go(){var v=q.value.trim();if(!v)return;window.chrome.webview.postMessage('search:'+v);}
q.addEventListener('keydown',function(e){if(e.key==='Enter'){e.preventDefault();go();}});
b.addEventListener('click',go);
})();
</script>
</body></html>)HTML";
    ReplaceAll(h, L"__BG__", WallpaperBg());
    std::wstring cards;
    for (const auto& sc : g_cfg.shortcuts) {
        std::wstring url = sc.url;
        if (url.find(L"://") == std::wstring::npos) url = L"https://" + url;
        cards += L"<a class=\"card\" href=\"" + EscapeHtml(url) + L"\"><b>" +
                 EscapeHtml(sc.name) + L"</b><span>" + EscapeHtml(ShortHost(url)) + L"</span></a>";
    }
    ReplaceAll(h, L"__CARDS__", cards);

    // 最近访问：从历史尾部取不重复的 6 条，做成一行小胶囊（首页不再只是几个固定快捷方式）
    // 无痕标签页：这一行（底部“最近访问”栏）直接不生成，页面上不留任何之前浏览过的痕迹。
    std::wstring recent;
    if (g_tabIncognito || g_cfg.incognito) {
        recent = L"<div class=\"rsec\"><div class=\"rtitle\">◐ 无痕浏览：不记录历史，也不显示最近访问</div></div>";
    } else if (!g_cfg.hist.empty()) {
        std::vector<std::wstring> seen, lines;
        for (size_t i = g_cfg.hist.size(); i-- > 0 && lines.size() < 6;) {
            auto parts = SplitW(g_cfg.hist[i], L'|');
            if (parts.empty() || parts[0].empty()) continue;
            std::wstring u = parts[0];
            if (u.find(L"://") == std::wstring::npos) continue;
            bool dup = false;
            for (const auto& s : seen) if (s == u) { dup = true; break; }
            if (dup) continue;
            seen.push_back(u);
            std::wstring t = parts.size() >= 2 && !parts[1].empty() ? parts[1] : ShortHost(u);
            lines.push_back(L"<a class=\"rc\" href=\"" + EscapeHtml(u) + L"\">" + EscapeHtml(t) + L"</a>");
        }
        if (!lines.empty()) {
            recent = L"<div class=\"rsec\"><div class=\"rtitle\">最近访问</div><div class=\"rrow\">";
            for (const auto& l : lines) recent += l;
            recent += L"</div></div>";
        }
    }
    ReplaceAll(h, L"__RECENT__", recent);
    // 经典（标准）档：首页去掉大橘商标 logo 与品牌标题，只留搜索与卡片（用户明确要求）
    if (g_scene == 0)
        ReplaceAll(h, L"</head>", L"<style id=\"djHero\">.hero{display:none !important}</style></head>");
    // 精简文字：首页只留 logo、搜索框和卡片，说明型文字全不画
    if (g_cfg.hideText)
        ReplaceAll(h, L"</head>", L"<style>.hint,.rtitle{display:none !important}.hero h1{display:none !important}</style></head>");
    // GitHub / 夜间情景：首页也换暗色，否则外壳暗、内容白，像两个世界拼在一起
    if (g_scene == 2 || g_scene == 4) {
        std::wstring dark = L"<style id=\"djDark\">" + SceneDarkCssText() + L"</style>";
        ReplaceAll(h, L"</head>", dark + L"</head>");
    }
    return h;
}

// 内置页统一暗色补丁：收藏 / 下载 / 历史 / 标签总览 / 错误页 / 证书页等由内核渲染的页面
// 也要跟着情景模式走，否则外壳暗、页面亮，像两个世界拼在一起
// 暗色规则的唯一来源：生成时注入与运行中切档（BrowserApplySceneLive）都从这里取，
// 两处若各写一份，迟早会走样（首页与列表页原来就各自维护过一份）。
static std::wstring SceneDarkCssText() {
    return L"html,body{background:#0D1117 !important;color:#C9D1D9 !important}"
        L"h1,h2,h3,h4,b,strong,.head b,.row b,.card b{color:#E6EDF3 !important}"
        L"span,p,label,small,.empty,.row span,.hint,.rtitle,.card span{color:#8B949E !important}"
        L".row,.card,.box,.panel,.item,a.card,a.rc{background:#161B22 !important;border-color:#30363D !important}"
        L"a.card,a.rc{color:#C9D1D9 !important}"
        L"a.card:hover,a.rc:hover{border-color:#58A6FF !important}"
        L".logo{background:#161B22 !important;border-color:#30363D !important}"
        L".dot{background:#1C2430 !important;color:#58A6FF !important}"
        L"button{background:#21262D !important;border-color:#30363D !important;color:#C9D1D9 !important}"
        L"button:hover{background:#30363D !important;border-color:#8B949E !important;color:#E6EDF3 !important}"
        L"button.main{background:#238636 !important;border-color:#238636 !important;color:#fff !important}"
        L".gobar button{background:#238636 !important;border-color:#238636 !important;color:#fff !important}"
        L".gobar button:hover{background:#2EA043 !important;border-color:#2EA043 !important}"
        L"input,select,textarea,.gobar input{background:#0D1117 !important;border-color:#30363D !important;color:#C9D1D9 !important}"
        L"a{color:#58A6FF !important}hr{border-color:#30363D !important}"
        // 设置页专用结构（.sec/.opt/.note/.ghost/表格）：并入同一份，切档即时改色才齐全
        L"h2,.sec h2,.nm{color:#E6EDF3 !important}"
        L".sec{background:#161B22 !important;border-color:#30363D !important;box-shadow:none !important}"
        L".opt{background:#161B22 !important;border-color:#30363D !important;color:#C9D1D9 !important}"
        L".note,.ur{color:#8B949E !important}"
        L".add input,.solidIn input,.urlIn{background:#0D1117 !important;border-color:#30363D !important;color:#C9D1D9 !important}"
        L".ghost{background:#21262D !important;border-color:#30363D !important;color:#C9D1D9 !important}"
        L"table{color:#C9D1D9 !important}";
}
static std::wstring ApplySceneCss(std::wstring h) {
    if (!(g_scene == 2 || g_scene == 4)) return h;
    size_t p = h.find(L"</head>");
    if (p == std::wstring::npos) return h;
    h.insert(p, L"<style id=\"djDark\">" + SceneDarkCssText() + L"</style>");
    return h;
}

static std::wstring EscapeJs(const std::wstring& s) {    std::wstring o;
    for (wchar_t c : s) {
        if (c == L'\\') o += L"\\\\";
        else if (c == L'"') o += L"\\\"";
        else if (c == L'\n') o += L"\\n";
        else if (c == L'\r') o += L"";
        else o += c;
    }
    return o;
}

// HTML 属性 / 文本转义（快捷方式名与网址来自用户配置，必须过滤）
static std::wstring EscapeHtml(const std::wstring& s) {    std::wstring o;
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

static std::wstring WallpaperBg() {    if (g_cfg.wallpaper == L"preset2") return L"#EAF2FB";    if (g_cfg.wallpaper == L"preset3") return L"#FBEFE3";
    if (g_cfg.wallpaper == L"solid") {
        if (g_cfg.solid.size() == 7 && g_cfg.solid[0] == L'#') return g_cfg.solid;
        return L"#FAFAFC";
    }
    return L"#FAFAFC";
}

// 卡片副标题：去掉 scheme 后的短域名
static std::wstring ShortHost(const std::wstring& u) {
    std::wstring h = u;
    size_t p = h.find(L"://");
    if (p != std::wstring::npos) h = h.substr(p + 3);
    size_t slash = h.find(L'/');
    if (slash != std::wstring::npos) h = h.substr(0, slash);
    return h.empty() ? u : h;
}

static void ReplaceAll(std::wstring& s, const std::wstring& from, const std::wstring& to) {
    if (from.empty()) return;
    size_t p = 0;
    while ((p = s.find(from, p)) != std::wstring::npos) {
        s.replace(p, from.size(), to);
        p += to.size();
    }
}

static std::wstring ErrorHtml(const std::wstring& url, const std::wstring& why) {
    std::wstring h =
LR"HTML(<!doctype html><html><head><meta charset="utf-8"><title>打不开</title>
<style>html,body{margin:0;padding:0;overflow:hidden}
body{height:100vh;display:flex;align-items:center;justify-content:center;background:#FAFAFC;
font-family:"Microsoft YaHei UI",sans-serif;color:#3C3C3C}
.box{max-width:600px;padding:28px 30px;border-radius:16px;background:#fff;border:1px solid rgba(235,140,70,.35);
box-shadow:0 14px 38px rgba(0,0,0,.10)}
.dot{width:54px;height:54px;border-radius:15px;background:#FFF3E2;color:#EB783C;display:flex;
align-items:center;justify-content:center;font-size:27px;margin-bottom:14px}
h2{margin:0 0 10px;font-size:18px;color:#462D14}p{font-size:13px;line-height:1.9;color:#5A5A5A;word-break:break-all}
b{color:#EB783C}
.btns{margin-top:18px;display:flex;gap:10px}
.btns button{flex:1 1 0;height:38px;margin:0;padding:0 16px;border:1px solid #C88C5A;border-radius:10px;
background:#fff;color:#3C3C3C;font:14px "Microsoft YaHei UI",sans-serif;cursor:pointer;
display:flex;align-items:center;justify-content:center}
.btns button:hover{border-color:#EB783C;background:#F2D6B2;color:#EB783C}</style>
</head><body><div class="box"><div class="dot">喵</div>
<h2>这个页面打不开</h2><p>地址：<b id="u"></b></p><p>原因：<span id="w"></span></p>
<p>内网地址请确认机器连在公司/家里网络、端口没写错；外网地址可能是当前网络不通。</p>
<div class="btns"><button onclick="window.chrome.webview.postMessage('retry')">再试一次</button>
<button onclick="window.chrome.webview.postMessage('home')">回首页</button></div>
</div><script>
document.getElementById('u').textContent=decodeURIComponent("__URL__");
document.getElementById('w').textContent=decodeURIComponent("__WHY__");
</script></body></html>)HTML";
    // 2026-11-29 巡检：UrlEncode 把空格编成 '+'，而页面用 decodeURIComponent 还原（它只认 %XX，
    // 不把 '+' 当空格），于是错误页的“原因”里所有空格都显示成加号。实测截图证据：
    // "域名解析不到（DNS+查不到这台主机）"、"服务没响应+/+端口没开"。
    // 这里把 '+' 换成 %20，JS 解码后就恢复成空格；只动错误页的这两处，不影响搜索词编码。
    std::wstring u = UrlEncode(url), w = UrlEncode(why);
    ReplaceAll(u, L"+", L"%20");
    ReplaceAll(w, L"+", L"%20");
    u = EscapeJs(u); w = EscapeJs(w);
    size_t p1 = h.find(L"__URL__");
    if (p1 != std::wstring::npos) h.replace(p1, 7, u);
    size_t p2 = h.find(L"__WHY__");
    if (p2 != std::wstring::npos) h.replace(p2, 7, w);
    return ApplySceneCss(h);
}

// 下载端点识别：路径（去掉 query）以安装包/压缩包后缀结尾即视作“下载地址”而非网页。
// 这类地址本来就渲染不出网页，直接给错误页会误伤（豆包官网“下载电脑版”就是这样）。
static bool LooksLikeDownloadUrl(const std::wstring& u) {
    std::wstring low = Lower(u);
    size_t q = low.find_first_of(L"?#");
    std::wstring p = (q == std::wstring::npos) ? low : low.substr(0, q);
    static const wchar_t* exts[] = { L".exe", L".msi", L".zip", L".7z", L".rar", L".apk",
                                     L".dmg", L".pkg", L".deb", L".rpm", L".iso", L".cab" };
    for (const wchar_t* e : exts) {
        size_t n = wcslen(e);
        if (p.size() >= n && p.compare(p.size() - n, n, e) == 0) return true;
    }
    return false;
}

// 下载地址没被内核当下载处理时的兜底页：给出可点的“用系统浏览器打开下载”
static std::wstring DownloadHtml(const std::wstring& url) {
    std::wstring h =
LR"HTML(<!doctype html><html><head><meta charset="utf-8"><title>下载地址</title>
<style>html,body{margin:0;padding:0;overflow:hidden}
body{height:100vh;display:flex;align-items:center;justify-content:center;background:#FAFAFC;
font-family:"Microsoft YaHei UI",sans-serif;color:#3C3C3C}
.box{max-width:600px;padding:28px 30px;border-radius:16px;background:#fff;border:1px solid rgba(235,140,70,.35);
box-shadow:0 14px 38px rgba(0,0,0,.10)}
.dot{width:54px;height:54px;border-radius:15px;background:#FFF3E2;color:#EB783C;display:flex;
align-items:center;justify-content:center;font-size:27px;margin-bottom:14px}
h2{margin:0 0 10px;font-size:18px;color:#462D14}p{font-size:13px;line-height:1.9;color:#5A5A5A;word-break:break-all}
.btns{margin-top:18px;display:flex;gap:10px}
.btns button{flex:1 1 0;height:38px;margin:0;padding:0 16px;border:1px solid #C88C5A;border-radius:10px;
background:#fff;color:#3C3C3C;font:14px "Microsoft YaHei UI",sans-serif;cursor:pointer;
display:flex;align-items:center;justify-content:center}
.btns button:hover{border-color:#EB783C;background:#F2D6B2;color:#EB783C}</style>
</head><body><div class="box"><div class="dot">喵</div>
<h2>这是下载地址，不是网页</h2><p>地址：<b id="u"></b></p>
<p>大橘会直接把它存到“下载”文件夹；万一内核没接住，点下面按钮用系统下载。</p>
<div class="btns"><button id="dl">用系统下载</button>
<button onclick="window.chrome.webview.postMessage('home')">回首页</button></div>
</div><script>
document.getElementById('u').textContent=decodeURIComponent("__URL__");
document.getElementById('dl').onclick=function(){window.chrome.webview.postMessage('extdl:'+decodeURIComponent("__URL__"));};
</script></body></html>)HTML";
    std::wstring u = EscapeJs(UrlEncode(url));
    size_t p = h.find(L"__URL__");
    if (p != std::wstring::npos) h.replace(p, 7, u);
    return ApplySceneCss(h);
}

// ---------------------------------------------------------------- 内置视图（收藏 / 下载 / 历史）
// 记录全部落在 browser.ini（fav / dl / hist 三类行），重启后仍在。
static std::wstring TimeText(const std::wstring& msStr) {
    long long ms = _wtoi64(msStr.c_str());
    if (ms <= 0) return L"";
    ULARGE_INTEGER u; u.QuadPart = (ULONGLONG)ms * 10000ULL + 116444736000000000ULL;
    FILETIME ft; ft.dwLowDateTime = (DWORD)u.LowPart; ft.dwHighDateTime = (DWORD)u.HighPart;
    SYSTEMTIME st{}; FileTimeToSystemTime(&ft, &st);
    wchar_t b[64];
    swprintf(b, 64, L"%02d-%02d %02d:%02d", st.wMonth, st.wDay, st.wHour, st.wMinute);
    return b;
}

static long long NowMs() {
    FILETIME ft; GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u; u.LowPart = ft.dwLowDateTime; u.HighPart = ft.dwHighDateTime;
    return (long long)((u.QuadPart - 116444736000000000ULL) / 10000ULL);
}

static std::wstring FileSizeText(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA d{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &d)) return L"";
    unsigned long long sz = ((unsigned long long)d.nFileSizeHigh << 32) | d.nFileSizeLow;
    wchar_t b[64];
    if (sz >= 1024ULL * 1024) swprintf(b, 64, L"%.1f MB", (double)sz / (1024.0 * 1024.0));
    else if (sz >= 1024) swprintf(b, 64, L"%.0f KB", (double)sz / 1024.0);
    else swprintf(b, 64, L"%llu B", sz);
    return b;
}

// 列表页公共外壳：标题 + 顶部动作按钮 + 行列表
static std::wstring ListPage(const std::wstring& title, const std::wstring& icon,
                             const std::wstring& actions, const std::wstring& rows,
                             const std::wstring& empty) {
    std::wstring h =
LR"HTML(<!doctype html><html><head><meta charset="utf-8"><title>__T__</title>
<style>html,body{margin:0;padding:0;overflow:auto}
*{box-sizing:border-box}
body{min-height:100vh;background:#FAFAFC;font-family:"Microsoft YaHei UI",sans-serif;color:#3C3C3C;padding:26px 30px}
.head{display:flex;align-items:center;gap:10px;margin-bottom:6px}
.dot{width:38px;height:38px;border-radius:11px;background:#FFF3E2;color:#EB783C;display:flex;
align-items:center;justify-content:center;font-size:20px}
h2{margin:0;font-size:19px;color:#462D14}
.acts{display:flex;gap:8px;margin:16px 0 18px;flex-wrap:wrap}
button{padding:8px 16px;border:1px solid #C88C5A;border-radius:10px;background:#fff;color:#3C3C3C;
font:13px "Microsoft YaHei UI",sans-serif;cursor:pointer}
button:hover{border-color:#EB783C;background:#F2D6B2;color:#AB4E1E}
button.main{background:#EB783C;border-color:#EB783C;color:#fff}
button.main:hover{background:#C95E32;border-color:#C95E32;color:#fff}
.row{display:flex;align-items:center;gap:12px;padding:11px 14px;margin-bottom:8px;border-radius:12px;
background:#fff;border:1px solid rgba(235,140,70,.28)}
.row .txt{flex:1;min-width:0}
.row b{display:block;font-size:14px;color:#462D14;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.row span{display:block;font-size:11px;color:#8E8E8E;margin-top:3px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.row button{padding:6px 12px;font-size:12px}
.empty{padding:40px 0;text-align:center;font-size:13px;color:#9B8C7C}</style>
</head><body><div class="head"><div class="dot">__I__</div><h2>__T__</h2></div>
<div class="acts">__A__</div><div id="list">__R__</div></body></html>)HTML";
    ReplaceAll(h, L"__T__", title);
    ReplaceAll(h, L"__I__", icon);
    ReplaceAll(h, L"__A__", actions);
    ReplaceAll(h, L"__R__", rows.empty() ? (L"<div class=\"empty\">" + empty + L"</div>") : rows);
    return ApplySceneCss(h);
}

// 标签总览页的行 HTML（由外壳注入的取数回调生成）
static std::wstring TabListRows() {
    if (!g_tabRowsFn) return L"<div class=\"empty\">标签总览暂不可用。</div>";
    const wchar_t* r = g_tabRowsFn(g_tabCtx);
    return (r && r[0]) ? std::wstring(r) : L"";
}

static std::wstring BuiltinHtml(const std::wstring& kind) {
    LoadConfig();
    if (kind == L"favorites") {
        std::wstring acts;
        std::wstring curUrl = g_curPageUrl, curTitle = g_curPageTitle;
        if (curUrl.find(L"://") != std::wstring::npos) {
            acts += L"<button class=\"main\" onclick=\"addFav()\">收藏当前页</button>";
            acts += L"<script>function addFav(){window.chrome.webview.postMessage('fav:add:'"
                    + EscapeJs(curUrl) + L"|" + EscapeJs(curTitle) + L"');}</script>";
        }
        std::wstring rows;
        for (size_t i = 0; i < g_cfg.favs.size(); ++i) {
            const ShortcutItem& f = g_cfg.favs[i];
            std::wstring idx = std::to_wstring(i);
            rows += L"<div class=\"row\"><div class=\"txt\"><b>" + EscapeHtml(f.name) +
                    L"</b><span>" + EscapeHtml(f.url) + L"</span></div>" +
                    L"<button onclick=\"window.chrome.webview.postMessage('nav:" +
                    EscapeJs(f.url) + L"')\">打开</button>" +
                    L"<button onclick=\"renameFav(" + idx + L",'" + EscapeJs(f.name) + L"')\">改名</button>" +
                    L"<button onclick=\"window.chrome.webview.postMessage('fav:del:" +
                    idx + L"')\">删除</button></div>";
        }
        if (g_cfg.favs.empty()) {
            rows.clear();
        }
        acts += L"<script>function renameFav(i,old){var n=prompt('给这个书签起个新名字',old);"
                L"if(n===null)return;n=n.trim();if(!n)return;"
                L"window.chrome.webview.postMessage('fav:rename:'+i+'|'+n);}</script>";
        return ListPage(L"收藏夹", L"☆", acts, rows, L"还没有收藏。打开网页后点这里的“收藏当前页”。");
    }
    if (kind == L"downloads") {
        std::wstring acts = g_cfg.dls.empty() ? L""
            : L"<button onclick=\"window.chrome.webview.postMessage('dl:clear:1')\">清空记录</button>";
        std::wstring rows;
        for (size_t i = g_cfg.dls.size(); i-- > 0;) {             // 新的在上
            auto parts = SplitW(g_cfg.dls[i], L'|');
            if (parts.size() < 2) continue;
            std::wstring name = parts[0], path = parts[1];
            std::wstring meta = TimeText(parts.size() >= 3 ? parts[2] : L"");
            std::wstring sz = FileSizeText(path);
            if (!sz.empty()) meta = (meta.empty() ? sz : (meta + L" · " + sz));
            std::wstring idx = std::to_wstring(i);
            rows += L"<div class=\"row\"><div class=\"txt\"><b>" + EscapeHtml(name) +
                    L"</b><span>" + EscapeHtml(path) + L"</span><span>" + EscapeHtml(meta) + L"</span></div>" +
                    L"<button onclick=\"window.chrome.webview.postMessage('dl:open:" + idx + L"')\">打开</button>" +
                    L"<button onclick=\"window.chrome.webview.postMessage('dl:dir:" + idx + L"')\">文件夹</button></div>";
        }
        return ListPage(L"下载", L"↓", acts, rows, L"还没有下载记录。点网页里的下载链接，文件会存到本机“下载”目录。");
    }
    if (kind == L"history") {
        std::wstring acts = g_cfg.hist.empty() ? L""
            : L"<button onclick=\"window.chrome.webview.postMessage('hist:clear:1')\">清空历史</button>";
        if (!g_cfg.hist.empty())
            acts = L"<input id=\"hq\" placeholder=\"搜索历史：标题或网址\" oninput=\"hfilt()\" "
                   L"style=\"flex:1;min-width:200px;border:1px solid #EBD3BE;border-radius:10px;"
                   L"padding:7px 12px;font:13px 'Microsoft YaHei UI',sans-serif;outline:0\">" + acts;
        std::wstring rows;
        int shown = 0;
        std::wstring lastDay;
        for (size_t i = g_cfg.hist.size(); i-- > 0 && shown < 200;) {
            auto parts = SplitW(g_cfg.hist[i], L'|');
            if (parts.size() < 1 || parts[0].empty()) continue;
            std::wstring url = parts[0], title = parts.size() >= 2 ? parts[1] : L"";
            std::wstring meta = parts.size() >= 3 ? TimeText(parts[2]) : L"";
            if (title.empty()) title = ShortHost(url);
            std::wstring day = meta.size() >= 5 ? meta.substr(0, 5) : L"";   // “MM-DD”，按天分组的标题
            if (!day.empty() && day != lastDay) {
                lastDay = day;
                rows += L"<div class=\"hday\" style=\"margin:14px 0 6px;font-size:12px;color:#A98B70;letter-spacing:.5px\">" +
                        EscapeHtml(day) + L"</div>";
            }
            std::wstring key = title + L" " + url;
            rows += L"<div class=\"row hrow\" data-k=\"" + EscapeHtml(key) +
                    L"\"><div class=\"txt\"><b>" + EscapeHtml(title) +
                    L"</b><span>" + EscapeHtml(url) + L"</span><span>" + EscapeHtml(meta) + L"</span></div>" +
                    L"<button onclick=\"window.chrome.webview.postMessage('nav:" + EscapeJs(url) + L"')\">打开</button></div>";
            ++shown;
        }
        if (shown > 0) {
            // 页内过滤：纯前端筛，不打服务器、不重载页面
            rows += L"<div id=\"hnone\" class=\"empty\" style=\"display:none\">没有匹配的记录。</div>"
                    L"<script>function hfilt(){var q=document.getElementById('hq').value.toLowerCase();"
                    L"var rs=document.querySelectorAll('.hrow');var n=0;"
                    L"var ds=document.querySelectorAll('.hday');for(var j=0;j<ds.length;j++){ds[j].style.display=q?'none':'';}"
                    L"for(var i=0;i<rs.length;i++){var k=(rs[i].getAttribute('data-k')||'').toLowerCase();"
                    L"var m=!q||k.indexOf(q)>=0;rs[i].style.display=m?'':'none';if(m)n++;}"
                    L"document.getElementById('hnone').style.display=n?'none':'';}</script>";
        }
        return ListPage(L"历史记录", L"▤", acts, rows, L"还没有访问记录。");
    }
    if (kind == L"incognito") {
        std::wstring acts = g_cfg.incognito
            ? L"<button class=\"main\" onclick=\"window.chrome.webview.postMessage('incognito:0')\">关闭无痕模式</button>"
            : L"<button class=\"main\" onclick=\"window.chrome.webview.postMessage('incognito:1')\">开启无痕模式</button>";
        acts += L"<button onclick=\"window.chrome.webview.postMessage('home')\">返回新标签页</button>";
        std::wstring rows = std::wstring(L"<div class=\"empty\">当前状态：") +
            (g_cfg.incognito ? L"<b>已开启</b>（不写浏览历史；下载与收藏照常记录）"
                             : L"<b>已关闭</b>（正常记录浏览历史与下载条目）") + L"</div>";
        return ListPage(L"无痕浏览", L"◐", acts, rows, L"");
    }
    if (kind == L"workspace") {
        std::wstring acts = L"<button class=\"main\" onclick=\"window.chrome.webview.postMessage('tab:new')\">新建标签页</button>"
                            L"<button onclick=\"window.chrome.webview.postMessage('tab:refresh')\">刷新列表</button>";
        std::wstring rows = TabListRows();
        return ListPage(L"工作区 · 标签总览", L"▦", acts, rows,
                        L"还没有打开的标签页。");
    }
    // 兜底：未知视图给一个能回去的说明页
    return ListPage(L"大橘浏览器", L"喵",
                    L"<button onclick=\"window.chrome.webview.postMessage('home')\">返回新标签页</button>",
                    L"<div class=\"empty\">这个视图还没有内容。</div>", L"");
}

// ---------------------------------------------------------------- 设置页（第 1 批）
static std::wstring SettingsHtml() {
    LoadConfig();
    struct Eng { const wchar_t* key; const wchar_t* label; };
    const Eng engs[] = { { L"bing", L"必应中国" }, { L"baidu", L"百度" }, { L"sogou", L"搜狗" },
                          { L"custom", L"自定义" } };
    std::wstring engHtml;
    for (const auto& e : engs) {
        std::wstring ck = (g_cfg.engine == e.key) ? L" checked" : L"";
        engHtml += L"<label class=\"opt\"><input type=\"radio\" name=\"engine\" value=\"" +
                   std::wstring(e.key) + L"\"" + ck + L" onchange=\"send('engine:'+this.value)\">" +
                   std::wstring(e.label) + L"</label>";
    }
    std::wstring engUrlEsc = EscapeHtml(g_cfg.engineurl);
    engHtml += L"<input id=\"engUrl\" class=\"urlIn\" value=\"__ENGURL__\""
               L" onchange=\"send('engineurl:'+this.value)\">";
    ReplaceAll(engHtml, L"__ENGURL__", engUrlEsc);
    struct Wp { const wchar_t* key; const wchar_t* label; };
    const Wp wps[] = { { L"preset1", L"暖白" }, { L"preset2", L"淡蓝" },
                        { L"preset3", L"淡橘" }, { L"solid", L"纯色" } };
    std::wstring wpHtml;    for (const auto& w : wps) {
        std::wstring ck = (g_cfg.wallpaper == w.key) ? L" checked" : L"";
        wpHtml += L"<label class=\"opt\"><input type=\"radio\" name=\"wp\" value=\"" +
                  std::wstring(w.key) + L"\"" + ck + L" onchange=\"send('wallpaper:'+this.value)\">" +
                  std::wstring(w.label) + L"</label>";
    }
    std::wstring scRows;
    for (size_t i = 0; i < g_cfg.shortcuts.size(); ++i) {        const auto& sc = g_cfg.shortcuts[i];
        scRows += L"<div class=\"row\"><span class=\"nm\">" + EscapeHtml(sc.name) + L"</span><span class=\"ur\">" +
                  EscapeHtml(sc.url) + L"</span><button class=\"del\" onclick=\"send('shortcut-del:" +
                  std::to_wstring(i) + L"')\">删除</button></div>";
    }
    // 证书放行摘要：条数 + 前几个站点（设置页一眼能看到自己放行过谁）
    CertAllowLoad();
    std::wstring certLine;
    if (CertAllowCount() > 0)
        certLine = std::to_wstring(CertAllowCount()) + L" 条 · " + CertAllowSummary();
    else
        certLine = L"无";

    std::wstring h = LR"HTML(<!doctype html><html lang="zh-CN"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>大橘浏览器设置</title>
<style>
html,body{margin:0;padding:0;overflow:hidden}
*{box-sizing:border-box}
body{height:100vh;background:__BG__;font-family:"Microsoft YaHei UI",sans-serif;color:#3C3C3C;
display:flex;align-items:center;justify-content:center;padding:24px}
.wrap{width:100%;max-width:680px;max-height:100%;overflow:auto}
h1{font-size:21px;color:#462D14;margin:0 0 18px}
.sec{background:rgba(255,255,255,.92);border:1px solid rgba(235,140,70,.3);border-radius:14px;
padding:16px 18px;margin-bottom:14px;box-shadow:0 8px 22px rgba(0,0,0,.06)}
.sec h2{font-size:15px;color:#462D14;margin:0 0 12px}
.opts{display:flex;flex-wrap:wrap;gap:10px}
.opt{display:flex;align-items:center;gap:6px;font-size:13px;background:#FFF7F0;
border:1px solid #EBD3BE;border-radius:9px;padding:8px 12px;cursor:pointer}
.opt input{accent-color:#EB783C}
.row{display:flex;align-items:center;gap:10px;padding:8px 0;border-bottom:1px dashed #EBD3BE}
.row:last-child{border-bottom:0}
.nm{width:110px;font-size:13px;color:#462D14;flex:none}
.ur{flex:1;font-size:12px;color:#8E8E8E;word-break:break-all}
.del{border:1px solid #C88C5A;background:#fff;color:#EB783C;border-radius:8px;padding:5px 12px;
font:12px "Microsoft YaHei UI",sans-serif;cursor:pointer;flex:none}
.del:hover{background:#F2D6B2}
.add{display:flex;gap:8px;margin-top:10px}
.add input{flex:1;border:1px solid #EBD3BE;border-radius:9px;padding:8px 10px;font:13px "Microsoft YaHei UI",sans-serif;outline:0}
.add input:focus{border-color:#EB783C}
.btns{display:flex;gap:10px;margin-top:6px}
.btn{border:0;border-radius:10px;padding:10px 18px;font:14px "Microsoft YaHei UI",sans-serif;cursor:pointer}
.primary{background:#EB783C;color:#fff}
.ghost{background:#fff;border:1px solid #C88C5A;color:#3C3C3C}
.danger{background:#FFF0EC;border:1px solid #E8A79A;color:#C0492F}
.note{font-size:12px;color:#8E8E8E;margin-top:8px;line-height:1.7}
.solidIn{margin-top:10px}
.solidIn input{border:1px solid #EBD3BE;border-radius:9px;padding:7px 10px;font:13px "Microsoft YaHei UI",sans-serif;width:120px;outline:0}
.urlIn{border:1px solid #EBD3BE;border-radius:9px;padding:7px 10px;font:13px "Microsoft YaHei UI",sans-serif;flex:1;min-width:220px;outline:0}
</style></head><body><div class="wrap">
<h1>大橘浏览器设置</h1>

<div class="sec"><h2>默认搜索引擎</h2><div class="opts">__ENG__</div></div>

<div class="sec"><h2>外观 · 新标签页壁纸</h2><div class="opts">__WP__</div>
<div class="solidIn"><input id="solid" value="__SOLID__" placeholder="#FAFAFC"
onchange="send('solid:'+this.value)"></div>
<div class="opts" style="margin-top:12px"><label class="opt"><input type="checkbox" id="fb" __FBAR__ onchange="send('favbar:'+(this.checked?1:0))">显示书签栏（收藏的网站在地址栏下方常驻）</label></div>
<div class="opts" style="margin-top:10px"><label class="opt"><input type="checkbox" id="ht" __HTXT__ onchange="send('hidetext:'+(this.checked?1:0))">精简文字（隐藏首页标题与说明，只留搜索和卡片）</label></div>
<div class="note">书签栏只在有收藏时出现；点站名直接打开，右键收藏夹页可删除。</div></div>

<div class="sec"><h2>外壳色调（情景模式）</h2><div class="opts">__SCENE__</div>
<div class="note">「深度浏览」纯白、去装饰去棕色；「GitHub」暗色，翻译时保护代码与 fork/commit/pull request 这类术语；「夜间」深灰低亮度；「跟随系统」跟随 Windows 深/浅色设置自动切换。</div></div>

<div class="sec"><h2>快捷方式（新标签页显示）</h2>
__ROWS__
<div class="add"><input id="scName" placeholder=""><input id="scUrl" placeholder="">
<button class="btn ghost" onclick="addShortcut()">添加</button></div></div>

<div class="sec"><h2>启动与标签</h2>
<div class="opts"><label class="opt"><input type="checkbox" id="sess" __SESS__ onchange="send('sessionon:'+(this.checked?1:0))">关面板时记住标签，下次打开接着用</label></div>
<div class="note">开启后：关掉浏览器面板不会丢失打开的网页，下次打开按原样恢复（最多 20 个标签）。</div></div>

<div class="sec"><h2>快捷键</h2>
<table style="width:100%;border-collapse:collapse;font-size:13px;color:#6B4A2E">
<tr><td style="padding:5px 0;width:150px"><b>Ctrl+T</b></td><td>新建标签并聚焦地址栏</td></tr>
<tr><td style="padding:5px 0"><b>Ctrl+Shift+T</b></td><td>恢复刚关闭的标签</td></tr>
<tr><td style="padding:5px 0"><b>Ctrl+W</b></td><td>关闭当前标签（只剩一个时关面板）</td></tr>
<tr><td style="padding:5px 0"><b>Ctrl+Tab</b> / <b>Ctrl+1~9</b></td><td>切下一个标签 / 直切第 N 个</td></tr>
<tr><td style="padding:5px 0"><b>Ctrl+L</b> / <b>F6</b></td><td>聚焦地址栏</td></tr>
<tr><td style="padding:5px 0"><b>Ctrl+D</b></td><td>收藏当前页</td></tr>
<tr><td style="padding:5px 0"><b>Ctrl+R</b> / <b>F5</b></td><td>刷新</td></tr>
<tr><td style="padding:5px 0"><b>Ctrl+F</b></td><td>页内查找（回车跳到下一处）</td></tr>
<tr><td style="padding:5px 0"><b>Ctrl+P</b></td><td>打印 / 另存为 PDF</td></tr>
<tr><td style="padding:5px 0"><b>Ctrl + / - / 0</b></td><td>放大 / 缩小 / 还原</td></tr>
<tr><td style="padding:5px 0"><b>Alt+← / → / Home</b></td><td>后退 / 前进 / 回新标签页</td></tr>
<tr><td style="padding:5px 0"><b>Esc</b></td><td>停止加载 / 地址栏交还焦点</td></tr>
</table></div>

<div class="sec"><h2>隐私 · 无痕模式</h2>
<div class="opts"><label class="opt"><input type="checkbox" id="inco" __INCO__ onchange="send('incognito:'+(this.checked?1:0))">不记录浏览历史（下载记录照常保存）</label></div>
<div class="note">开启后：访问过的网页、下载条目都不再写入本机配置；下载的文件本身照常保存。收藏夹不受影响。</div></div>

<div class="sec"><h2>安全 · 证书放行</h2>
<div class="note" style="margin:0 0 10px">点过「确定访问」的自签 / 不受信任证书会记在这里，重启浏览器仍生效。放行绑定到证书指纹，对方换了证书就要重新确认。</div>
<div class="row"><span class="nm">已放行</span><span class="ur">__CERT__</span>
<button class="del" onclick="send('cert:clearall')">全部清除</button></div></div>

<div class="sec"><h2>网页信息保存</h2>
<div class="btns"><button class="btn danger" onclick="send('clear:all')">一键清空收藏 / 历史 / 下载记录</button></div>
<div class="note">只清本机保存的这三类记录，不动浏览器缓存文件、不动下载好的文件。</div></div>

<div class="btns"><button class="btn primary" onclick="send('home')">返回新标签页</button></div>
</div><script>
function send(m){window.chrome.webview.postMessage(m);}
function addShortcut(){
  var n=document.getElementById('scName').value.trim();
  var u=document.getElementById('scUrl').value.trim();
  if(n&&u){send('shortcut-add:'+n+'|'+u);}
}
</script></body></html>)HTML";
    ReplaceAll(h, L"__BG__", WallpaperBg());
    ReplaceAll(h, L"__ENG__", engHtml);
    ReplaceAll(h, L"__WP__", wpHtml);
    ReplaceAll(h, L"__SOLID__", g_cfg.solid);
    ReplaceAll(h, L"__ROWS__", scRows);
    ReplaceAll(h, L"__CERT__", EscapeHtml(certLine));
    ReplaceAll(h, L"__INCO__", g_cfg.incognito ? L"checked" : L"");
    ReplaceAll(h, L"__FBAR__", g_cfg.favbar ? L"checked" : L"");
    ReplaceAll(h, L"__SESS__", g_cfg.sessionOn ? L"checked" : L"");
    ReplaceAll(h, L"__HTXT__", g_cfg.hideText ? L"checked" : L"");
    {   // 外壳色调：单选，高亮当前记忆档位（6=跟随系统）；只留 5 个真有区别的档
        static const int prefOf[5] = { 0, 1, 2, 4, 6 };
        static const wchar_t* nm[5] = { L"标准", L"深度浏览", L"GitHub", L"夜间", L"跟随系统" };
        std::wstring sc;
        for (int i = 0; i < 5; ++i) {
            sc += std::wstring(L"<label class=\"opt\"><input type=\"radio\" name=\"scn\"") +
                  (prefOf[i] == g_scenePref ? L" checked" : L"") + L" onchange=\"send('scene:" +
                  std::to_wstring(prefOf[i]) + L"')\">" + nm[i] + L"</label>";
        }
        ReplaceAll(h, L"__SCENE__", sc);
    }
    // 暗色档（GitHub / 夜间）：设置页同样换暗色，避免外壳暗、内容白的割裂。
    // 必须用共享的 id="djDark" 块：原来的匿名 <style> 切回浅色档时删不掉，
    // 会出现“明明切到标准档，设置页还停在暗色”的僵尸样式（2026-12-04 实测发现的同类缺陷）
    if (g_scene == 2 || g_scene == 4)
        ReplaceAll(h, L"</head>", L"<style id=\"djDark\">" + SceneDarkCssText() + L"</style></head>");
    return h;
}

// ---------------------------------------------------------------- 面板状态
struct Sheet {    HWND host = nullptr;
    HWND parent = nullptr;
    ICoreWebView2Environment* env = nullptr;   // 环境常驻（懒加载一次）
    ICoreWebView2Controller* ctl = nullptr;
    ICoreWebView2* wv = nullptr;
    bool ready = false;
    bool failed = false;       // 内核没起来
    bool needRuntime = false;  // 系统没装 WebView2 运行时：该引导安装，而非无脑重试（build26.8 补丁新增）
    bool loading = false;
    bool ctlPending = false;
    bool triedFallback = false;
    std::wstring url;          // 当前地址（标题栏可读）
    std::wstring lastInput;    // 最近一次用户输入（重试用）
    std::wstring fallback;     // https 失败后的 http 备选
    std::wstring title = L"大橘浏览器";
    std::wstring err;
    std::wstring lastNavUrl;   // 最近一次真正下发的导航地址（去重节流用）
    DWORD lastNavTick = 0;     // 最近一次导航的 tick（去重节流用）
    int failStreak = 0;        // 连续导航失败次数（熔断用，杜绝失败反复重试刷屏）
    DWORD failFirstTick = 0;   // 本轮连续失败起点（熔断窗口起点）
    int failBurstN = 0;        // build28.7：1 秒内进入失败处理的次数（与 URL 无关的自激硬闸）
    DWORD failBurstTick = 0;   // 硬闸统计窗口起点
    bool navFrozen = false;    // 熔断后冻结自动导航，必须用户手动再点才解冻
    bool builtinNav = false;   // 本次导航是内置字符串页（错误页/首页/设置页），其“成功”不算真实页面成功
    // build28.6-hotfix：内置页身份要“保持住”，不能只在导航瞬间为真。
    // 导航完成事件里 builtinNav 会被清掉，用户随后在内置页（保险箱/AI 接口配置）点按钮时
    // 门禁已经认不出这是自家页面，pw:setup、ai:cfg 全被当真实网页拦掉（实测 browser.log：
    // "webmsg blocked (real page): pw:setup:201658||"，点了创建毫无反应）。
    bool onBuiltin = false;    // 当前显示的页面是宿主自己生成的内置页（真实导航开始即置 false）
    UINT_PTR timer = 0;
    UINT_PTR timerInco = 0;    // 无痕模式重建：旧 controller 关闭后延时重建新 controller
};

static Sheet g_sh;
static bool g_dlPageOpened = false;   // 缺运行时提示下是否已打开过下载页：第一次点＝去下载，再点＝重试
static bool g_comInit = false;
static bool g_wdAutoRetried = false;  // build28.5：看门狗自动重试一次（强杀/残留进程锁住数据目录时能自愈）
static int  g_wdTicks = 0;            // build28.5：看门狗计数。内核冷启动实测要 14 秒，20 秒硬判死会误伤
static void StartBrowser();
// 对外接口（browser.h 也声明）：一个 controller 只能是一种 profile 模式，切无痕要重建
void BrowserSwitchIncognito(bool on, const wchar_t* url);
bool BrowserControllerModeMatches(bool incognito);

static void UpdateBounds() {
    if (!g_sh.ctl || !g_sh.host) return;
    RECT rc; GetClientRect(g_sh.host, &rc);
    if (rc.right <= 0 || rc.bottom <= 0) return;
    // build28.6-hotfix2：宿主进程未声明 DPI 感知，客户区拿到的是被系统虚拟化（÷缩放）的尺寸；
    // 而 WebView2 会按屏幕 DPI（125%）自己放大渲染。两者叠在一起＝内容按 1.25 渲染，
    // 但视口只按虚拟尺寸裁剪 → 页面底部约 20% 永远看不到（fixed bottom:0 的悬浮层、
    // 网页底部按钮、右下角提示卡全部落在屏幕外，实测卡片 rect top≈657 不可见）。
    // 修法：线程临时切到 PerMonitorV2 查出真实 DPI，Bounds 换算成物理像素交给 WebView2，
    // 再把 RasterizationScale 同步成同一倍率 —— 物理像素 ÷ 倍率 = 虚拟尺寸，和控件大小一致。
    UINT dpi = 96;
    typedef UINT(WINAPI* PFN_GetDpiForWindow)(HWND);
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    if (u32) {
        PFN_GetDpiForWindow fn = (PFN_GetDpiForWindow)GetProcAddress(u32, "GetDpiForWindow");
        if (fn) dpi = fn(g_sh.host);
    }
    if (dpi == 0) dpi = 96;
    double sc = (double)dpi / 96.0;
    if (sc < 1.0) sc = 1.0;
    // 实测（1920×1080 / 125%）：WebView2 渲染倍率是 1.25×1.25=1.5625，页面按 1551 CSS 宽布局
    // 却画到 2423 物理宽 → 右侧/底部约 20% 永远在屏幕外（贴右下角的提示卡直接消失、网页右边缘看不全）。
    // 按屏幕倍率把 Bounds 折回 DIP，让渲染面正好等于控件物理尺寸。
    // build29.2：Bounds 不再除以缩放比。宿主进程是 PerMonitorV2（manifest 已声明），客户区 rc 就是物理像素，
    // 而 WebView2 内核自己会按窗口 DPI 放大渲染 —— 再除一次 sc 等于双重缩小：1920 物理宽的窗口只建了
    // 1536 宽的网页控件，右边/下边固定留一条宿主的白（用户看到“一大片空白/黑边”）。
    // 实测（注入 position:fixed;inset:0 红块）：改前红块只铺到 1536×755、innerWidth=1230；改后应铺满 1920。
    RECT wb = { 0, 0, rc.right, rc.bottom };
    g_sh.ctl->put_Bounds(wb);
    ICoreWebView2Controller3* c3 = nullptr;
    bool rasterOk = false;
    if (SUCCEEDED(g_sh.ctl->QueryInterface(IID_ICoreWebView2Controller3, (void**)&c3)) && c3) {
        c3->put_RasterizationScale(sc);
        c3->Release();
        rasterOk = true;
    }
    {
        static int lastW = 0, lastH = 0;
        if (rc.right != lastW || rc.bottom != lastH) {   // 尺寸真变了才打，便于复现最大化/恢复后的错位
            lastW = rc.right; lastH = rc.bottom;
            HWND hw = g_sh.host; RECT hr = { 0 };
            if (hw) GetWindowRect(hw, &hr);
            Blog("wv bounds %dx%d client %dx%d hostwin %dx%d dpi=%u scale=%.2f rasterOk=%d",
                 wb.right, wb.bottom, rc.right, rc.bottom,
                 hr.right - hr.left, hr.bottom - hr.top, dpi, sc, rasterOk ? 1 : 0);
        }
    }
}

static void GoHome();
static void NavToUrl(const std::wstring& raw);
static void NavToSearch(const std::wstring& raw);

// build29.9+ 第四轮：网页跳转按设置走。
// HKCU\Software\DajuPet\WebOpenMode：0 = 留在「大橘浏览器」当前标签（默认），1 = 交给系统默认浏览器。
// 页面里那些「去某处」「下载页」的跳转都从这里出去，口径就只有一个地方。
static void OpenWebBySetting(const std::wstring& u) {
    if (u.empty()) return;
    DWORD v = 0; HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        DWORD sz = sizeof(v), ty = 0;
        if (RegQueryValueExW(k, L"WebOpenMode", nullptr, &ty, (LPBYTE)&v, &sz) != ERROR_SUCCESS) v = 0;
        RegCloseKey(k);
    }
    if (v == 1) { ShellExecuteW(nullptr, L"open", u.c_str(), nullptr, nullptr, SW_SHOWNORMAL); return; }
    NavToUrl(u);      // 默认：就在大橘浏览器里开，不往外抛
}

// 内置字符串页统一入口：NavigatationCompleted 对 NavigateToString 永远报“成功”，
// 若不区分，错误页一渲染就把 failStreak 清零，熔断（15 秒内 3 次）永远达不到。
static void NavBuiltin(const std::wstring& html) {
    if (!g_sh.wv) return;
    // 内置页统一走一遍情景配色：内核渲染的页面（收藏/下载/历史/设置/AI 配置/证书/密码库…）
    // 全部跟随当前档位，避免“外壳暗、内容白”。已自带暗色补丁的页面不重复注入。
    std::wstring page = (html.find(L"id=\"djDark\"") != std::wstring::npos) ? html : ApplySceneCss(html);
    g_sh.builtinNav = true;
    g_sh.onBuiltin = true;      // 内置页身份保持到下一次真实导航为止
    g_curPageUrl.clear(); g_curPageTitle.clear();   // 内置页不算“当前网页”，不允许收藏
    g_sh.wv->NavigateToString(page.c_str());
}

static void ShowErrorPage(const std::wstring& url, const std::wstring& why) {
    // 2026-11-30 巡检：原先 !wv 时静默 return，日志里只剩一行 nav fail、没有 error page，
    // 事后无法判断“错误页没画出来”到底是没 webview 还是渲染失败。这里补一行取证日志。
    if (!g_sh.wv) { Blog("error page skipped: no webview url=%s", W2A(url).c_str()); return; }
    // 2026-11-27 巡检：此前渲染错误页不留痕，日志里 error page 恒为 0，日报统计失真。
    // 这里只补一行取证日志，不改渲染流程。
    Blog("error page url=%s", W2A(url).c_str());
    g_sh.err = why;
    NavBuiltin(ErrorHtml(url, why));
}

// ---------------------------------------------------------------- 事件
struct NavStartEv : Cb<ICoreWebView2NavigationStartingEventHandler> {
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) override {
        // 网络安全：网页自己发起的跳转也只放行 http/https/about，
        // 拦掉 javascript: / file: / data: / vbscript: 这类可被用来读本地文件或执行脚本的地址
        LPWSTR uri = nullptr;
        if (SUCCEEDED(args->get_Uri(&uri)) && uri) {
            std::wstring u = uri;
            CoTaskMemFree(uri);
            std::wstring low = Lower(u);
            bool safe = StartsWith(low, L"http://") || StartsWith(low, L"https://") ||
                        StartsWith(low, L"about:") || StartsWith(low, L"data:text/html");
            if (StartsWith(low, L"http://") || StartsWith(low, L"https://")) {
                g_sh.onBuiltin = false;   // 真实网页：内置页身份到此结束
                g_fillIdx = -1;           // 换站点了，之前那次「填充」询问作废（防跨站误填）
            }
            if (!safe) {
                Blog("nav blocked by scheme: %s", W2A(u).c_str());
                args->put_Cancel(TRUE);
                return S_OK;
            }
        }
        g_sh.loading = true;
        g_sh.err.clear();
        return S_OK;
    }
};

struct NavDoneEv : Cb<ICoreWebView2NavigationCompletedEventHandler> {
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender, ICoreWebView2NavigationCompletedEventArgs* args) override {
        g_sh.loading = false;
        BOOL ok = TRUE;
        args->get_IsSuccess(&ok);
        if (ok) {
            g_sh.triedFallback = false;
            if (g_sh.builtinNav) {    // 内置页渲染成功 ≠ 真实页面打开成功：绝不能清零失败计数
                g_sh.builtinNav = false;
                return S_OK;
            }
            // 2026-12-03 修复：SourceChanged 可能晚于 NavigationCompleted 到达，此时 g_sh.url
            // 仍是上一次的地址（或被 NavBuiltin 清空），导致 g_curPageUrl 记成旧页/空串，
            // 收藏与地址栏回显跟着出错。这里直接从事件源对象取本次落地地址，不依赖事件先后。
            if (sender) {
                LPWSTR su = nullptr;
                if (SUCCEEDED(sender->get_Source(&su)) && su) {
                    std::wstring s(su);
                    CoTaskMemFree(su);
                    if (s.find(L"://") != std::wstring::npos) g_sh.url = s;
                }
                LPWSTR st = nullptr;
                if (SUCCEEDED(sender->get_DocumentTitle(&st)) && st) {
                    std::wstring t(st);
                    CoTaskMemFree(st);
                    if (!t.empty()) g_sh.title = t;
                }
            }
            g_sh.err.clear();
            g_sh.failStreak = 0;      // 真实页面成功才清空熔断计数
            g_sh.failFirstTick = 0;
            g_curPageUrl = g_sh.url; g_curPageTitle = g_sh.title;
            // 历史记录：只记真实 http(s) 页面，同一地址连续访问不重复写；无痕（全局或本标签）不记
            if (!g_cfg.incognito && !g_tabIncognito && g_sh.url.find(L"://") != std::wstring::npos) {
                std::wstring rec = g_sh.url + L"|" + g_sh.title + L"|" + std::to_wstring(NowMs());
                if (g_cfg.hist.empty() || SplitW(g_cfg.hist.back(), L'|')[0] != g_sh.url) {
                    g_cfg.hist.push_back(rec);
                    while (g_cfg.hist.size() > 200) g_cfg.hist.erase(g_cfg.hist.begin());
                    SaveConfig();
                }
            }
            AutoFillIfPending();       // 从保险箱发起的“打开并填充”
            if (g_sh.wv) g_sh.wv->ExecuteScript(kPwJs, nullptr);   // 挂上“输入密码就提示保存”的监听
            AutoTranslateIfEnglish();   // 英文页自动翻译：没配 AI Key 时内部直接返回，不打扰
            return S_OK;
        }
        g_sh.builtinNav = false;
        COREWEBVIEW2_WEB_ERROR_STATUS st = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
        args->get_WebErrorStatus(&st);
        // build28.6-hotfix2：真·取消（OPERATION_CANCELED=14）是上一次导航被我们自己打断（弹错误页、
        // 点刷新、切标签都会产生），不是故障，直接忽略。
        // build28.7 修正（2026-11-22 巡检）：原注释写“st=9 是 OPERATION_CANCELED”是记错了 ——
        // 查 WebView2.h 枚举，9 = CONNECTION_ABORTED，OPERATION_CANCELED 是 14。实测 11-21 22:02
        // 那批 4630 条“nav fail st=9”是连接被中断，上面这条判断从来没挡住过它。
        // CONNECTION_ABORTED 仍按故障处理（否则死端口就只剩白屏、没有错误页）；
        // 但“内置页正在渲染时被中断”是我们自己的动作（NavigateToString 顶掉了旧请求），不算故障。
        if (st == COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED) return S_OK;
        if (st == COREWEBVIEW2_WEB_ERROR_STATUS_CONNECTION_ABORTED && g_sh.onBuiltin) {
            Blog("nav aborted by builtin swap st=%d ignored", (int)st);
            return S_OK;
        }
        // build28.7：与 URL 无关的自激硬闸。下面那段 4 秒去抖只对“同一地址”生效，
        // 跳转链里地址一变就绕过去了；熔断（failStreak）又是在错误页画完之后才置位。
        // 这里限死 1 秒内最多处理 6 次失败，第 7 次起只留一条 clipped 记录并丢弃事件 ——
        // 任何形态的自激（失败→弹页→打断→再失败）都不可能把日志刷穿。
        {
            DWORD bt = GetTickCount();
            if (bt - g_sh.failBurstTick >= 1000) { g_sh.failBurstTick = bt; g_sh.failBurstN = 0; }
            if (++g_sh.failBurstN > 6) {
                if (g_sh.failBurstN == 7)
                    Blog("nav fail burst clipped (>6/s) st=%d url=%s", (int)st, W2A(g_sh.url).c_str());
                return S_OK;
            }
        }
        // 证书类错误：绝不让内核的微软原生错误页留在界面上，改由大橘全屏警告页接管
        if (st == COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_COMMON_NAME_IS_INCORRECT ||
            st == COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_EXPIRED ||
            st == COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_REVOKED ||
            st == COREWEBVIEW2_WEB_ERROR_STATUS_CERTIFICATE_IS_INVALID) {
            g_sh.failStreak = 0; g_sh.failFirstTick = 0;   // 证书拦截不是网络故障，不计入熔断
            if (CertErrFallback(g_sh.url)) { Blog("nav certerr st=%d -> daju warn", (int)st); return S_OK; }
        }
        // https 打不通且存在 http 备选 → 只对本机/内网自动回退一次
        // build28：公网域名不再静默降级到明文 http（中间人打断 TLS 就能把用户推到明文页，
        // 而且这条路径绕过了下面的 SecAllowNav 明文警告）。公网站点该报错就报错。
        if (!g_sh.triedFallback && !g_sh.fallback.empty() && g_sh.wv) {
            std::wstring fb = g_sh.fallback;
            g_sh.fallback.clear();
            g_sh.triedFallback = true;
            if (HostIsLocalOrLan(fb)) {
                g_sh.url = fb;
                Blog("nav fallback -> %s", W2A(fb).c_str());
                g_sh.wv->Navigate(fb.c_str());
                return S_OK;
            }
            Blog("nav fallback skipped: public host, no silent http downgrade -> %s", W2A(fb).c_str());
        }
        if (LooksLikeDownloadUrl(g_sh.url)) {
            // 下载端点渲染不出网页：不给“打不开”，改成下载页（一键交给系统下载）
            g_sh.failStreak = 0; g_sh.failFirstTick = 0;
            if (g_sh.wv) NavBuiltin(DownloadHtml(g_sh.url));
            Blog("download url page: %s", W2A(g_sh.url).c_str());
            return S_OK;
        }
        if (g_sh.url.empty() && g_sh.builtinNav == false) {
            Blog("nav fail(st=%d) with empty url, ignored", (int)st);
            return S_OK;
        }
        {   // 同一地址错误页已经显示过就别反复重画（再叠一层保险，防止任何形态的自激）
            static std::wstring lastErrUrl; static DWORD lastErrTick = 0;
            DWORD tk = GetTickCount();
            if (g_sh.url == lastErrUrl && tk - lastErrTick < 4000) return S_OK;
            lastErrUrl = g_sh.url; lastErrTick = tk;
        }
        Blog("nav fail st=%d url=%s", (int)st, W2A(g_sh.url).c_str());
        ShowErrorPage(g_sh.url, WhyText(st));
        // 熔断：15 秒窗口内连续失败 3 次即冻结自动导航。实测“打不开 → 自动回退 → 再失败 → 再试”
        // 会连成刷新风暴（页面一直闪、反复请求对方站点），用户看到的卡死多半来自这里。
        DWORD now = GetTickCount();
        if (g_sh.failStreak == 0 || now - g_sh.failFirstTick > 15000) {
            g_sh.failStreak = 0;
            g_sh.failFirstTick = now;
        }
        ++g_sh.failStreak;
        if (g_sh.failStreak >= 3 && !g_sh.navFrozen) {
            g_sh.navFrozen = true;
            g_sh.fallback.clear();
            Blog("nav storm frozen after %d fails", g_sh.failStreak);
            ShowErrorPage(g_sh.url, L"连续多次打不开，已暂停自动重试；请检查网络或地址后手动点“再试一次”");
        }
        return S_OK;
    }
};

struct TitleEv : Cb<ICoreWebView2DocumentTitleChangedEventHandler> {
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender, IUnknown*) override {
        if (g_switching) return S_OK;   // 重建 controller 期间旧页面的标题事件不作数
        LPWSTR t = nullptr;
        if (SUCCEEDED(sender->get_DocumentTitle(&t)) && t) {
            g_sh.title = t;
            CoTaskMemFree(t);
        }
        return S_OK;
    }
};

struct SrcEv : Cb<ICoreWebView2SourceChangedEventHandler> {
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2* sender, ICoreWebView2SourceChangedEventArgs*) override {
        if (g_switching) return S_OK;   // 重建 controller 期间旧页面会甩 about:blank
        LPWSTR u = nullptr;
        if (SUCCEEDED(sender->get_Source(&u)) && u) {
            std::wstring su = u;
            CoTaskMemFree(u);
            // 相册页靠虚拟主机取缩略图，别让地址栏把它显示成外网地址
            if (!(g_curKind == L"shots" && su.rfind(L"https://daju-shots/", 0) == 0))
                g_sh.url = su;
        }
        return S_OK;
    }
};

// 内核证书错误自管：拿 ICoreWebView2_14 的事件，用户点过「确定访问」才 ALWAYS_ALLOW，
// 否则 CANCEL 并让大橘全屏警告页接管——从此不会再落到微软原生 ERR_CERT_* 页面。
struct CertErrEv : Cb<ICoreWebView2ServerCertificateErrorDetectedEventHandler> {
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2*,
                                     ICoreWebView2ServerCertificateErrorDetectedEventArgs* args) override {
        if (!args) return S_OK;
        LPWSTR uri = nullptr;
        args->get_RequestUri(&uri);
        std::wstring u = uri ? uri : L"";
        if (uri) CoTaskMemFree(uri);
        int d = CertKernelDecide(u);
        COREWEBVIEW2_SERVER_CERTIFICATE_ERROR_ACTION act =
            COREWEBVIEW2_SERVER_CERTIFICATE_ERROR_ACTION_DEFAULT;
        if (d == 1) act = COREWEBVIEW2_SERVER_CERTIFICATE_ERROR_ACTION_ALWAYS_ALLOW;
        else if (d == 2) {
            act = COREWEBVIEW2_SERVER_CERTIFICATE_ERROR_ACTION_CANCEL;
            if (g_sh.host) PostMessageW(g_sh.host, WM_APP + 103, 0, 0);
        }
        args->put_Action(act);
        return S_OK;
    }
};

struct NewWinEv : Cb<ICoreWebView2NewWindowRequestedEventHandler> {
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) override {
        // 面板只有一个：新窗口请求优先交给外壳开新标签页；外壳没接就退化为当前页打开
        LPWSTR uri = nullptr;
        if (SUCCEEDED(args->get_Uri(&uri)) && uri) {
            std::wstring u = uri;
            CoTaskMemFree(uri);
            args->put_Handled(TRUE);
            if (g_newTabFn) g_newTabFn(u.c_str(), g_newTabCtx);
            else if (g_sh.wv) g_sh.wv->Navigate(u.c_str());
        }
        return S_OK;
    }
};

// ---------------------------------------------------------------- 下载 / 提示
// 系统“下载”文件夹：优先 CSIDL_DOWNLOADS，取不到退回用户目录\Downloads，再退回“我的文档”
static std::wstring DownloadsDir() {
    wchar_t buf[MAX_PATH] = {};
    // CSIDL_DOWNLOADS(0x003A) 在部分头文件里没有宏，这里直接用数值
    if (SUCCEEDED(SHGetFolderPathW(nullptr, 0x003A, nullptr, 0, buf)) && buf[0])
        return buf;
    wchar_t prof[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PROFILE, nullptr, 0, prof)) && prof[0]) {
        std::wstring p = std::wstring(prof) + L"\\Downloads";
        if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return p;
    }
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, 0, buf)) && buf[0])
        return buf;
    return L".";
}

static std::wstring FileBaseName(const std::wstring& p) {
    size_t s = p.find_last_of(L"\\/");
    return (s == std::wstring::npos) ? p : p.substr(s + 1);
}

// 同名文件已存在时追加 (1)(2)…，绝不覆盖用户已有文件
static std::wstring UniqueFilePath(const std::wstring& dir, const std::wstring& name) {
    std::wstring p = dir + L"\\" + name;
    if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) return p;
    std::wstring stem = name, ext;
    size_t dot = name.find_last_of(L'.');
    if (dot != std::wstring::npos) { stem = name.substr(0, dot); ext = name.substr(dot); }
    for (int i = 1; i < 200; ++i) {
        std::wstring t = dir + L"\\" + stem + L" (" + std::to_wstring(i) + L")" + ext;
        if (GetFileAttributesW(t.c_str()) == INVALID_FILE_ATTRIBUTES) return t;
    }
    return p;
}

// 页面右下角轻提示：不弹窗、不阻塞，失败也不影响浏览
static void PageToast(const std::wstring& text) {
    if (!g_sh.wv) return;
    std::wstring js =
        L"(function(){try{var d=document.createElement('div');d.textContent=\"" + EscapeJs(text) +
        L"\";d.style.cssText='position:fixed;right:16px;bottom:16px;z-index:2147483647;"
        L"background:rgba(38,28,20,.92);color:#fff;font:14px \"Microsoft YaHei UI\",sans-serif;"
        L"padding:10px 16px;border-radius:10px;box-shadow:0 8px 24px rgba(0,0,0,.25);max-width:70vw';"
        L"document.body.appendChild(d);setTimeout(function(){d.style.transition='opacity .4s';"
        L"d.style.opacity='0';setTimeout(function(){try{d.remove()}catch(e){}},450)},2800)}catch(e){}})()";
    g_sh.wv->ExecuteScript(js.c_str(), nullptr);
}

// 下载完成 / 中断提示：真正的完成态由 DownloadOperation 的 StateChanged 报告
struct DlStateEv : Cb<ICoreWebView2StateChangedEventHandler> {
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2DownloadOperation* op, IUnknown*) override {
        if (!op) return S_OK;
        COREWEBVIEW2_DOWNLOAD_STATE st = COREWEBVIEW2_DOWNLOAD_STATE_IN_PROGRESS;
        if (FAILED(op->get_State(&st))) return S_OK;
        if (st == COREWEBVIEW2_DOWNLOAD_STATE_COMPLETED) {
            LPWSTR fp = nullptr;
            std::wstring name = L"文件";
            if (SUCCEEDED(op->get_ResultFilePath(&fp)) && fp) {
                if (fp[0]) name = FileBaseName(fp);
                CoTaskMemFree(fp);
            }
            Blog("download completed %s", W2A(name).c_str());
            PageToast(L"下载完成：" + name);
            if (g_curKind == L"downloads") BrowserShowBuiltin(L"downloads");   // 列表页开着就刷新一下
        } else if (st == COREWEBVIEW2_DOWNLOAD_STATE_INTERRUPTED) {
            PageToast(L"下载中断了喵");
            Blog("download interrupted");
        }
        return S_OK;
    }
};

// 下载地址（服务器返回 attachment）：WebView2 事件接管，直接落盘到“下载”目录。
// 原来不做处理时，内核会自己弹下载窗口/导航到非网页地址，用户看到的就是“页面打不开 + 弹出窗口”。
struct DownloadEv : Cb<ICoreWebView2DownloadStartingEventHandler> {
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs* args) override {
        LPWSTR p = nullptr;
        std::wstring name = L"download.bin";
        if (SUCCEEDED(args->get_ResultFilePath(&p)) && p) {
            if (p[0]) name = FileBaseName(p);
            CoTaskMemFree(p);
        }
        if (name.empty() || name == L"." || name == L"..") name = L"download.bin";
        std::wstring dir = DownloadsDir();
        std::wstring path = UniqueFilePath(dir, name);
        args->put_ResultFilePath(path.c_str());
        args->put_Handled(TRUE);          // 关闭内核自带下载 UI/窗口，改由我们落盘
        // 订阅下载状态：完成 / 中断时给页面 toast（事件源自己持有 handler 引用）
        ICoreWebView2DownloadOperation* op = nullptr;
        if (SUCCEEDED(args->get_DownloadOperation(&op)) && op) {
            EventRegistrationToken tk2 = {};
            DlStateEv* s = new DlStateEv();
            if (FAILED(op->add_StateChanged(s, &tk2))) s->Release();
            op->Release();
        }
        {   // 下载记录：无痕模式也照记（文件真的落盘了，用户要能在下载页找到它）
            g_cfg.dls.push_back(name + L"|" + path + L"|" + std::to_wstring(NowMs()));
            while (g_cfg.dls.size() > 200) g_cfg.dls.erase(g_cfg.dls.begin());
            SaveConfig();                 // 立刻落盘：面板关掉后再开，下载记录还在
        }
        Blog("download start name=%s -> %s", W2A(name).c_str(), W2A(path).c_str());
        PageToast(std::wstring(L"开始下载：") + name);
        return S_OK;
    }
};

static void RefreshSettings() {
    g_curKind = L"settings";
    if (g_sh.wv) NavBuiltin(SettingsHtml());
}

static void ShotsDelete(const std::wstring& nm);   // 前置声明（实现在相册页那段）
static void BrowserViewShot(const std::wstring& nm);

// build28 安全：网页→宿主的消息通道是不分来源的（WebView2 对任意页面都投递），
// 而高危动作（改 AI 配置、放行证书、交给系统执行、动文件）都在这个通道里。
// 这里按「当前是否是内置页」设门禁：内置页是宿主自己 NavigateToString 生成的静态 HTML，
// 页面侧无法注入脚本；真实网页（包括我们 ExecuteScript 注入脚本的那些页面，
// 同一上下文无法区分来源）只允许下面这组低危消息。
static bool HostMsgLowRisk(const std::wstring& m) {
    static const wchar_t* kOk[] = {
        L"djhost:", L"pw:detect:", L"pw:filled:", L"pw:saveok", L"pw:cancel",
        L"fill:yes", L"fill:no", L"fill:unlock",
        L"trans:collect:", L"ai:ask:", L"go:", L"nav:", L"search:"
    };
    for (size_t i = 0; i < sizeof(kOk) / sizeof(kOk[0]); ++i)
        if (StartsWith(m, kOk[i])) return true;
    return false;
}

struct MsgEv : Cb<ICoreWebView2WebMessageReceivedEventHandler> {
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) override {
        LPWSTR s = nullptr;
        if (FAILED(args->TryGetWebMessageAsString(&s)) || !s) return S_OK;
        std::wstring m = s;
        CoTaskMemFree(s);
        if (!g_sh.onBuiltin && !HostMsgLowRisk(m)) {
            Blog("webmsg blocked (real page): %.90s", W2A(m).c_str());
            return S_OK;
        }
        if (StartsWith(m, L"go:")) {
            // 新标签页里的统一输入框：是网址就打开，是词就搜（判断规则在 NavToUrl 里）
            std::wstring t = Trim(m.substr(3));
            if (!t.empty()) NavToUrl(t);
        } else if (StartsWith(m, L"nav:")) {
            NavToUrl(m.substr(4));
        } else if (StartsWith(m, L"tab:")) {
            // 工作区页的标签操作（切换 / 关闭 / 休眠 / 新建）交回外壳处理
            if (g_tabActFn && g_tabActFn(m.c_str(), g_tabCtx)) return S_OK;
        } else if (StartsWith(m, L"search:")) {
            NavToSearch(m.substr(7));
        } else if (StartsWith(m, L"ai:cfg:")) {
            std::wstring rest = m.substr(7);          // "<idx>:<name>|<url>|<key>|<model>"
            size_t c = rest.find(L':');
            if (c != std::wstring::npos) {
                int idx = _wtoi(rest.substr(0, c).c_str());
                auto p = SplitW(rest.substr(c + 1), L'|');
                AiCfgLoad();
                if (idx >= 0 && idx < (int)g_aiProf.size() && p.size() >= 4) {
                    g_aiProf[idx] = { p[0], p[1], p[2], p[3] };
                    AiCfgSave();
                    PageToast(L"接口已保存");
                    BrowserAiSettings();
                }
            }
        } else if (StartsWith(m, L"ai:openurl:")) {
            // build26.7：从接口卡片直接跳去平台申请 API Key
            std::wstring u = m.substr(11);
            if (!u.empty()) OpenWebBySetting(u);   // build29.9+ 第四轮：默认留在大橘浏览器
        } else if (m == L"ai:add") {
            AiCfgLoad();
            wchar_t nm[32]; swprintf(nm, 32, L"接口%d", (int)g_aiProf.size());
            g_aiProf.push_back({ nm, L"https://api.deepseek.com", L"", L"deepseek-chat" });
            AiCfgSave();
            BrowserAiSettings();
        } else if (StartsWith(m, L"ai:addp:")) {
            // build26.6：预设一键添加（ai:addp:名称|接口地址|模型名），加完立刻切过去
            AiCfgLoad();
            auto p = SplitW(m.substr(8), L'|');
            if (p.size() >= 3) {
                g_aiProf.push_back({ p[0], p[1], L"", p[2] });
                g_aiActive = (int)g_aiProf.size() - 1;
                AiCfgSave();
                PageToast(L"已添加并切换到 " + p[0] + L"，填上 Key 就能用");
                BrowserAiSettings();
            }
        } else if (StartsWith(m, L"ai:del:")) {
            AiCfgLoad();
            int idx = _wtoi(m.substr(7).c_str());
            if (idx >= 0 && idx < (int)g_aiProf.size() && g_aiProf.size() > 1) {
                g_aiProf.erase(g_aiProf.begin() + idx);
                if (g_aiActive >= (int)g_aiProf.size()) g_aiActive = 0;
                AiCfgSave();
                BrowserAiSettings();
            }
        } else if (StartsWith(m, L"ai:active:")) {
            AiCfgLoad();
            int idx = _wtoi(m.substr(10).c_str());
            if (idx >= 0 && idx < (int)g_aiProf.size()) {
                g_aiActive = idx;
                AiCfgSave();
                PageToast(L"已切到这个接口");
                BrowserAiSettings();
            }
        } else if (StartsWith(m, L"ai:ask:")) {
            // 页面内 AI 浮窗发来的问题 → 后台线程调大橘本体 AI
            std::wstring q = Trim(m.substr(7));
            if (!q.empty()) StartAiAsk(q);
        } else if (StartsWith(m, L"trans:collect:")) {
            // 页面采集到的待翻译段落（\u0001 分隔）→ 后台线程调 AI，回主线程回填
            StartTranslate(m.substr(14));
        } else if (m == L"retry") {
            g_sh.lastNavUrl.clear();          // 用户手动重试：绕过同地址去重节流
            g_sh.failStreak = 0; g_sh.failFirstTick = 0; g_sh.navFrozen = false;
            if (g_sh.lastInput.empty()) GoHome();
            else NavToUrl(g_sh.lastInput);
        } else if (m == L"home") {
            GoHome();
        } else if (StartsWith(m, L"extdl:")) {
            // 下载页兜底：交给系统默认浏览器/下载器（用户点击才发生，不算自动弹窗）
            std::wstring u = Trim(m.substr(6));
            std::wstring low = Lower(u);
            // build28 安全：只放行 http/https。file:/ms-*/自定义协议交给 ShellExecute
            // 等于"点一下就执行本地程序"，是现成的 RCE 落地通道，必须堵。
            if (!u.empty() && (low.compare(0, 7, L"http://") == 0 || low.compare(0, 8, L"https://") == 0)) {
                Blog("extdl -> %s", W2A(u).c_str());
                OpenWebBySetting(u);   // build29.9+ 第四轮：默认在大橘浏览器里打开这个下载页
            } else if (!u.empty()) {
                Blog("extdl rejected scheme: %s", W2A(u).c_str());
            }
        } else if (m == L"shots:open") {
            std::wstring sd = BrowserShotDir();
            ShellExecuteW(nullptr, L"open", sd.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            Blog("shots open dir=%s", W2A(sd).c_str());
        } else if (StartsWith(m, L"shots:view:")) {
            BrowserViewShot(m.substr(11));
        } else if (m == L"shots:back") {
            BrowserShowShots();
        } else if (StartsWith(m, L"shots:del:")) {
            ShotsDelete(m.substr(10));
            BrowserShowShots();
        } else if (StartsWith(m, L"pw:detect:")) {
            // 页面里输入过密码：不偷偷存，改成由大橘本喵出面问一句（喵一声 + 「大橘：」橙色气泡），
            // 点「存起来」才落库，点「不存」什么都不做。
            auto p = SplitW(m.substr(10), L'|');
            if (p.size() >= 3 && !p[2].empty()) {
                g_detSite = p[0]; g_detUser = p[1]; g_detPass = p[2];
                if (g_meowFn) g_meowFn(g_meowCtx);
                std::wstring js = L"window.__djPwAsk && window.__djPwAsk(" + JsQuote(p[0]) + L"," + JsQuote(p[1]) + L");";
                if (g_sh.wv) g_sh.wv->ExecuteScript(js.c_str(), nullptr);
                Blog("pw ask: daju asks to save");
            }
        } else if (m == L"pw:saveok") {
            if (!g_detPass.empty()) {
                if (BrowserVaultHasMaster() && BrowserVaultUnlocked()) {
                    BrowserVaultAdd(g_detSite, g_detUser, g_detPass);
                    PageToast(L"已存进密码保险箱，下次进这个站能自动填");
                    g_detSite.clear(); g_detUser.clear(); g_detPass.clear();
                } else if (BrowserVaultHasMaster()) {
                    PageToast(L"保险箱还锁着：先解锁，这条我先留着");
                    BrowserShowPasswords();
                } else {
                    PageToast(L"先设一次主密码，设好这条我替你存进去");
                    BrowserShowPasswords();
                }
            }
        } else if (m == L"pw:cancel") {
            g_detSite.clear(); g_detUser.clear(); g_detPass.clear();
        } else if (StartsWith(m, L"pw:setup:")) {
            auto p = SplitW(m.substr(9), L'|');
            if (p.size() >= 3) {
                // 密保问题只留可见字符：把 C0/C1 控制符剥掉，避免输入被注入坏字符时整串乱码
                BrowserVaultSetup(Trim(p[0]), CleanVisible(p[1]), p[2]);
                if (BrowserVaultUnlocked() && !g_detPass.empty()) {   // 刚才弹框时留的那条，现在补存
                    BrowserVaultAdd(g_detSite, g_detUser, g_detPass);
                    PageToast(L"主密码设好了，刚才那条密码也存进去了");
                    g_detSite.clear(); g_detUser.clear(); g_detPass.clear();
                }
                BrowserShowPasswords();
            }
        } else if (StartsWith(m, L"fav:rename:")) {
            auto p = SplitW(m.substr(11), L'|');
            if (p.size() >= 2) {
                int idx = _wtoi(p[0].c_str());
                std::wstring nn = Trim(p[1]);
                if (idx >= 0 && idx < (int)g_cfg.favs.size() && !nn.empty()) {
                    g_cfg.favs[idx].name = nn;
                    SaveConfig();
                    PageToast(L"书签名已改成：" + nn);
                    BrowserShowBuiltin(L"favorites");
                }
            }
        } else if (StartsWith(m, L"pw:unlock:")) {
            std::wstring pw = Trim(m.substr(10));
            if (pw.empty()) {
                Blog("unlock empty submit");
                PageToast(L"主密码框是空的喵，把输入法切到英文再打一次");
            } else if (!BrowserVaultUnlock(pw)) {
                Blog("unlock fail len=%d", (int)pw.size());
                PageToast(L"主密码不对喵");
            } else {
                Blog("unlock ok");
            }
            if (BrowserVaultUnlocked() && !g_detPass.empty()) {
                BrowserVaultAdd(g_detSite, g_detUser, g_detPass);
                PageToast(L"解锁了，刚才那条密码也存进去了");
                g_detSite.clear(); g_detUser.clear(); g_detPass.clear();
            }
            BrowserShowPasswords();
        } else if (StartsWith(m, L"pw:qa:")) {
            // 忘记密码：校验密保答案，过了才允许重设主密码
            std::wstring a = Trim(m.substr(6));
            if (a.empty()) {
                Blog("vault qa empty");
                PageToast(L"密保答案框是空的喵");
                BrowserShowPasswords();
                return S_OK;
            }
            g_qaOk = BrowserVaultQaMatch(a);
            if (g_qaOk) { Blog("vault qa ok"); PageToast(L"密保答案对了，来设新主密码"); }
            else { Blog("vault qa fail len=%d", (int)a.size()); PageToast(L"密保答案不对喵"); }
            BrowserShowPasswords();
        } else if (StartsWith(m, L"pw:reset:")) {
            std::wstring np = Trim(m.substr(9));
            if (!g_qaOk) PageToast(L"先答对密保问题才能重设");
            else if (np.size() < 6) PageToast(L"新主密码至少 6 位");
            else if (BrowserVaultResetMaster(np)) { g_qaOk = false; PageToast(L"主密码已重设，箱子也开了"); }
            else PageToast(L"重设没成功");
            BrowserShowPasswords();
        } else if (m == L"sec:go") {
            std::wstring u = g_secPending; g_secPending.clear();
            if (!u.empty()) { g_secOkUrl = u; Blog("sec go %s", W2A(u).c_str()); NavToUrl(u); }
        } else if (m == L"sec:home") {
            g_secPending.clear(); GoHome();
        } else if (m == L"cert:go") {
            std::wstring u = g_certPending, k = g_certPendingKey;
            g_certPending.clear(); g_certPendingKey.clear();
            // 放行要落盘：绑定 host:port + 证书指纹，重启后仍有效（可在设置里一键清空）
            if (!u.empty()) { g_certAllow.insert(k); CertAllowSave(k); Blog("cert allow %s", W2A(u).c_str()); NavToUrl(u); }
        } else if (m == L"cert:home") {
            g_certPending.clear(); g_certPendingKey.clear(); GoHome();
        } else if (m == L"cert:clearall") {
            CertAllowClearAll();
            PageToast(L"证书放行记录已清空，下次访问会重新确认");
            RefreshSettings();
        } else if (StartsWith(m, L"agent:save:")) {      // agent:save:<mode>:<mask>
            std::wstring rest = m.substr(11);
            size_t c = rest.find(L':');
            DWORD mode = (DWORD)_wtoi(rest.substr(0, c).c_str());
            DWORD mask = (c == std::wstring::npos) ? 31u : (DWORD)_wtoi(rest.substr(c + 1).c_str());
            if (mode > AGM_AUTO) mode = AGM_AUTO;
            AgentSaveMode(mode);
            AgentSavePerm(mask);
            PageToast(L"Agent 权限已更新");
            Blog("agent save mode=%lu mask=%lu", (unsigned long)mode, (unsigned long)mask);
            BrowserAgentPermPage();
        } else if (m == L"agent:memclear") {
            AgentMemSaveLines(std::vector<std::wstring>());
            PageToast(L"记忆已清空");
            Blog("agent mem cleared");
            BrowserAgentPermPage();
        } else if (m == L"ai:uselocal") {           // 本地 AI 模型页：切成 127.0.0.1:11434
            AiCfgLoad();
            for (size_t i = 0; i < g_aiProf.size(); ++i) {
                if (g_aiProf[i].url.find(L"127.0.0.1:11434") != std::wstring::npos) { g_aiActive = (int)i; break; }
            }
            if (g_aiActive == 0 && (g_aiProf.empty() || g_aiProf[0].url.find(L"127.0.0.1:11434") == std::wstring::npos)) {
                g_aiProf.push_back({ L"本地Ollama", L"http://127.0.0.1:11434", L"", L"qwen2.5:7b" });
                g_aiActive = (int)g_aiProf.size() - 1;
            }
            AiCfgSave();
            PageToast(L"已切到本地接口，回 AI 面板点「检测本地 AI 服务」");
            Blog("ai uselocal");
            AiLocalPage();
        } else if (m == L"ai:settings") {
            BrowserAiSettings();
        } else if (StartsWith(m, L"agent:perm:")) {     // 旧版入口兼容
            DWORD mask = (DWORD)_wtoi(m.substr(11).c_str());
            AgentSavePerm(mask);
            PageToast(L"Agent 权限已更新");
            Blog("agent perm=%lu", (unsigned long)mask);
            BrowserAgentPermPage();
        } else if (StartsWith(m, L"agent:page:")) {
            g_agentPageText = m.substr(11);
            Blog("agent page %d chars", (int)g_agentPageText.size());
        } else if (StartsWith(m, L"agent:act:")) {
            Blog("agent act %s", W2A(m.substr(10)).c_str());   // 页内动作回执：仅记录，用于自检
                } else if (StartsWith(m, L"pw:chpw:")) {
            // 改主密码：<旧密码>|<新密码>，旧密码必须复核
            auto p = SplitW(m.substr(9), L'|');
            if (p.size() < 2) { PageToast(L"改主密码的格式不对喵"); BrowserShowPasswords(); return S_OK; }
            int r = BrowserVaultChangeMaster(Trim(p[0]), Trim(p[1]));
            if (r == 0) PageToast(L"主密码改好了，条目都还在");
            else if (r == 1) PageToast(L"旧主密码不对，没改");
            else if (r == 2) PageToast(L"新主密码至少 6 位");
            else if (r == 3) PageToast(L"新旧主密码一样，没改");
            else PageToast(L"改主密码没成功");
            BrowserShowPasswords();
        } else if (StartsWith(m, L"pw:chqa:")) {
            // 改密保问题：<旧密码>|<问题>|<答案>
            auto p = SplitW(m.substr(8), L'|');
            if (p.size() < 3) { PageToast(L"改密保的格式不对喵"); BrowserShowPasswords(); return S_OK; }
            if (!VaultVerifyOld(Trim(p[0]))) PageToast(L"旧主密码不对，密保没改");
            else if (Trim(p[1]).empty() || Trim(p[2]).empty()) PageToast(L"问题和答案都要填");
            else if (BrowserVaultChangeQa(Trim(p[0]), Trim(p[1]), Trim(p[2]))) PageToast(L"密保问题换好了");
            else PageToast(L"改密保没成功");
            BrowserShowPasswords();
        } else if (StartsWith(m, L"pw:add:")) {
            auto p = SplitW(m.substr(7), L'|');
            if (p.size() >= 3 && !p[0].empty() && !p[2].empty()) { BrowserVaultAdd(p[0], p[1], p[2]); BrowserShowPasswords(); }
        } else if (StartsWith(m, L"pw:del:")) {
            BrowserVaultDel(_wtoi(m.substr(7).c_str()));
            BrowserShowPasswords();
        } else if (StartsWith(m, L"pw:update:")) {
            auto p = SplitW(m.substr(10), L'|');
            if (p.size() >= 4) {
                BrowserVaultEdit(_wtoi(p[0].c_str()), p[1], p[2], p[3]);
                PageToast(L"密码已更新");
                BrowserShowPasswords();
            }
        } else if (m == L"pw:show") {
            BrowserShowPasswords();
        } else if (StartsWith(m, L"djhost:")) {
            if (g_justAutofilled) { g_justAutofilled = false; }   // 刚自动填过，跳过紧接着的这次询问
            else {
                std::wstring host = m.substr(7);
                // 安全：页面自报的 hostname 可以造假（伪造成 bank.com 就能把该站密码骗进来），
                // 真实页面一律以宿主自己记下的当前页 URL 为准。
                std::wstring realHost = g_curPageUrl.empty() ? L"" : SiteHost(g_curPageUrl);
                if (!realHost.empty()) host = realHost;
                BrowserVaultHasMaster();   // 冷启动时把磁盘上的条目读进内存，否则按钮点了找不到记录
                int idx = FindVaultByHost(host);
                // 同一个站点 2 分钟内只提醒一次，别每翻一页都弹；用户点过「不填」就整个会话不再问
                if (idx >= 0 && host != g_fillAskNoHost &&
                    (host != g_fillAskHost || GetTickCount() - g_fillAskTick > 120000)) {
                    g_fillAskHost = host;
                    g_fillAskTick = GetTickCount();
                    g_fillIdx = idx;
                    bool unlocked = BrowserVaultUnlocked();
                    if (g_meowFn) g_meowFn(g_meowCtx);   // 大橘：喵一声代替人声提示（内置喵叫，不播 TTS）
                    Blog(g_meowFn ? "fill ask: meow played" : "fill ask: meow hook missing");
                    std::wstring js = L"window.__djFillAsk && window.__djFillAsk(" +
                        JsQuote(BrowserVaultSite(idx)) + L"," + JsQuote(BrowserVaultUser(idx)) + L"," +
                        (unlocked ? L"1" : L"0") + L");";
                    if (g_sh.wv) g_sh.wv->ExecuteScript(js.c_str(), nullptr);
                }
            }
        } else if (StartsWith(m, L"pw:filled:")) {
            std::wstring r = m.substr(10);
            if (r == L"ok")                 PageToast(L"账号密码已填好，点页面上的登录就行");
            else if (r == L"useronly")      PageToast(L"这页只有账号框，先填了账号；点下一步后密码在后面一页");
            else if (r == L"fail:otp")      PageToast(L"这页是分格验证码，自动填不进去，请手动输入");
            else                            PageToast(L"这页没找到登录框，可能还没加载出来或登录框在别的网页里");
        } else if (m == L"fill:yes") {
            if (g_fillIdx >= 0 && g_fillIdx < BrowserVaultCount() && BrowserVaultUnlocked()) {
                g_fillUser = BrowserVaultUser(g_fillIdx);
                g_fillPass = BrowserVaultPass(g_fillIdx);
                Blog("fill:yes idx=%d site=%s", g_fillIdx, W2A(BrowserVaultSite(g_fillIdx)).c_str());
                AutoFillIfPending();
            } else if (!BrowserVaultUnlocked()) {
                PageToast(L"保险箱还锁着，先解锁才能填");
                BrowserShowPasswords();
            }
            g_fillIdx = -1;
        } else if (m == L"fill:unlock") {     // 右侧轻提醒里点「去解锁」：去保险箱页解锁，回来再问要不要填
            BrowserShowPasswords();
        } else if (m == L"fill:no") {
            if (!g_curPageUrl.empty()) g_fillAskNoHost = SiteHost(g_curPageUrl);   // 这个站这次别再问了
            g_fillIdx = -1;
            Blog("fill ask: user declined for %s", W2A(g_fillAskNoHost).c_str());
        } else if (m == L"pw:lock") {
            BrowserVaultLock();
            BrowserShowPasswords();
        } else if (StartsWith(m, L"pw:open:")) {
            int i = _wtoi(m.substr(8).c_str());
            if (i >= 0 && i < BrowserVaultCount()) {
                if (!BrowserVaultUnlocked()) {   // 锁态拿不到密码：先去解锁，别假装填完再静默失败
                    PageToast(L"先解锁保险箱，再点一次「打开并填充」");
                    BrowserShowPasswords();
                    return S_OK;
                }
                g_fillUser = BrowserVaultUser(i);
                g_fillPass = BrowserVaultPass(i);
                Blog("pw open+fill idx=%d site=%s passLen=%d", i,
                     W2A(BrowserVaultSite(i)).c_str(), (int)g_fillPass.size());
                NavToUrl(BrowserVaultSite(i));
            }
        } else if (StartsWith(m, L"fav:add:")) {
            auto parts = SplitW(m.substr(8), L'|');
            if (parts.size() >= 1 && !parts[0].empty()) {
                std::wstring name = parts.size() >= 2 ? parts[1] : L"";
                if (name.empty()) name = ShortHost(parts[0]);
                bool dup = false;
                for (const auto& f : g_cfg.favs) if (f.url == parts[0]) dup = true;
                if (!dup) { g_cfg.favs.push_back({ name, parts[0] }); SaveConfig(); }
                PageToast(dup ? L"已经在收藏夹里了" : (L"已收藏：" + name));
                BrowserShowBuiltin(L"favorites");
            }
        } else if (StartsWith(m, L"fav:del:")) {
            int idx = _wtoi(m.substr(8).c_str());
            if (idx >= 0 && idx < (int)g_cfg.favs.size()) {
                g_cfg.favs.erase(g_cfg.favs.begin() + idx);
                SaveConfig();
                BrowserShowBuiltin(L"favorites");
            }
        } else if (StartsWith(m, L"dl:open:")) {
            int idx = _wtoi(m.substr(8).c_str());
            if (idx >= 0 && idx < (int)g_cfg.dls.size()) {
                auto parts = SplitW(g_cfg.dls[idx], L'|');
                if (parts.size() >= 2) {
                    Blog("dl open %s", W2A(parts[1]).c_str());
                    ShellExecuteW(nullptr, L"open", parts[1].c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                }
            }
        } else if (StartsWith(m, L"dl:dir:")) {
            int idx = _wtoi(m.substr(7).c_str());
            if (idx >= 0 && idx < (int)g_cfg.dls.size()) {
                auto parts = SplitW(g_cfg.dls[idx], L'|');
                if (parts.size() >= 2) {
                    std::wstring path = parts[1];
                    std::wstring args = L"/select,\"" + path + L"\"";
                    ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
                }
            }
        } else if (m == L"dl:clear:1") {            g_cfg.dls.clear(); SaveConfig();
            BrowserShowBuiltin(L"downloads");
        } else if (m == L"hist:clear:1") {
            g_cfg.hist.clear(); SaveConfig();
            PageToast(L"历史记录已清空");
            BrowserShowBuiltin(L"history");
        } else if (StartsWith(m, L"engine:")) {
            g_cfg.engine = Trim(m.substr(7)); SaveConfig(); RefreshSettings();
        } else if (StartsWith(m, L"engineurl:")) {
            g_cfg.engineurl = Trim(m.substr(10)); SaveConfig(); RefreshSettings();
        } else if (StartsWith(m, L"startpage:")) {
            g_cfg.startpage = Trim(m.substr(10)); SaveConfig(); RefreshSettings();
        } else if (StartsWith(m, L"starturl:")) {
            g_cfg.starturl = Trim(m.substr(9)); SaveConfig(); RefreshSettings();
        } else if (StartsWith(m, L"wallpaper:")) {
            g_cfg.wallpaper = Trim(m.substr(10)); SaveConfig(); RefreshSettings();
        } else if (StartsWith(m, L"solid:")) {
            g_cfg.solid = Trim(m.substr(6)); SaveConfig(); RefreshSettings();
        } else if (StartsWith(m, L"toolbar:")) {
            g_cfg.toolbar = Trim(m.substr(8)); SaveConfig(); RefreshSettings();
        } else if (StartsWith(m, L"shortcut-add:")) {
            auto parts = SplitW(m.substr(13), L'|');
            if (parts.size() >= 2 && !parts[0].empty()) {
                g_cfg.shortcuts.push_back({ parts[0], parts[1] });
                SaveConfig(); RefreshSettings();
            }
        } else if (StartsWith(m, L"shortcut-del:")) {
            int idx = _wtoi(m.substr(13).c_str());
            if (idx >= 0 && idx < (int)g_cfg.shortcuts.size()) {
                g_cfg.shortcuts.erase(g_cfg.shortcuts.begin() + idx);
                SaveConfig(); RefreshSettings();
            }
        } else if (StartsWith(m, L"sessionon:")) {
            g_cfg.sessionOn = (Trim(m.substr(10)) == L"1");
            SaveConfig();
            PageToast(g_cfg.sessionOn ? L"已开启：下次打开接着用这些标签" : L"已关闭标签记忆");
            RefreshSettings();
        } else if (StartsWith(m, L"hidetext:")) {   // 精简文字：首页标题/说明不画
            g_cfg.hideText = (Trim(m.substr(9)) == L"1");
            SaveConfig();
            RefreshSettings();
        } else if (StartsWith(m, L"favbar:")) {
            g_cfg.favbar = (Trim(m.substr(7)) == L"1");
            SaveConfig();
            RefreshSettings();
        } else if (StartsWith(m, L"incognito:")) {
            g_cfg.incognito = (Trim(m.substr(10)) == L"1");
            SaveConfig();
            PageToast(g_cfg.incognito ? L"已开启无痕模式：不再记录历史与下载" : L"已关闭无痕模式");
            RefreshSettings();
        } else if (StartsWith(m, L"scene:")) {          // 设置页改外壳色调 → 交回外壳统一改档
            int pref = _wtoi(Trim(m.substr(6)).c_str());
            if (pref >= 0 && pref <= 6) {
                g_scenePref = pref;
                if (g_sceneHook) g_sceneHook(pref, g_sceneHookCtx);
                else BrowserSetScene(pref <= 5 ? pref : 0);
                if (pref <= 5) g_scene = pref;          // 跟随系统的生效档由外壳回写 BrowserSetScene
                // 不再 RefreshSettings()：用户刚点的单选框本来就是新档，重载反而把设置页滚回顶部、
                // 并让“壳已换色、页未换色”的中间态被一次整页重建掩盖掉（2026-12-04 实测）
            }
        } else if (m == L"clear:all") {
            g_cfg.favs.clear();
            g_cfg.hist.clear();
            g_cfg.dls.clear();
            SaveConfig();
            Blog("clear all: favs/hist/dls cleared");
            PageToast(L"收藏 / 历史 / 下载记录已清空");
            RefreshSettings();
        }
        return S_OK;
    }
};

struct ProcFailEv : Cb<ICoreWebView2ProcessFailedEventHandler> {
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs* args) override {
        COREWEBVIEW2_PROCESS_FAILED_KIND k = COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED;
        args->get_ProcessFailedKind(&k);
        // 取退出原因 / 退出码 / 进程描述（EventArgs2），便于在日志里区分崩溃、被杀、资源耗尽
        ICoreWebView2ProcessFailedEventArgs2* e2 = nullptr;
        if (SUCCEEDED(args->QueryInterface(IID_ICoreWebView2ProcessFailedEventArgs2, (void**)&e2)) && e2) {
            COREWEBVIEW2_PROCESS_FAILED_REASON reason = COREWEBVIEW2_PROCESS_FAILED_REASON_UNEXPECTED;
            int exitCode = 0;
            LPWSTR desc = nullptr;
            e2->get_Reason(&reason);
            e2->get_ExitCode(&exitCode);
            e2->get_ProcessDescription(&desc);
            Blog("process failed kind=%d reason=%d exit=%d desc=%s",
                 (int)k, (int)reason, exitCode, desc ? W2A(desc).c_str() : "");
            if (desc) CoTaskMemFree(desc);
            e2->Release();
        } else {
            Blog("process failed kind=%d", (int)k);
        }
        if (k == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED) {
            // 浏览器主进程退出：旧控制器 / 网页 / 环境都已失效，全部摘掉，下次开面板重建全新内核
            g_sh.failed = true;
            g_sh.ready = false;
            g_sh.loading = false;
            if (g_sh.wv) { g_sh.wv->Release(); g_sh.wv = nullptr; }
            if (g_sh.ctl) { g_sh.ctl->Close(); g_sh.ctl->Release(); g_sh.ctl = nullptr; }
            if (g_sh.env) { g_sh.env->Release(); g_sh.env = nullptr; }
        }
        if (g_sh.host) InvalidateRect(g_sh.host, nullptr, TRUE);
        return S_OK;
    }
};

struct AccelEv : Cb<ICoreWebView2AcceleratorKeyPressedEventHandler> {
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2Controller*, ICoreWebView2AcceleratorKeyPressedEventArgs* args) override {
        COREWEBVIEW2_KEY_EVENT_KIND kind;
        args->get_KeyEventKind(&kind);
        if (kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN &&
            kind != COREWEBVIEW2_KEY_EVENT_KIND_SYSTEM_KEY_DOWN) return S_OK;
        UINT vk = 0;
        args->get_VirtualKey(&vk);
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
        if (vk == VK_F5 || (ctrl && (vk == 'R' || vk == 'r'))) {
            if (g_sh.wv) g_sh.wv->Reload();
            args->put_Handled(TRUE);
        } else if (ctrl && (vk == 'L' || vk == 'l')) {
            // 让外壳把焦点交给真地址栏；没有外壳钩子时退回老行为（回首页）
            if (g_keyFn) g_keyFn(L"addr", g_keyCtx); else GoHome();
            args->put_Handled(TRUE);
        } else if (vk == VK_ESCAPE) {                   // Esc 停止加载
            if (g_sh.loading && g_sh.wv) { g_sh.wv->Stop(); args->put_Handled(TRUE); }
        } else if (alt && vk == VK_LEFT) {
            if (g_sh.wv) g_sh.wv->GoBack();
            args->put_Handled(TRUE);
        } else if (alt && vk == VK_RIGHT) {
            if (g_sh.wv) g_sh.wv->GoForward();
            args->put_Handled(TRUE);
        } else if (ctrl && (vk == 'F' || vk == 'f')) {   // 页内查找
            BrowserFindStart();
            args->put_Handled(TRUE);
        } else if ((ctrl && (vk == 'P' || vk == 'p'))) { // 打印
            BrowserShowPrint();
            args->put_Handled(TRUE);
        } else if (ctrl && vk == VK_TAB) {               // 切下一个标签（外壳执行）
            if (g_keyFn) g_keyFn(L"tab:next", g_keyCtx);
            args->put_Handled(TRUE);
        } else if (ctrl && (vk == 'T' || vk == 't')) {   // 新建标签 / 恢复刚关的标签
            bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            if (g_keyFn) g_keyFn(shift ? L"tab:reopen" : L"tab:new", g_keyCtx);
            args->put_Handled(TRUE);
        } else if (ctrl && (vk == 'W' || vk == 'w')) {    // 关标签
            if (g_keyFn) g_keyFn(L"tab:close", g_keyCtx);
            args->put_Handled(TRUE);
        } else if (ctrl && (vk == 'D' || vk == 'd')) {    // 收藏当前页
            if (g_keyFn) g_keyFn(L"fav:add", g_keyCtx);
            args->put_Handled(TRUE);
        } else if (ctrl && (vk == VK_OEM_PLUS || vk == VK_ADD)) {
            BrowserZoomIn(); args->put_Handled(TRUE);
        } else if (ctrl && (vk == VK_OEM_MINUS || vk == VK_SUBTRACT)) {
            BrowserZoomOut(); args->put_Handled(TRUE);
        } else if (ctrl && (vk == '0' || vk == VK_NUMPAD0)) {
            BrowserZoomReset(); args->put_Handled(TRUE);
        } else if (ctrl && vk >= '1' && vk <= '9') {      // Ctrl+1..9 直切标签
            if (g_keyFn) {
                std::wstring code = L"tab:index:" + std::to_wstring((int)(vk - '0'));
                g_keyFn(code.c_str(), g_keyCtx);
            }
            args->put_Handled(TRUE);
        }
        return S_OK;
    }
};

// ---------------------------------------------------------------- 环境 / 控制器
struct CtlHandler : Cb<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler> {
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT hr, ICoreWebView2Controller* c) override {
        g_sh.ctlPending = false;
        if (!g_sh.host) { if (c) ((ICoreWebView2Controller*)c)->Release(); return S_OK; }
        if (FAILED(hr) || !c) {
            Blog("ctl failed hr=0x%08lX", (unsigned long)hr);
            g_sh.failed = true;
            InvalidateRect(g_sh.host, nullptr, TRUE);
            return S_OK;
        }
        g_sh.ctl = c;
        c->AddRef();
        if (g_sh.timer) { KillTimer(g_sh.host, 1); g_sh.timer = 0; }
        UpdateBounds();
        c->put_IsVisible(TRUE);

        // 面板底色：必须和当前情景一致，否则刷新/新标签时内核先刷一层白，就是用户说的「闪光弹」
        ICoreWebView2Controller2* c2 = nullptr;
        if (SUCCEEDED(c->QueryInterface(IID_ICoreWebView2Controller2, (void**)&c2)) && c2) {
            c2->put_DefaultBackgroundColor(SceneBgColor());
            c2->Release();
        }

        ICoreWebView2* wv = nullptr;
        if (FAILED(c->get_CoreWebView2(&wv)) || !wv) {
            g_sh.failed = true;
            InvalidateRect(g_sh.host, nullptr, TRUE);
            return S_OK;
        }
        g_sh.wv = wv;
        g_sh.ready = true;
        g_sh.failed = false;
        g_ctlIncognito = g_ctlWantIncognito;   // 记录这次真正建出来的模式（InPrivate / 普通）
        if (g_zoom != 1.0) c->put_ZoomFactor(g_zoom);   // 恢复上次的缩放比例

        ICoreWebView2Settings* set = nullptr;
        if (SUCCEEDED(wv->get_Settings(&set)) && set) {
            set->put_IsStatusBarEnabled(FALSE);
            set->put_AreDefaultContextMenusEnabled(TRUE);
            set->put_IsZoomControlEnabled(TRUE);
            set->Release();
        }

        EventRegistrationToken tk{};
        auto add = [&](auto* h) { h->Release(); };
        NavStartEv* s1 = new NavStartEv(); wv->add_NavigationStarting(s1, &tk); add(s1);
        NavDoneEv* s2 = new NavDoneEv(); wv->add_NavigationCompleted(s2, &tk); add(s2);
        TitleEv* s3 = new TitleEv(); wv->add_DocumentTitleChanged(s3, &tk); add(s3);
        SrcEv* s4 = new SrcEv(); wv->add_SourceChanged(s4, &tk); add(s4);
        NewWinEv* s5 = new NewWinEv(); wv->add_NewWindowRequested(s5, &tk); add(s5);
        MsgEv* s6 = new MsgEv(); wv->add_WebMessageReceived(s6, &tk); add(s6);
        ProcFailEv* s7 = new ProcFailEv(); wv->add_ProcessFailed(s7, &tk); add(s7);
        AccelEv* s8 = new AccelEv(); c->add_AcceleratorKeyPressed(s8, &tk); add(s8);

        // 下载接管（ICoreWebView2_4 起才有 add_DownloadStarting）：拿不到接口就跳过，不影响其它功能
        ICoreWebView2_4* wv4 = nullptr;
        if (SUCCEEDED(wv->QueryInterface(IID_ICoreWebView2_4, (void**)&wv4)) && wv4) {
            DownloadEv* s9 = new DownloadEv();
            wv4->add_DownloadStarting(s9, &tk);
            s9->Release();
            wv4->Release();
            Blog("download hook ok");
        } else {
            Blog("download hook unavailable");
        }

        // 证书错误自管（ICoreWebView2_14 起才有 add_ServerCertificateErrorDetected）：
        // 自签 / 不可信一律由大橘全屏警告页接管，点「确定访问」才 ALWAYS_ALLOW。
        ICoreWebView2_14* wv14 = nullptr;
        if (SUCCEEDED(wv->QueryInterface(IID_ICoreWebView2_14, (void**)&wv14)) && wv14) {
            CertErrEv* s10 = new CertErrEv();
            wv14->add_ServerCertificateErrorDetected(s10, &tk);
            s10->Release();
            wv14->Release();
            Blog("cert err hook ok");
        } else {
            Blog("cert err hook unavailable (kernel too old)");
        }

        g_switching = false;   // 事件挂完，后面的导航/标题事件照常记录
        Blog("ctl ready, navigate to %s", W2A(g_sh.lastInput).c_str());
        // 截图相册用虚拟主机直读本地 PNG（file:// 子资源会被 Chromium 拦掉）
        {
            std::wstring sd = BrowserShotDir();
            HRESULT mhr = MapShotHost(sd);
            Blog("shots mapping hr=0x%08x dir=%s", (unsigned)mhr, W2A(sd).c_str());
        }

        if (!g_pendingBuiltin.empty()) {
            std::wstring b = g_pendingBuiltin; g_pendingBuiltin.clear();
            if (b == L"agentperm") BrowserAgentPermPage();
            else if (b == L"ailocal") AiLocalPage();
            else if (b == L"aids") BrowserAiSettings();
            else if (g_sh.lastInput.empty()) GoHome();
            else NavToUrl(g_sh.lastInput);
        } else if (g_sh.lastInput.empty()) GoHome();
        else NavToUrl(g_sh.lastInput);
        // 创建期间外壳又切了标签（模式变了）：建完再换一次，保证 controller 模式与当前标签一致
        if (g_ctlIncognito != g_tabIncognito) {
            Blog("ctl mode mismatch rebuild want=%d", (int)g_tabIncognito);
            BrowserSwitchIncognito(g_tabIncognito, g_sh.lastInput.empty() ? nullptr : g_sh.lastInput.c_str());
        }
        return S_OK;
    }
};

struct EnvHandler : Cb<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler> {
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT hr, ICoreWebView2Environment* e) override {
        if (FAILED(hr) || !e) {
            Blog("env failed hr=0x%08lX", (unsigned long)hr);
            g_sh.failed = true;
            if (g_sh.host) InvalidateRect(g_sh.host, nullptr, TRUE);
            return S_OK;
        }
        if (g_sh.env) g_sh.env->Release();
        g_sh.env = e;
        e->AddRef();
        Blog("env ready");
        if (g_sh.host) StartBrowser();
        return S_OK;
    }
};

// 内核自带（Fixed Version Runtime）：exe 同目录的 WebView2Runtime 里有 msedgewebview2.exe 就算可用。
// 这样大橘浏览器不再依赖系统是否装了 WebView2，拷走整个 dist 目录即可在别人机器上跑。
static std::wstring LocalRuntimeDir() {
    std::wstring d = ExeDir() + L"\\WebView2Runtime";
    if (GetFileAttributesW((d + L"\\msedgewebview2.exe").c_str()) != INVALID_FILE_ATTRIBUTES) return d;
    return std::wstring();
}

static void EnsureEnvironment() {
    if (g_sh.env || g_sh.ctlPending) return;
    if (!g_comInit) {
        HRESULT hrCom = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (hrCom == S_OK || hrCom == S_FALSE) g_comInit = true;
        else Blog("com init hr=0x%08lX", (unsigned long)hrCom);
    }
    HMODULE ld = LoadLoader();
    if (!ld) {
        g_sh.failed = true;
        g_sh.err = L"内核文件缺失：WebView2Loader.dll 未找到 · 点一下重试";
        Blog("loader missing");
        if (g_sh.host) InvalidateRect(g_sh.host, nullptr, TRUE);
        return;
    }
    if (!g_pCreateEnv) {
        g_pCreateEnv = (PFN_CreateEnv)GetProcAddress(ld, "CreateCoreWebView2EnvironmentWithOptions");
        if (!g_pCreateEnv) {
            g_sh.failed = true;
            g_sh.err = L"内核文件不完整：缺少 CreateCoreWebView2EnvironmentWithOptions · 点一下重试";
            Blog("env entry missing");
            if (g_sh.host) InvalidateRect(g_sh.host, nullptr, TRUE);
            return;
        }
    }
    // 内核取用顺序：exe 自带的 WebView2Runtime → 系统 Evergreen → 都没有才引导安装。
    // 先探测清楚再建环境：不装运行时，后面 CreateEnv 必然失败，而失败码会被猜成别的原因。
    std::wstring useFolder = LocalRuntimeDir();
    if (!g_pGetVer)
        g_pGetVer = (PFN_GetVer)GetProcAddress(ld, "GetAvailableCoreWebView2BrowserVersionString");
    if (g_pGetVer) {
        if (!useFolder.empty()) {
            LPWSTR ver = nullptr;
            HRESULT hrL = g_pGetVer(useFolder.c_str(), &ver);
            bool okL = SUCCEEDED(hrL) && ver && ver[0];
            Blog("runtime local hr=0x%08lX ver=%s dir=%s", (unsigned long)hrL,
                 okL ? W2A(ver).c_str() : "(none)", W2A(useFolder).c_str());
            if (ver) CoTaskMemFree(ver);
            if (!okL) { Blog("runtime local unusable, fallback to system"); useFolder.clear(); }
        }
        if (useFolder.empty()) {
            LPWSTR ver = nullptr;
            HRESULT hrS = g_pGetVer(nullptr, &ver);
            bool okS = SUCCEEDED(hrS) && ver && ver[0];
            Blog("runtime system hr=0x%08lX ver=%s", (unsigned long)hrS, okS ? W2A(ver).c_str() : "(none)");
            if (ver) CoTaskMemFree(ver);
            if (!okS) {
                g_sh.failed = true;
                g_sh.needRuntime = true;
                g_sh.err = L"缺 WebView2 运行时（大橘浏览器靠它渲染网页）· 点这里下载安装，装完关掉重开";
                if (g_sh.host) InvalidateRect(g_sh.host, nullptr, TRUE);
                return;
            }
        }
    }
    std::wstring ud = DataDir();
    bool proxy = HasSystemProxy();
    EnvOptions* opt = proxy ? new EnvOptions() : nullptr;   // 无代理时传 nullptr 最稳
    auto* h = new EnvHandler();
    HRESULT hr = g_pCreateEnv(useFolder.empty() ? nullptr : useFolder.c_str(), ud.c_str(), opt, h);
    h->Release();
    if (opt) opt->Release();
    Blog("createEnv hr=0x%08lX proxy=%d kernel=%s", (unsigned long)hr, proxy ? 1 : 0,
         useFolder.empty() ? "system" : W2A(useFolder).c_str());
    if (FAILED(hr)) {
        // 失败即终止，不再往下走（原来只写日志继续执行，必然再次失败，界面永远是同一句笼统提示）
        g_sh.failed = true;
        if ((unsigned long)hr == 0x80010106UL)
            g_sh.err = L"内核启动失败：套间模式冲突(0x80010106) · 点一下重试";
        else if ((unsigned long)hr == 0x80070002UL) {
            // ERROR_FILE_NOT_FOUND：找不到 WebView2 运行时（也有极小概率是数据目录被删）
            // 原来的归类是「数据目录不可写」，方向完全错了 —— 用户照着重试永远修不好
            g_sh.needRuntime = true;
            g_sh.err = L"缺 WebView2 运行时（大橘浏览器靠它渲染网页）· 点这里下载安装，装完关掉重开";
        }
        else if ((unsigned long)hr == 0x80070005UL)
            g_sh.err = L"内核启动失败：数据目录不可写（0x80070005）· 点一下重试";
        else {
            wchar_t buf[64] = {};
            swprintf(buf, 64, L"内核启动失败(0x%08lX) · 点一下重试", (unsigned long)hr);
            g_sh.err = buf;
        }
        Blog("env failed hr=0x%08lX (classified)", (unsigned long)hr);
        if (g_sh.host) InvalidateRect(g_sh.host, nullptr, TRUE);
    }
}

static void StartBrowser() {
    if (!g_sh.env || !g_sh.host || g_sh.ctl || g_sh.ctlPending) return;
    g_switching = false;   // 走到这里旧 controller 已销毁，事件屏蔽到此为止（防止失败重试时标志卡死）
    g_sh.ctlPending = true;
    auto* h = new CtlHandler();
    g_ctlWantIncognito = g_tabIncognito;      // 本次要建哪种模式（外壳已按当前标签设好标志）
    bool want = g_ctlWantIncognito;
    HRESULT hr = E_FAIL;
    // 真无痕：用 InPrivate controller（独立 Cookie / 缓存 / localStorage，且不落盘）。
    // 依赖 SDK 的 ICoreWebView2Environment10 + ICoreWebView2ControllerOptions；内核太旧拿不到就退回普通模式。
    ICoreWebView2Environment10* e10 = nullptr;
    if (SUCCEEDED(g_sh.env->QueryInterface(IID_ICoreWebView2Environment10, (void**)&e10)) && e10) {
        ICoreWebView2ControllerOptions* opt = nullptr;
        if (SUCCEEDED(e10->CreateCoreWebView2ControllerOptions(&opt)) && opt) {
            opt->put_IsInPrivateModeEnabled(want ? TRUE : FALSE);
            hr = e10->CreateCoreWebView2ControllerWithOptions(g_sh.host, opt, h);
            opt->Release();
        }
        e10->Release();
        Blog("createCtl options inprivate=%d hr=0x%08lX", (int)want, (unsigned long)hr);
        if (SUCCEEDED(hr)) g_inPrivateUnsupported = false;
    } else {
        g_inPrivateUnsupported = true;
        Blog("inprivate unsupported, fallback to normal profile");
    }
    if (FAILED(hr)) {
        g_ctlWantIncognito = false;   // 退回普通 controller：无痕只剩行为层（不写历史、不显最近访问）
        hr = g_sh.env->CreateCoreWebView2Controller(g_sh.host, h);
        Blog("createCtl legacy hr=0x%08lX", (unsigned long)hr);
    }
    h->Release();
    if (FAILED(hr)) {
        g_sh.ctlPending = false;
        g_sh.failed = true;
        if (g_sh.host) InvalidateRect(g_sh.host, nullptr, TRUE);
    }
}

// 导航去重节流：同一地址 1 秒内重复下发直接忽略，避免页面脚本/事件/回车双触发
// 反复新建渲染进程（本次实测同一搜索 URL 被每秒重复导航多次，最终堆积上千内核进程）。
static bool ShouldThrottleNav(const std::wstring& u) {
    DWORD now = GetTickCount();
    if (!g_sh.lastNavUrl.empty() && g_sh.lastNavUrl == u) {
        if (g_sh.loading) return true;                       // 同地址上一次导航还没结束 → 直接忽略（原来只按 1 秒窗口，每秒仍放行一次真实导航）
        if (now - g_sh.lastNavTick < 2000) return true;      // 同地址 2 秒内重复下发也忽略
    }
    g_sh.lastNavUrl = u;
    g_sh.lastNavTick = now;
    return false;
}

// ---------------------------------------------------------------- 导航
static void GoHome() {
    LoadConfig();   // 必须放在 wv 判空之前：面板刚打开、内核还没就绪时若提前 return，
                    // 这次配置读取就被跳过 → 书签栏拿不到收藏数（favs=0）而不显示、设置项也全是默认值
    if (!g_sh.wv) { g_sh.lastInput.clear(); return; }
    LoadConfig();
    g_sh.lastInput.clear();
    g_sh.fallback.clear();
    g_sh.triedFallback = false;
    g_sh.lastNavUrl.clear();   // 回首页后允许立即再导航到任意地址
    g_sh.navFrozen = false;    // 回首页解除熔断
    g_sh.failStreak = 0;
    g_sh.failFirstTick = 0;
    // 起始页选择已取消：新建标签固定回到大橘首页
    g_sh.url.clear();   // 首页地址必须为空串：外壳据此清空地址栏（写中文占位会让地址栏一直残留上一页网址）
    g_sh.title = L"大橘浏览器";
    g_curKind = L"home";
    NavBuiltin(HomeHtml());
}

static void NavToUrl(const std::wstring& raw) {
    std::wstring fb;
    std::wstring u = ResolveUrlInput(raw, &fb);
    g_sh.lastInput = raw;
    g_sh.fallback = fb;
    g_sh.triedFallback = false;
    g_sh.navFrozen = false;      // 用户主动导航：解除熔断
    g_sh.failStreak = 0;
    g_sh.failFirstTick = 0;
    if (u.empty()) {
        // 首页搜索框已取消：地址栏里不像网址的输入（单词 / 中文 / 带空格）直接当搜索词交给搜索引擎，
        // 不再甩“这不像可访问的网址”的提示页——这也是常规浏览器的行为。
        NavToSearch(raw);
        return;
    }
    if (!SecAllowNav(u)) return;       // build26：http 明文页先过一道安全提示（HTTPS 直接放行）
    if (!CertGate(u)) return;              // build26：https 自签/不可信 → 全屏警告
    g_sh.url = u;
    g_curKind.clear();                 // 真实网页：不再是内置页
    if (!g_sh.wv) return;                 // 内核还没好，等 ready 后再跳
    if (ShouldThrottleNav(u)) return;     // 同一地址 1 秒内不重复下发
    Blog("nav %s", W2A(u).c_str());
    g_sh.wv->Navigate(u.c_str());
}

static void NavToSearch(const std::wstring& raw) {
    std::wstring u = ResolveSearchInput(raw);
    g_sh.lastInput = raw;
    g_sh.fallback.clear();
    g_sh.triedFallback = false;
    g_sh.navFrozen = false;      // 用户主动搜索：解除熔断
    g_sh.failStreak = 0;
    g_sh.failFirstTick = 0;
    if (u.empty()) { GoHome(); return; }
    g_sh.url = u;
    g_curKind.clear();                 // 搜索结果页：内置视图状态复位
    if (!g_sh.wv) return;
    if (ShouldThrottleNav(u)) return;
    Blog("search %s", W2A(u).c_str());
    g_sh.wv->Navigate(u.c_str());
}

// 截图完成回调：把流里的 PNG 落到「图片\大橘截图」
struct CapHandler : ICoreWebView2CapturePreviewCompletedHandler {
    LONG ref = 1;
    IStream* st = nullptr;
    std::wstring path;
    STDMETHODIMP QueryInterface(REFIID, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = static_cast<ICoreWebView2CapturePreviewCompletedHandler*>(this);
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&ref); }
    STDMETHODIMP_(ULONG) Release() override {
        LONG r = InterlockedDecrement(&ref);
        if (r == 0) delete this;
        return (ULONG)r;
    }
    STDMETHODIMP Invoke(HRESULT res) override {
        bool ok = false;
        Blog("capture invoke res=0x%08x", (unsigned)res);
        if (SUCCEEDED(res) && st) {
            HGLOBAL hg = nullptr;
            if (SUCCEEDED(GetHGlobalFromStream(st, &hg)) && hg) {
                const void* data = GlobalLock(hg);
                SIZE_T n = GlobalSize(hg);
                if (data && n > 0) {
                    FILE* f = _wfopen(path.c_str(), L"wb");
                    if (f) { fwrite(data, 1, n, f); fclose(f); ok = true; }
                }
                GlobalUnlock(hg);
            }
        }
        if (st) { st->Release(); st = nullptr; }
        if (ok) {
            PageToast(L"截图存好了，在「我的截图」里能看到喵");
            std::wstring p = path;
            if (OpenClipboard(nullptr)) {   // 顺手把图片路径塞进剪贴板，方便粘到聊天里
                EmptyClipboard();
                HGLOBAL htxt = GlobalAlloc(GMEM_MOVEABLE, (p.size() + 1) * sizeof(wchar_t));
                if (htxt) {
                    void* dst = GlobalLock(htxt);
                    if (dst) memcpy(dst, p.c_str(), (p.size() + 1) * sizeof(wchar_t));
                    GlobalUnlock(htxt);
                    SetClipboardData(CF_UNICODETEXT, htxt);
                }
                CloseClipboard();
            }
            Blog("capture saved %s", W2A(p).c_str());
        } else {
            PageToast(L"截图失败：内核没返回画面");
        }
        return S_OK;
    }
};

// 虚拟主机映射在 ICoreWebView2_3 上：基础 ICoreWebView2 没有这个方法，必须 QueryInterface
static HRESULT MapShotHost(const std::wstring& dir) {
    if (!g_sh.wv) return E_FAIL;
    ICoreWebView2_3* w3 = nullptr;
    HRESULT hr = g_sh.wv->QueryInterface(IID_ICoreWebView2_3, (void**)&w3);
    if (FAILED(hr) || !w3) return FAILED(hr) ? hr : E_NOINTERFACE;
    hr = w3->SetVirtualHostNameToFolderMapping(L"daju-shots", dir.c_str(),
            COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
    w3->Release();
    return hr;
}

// 截图目录：一律写到用户数据目录，绝不污染发布目录。
// 交付约束要求 dist\ 下只允许 Daju.exe 与 data\；旧实现优先用 <exe 目录>\browser，
// 实测在 dist\browser 里建目录并落 PNG，属于发布目录污染，故顺序改为 LocalAppData 优先。
// 候选顺序：%LOCALAPPDATA%\DajuPet\browser → <exe 目录>\browser（仅当上一处不可写时兜底）。
static std::wstring ShotExeDir() {
    wchar_t p[MAX_PATH] = {};
    if (!GetModuleFileNameW(nullptr, p, MAX_PATH)) return L"";
    std::wstring s = p;
    size_t sl = s.find_last_of(L"\\/");
    return (sl == std::wstring::npos) ? L"" : s.substr(0, sl);
}
std::wstring BrowserShotDir() {
    static std::wstring cached;
    if (!cached.empty()) return cached;
    std::vector<std::wstring> cands;
    wchar_t* la = _wgetenv(L"LOCALAPPDATA");
    if (la) cands.push_back(std::wstring(la) + L"\\DajuPet\\browser");
    std::wstring ed = ShotExeDir();
    if (!ed.empty()) cands.push_back(ed + L"\\browser");
    for (size_t i = 0; i < cands.size(); ++i) {
        CreateDirectoryW(cands[i].c_str(), nullptr);
        std::wstring probe = cands[i] + L"\\.write_probe";
        FILE* pf = _wfopen(probe.c_str(), L"wb");
        if (pf) {
            fclose(pf);
            DeleteFileW(probe.c_str());
            cached = cands[i];
            return cached;
        }
    }
    cached = cands.back();   // 都不可写：退回 LOCALAPPDATA（若连它都没有则用它兜底）
    CreateDirectoryW(cached.c_str(), nullptr);
    return cached;
}

// 我的截图：内置相册页（缩略图直读本地 PNG，可点开原图 / 打开文件夹 / 删掉）
static void ShotsDelete(const std::wstring& nm) {
    bool safe = nm.size() > 9 && nm.rfind(L"shot_", 0) == 0 &&
                nm.substr(nm.size() - 4) == L".png" &&
                nm.find_first_of(L"\\/:*?\"<>|") == std::wstring::npos;
    if (!safe) return;
    std::wstring fp = BrowserShotDir() + L"\\" + nm;
    if (DeleteFileW(fp.c_str())) Blog("shots del %s", W2A(nm).c_str());
    else Blog("shots del failed %s", W2A(nm).c_str());
}

// 相册里点图：面板内看大图（不跳出应用；系统默认看图程序不一定有，会弹“用什么打开”挡页面）
static void BrowserViewShot(const std::wstring& nm) {
    bool safe = nm.size() > 9 && nm.rfind(L"shot_", 0) == 0 &&
                nm.substr(nm.size() - 4) == L".png" &&
                nm.find_first_of(L"\\/:*?\"<>|") == std::wstring::npos;
    if (!safe) return;
    std::wstring html;
    html += L"<!doctype html><html lang='zh-CN'><head><meta charset='utf-8'><title>查看截图</title><style>";
    html += L"body{margin:0;padding:18px 22px 30px;background:#1f1a15;font-family:'Microsoft YaHei',sans-serif;color:#e9e1d5}";
    html += L"h1{font-size:16px;margin:0 0 12px;font-weight:400;color:#c9bcab}";
    html += L"button{font:13px sans-serif;padding:8px 14px;border:0;border-radius:9px;background:#f2913d;color:#fff;cursor:pointer;margin-right:8px}";
    html += L"button.ghost{background:#3a3128;color:#d9cebd}";
    html += L".wrap{text-align:center}";
    html += L".wrap img{max-width:100%;max-height:calc(100vh - 130px);border-radius:10px;box-shadow:0 6px 24px rgba(0,0,0,.5);background:#fff}";
    html += L"</style></head><body><h1>" + nm + L"</h1>";
    html += L"<div style='margin-bottom:14px'>";
    html += L"<button onclick=\"chrome.webview.postMessage('shots:back')\">回到我的截图</button>";
    html += L"<button class='ghost' onclick=\"chrome.webview.postMessage('shots:open')\">打开这个文件夹</button>";
    html += L"</div><div class='wrap'><img src='https://daju-shots/" + nm + L"'></div>";
    html += L"</body></html>";
    g_sh.url.clear();
    g_sh.lastInput.clear();
    g_curKind = L"shots";
    g_sh.title = L"查看截图";
    NavBuiltin(html);
    Blog("shots view %s", W2A(nm).c_str());
}

// 自检通道（WM_APP+126）：删掉最新一张，验证删除链路本身
void BrowserShotsDelNewest() {
    std::wstring dir = BrowserShotDir();
    WIN32_FIND_DATAW fd;
    HANDLE hf = FindFirstFileW((dir + L"\\shot_*.png").c_str(), &fd);
    if (hf == INVALID_HANDLE_VALUE) return;
    std::wstring best = fd.cFileName;
    while (FindNextFileW(hf, &fd)) {
        if (fd.cFileName > best) best = fd.cFileName;
    }
    FindClose(hf);
    ShotsDelete(best);
    BrowserShowShots();
}

void BrowserShowShots() {
    if (!g_sh.wv) return;
    std::wstring dir = BrowserShotDir();
    CreateDirectoryW(dir.c_str(), nullptr);
    MapShotHost(dir);
    std::vector<std::wstring> names;
    WIN32_FIND_DATAW fd;
    std::wstring pat = dir + L"\\shot_*.png";
    HANDLE hf = FindFirstFileW(pat.c_str(), &fd);
    if (hf != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) names.push_back(fd.cFileName);
        } while (FindNextFileW(hf, &fd));
        FindClose(hf);
    }
    std::sort(names.begin(), names.end());
    std::reverse(names.begin(), names.end());   // 文件名带时间戳，倒序即最新在前

    std::wstring html;
    html += L"<!doctype html><html lang='zh-CN'><head><meta charset='utf-8'><title>我的截图</title><style>";
    html += L"body{margin:0;padding:26px 30px 60px;background:#f7efe2;font-family:'Microsoft YaHei',sans-serif;font-size:14px;line-height:1.6;color:#4a4037}";
    html += L"h1{font-size:22px;margin:0 0 2px}.sub{color:#8b7c6b;margin-bottom:16px}";
    html += L".bar{display:flex;gap:10px;align-items:center;margin-bottom:14px;flex-wrap:wrap}";
    html += L"button{font:14px sans-serif;padding:9px 16px;border:0;border-radius:10px;background:#f2913d;color:#fff;cursor:pointer}";
    html += L"button.ghost{background:#fff;color:#8b7c6b;border:1px solid #eadfd0}";
    html += L".path{color:#a3947f;font-size:12px;word-break:break-all;margin-bottom:22px}";
    html += L".grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(260px,1fr));gap:16px}";
    html += L".card{background:#fff;border-radius:14px;overflow:hidden;box-shadow:0 2px 10px rgba(120,90,50,.08)}";
    html += L".card img{width:100%;height:200px;object-fit:contain;display:block;background:#faf7f1;cursor:zoom-in}";
    html += L".meta{display:flex;align-items:center;gap:8px;padding:9px 12px;font-size:12px;color:#8b7c6b}";
    html += L".meta .fn{flex:1;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}";
    html += L".meta button{padding:5px 10px;font-size:12px}";
    html += L".empty{color:#a3947f;padding:40px 0}";
    html += L"</style></head><body><h1>我的截图</h1>";
    html += L"<div class='sub'>共 " + std::to_wstring(names.size()) + L" 张 · 点图片看原图</div>";
    html += L"<div class='bar'><button onclick=\"chrome.webview.postMessage('shots:open')\">打开这个文件夹</button>";
    html += L"<button class='ghost' onclick='location.reload()'>刷新</button></div>";
    html += L"<div class='path'>" + dir + L"</div>";
    if (names.empty()) {
        html += L"<div class='empty'>还没有截图喵。在网页上点「…」→ 截图，就会出现在这里。</div>";
    } else {
        html += L"<div class='grid'>";
        int cap = 0;
        for (size_t i = 0; i < names.size(); ++i) {
            if (++cap > 240) break;
            const std::wstring& nm = names[i];
            html += L"<div class='card'><img loading='lazy' class='shot' src='https://daju-shots/" + nm + L"'"
                    L" onclick=\"chrome.webview.postMessage('shots:view:" + nm + L"')\">";
            html += L"<div class='meta'><span class='fn'>" + nm + L"</span>";
            html += L"<button class='ghost' onclick=\"chrome.webview.postMessage('shots:del:" + nm + L"')\">删掉</button></div></div>";
        }
        html += L"</div>";
    }
    html += L"</body></html>";

    std::wstring album = dir + L"\\album.html";
    FILE* af = _wfopen(album.c_str(), L"wb");
    if (!af) { PageToast(L"截图目录打不开喵"); return; }
    std::string u8 = W2AAll(html);
    fwrite(u8.data(), 1, u8.size(), af);
    fclose(af);

    g_sh.url.clear();           // 相册是内置页，地址栏不挂任何地址
    g_sh.lastInput.clear();
    g_curKind = L"shots";
    g_sh.title = L"我的截图";
    NavBuiltin(html);
    Blog("shots page n=%d dir=%s", (int)names.size(), W2A(dir).c_str());
}

bool BrowserCapturePage() {
    if (!g_sh.wv) { PageToast(L"浏览器还没起来喵"); return false; }
    std::wstring dir = BrowserShotDir();
    CreateDirectoryW(dir.c_str(), nullptr);
    if (dir.empty()) { PageToast(L"截图失败：找不到能写的目录"); return false; }
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t ts[64];
    // 注意：MinGW 下 %s 是窄字符指针，这里只用数字格式，避免宽的路径被截断
    swprintf(ts, 64, L"%04d%02d%02d_%02d%02d%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    std::wstring name = dir + L"\\shot_" + ts + L".png";
    IStream* s = nullptr;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &s)) || !s) { PageToast(L"截图失败：建流失败"); return false; }
    CapHandler* cb = new CapHandler();
    cb->st = s;
    cb->path = name;
    HRESULT hr = g_sh.wv->CapturePreview(COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG, s, cb);
    cb->Release();
    Blog("capture called hr=0x%08x path=%s", (unsigned)hr, W2A(name).c_str());
    if (FAILED(hr)) { s->Release(); PageToast(L"截图失败：内核拒绝（先让页面加载完）"); return false; }
    return true;
}


static LRESULT CALLBACK HostProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
        case WM_APP + 102: {         // AI 回复回到 UI 线程再注入浮窗
            if (g_aiThread.joinable()) g_aiThread.join();
            g_aiBusy = false;
            std::wstring out = g_aiOut;
            if (out.empty()) out = std::wstring(L"AI 没回复：") + (g_aiErr.empty() ? L"没拿到内容" : g_aiErr);
            std::wstring js = L"window.__djAiReply(" + JsQuote(out) + L");";
            if (g_sh.wv) g_sh.wv->ExecuteScript(js.c_str(), nullptr);
            return 0;
        }
        case WM_APP + 101: {         // 翻译结果回到 UI 线程再注入页面
            if (g_trThread.joinable()) g_trThread.join();
            g_trBusy = false;
            std::wstring out = g_trOut;
            if (out.empty()) {
                if (g_sh.wv) g_sh.wv->ExecuteScript(L"window.__djtBusy=0;", nullptr);
                PageToast(std::wstring(L"翻译失败：") + (g_trErr.empty() ? L"没拿到回复" : g_trErr));
                return 0;
            }
            // 2026-12-04 实测（mock 服务）发现：模型偶尔会把 \uE000…\uE001 术语占位符吞掉，
            // 还原时这些词就凭空消失，页面变成「about the and asks you to to the」这种断句。
            // 中文里混着缺词的英文残句比不翻译更糟，所以先核对占位符是否一个不少：
            // 缺了就放弃这一次注入，页面保持原文，并如实告诉用户。
            if (g_trGlossScene == 2 && !g_trGloss.empty()) {
                int missing = 0;
                for (size_t i = 0; i < g_trGloss.size(); ++i) {
                    std::wstring tok;
                    tok += (wchar_t)0xE000; tok += (wchar_t)(0xE100 + (int)i); tok += (wchar_t)0xE001;
                    if (out.find(tok) == std::wstring::npos) ++missing;
                }
                if (missing > 0) {
                    if (g_sh.wv) g_sh.wv->ExecuteScript(L"window.__djtBusy=0;", nullptr);
                    Blog("translate aborted: %d/%d placeholders lost by model", missing, (int)g_trGloss.size());
                    PageToast(L"这次译文把术语占位符弄丢了（" + std::to_wstring(missing) + L"/" +
                              std::to_wstring(g_trGloss.size()) + L" 个），页面先保持原文，再点一次翻译试试");
                    return 0;
                }
            }
            // 按单独的 “|||” 行切段
            std::vector<std::wstring> parts;
            size_t pos = 0;
            while (true) {
                size_t q = out.find(L"|||", pos);
                if (q == std::wstring::npos) { parts.push_back(out.substr(pos)); break; }
                parts.push_back(out.substr(pos, q - pos));
                pos = q + 3;
            }
            std::wstring js = L"window.__djtApply([";
            bool first = true;
            for (auto& s : parts) {
                std::wstring t = Trim(s);
                // 去掉模型可能加的行号 “12. ”
                size_t i = 0;
                while (i < t.size() && iswdigit(t[i])) ++i;
                if (i > 0 && i < t.size() && (t[i] == L'.' || t[i] == L'、')) {
                    size_t j = i + 1;
                    while (j < t.size() && t[j] == L' ') ++j;
                    t = t.substr(j);
                }
                if (t.empty()) continue;
                if (g_trGlossScene == 2) t = GhRestoreText(t);   // GitHub 模式：把术语占位还原成英文原词
                if (!first) js += L",";
                js += JsQuote(t);
                first = false;
            }
            js += L"]);";
            if (g_sh.wv) g_sh.wv->ExecuteScript(js.c_str(), nullptr);
            PageToast(g_trGlossScene == 2 ? L"已翻译本页（代码块与 GitHub 术语保持原文）"
                                          : L"已翻译本页（代码块保持原文）");
            Blog("translate applied parts=%d", (int)parts.size());
            return 0;
        }
        case WM_APP + 103: {         // 内核证书被拒：改由大橘全屏警告页接管（不在微软原生页上停留）
            CertShowPendingWarn();
            return 0;
        }
        case WM_SIZE:
            UpdateBounds();
            return 0;
        case WM_ERASEBKGND:
            return 1;      // 交给 WM_PAINT / WebView2，避免闪白
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            RECT rc; GetClientRect(h, &rc);
            if (!g_sh.ready) {
                // 启动占位页必须跟着情景模式走，否则暗色外壳下先甩一块大白板（用户实拍提过）。
                // 启动期 WM_PAINT 会被反复触发，画刷/字体按「档位」缓存，切档时才重建。
                static HBRUSH s_bgBrush = nullptr;
                static int    s_bgScene = -1;
                static HFONT  s_loadFont = nullptr;
                static HFONT  s_failFont = nullptr;
                if (!s_bgBrush || s_bgScene != g_scene) {
                    if (s_bgBrush) DeleteObject(s_bgBrush);
                    COLORREF bg = (g_scene == 2) ? RGB(13, 17, 23)
                                : (g_scene == 4) ? RGB(32, 33, 36)
                                : (g_scene == 3) ? RGB(246, 248, 250)
                                : RGB(255, 255, 255);
                    s_bgBrush = CreateSolidBrush(bg);
                    s_bgScene = g_scene;
                }
                if (!s_loadFont) s_loadFont = CreateFontW(-15, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                                        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                        DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
                if (!s_failFont) s_failFont = CreateFontW(-15, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET,
                                        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                        DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
                FillRect(dc, &rc, s_bgBrush);
                SetBkMode(dc, TRANSPARENT);
                SetTextColor(dc, g_sh.failed ? RGB(235, 120, 60)
                              : (g_scene == 2) ? RGB(139, 148, 158)
                              : (g_scene == 4) ? RGB(154, 160, 166) : RGB(140, 140, 140));
                HGDIOBJ old = SelectObject(dc, g_sh.failed ? s_failFont : s_loadFont);
                const wchar_t* t = L"正在启动大橘浏览器…";
                std::wstring failLine;   // 失败按原因分型：缺文件 / 数据目录不可写 / 套间冲突 / 其它
                if (g_sh.failed) {
                    failLine = g_sh.err.empty() ? L"浏览器内核没起来 · 点一下重试" : g_sh.err;
                    t = failLine.c_str();
                }
                if (!g_cfg.hideText)   // 精简文字：连这行提示也不画
                    DrawTextW(dc, t, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                SelectObject(dc, old);
            }
            EndPaint(h, &ps);
            return 0;
        }
        case WM_LBUTTONUP:
            if (g_sh.failed && !g_sh.ready) {
                // 缺运行时：第一次点＝打开微软官方引导安装程序；下载/装完后第二次点＝重新探测。
                // 这种前提下单纯重试必然还是失败，所以不能只给「点一下重试」。
                if (g_sh.needRuntime && !g_dlPageOpened) {
                    g_dlPageOpened = true;
                    ShellExecuteW(nullptr, L"open", L"https://go.microsoft.com/fwlink/p/?LinkId=2124703",
                                  nullptr, nullptr, SW_SHOWNORMAL);
                    Blog("needRuntime: opened download page");
                    if (g_sh.host) InvalidateRect(g_sh.host, nullptr, TRUE);
                    return 0;
                }
                // 先摘掉可能残留的失效控制器 / 网页引用，避免在已退出内核上再次创建
                if (g_sh.wv) { g_sh.wv->Release(); g_sh.wv = nullptr; }
                if (g_sh.ctl) { g_sh.ctl->Close(); g_sh.ctl->Release(); g_sh.ctl = nullptr; }
                g_sh.failed = false;
                g_sh.needRuntime = false;
                g_sh.err.clear();
                g_sh.ctlPending = false;
                g_sh.lastNavUrl.clear();
                InvalidateRect(h, nullptr, TRUE);
                EnsureEnvironment();
                if (g_sh.env) StartBrowser();
                if (!g_sh.timer) g_sh.timer = SetTimer(h, 1, 10000, nullptr);
            }
            return 0;
        case WM_TIMER:
            if (w == 2) {          // 无痕 / 普通 controller 重建：旧 controller 关闭后再延时建新的
                if (g_sh.timerInco) { KillTimer(h, 2); g_sh.timerInco = 0; }
                if (g_sh.env && !g_sh.ctl && !g_sh.ctlPending) StartBrowser();
                return 0;
            }
            if (w == 1 && !g_sh.ready) {
                // 环境已建 / 控制器创建中 = 内核在推进，继续等，绝不中途翻失败弹提示。
                // 只有环境和控制器都没起来，才由看门狗兜底标 failed。
                if (g_sh.env || g_sh.ctlPending) return 0;
                // build28.5：内核冷启动实测 14.7 秒（含 100MB+ 固定运行时加载），原来 20 秒硬判死
                // 在慢机器/首启动时会把正常启动误判成「内核没起来」。改为分档：30 秒才自动重建，
                // 60 秒还没环境才真报失败；真实失败（缺 loader / 缺入口 / CreateEnv 回调报错）
                // 由 EnsureEnvironment 和 EnvHandler 直接标 failed，不依赖这个计时器。
                g_wdTicks++;
                if (g_wdTicks < 3) { Blog("watchdog: tick %d, still starting", g_wdTicks); InvalidateRect(h, nullptr, TRUE); return 0; }
                // 30 秒还是空环境：先自动重试一次（强杀或残留 msedgewebview2 占着数据目录时能自愈）
                if (!g_wdAutoRetried) {
                    g_wdAutoRetried = true;
                    g_wdTicks = 0;
                    Blog("watchdog: not ready after 30s, auto retry once");
                    if (g_sh.wv) { g_sh.wv->Release(); g_sh.wv = nullptr; }
                    if (g_sh.ctl) { g_sh.ctl->Close(); g_sh.ctl->Release(); g_sh.ctl = nullptr; }
                    g_sh.ctlPending = false;
                    g_sh.failed = false;
                    g_sh.err.clear();
                    EnsureEnvironment();
                    if (g_sh.env) StartBrowser();
                    InvalidateRect(h, nullptr, TRUE);
                    return 0;
                }
                if (!g_sh.failed) Blog("watchdog: still not ready after retry");
                g_sh.failed = true;
                InvalidateRect(h, nullptr, TRUE);
            }
            return 0;
        case WM_DESTROY:
            return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static void RegisterHostClass() {
    static bool done = false;
    if (done) return;
    done = true;
    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = HostProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"DajuBrowserHost";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    static HBRUSH s_hostBg = nullptr;
    if (!s_hostBg) s_hostBg = CreateSolidBrush(RGB(253, 250, 247));   // 只建一次，类注册反复调用也不泄漏
    wc.hbrBackground = s_hostBg;  // 导航间隙不透明兜底，不透桌面
    wc.style = CS_DBLCLKS;
    RegisterClassExW(&wc);
}

// ---------------------------------------------------------------- 对外接口

// 当前 controller 是否已经是目标模式。内核还没起来时返回 true——那种情况下
// StartBrowser 会按 g_tabIncognito 直接建对应的 controller，不需要额外重建。
bool BrowserControllerModeMatches(bool incognito) {
    if (!g_sh.ready || !g_sh.ctl) return true;
    return g_ctlIncognito == incognito;
}

// 切换无痕模式 = 换 controller。WebView2 一个 controller 绑定一种 profile 模式
// （InPrivate 与普通互斥），运行中不能改，所以只能：旧 controller Close → 延时 800ms
// 再在同一父窗口上重建（旧 controller 没真正销毁时新 controller 会创建失败）。
// 重建后由 CtlHandler 按 g_sh.lastInput 恢复页面（空地址=起始页）。
void BrowserSwitchIncognito(bool on, const wchar_t* url) {
    BrowserSetTabIncognito(on);              // 先落标志，StartBrowser 读它
    if (!g_sh.host || !IsWindow(g_sh.host)) return;
    if (!g_sh.ready || !g_sh.ctl) return;    // 内核未就绪：下次 StartBrowser 自会按新标志建
    if (g_ctlIncognito == on) return;        // 模式已经对，什么都不用做
    Blog("switch incognito=%d (rebuild controller)", (int)on);
    g_switching = true;                      // 旧 controller 关闭前会甩 about:blank，屏蔽掉
    g_sh.lastInput = url ? url : L"";
    g_sh.lastNavUrl.clear();
    g_sh.builtinNav = false;
    g_sh.onBuiltin = false;
    g_curPageUrl.clear(); g_curPageTitle.clear();
    g_fillIdx = -1; g_fillUser.clear(); g_fillPass.clear();
    g_justAutofilled = false;
    if (g_sh.wv) { g_sh.wv->Release(); g_sh.wv = nullptr; }
    if (g_sh.ctl) {
        g_sh.ctl->put_IsVisible(FALSE);
        g_sh.ctl->Close();
        g_sh.ctl->Release();
        g_sh.ctl = nullptr;
    }
    g_sh.ready = false;
    g_sh.failed = false;
    g_sh.ctlPending = false;
    InvalidateRect(g_sh.host, nullptr, TRUE);
    if (g_sh.timerInco) KillTimer(g_sh.host, 2);
    g_sh.timerInco = SetTimer(g_sh.host, 2, 800, nullptr);
}

HWND CreateBrowserSheet(HWND parent, RECT contentRect) {
    if (!parent || !IsWindow(parent)) return nullptr;
    if (g_sh.host && IsWindow(g_sh.host)) DestroyBrowserSheet();
    RegisterHostClass();

    // 任务栏显隐由本体 main.cpp 统一决定（APPWINDOW / TOOLWINDOW），这里不再强制改写父窗扩展样式。

    int w = contentRect.right - contentRect.left;
    int hgt = contentRect.bottom - contentRect.top;
    if (w < 1) w = 1;
    if (hgt < 1) hgt = 1;

    HWND host = CreateWindowExW(0, L"DajuBrowserHost", L"",
                                WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                                contentRect.left, contentRect.top, w, hgt,
                                parent, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!host) { Blog("create host failed"); return nullptr; }

    g_sh.host = host;
    g_sh.parent = parent;
    g_sh.ready = false;
    g_sh.failed = false;
    g_sh.needRuntime = false;      // 每次重开面板重新探测，不继承上次的缺运行时报错
    g_sh.err.clear();
    g_dlPageOpened = false;
    g_wdAutoRetried = false;       // build28.5：每次重开面板都允许一次自动重试
    g_wdTicks = 0;
    g_sh.ctlPending = false;
    g_sh.title = L"大橘浏览器";
    g_sh.timer = SetTimer(host, 1, 10000, nullptr);   // 10 秒一拍看门狗：30 秒才自动重建，60 秒才报失败

    EnsureEnvironment();
    if (g_sh.env) StartBrowser();
    Blog("sheet created %dx%d", w, hgt);
    return host;
}

void DestroyBrowserSheet() {
    // 2026-11-21：本函数会被“关面板 + 进程退出”各调一次，第二次进来 g_sh.host 已是 nullptr。
    // 以前无论有没有真宿主都打 "sheet destroyed"，日志里出现同一秒两条销毁记录，
    // created/destroyed 计数失真（11-20 的 30:5 差异有一部分就是这么来的）。空调用单独记。
    bool hadHost = (g_sh.host != nullptr);
    if (g_sh.timer && g_sh.host) { KillTimer(g_sh.host, 1); g_sh.timer = 0; }
    if (g_sh.timerInco && g_sh.host) { KillTimer(g_sh.host, 2); g_sh.timerInco = 0; }
    if (g_sh.wv) {
        g_sh.wv->Release();
        g_sh.wv = nullptr;
    }
    if (g_sh.ctl) {
        g_sh.ctl->put_IsVisible(FALSE);   // 先隐藏，销毁瞬间不再往窗口上贴帧
        g_sh.ctl->Close();
        g_sh.ctl->Release();
        g_sh.ctl = nullptr;
    }
    // 环境保持常驻、这里不释放：WebView2 的 env->Release() 会在 UI 线程上等内核收尾，
    // 实测点关闭钮时能把消息循环卡住数秒，Windows 直接弹“Microsoft Windows 结束程序”窗口。
    // 常驻环境同时也让下次开面板秒起（不再是 createEnv 63 次那种反复重建）。
    if (g_sh.host) {
        HWND h = g_sh.host;
        g_sh.host = nullptr;
        DestroyWindow(h);
    }
    g_sh.parent = nullptr;
    g_sh.ready = false;
    g_sh.failed = false;
    g_sh.ctlPending = false;
    g_sh.loading = false;
    g_sh.url.clear();
    g_sh.lastInput.clear();
    g_sh.fallback.clear();
    g_sh.lastNavUrl.clear();
    g_sh.lastNavTick = 0;
    if (hadHost) Blog("sheet destroyed");
    else Blog("sheet destroy skipped: no host");
}

bool BrowserSheetAlive() { return g_sh.host && IsWindow(g_sh.host); }

void BrowserLayout(RECT contentRect) {
    if (!g_sh.host) return;
    SetWindowPos(g_sh.host, nullptr, contentRect.left, contentRect.top,
                  contentRect.right - contentRect.left, contentRect.bottom - contentRect.top,
                  SWP_NOZORDER | SWP_NOACTIVATE);
    UpdateBounds();
}
bool BrowserSheetReady() { return g_sh.ready; }
bool BrowserIsLoading() { return g_sh.loading; }
void BrowserSetKeyHook(BrKeyFn fn, void* ctx) { g_keyFn = fn; g_keyCtx = ctx; }

// 页内查找：在页面 DOM 里插一个浮层（不导航、不动页面状态），回车/下一个用 window.find 跳
const wchar_t* kFindJs =
    L"(function(){var o=document.getElementById('__djf');if(o)o.remove();"
    L"var b=document.createElement('div');b.id='__djf';"
    L"b.style.cssText='position:fixed;top:10px;right:14px;z-index:2147483647;background:#fffdf9;"
    L"border:1px solid #D9B79A;border-radius:12px;padding:6px 8px;box-shadow:0 6px 18px rgba(90,60,30,.18);"
    L"font:13px \"Microsoft YaHei UI\",sans-serif;display:flex;gap:6px;align-items:center';"
    L"b.innerHTML='<input id=\"__djfq\" placeholder=\"页内查找\" style=\"width:180px;border:1px solid #E3CCB6;"
    L"border-radius:9px;padding:4px 9px;outline:0\"><button id=\"__djfn\" style=\"border:0;background:#F4E3D3;"
    L"border-radius:9px;padding:5px 10px;cursor:pointer\">下一个</button><button id=\"__djfx\" style=\"border:0;"
    L"background:#F4E3D3;border-radius:9px;padding:5px 9px;cursor:pointer\">×</button>';"
    L"document.body.appendChild(b);var q=document.getElementById('__djfq');q.focus();"
    L"function nx(){if(q.value)window.find(q.value,false,false,true,false,false,false);}"
    L"q.onkeydown=function(e){if(e.key==='Enter'){e.preventDefault();nx();}else if(e.key==='Escape'){b.remove();}};"
    L"document.getElementById('__djfn').onclick=nx;"
    L"document.getElementById('__djfx').onclick=function(){b.remove();};})();";

bool BrowserFindStart() {
    if (!g_sh.wv || !g_sh.ready) return false;
    g_sh.wv->ExecuteScript(kFindJs, nullptr);
    return true;
}

// ---------------------------------------------------------------- 页面翻译
// 走本体同一套 ai_engine（DeepSeek / 任意 OpenAI 兼容端点），不另接一家。
// 采集时跳过 code/pre/script/style 等节点，所以代码块、命令、变量名原样保留。
static const wchar_t* kTransJs = L"(function(){try{"
    L"window.__djtApply=function(list){try{for(var i=0;i<list.length&&i<(window.__djtNodes||[]).length;i++){"
    L"window.__djtNodes[i].nodeValue=list[i];}window.__djtBusy=0;}catch(e){window.__djtBusy=0;}};"
    L"if(window.__djtBusy)return;"
    L"var skip=/^(SCRIPT|STYLE|CODE|PRE|TEXTAREA|INPUT|KBD|SAMP|VAR|SVG|CANVAS)$/;"
    L"var nodes=[];var w=document.createTreeWalker(document.body||document.documentElement,4,null);var n;"
    L"while((n=w.nextNode())){var t=n.nodeValue;if(!t)continue;var p=n.parentNode;if(!p||skip.test(p.nodeName))continue;"
    L"var s=t.replace(/\\s+/g,' ').trim();if(s.length<2)continue;if(!/[A-Za-z\\u4e00-\\u9fa5]/.test(s))continue;"
    L"nodes.push(n);if(nodes.length>=60)break;}"
    L"var all=nodes.map(function(x){return x.nodeValue}).join(' ');"
    L"var lat=(all.match(/[A-Za-z]/g)||[]).length,han=(all.match(/[\\u4e00-\\u9fa5]/g)||[]).length;"
    L"if(!window.__djForce&&!(lat>150&&han<(lat*0.1+5)))return;"
    L"if(!nodes.length)return;window.__djtNodes=nodes;window.__djtBusy=1;"
    L"var arr=nodes.map(function(x){return x.nodeValue.replace(/\\s+/g,' ').trim();});"
    L"chrome.webview.postMessage('trans:collect:'+arr.join('\\u0001'));"
    L"}catch(e){window.__djtBusy=0;}})();";

static std::wstring JsQuote(const std::wstring& s) {
    std::wstring o = L"\"";
    for (wchar_t c : s) {
        if (c == L'\\' ) o += L"\\\\";
        else if (c == L'"') o += L"\\\"";
        else if (c == L'\n') o += L"\\n";
        else if (c == L'\r') continue;
        else o += c;
    }
    o += L"\"";
    return o;
}

static void StartAiAsk(const std::wstring& q) {
    if (g_aiBusy) { PageToast(L"大橘还在想上一句喵"); return; }
    AiCfgLoad();
    AiConfig cfg = AiLoadConfig();          // 继承本体的云端/本地开关与默认值
    const AiProf* pr = (g_aiActive >= 0 && g_aiActive < (int)g_aiProf.size()) ? &g_aiProf[g_aiActive] : nullptr;
    if (pr) {                               // 选中的接口优先：一律按 OpenAI 兼容的云端接口发
        cfg.engine = 0;
        if (!pr->url.empty()) cfg.baseUrl = pr->url;
        if (!pr->key.empty()) cfg.apiKey = pr->key;
        if (!pr->model.empty()) cfg.model = pr->model;
    }
    if (cfg.engine == 0 && cfg.apiKey.empty()) { PageToast(L"AI 还没配 Key：去「…」→ AI 设置里填喵"); return; }
    g_aiBusy = true;
    g_aiOut.clear(); g_aiErr.clear();
    if (g_aiThread.joinable()) g_aiThread.join();
    g_aiThread = std::thread([q, cfg]() {
        std::wstring err;
        g_aiOut = AiChat(cfg,
            L"你是「大橘浏览器」的内置助手。回答用中文，简洁分点，涉及操作给具体步骤；不确定就直说不确定。",
            q, err);
        g_aiErr = err;
        if (g_trHost) PostMessageW(g_trHost, WM_APP + 102, 0, 0);
    });
}

// 页面内 AI 浮窗（注入一次即可，重复点只是聚焦）
static const wchar_t* kAiJs = LR"JS(
(function(){
  if (window.__djAiBox) { window.__djAiBox.style.display='block'; return; }
  var d=document.createElement('div'); d.id='djAiBox'; window.__djAiBox=d;
  d.style.cssText='position:fixed;left:18px;bottom:18px;width:340px;background:#fffdfa;border:1px solid #e8c9a8;border-radius:14px;box-shadow:0 8px 28px rgba(90,60,30,.22);font:13px "Microsoft YaHei UI","Microsoft YaHei",sans-serif;z-index:2147483000;overflow:hidden;color:#2d2318';
  d.innerHTML='<div style="padding:8px 10px;background:#fff3e6;font-weight:600">大橘 AI'+
    '<span id="djAiX" style="float:right;cursor:pointer;color:#b08968">✕</span></div>'+
    '<div id="djAiOut" style="max-height:220px;overflow:auto;padding:8px 10px;white-space:pre-wrap;line-height:1.5;color:#4a3a2a">问点什么吧～</div>'+
    '<div style="display:flex;gap:6px;padding:8px 10px;border-top:1px solid #f0e2d2">'+
    '<textarea id="djAiIn" rows="2" placeholder="输入问题，Ctrl+Enter 发送" style="flex:1;resize:none;border:1px solid #e3d3c1;border-radius:8px;padding:6px;font:13px inherit;outline:none"></textarea>'+
    '<button id="djAiGo" style="border:0;border-radius:8px;background:#eb783c;color:#fff;padding:0 12px;cursor:pointer">发送</button></div>';
  document.documentElement.appendChild(d);
  window.__djAiReply=function(t){
    var o=document.getElementById('djAiOut');
    o.textContent=t; o.scrollTop=0;
    var b=document.getElementById('djAiGo'); if(b){b.disabled=false;b.textContent='发送';}
  };
  document.getElementById('djAiX').onclick=function(){ d.style.display='none'; };
  function send(){
    var v=document.getElementById('djAiIn'); var t=(v.value||'').trim(); if(!t) return;
    var o=document.getElementById('djAiOut'); o.textContent='大橘想想…';
    var b=document.getElementById('djAiGo'); if(b){b.disabled=true;b.textContent='…';}
    chrome.webview.postMessage('ai:ask:'+t);
  }
  document.getElementById('djAiGo').onclick=send;
  document.getElementById('djAiIn').addEventListener('keydown',function(e){
    if(e.key==='Enter'&&(e.ctrlKey||e.metaKey)){ e.preventDefault(); send(); }
  });
})();
)JS";

void BrowserAiPanel() {
    if (!g_sh.wv) return;
    g_sh.wv->ExecuteScript(kAiJs, nullptr);
}

// ---------------------------------------------------------------- 情景模式（build30 · 261203-1）
// 外壳只负责配色/装饰；这里负责「翻译策略」，因为翻译在浏览器内核侧。
//   代码模式(3)：整页不翻译（读源码时翻译只会帮倒忙）
//   GitHub 模式(2)：正文照样翻译，但 code/pre 本来就跳过，再把 fork/commit/pull request
//                   这类术语用私有区字符占位保护起来，翻完原样还原（模型不得改写成中文）
void BrowserSetScene(int scene) {
    if (scene >= 0 && scene <= 5) g_scene = scene;
    // 立刻改内核默认底色：刷新/新标签的空窗期先刷底色，暗色档不会再闪白
    if (g_sh.ctl) {
        ICoreWebView2Controller2* c2 = nullptr;
        if (SUCCEEDED(g_sh.ctl->QueryInterface(IID_ICoreWebView2Controller2, (void**)&c2)) && c2) {
            c2->put_DefaultBackgroundColor(SceneBgColor());
            c2->Release();
        }
        if (g_sh.host) InvalidateRect(g_sh.host, nullptr, TRUE);
    }
}
int  BrowserGetScene() { return g_scene; }
void BrowserSetScenePref(int pref) { if (pref >= 0 && pref <= 6) g_scenePref = pref; }
void BrowserSetSceneHook(BrSceneHookFn fn, void* ctx) { g_sceneHook = fn; g_sceneHookCtx = ctx; }
// 运行中切档：外壳只重画了自己那一层，WebView2 里的内置页是生成时按当时档位烤死的，
// 不重新导航就会留在旧配色（实测「外壳已全暗、页面还全白」就是这么来的）。
// 这里直接改现行页面的 style 节点，既不丢滚动位置也不丢输入内容；非内置页一律不动。
bool BrowserApplySceneLive() {
    if (!g_sh.wv || !g_sh.onBuiltin) return false;
    bool dark = (g_scene == 2 || g_scene == 4);
    std::wstring js =
        L"(function(){var c=\"" + EscapeJs(SceneDarkCssText()) + L"\";"
        L"var s=document.getElementById('djDark');"
        L"if(" + std::wstring(dark ? L"1" : L"0") + L"){"
        L"if(!s){var t=document.createElement('style');t.id='djDark';t.textContent=c;"
        L"(document.head||document.documentElement).appendChild(t);}}"
        L"else{if(s&&s.parentNode)s.parentNode.removeChild(s);}"
        L"var h0=document.getElementById('djHero');"
        L"if(" + std::wstring(g_scene == 0 ? L"1" : L"0") + L"){"
        L"if(!h0){var t2=document.createElement('style');t2.id='djHero';"
        L"t2.textContent='.hero{display:none !important}';"
        L"(document.head||document.documentElement).appendChild(t2);}}"
        L"else{if(h0&&h0.parentNode)h0.parentNode.removeChild(h0);}"
        L"})();";
    g_sh.wv->ExecuteScript(js.c_str(), nullptr);
    return true;
}

static const wchar_t* kGhGloss[] = {
    L"GitHub Actions", L"GitHub Copilot", L"GitHub Pages", L"github.com", L"GitHub",
    L"pull request", L"pull requests", L"repository", L"repositories", L"repo", L"repos",
    L"commit", L"commits", L"branch", L"branches", L"fork", L"forks", L"merge", L"merged",
    L"rebase", L"issue", L"issues", L"clone", L"release", L"releases", L"tag", L"tags",
    L"workflow", L"workflows", L"action", L"actions", L"diff", L"blame", L"checks",
    L"review", L"reviews", L"gist", L"discussion", L"discussions", L"contributor",
    L"maintainers", L"maintainer", L"sponsor", L"webhook", L"README", L"LICENSE",
    L"CHANGELOG", L"CI", L"PR"
};
// 术语占位表：一次翻译过程中 originals 与 token 序号一一对应
static bool GhSame(const std::wstring& a, size_t pos, const std::wstring& t) {
    if (pos + t.size() > a.size()) return false;
    for (size_t k = 0; k < t.size(); ++k)
        if (towlower(a[pos + k]) != towlower(t[k])) return false;
    return true;
}
static bool GhAlnum(wchar_t c) { return iswalnum((wint_t)c) != 0; }

static std::wstring GhProtectText(const std::wstring& in) {
    std::wstring out;
    out.reserve(in.size() + 16);
    size_t i = 0;
    while (i < in.size()) {
        bool hit = false;
        for (const wchar_t* term : kGhGloss) {
            std::wstring t(term);
            if (!GhSame(in, i, t)) continue;
            bool leftOk = (i == 0) || !GhAlnum(in[i - 1]);
            bool rightOk = (i + t.size() >= in.size()) || !GhAlnum(in[i + t.size()]);
            if (!leftOk || !rightOk) continue;
            int idx = -1;
            std::wstring raw = in.substr(i, t.size());
            for (size_t g = 0; g < g_trGloss.size(); ++g)
                if (_wcsicmp(g_trGloss[g].c_str(), raw.c_str()) == 0) { idx = (int)g; break; }
            if (idx < 0) { g_trGloss.push_back(raw); idx = (int)g_trGloss.size() - 1; }
            if (idx >= 900) continue;             // 占位区不够用就放弃这次保护，不影响翻译本身
            out += (wchar_t)0xE000; out += (wchar_t)(0xE100 + idx); out += (wchar_t)0xE001;
            i += t.size();
            hit = true;
            break;
        }
        if (!hit) { out += in[i]; ++i; }
    }
    return out;
}
static std::wstring GhRestoreText(const std::wstring& in) {
    std::wstring out;
    out.reserve(in.size() + 16);
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == (wchar_t)0xE000 && i + 2 < in.size() && in[i + 2] == (wchar_t)0xE001) {
            int idx = (int)(in[i + 1] - 0xE100);
            if (idx >= 0 && idx < (int)g_trGloss.size()) out += g_trGloss[idx];
            i += 2;
            continue;
        }
        out += in[i];
    }
    return out;
}

static void StartTranslate(const std::wstring& payload) {
    if (g_trBusy.exchange(true)) return;                 // 同类请求正在进行
    AiConfig cfg = AiLoadConfig();
    if (cfg.engine == 0 && cfg.apiKey.empty()) {         // 云端必须有 key；本地引擎不用
        g_trBusy = false;
        PageToast(L"翻译要先在设置里填 DeepSeek API Key 喵");
        return;
    }
    std::vector<std::wstring> lines = SplitW(payload, (wchar_t)1);
    if (lines.empty()) { g_trBusy = false; return; }
    int scene = g_scene;
    g_trGlossScene = scene;
    g_trGloss.clear();
    if (scene == 2) {                        // GitHub 模式：术语先占位，翻完还原
        for (auto& ln : lines) ln = GhProtectText(ln);
    }
    g_trOut.clear(); g_trErr.clear();
    g_trHost = g_sh.host;
    if (g_trThread.joinable()) g_trThread.join();
    g_trThread = std::thread([lines, cfg, scene]() {
        std::wstring sys = L"你是网页翻译器。输入是若干段网页文本，每段一行。请逐段翻译成简体中文："
                           L"只输出译文，段与段之间用单独一行 ||| 分隔，段数与输入严格一致，不要解释、不要编号；"
                           L"代码、命令、变量名、URL、专有名词保持原文不变。";
        if (scene == 2) {
            sys += L"这是 GitHub 页面：代码块一律保持原文；单词 fork / commit / pull request / issue / branch / "
                   L"merge / repository / release / tag / clone / workflow / review / CI / PR 等术语必须保留英文原文，"
                   L"不得译成中文；文中出现的 \\uE000…\\uE001 占位符必须原样保留，不得改写、删除或翻译。";
        }
        std::wstring user;
        for (size_t i = 0; i < lines.size(); ++i) {
            if (i) user += L"\n";
            user += lines[i];
        }
        std::wstring err;
        g_trOut = AiChat(cfg, sys, user, err);
        g_trErr = err;
        if (g_trHost) PostMessageW(g_trHost, WM_APP + 101, 0, 0);
    });
}

bool BrowserTranslatePage() {
    if (!g_sh.wv || !g_sh.ready) return false;
    if (g_scene == 3) {                     // 代码模式：读源码不翻译
        PageToast(L"代码模式不翻译本页（切到标准或 GitHub 情景再翻）");
        return true;
    }
    g_sh.wv->ExecuteScript(L"window.__djForce=1;", nullptr);
    g_sh.wv->ExecuteScript(kTransJs, nullptr);
    return true;
}

// 英文页自动翻译：调用同一段采集脚本，force=0 时只有“拉丁字母多、汉字几乎没有”才动手
static void AutoTranslateIfEnglish() {
    if (!g_sh.wv || !g_sh.ready) return;
    if (g_scene == 3) return;               // 代码模式不自动翻译
    AiConfig cfg = AiLoadConfig();
    if (cfg.engine == 0 && cfg.apiKey.empty()) return;
    g_sh.wv->ExecuteScript(L"window.__djForce=0;", nullptr);
    g_sh.wv->ExecuteScript(kTransJs, nullptr);
}

bool BrowserNavigate(const wchar_t* url) {
    Blog("BrowserNavigate host=%p wv=%p url=%s", (void*)g_sh.host, (void*)g_sh.wv,
         url && url[0] ? W2A(url).c_str() : "(empty)");
    if (!g_sh.host) return false;
    if (!url || !url[0]) { GoHome(); return true; }
    NavToUrl(url);
    return true;
}

bool BrowserSearch(const wchar_t* query) {
    if (!g_sh.host) return false;
    if (!query || !query[0]) { GoHome(); return true; }
    NavToSearch(query);
    return true;
}

// 网址框专用入口：只认网址。ResolveUrlInput 返回空串＝这串字不像地址（单词/中文/带空格），
// 此时明确返回 false，让外壳提示用户去右侧搜索框，而不是像 BrowserNavigate 那样兜底成搜索。
bool BrowserGotoUrlOnly(const wchar_t* input) {
    if (!g_sh.host) return true;
    std::wstring in = Trim(input ? input : L"");
    if (in.empty()) { GoHome(); return true; }
    // 两个网址粘在一起：不发这个必然失败的请求，直接说明原因（根因是外壳地址框不清空，见 B1）。
    if (LooksLikeTwoUrls(in)) {
        Blog("nav reject double url: %s", W2A(in).c_str());
        g_sh.lastInput = in;
        ShowErrorPage(in, L"这个地址里像是有两个网址拼在一起（多半是地址栏没清空，新网址接在了旧网址后面）—— 清空地址栏，只留一个网址再输入");
        return true;
    }
    std::wstring fb;
    std::wstring u = ResolveUrlInput(in, &fb);
    if (u.empty()) return false;
    NavToUrl(in);
    return true;
}

// 搜索框专用入口：不解析成网址，直接走默认引擎
bool BrowserSearchKeyword(const wchar_t* kw) {
    if (!g_sh.host) return false;
    std::wstring q = Trim(kw ? kw : L"");
    if (q.empty()) return false;
    NavToSearch(q);
    return true;
}

void BrowserOpenSettings() {
    if (!g_sh.wv) return;
    g_sh.lastInput.clear();
    g_curKind = L"settings";
    NavBuiltin(SettingsHtml());
}

void BrowserShowBuiltin(const wchar_t* kind) {
    if (!g_sh.wv || !kind || !kind[0]) return;
    DWORD t0 = GetTickCount();
    std::wstring k = kind;
    g_sh.lastInput.clear();
    g_sh.fallback.clear();
    g_sh.triedFallback = false;
    g_sh.url = k;
    g_sh.title = k;
    Blog("builtin page: %s", W2A(k).c_str());
    g_curKind = k;
    NavBuiltin(BuiltinHtml(k));
    Blog("builtin %s built in %lu ms", W2A(k).c_str(), (unsigned long)(GetTickCount() - t0));
}

// 外壳面板快捷键入口（内核加速器仅在网页拥有焦点时触发，外壳层补一层兜底）
void BrowserGoBack()    { if (g_sh.wv) g_sh.wv->GoBack(); }
void BrowserGoForward()  { if (g_sh.wv) g_sh.wv->GoForward(); }
void BrowserReload() {
    // 内置页（首页/设置/收藏/下载/历史/工作区）不能用内核 Reload：
    // NavigateToString 的文档重载后会变空白，表现为“点刷新变成一页新的空白/首页”。
    // 这里按当前页种类重新渲染，页面内容原样保留。
    if (g_curKind == L"shots") { BrowserShowShots(); return; }
    if (g_curKind == L"home") { GoHome(); return; }
    if (g_curKind == L"settings") { BrowserOpenSettings(); return; }
    if (!g_curKind.empty()) { BrowserShowBuiltin(g_curKind.c_str()); return; }
    if (!g_sh.wv) return;
    std::wstring u = g_sh.url;
    if (u.find(L"://") == std::wstring::npos) {          // about:blank 之类：按上次输入重导航
        if (!g_sh.lastInput.empty()) NavToUrl(g_sh.lastInput);
        else GoHome();
        return;
    }
    Blog("reload %s", W2A(u).c_str());
    g_sh.wv->Reload();
}
void BrowserGoHome()    { GoHome(); }

bool BrowserCanGoBack() {
    BOOL b = FALSE;
    if (g_sh.wv && SUCCEEDED(g_sh.wv->get_CanGoBack(&b))) return b != FALSE;
    return false;
}
bool BrowserCanGoForward() {
    BOOL b = FALSE;
    if (g_sh.wv && SUCCEEDED(g_sh.wv->get_CanGoForward(&b))) return b != FALSE;
    return false;
}

// 2026-12-03 修复：g_curPageUrl 是事件缓存，导航失败弹错误页（NavBuiltin）会把它清空，
// 之后 SourceChanged 若晚到也可能留空。收藏时补一手“实时取源地址”，
// 只在拿到真实 http(s) 地址时才放行，内置页/错误页（about:blank 等）仍会被拒。
static std::wstring LivePageUrlForFav() {
    if (!g_sh.onBuiltin && g_curPageUrl.find(L"://") != std::wstring::npos) return g_curPageUrl;
    if (g_sh.wv) {
        LPWSTR u = nullptr;
        if (SUCCEEDED(g_sh.wv->get_Source(&u)) && u) {
            std::wstring s(u);
            CoTaskMemFree(u);
            if (s.find(L"://") != std::wstring::npos) return s;
        }
    }
    return L"";
}

bool BrowserAddFavoriteCurrent() {
    std::wstring url = LivePageUrlForFav();
    if (url.empty()) return false;
    for (const auto& f : g_cfg.favs) if (f.url == url) return false;   // 已在收藏夹
    std::wstring name = g_curPageTitle.empty() ? ShortHost(url) : g_curPageTitle;
    g_cfg.favs.push_back({ name, url });
    g_curPageUrl = url;
    SaveConfig();
    PageToast(L"已收藏：" + name);
    Blog("fav added %s", W2A(url).c_str());
    return true;
}

// 一键导入：从 Edge / Chrome 的 Bookmarks 文件里抓 url+name，合并进大橘收藏夹（去重）
static bool ImportFromBookmarksFile(const std::wstring& path, int& addedOut) {
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return false;
    std::string raw;
    char buf[8192];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) raw.append(buf, n);
    fclose(f);
    if (raw.empty()) return false;
    std::wstring w;
    w.resize(raw.size() * 2);
    int wn = MultiByteToWideChar(CP_UTF8, 0, raw.c_str(), (int)raw.size(), (w.data()), (int)w.size());
    if (wn <= 0) return false;
    w.resize(wn);

    auto unesc = [](std::wstring s) {
        std::wstring o;
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == L'\\' && i + 1 < s.size()) { o += s[i + 1]; ++i; }
            else o += s[i];
        }
        return o;
    };
    size_t pos = 0;
    while ((pos = w.find(L"\"url\": \"", pos)) != std::wstring::npos) {
        size_t u0 = pos + 8;
        size_t u1 = w.find(L'"', u0);
        if (u1 == std::wstring::npos) break;
        std::wstring url = unesc(w.substr(u0, u1 - u0));
        // 往前找最近的 "name":
        size_t np = w.rfind(L"\"name\": \"", pos);
        std::wstring name;
        if (np != std::wstring::npos) {
            size_t n0 = np + 9, n1 = w.find(L'"', n0);
            if (n1 != std::wstring::npos) name = unesc(w.substr(n0, n1 - n0));
        }
        if (url.find(L"http") == 0) {
            if (name.empty()) name = ShortHost(url);
            bool dup = false;
            for (const auto& fv : g_cfg.favs) if (fv.url == url) { dup = true; break; }
            if (!dup) { g_cfg.favs.push_back({ name, url }); ++addedOut; }
        }
        pos = u1;
    }
    return true;
}

bool BrowserFavImport() {
    std::wstring local;
    wchar_t* la = _wgetenv(L"LOCALAPPDATA");
    if (la) local = la;
    int added = 0;
    std::wstring paths[2] = {
        local + L"\\Microsoft\\Edge\\User Data\\Default\\Bookmarks",
        local + L"\\Google\\Chrome\\User Data\\Default\\Bookmarks"
    };
    bool any = false;
    for (int i = 0; i < 2; ++i) if (ImportFromBookmarksFile(paths[i], added)) any = true;
    if (!any) { PageToast(L"没找到 Edge / Chrome 的书签文件，导入不了喵"); return false; }
    SaveConfig();
    PageToast(added > 0 ? (L"已导入 " + std::to_wstring(added) + L" 条书签") : L"没有新书签可导入");
    Blog("fav import added=%d", added);
    return true;
}

// ================= 密码保险箱（主密码 + 加盐 SHA-256 校验 + 条目密钥加密）=================
static const unsigned int K256[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2 };

static inline unsigned int RR(unsigned int x, int n) { return (x >> n) | (x << (32 - n)); }

static void Sha256(const unsigned char* data, size_t len, unsigned char out[32]) {
    unsigned int h[8] = { 0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19 };
    std::vector<unsigned char> msg(data, data + len);
    size_t bits = len * 8;
    msg.push_back(0x80);
    while (msg.size() % 64 != 56) msg.push_back(0);
    for (int i = 7; i >= 0; --i) msg.push_back((unsigned char)((bits >> (i * 8)) & 0xFF));
    for (size_t off = 0; off < msg.size(); off += 64) {
        unsigned int w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = (msg[off + i * 4] << 24) | (msg[off + i * 4 + 1] << 16) | (msg[off + i * 4 + 2] << 8) | msg[off + i * 4 + 3];
        for (int i = 16; i < 64; ++i) {
            unsigned int s0 = RR(w[i - 15], 7) ^ RR(w[i - 15], 18) ^ (w[i - 15] >> 3);
            unsigned int s1 = RR(w[i - 2], 17) ^ RR(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        unsigned int a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], gg = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            unsigned int S1 = RR(e, 6) ^ RR(e, 11) ^ RR(e, 25);
            unsigned int ch = (e & f) ^ (~e & gg);
            unsigned int t1 = hh + S1 + ch + K256[i] + w[i];
            unsigned int S0 = RR(a, 2) ^ RR(a, 13) ^ RR(a, 22);
            unsigned int mj = (a & b) ^ (a & c) ^ (b & c);
            unsigned int t2 = S0 + mj;
            hh = gg; gg = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += gg; h[7] += hh;
    }
    for (int i = 0; i < 8; ++i) { out[i * 4] = (unsigned char)(h[i] >> 24); out[i * 4 + 1] = (unsigned char)(h[i] >> 16); out[i * 4 + 2] = (unsigned char)(h[i] >> 8); out[i * 4 + 3] = (unsigned char)h[i]; }
}

static std::wstring HexOf(const unsigned char* d, int n) {
    std::wstring s; wchar_t b[8];
    for (int i = 0; i < n; ++i) { swprintf(b, 8, L"%02x", d[i]); s += b; }
    return s;
}
static std::wstring Sha256Hex(const std::wstring& s) {
    unsigned char out[32];
    Sha256((const unsigned char*)s.c_str(), s.size() * sizeof(wchar_t), out);
    return HexOf(out, 32);
}

static std::wstring A2W(const std::string& a) {
    if (a.empty()) return std::wstring();
    int need = MultiByteToWideChar(CP_UTF8, 0, a.c_str(), (int)a.size(), nullptr, 0);
    if (need <= 0) return std::wstring();
    std::wstring w; w.resize((size_t)need);
    MultiByteToWideChar(CP_UTF8, 0, a.c_str(), (int)a.size(), w.data(), need);
    return w;
}

// ---------------------------------------------------------------------------
// build28：安全加固基础件
//  原来那套「SHA256(固定盐 + 密码)」只够防君子：固定盐意味着同一个密码在任何机器
//  上算出的哈希都一样，可以直接拿彩虹表对；条目再用 SHA256(key||i) 只取 1 字节异或，
//  等于没有密钥流，也没有完整性校验，改一个密文字节不会被发现。这里补上
//  HMAC-SHA256 / PBKDF2 / 系统随机数 / DPAPI，后面的保险箱与 AI Key 全部建在这上面。
// ---------------------------------------------------------------------------
static void HmacSha256(const unsigned char* key, size_t keyLen,
                       const unsigned char* msg, size_t msgLen, unsigned char out[32]) {
    unsigned char k[64]; memset(k, 0, 64);
    if (keyLen > 64) { Sha256(key, keyLen, k); keyLen = 32; }
    else if (keyLen) memcpy(k, key, keyLen);
    unsigned char ipad[64], opad[64];
    for (int i = 0; i < 64; ++i) { ipad[i] = (unsigned char)(k[i] ^ 0x36); opad[i] = (unsigned char)(k[i] ^ 0x5c); }
    std::vector<unsigned char> inner(64 + msgLen);
    memcpy(inner.data(), ipad, 64);
    if (msgLen) memcpy(inner.data() + 64, msg, msgLen);
    unsigned char ih[32]; Sha256(inner.data(), inner.size(), ih);
    unsigned char outer[96];
    memcpy(outer, opad, 64); memcpy(outer + 64, ih, 32);
    Sha256(outer, 96, out);
}

// PBKDF2-HMAC-SHA256，输出 32 字节（单块够用）
static void Pbkdf2Sha256(const unsigned char* pw, size_t pwLen,
                         const unsigned char* salt, size_t saltLen,
                         int iters, unsigned char out[32]) {
    if (iters < 1) iters = 1;
    std::vector<unsigned char> m(saltLen + 4);
    if (saltLen) memcpy(m.data(), salt, saltLen);
    m[saltLen] = 0; m[saltLen + 1] = 0; m[saltLen + 2] = 0; m[saltLen + 3] = 1;
    unsigned char u[32], t[32];
    HmacSha256(pw, pwLen, m.data(), m.size(), u);
    memcpy(t, u, 32);
    for (int i = 1; i < iters; ++i) {
        HmacSha256(pw, pwLen, u, 32, u);
        for (int b = 0; b < 32; ++b) t[b] ^= u[b];
    }
    memcpy(out, t, 32);
}

// 系统级随机数（advapi32 的 SystemFunction036），不自己造 PRNG
static bool HostRand(void* buf, int n) {
    typedef BOOLEAN (WINAPI* RtlGenRandomFn)(PVOID, ULONG);
    HMODULE h = LoadLibraryW(L"advapi32.dll");
    if (!h) return false;
    RtlGenRandomFn f = (RtlGenRandomFn)GetProcAddress(h, "SystemFunction036");
    bool ok = (f != nullptr) && f(buf, (ULONG)n);
    FreeLibrary(h);
    return ok;
}

static bool HexToBytes(const std::wstring& h, std::vector<unsigned char>& out) {
    out.clear();
    if (h.empty() || (h.size() % 2)) return false;
    for (size_t i = 0; i + 1 < h.size(); i += 2) {
        unsigned int v = 0;
        for (int j = 0; j < 2; ++j) {
            wchar_t c = h[i + j]; v <<= 4;
            if (c >= L'0' && c <= L'9') v |= (unsigned int)(c - L'0');
            else if (c >= L'a' && c <= L'f') v |= (unsigned int)(c - L'a' + 10);
            else if (c >= L'A' && c <= L'F') v |= (unsigned int)(c - L'A' + 10);
            else return false;
        }
        out.push_back((unsigned char)v);
    }
    return true;
}

// DPAPI：只有当前 Windows 账号能解开，拷到别的机器/别的账号都是废数据
static std::wstring DpapiSeal(const std::wstring& plain) {
    if (plain.empty()) return L"";
    std::string u8 = W2AAll(plain);
    DATA_BLOB in = {}; in.pbData = (BYTE*)u8.data(); in.cbData = (DWORD)u8.size();
    DATA_BLOB enc = {};
    if (!CryptProtectData(&in, L"DajuPet", nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &enc)) return L"";
    std::wstring hex = HexOf(enc.pbData, (int)enc.cbData);
    LocalFree(enc.pbData);
    return L"dpapi:" + hex;
}
static std::wstring DpapiUnseal(const std::wstring& stored) {
    if (stored.size() < 12 || stored.compare(0, 6, L"dpapi:") != 0) return L"";
    std::vector<unsigned char> bin;
    if (!HexToBytes(stored.substr(6), bin) || bin.empty()) return L"";
    DATA_BLOB in = {}; in.pbData = bin.data(); in.cbData = (DWORD)bin.size();
    DATA_BLOB dec = {};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr,
                            CRYPTPROTECT_UI_FORBIDDEN, &dec)) return L"";
    std::string u8((const char*)dec.pbData, (size_t)dec.cbData);
    LocalFree(dec.pbData);
    return A2W(u8);
}
static bool IsDpapiBlob(const std::wstring& s) { return s.size() > 6 && s.compare(0, 6, L"dpapi:") == 0; }

// 条目加密：keystream = HMAC(key, "ks"|aad|counter)，密文 = 明文(UTF-8) 逐字节异或；
// 再对 "mac"|aad|密文 算 HMAC 取前 16 字节做完整性校验（改一个字节就解不出来）。
// 存储格式：hex(密文) + "." + hex(mac)
static std::wstring CryptSeal(const std::wstring& plain, const std::wstring& keyHex, const std::wstring& aad) {
    std::vector<unsigned char> key;
    if (!HexToBytes(keyHex, key) || key.size() != 32) return L"";
    std::string u8 = W2AAll(plain);
    std::string a = W2AAll(aad);
    std::vector<unsigned char> ct(u8.size());
    for (size_t off = 0; off < u8.size(); off += 32) {
        std::vector<unsigned char> m;
        m.push_back('k'); m.push_back('s');
        m.insert(m.end(), a.begin(), a.end());
        unsigned int ctr = (unsigned int)(off / 32);
        m.push_back((unsigned char)(ctr >> 24)); m.push_back((unsigned char)(ctr >> 16));
        m.push_back((unsigned char)(ctr >> 8));  m.push_back((unsigned char)ctr);
        unsigned char ks[32]; HmacSha256(key.data(), key.size(), m.data(), m.size(), ks);
        for (size_t i = 0; i < 32 && off + i < u8.size(); ++i) ct[off + i] = (unsigned char)u8[off + i] ^ ks[i];
    }
    std::vector<unsigned char> mm;
    mm.push_back('m'); mm.push_back('a'); mm.push_back('c');
    mm.insert(mm.end(), a.begin(), a.end());
    mm.insert(mm.end(), ct.begin(), ct.end());
    unsigned char mac[32]; HmacSha256(key.data(), key.size(), mm.data(), mm.size(), mac);
    return HexOf(ct.data(), (int)ct.size()) + L"." + HexOf(mac, 16);
}
static bool CryptUnseal(const std::wstring& sealed, const std::wstring& keyHex, const std::wstring& aad,
                        std::wstring& out) {
    out.clear();
    size_t dot = sealed.find(L'.');
    if (dot == std::wstring::npos) return false;
    std::vector<unsigned char> key, ct, mac;
    if (!HexToBytes(keyHex, key) || key.size() != 32) return false;
    if (!HexToBytes(sealed.substr(0, dot), ct)) return false;
    if (ct.empty()) return false;
    if (!HexToBytes(sealed.substr(dot + 1), mac) || mac.size() < 16) return false;
    std::string a = W2AAll(aad);
    std::vector<unsigned char> mm;
    mm.push_back('m'); mm.push_back('a'); mm.push_back('c');
    mm.insert(mm.end(), a.begin(), a.end());
    mm.insert(mm.end(), ct.begin(), ct.end());
    unsigned char calc[32]; HmacSha256(key.data(), key.size(), mm.data(), mm.size(), calc);
    for (int i = 0; i < 16; ++i) if (calc[i] != mac[i]) return false;
    std::string u8(ct.size(), '\0');
    for (size_t off = 0; off < ct.size(); off += 32) {
        std::vector<unsigned char> m;
        m.push_back('k'); m.push_back('s');
        m.insert(m.end(), a.begin(), a.end());
        unsigned int ctr = (unsigned int)(off / 32);
        m.push_back((unsigned char)(ctr >> 24)); m.push_back((unsigned char)(ctr >> 16));
        m.push_back((unsigned char)(ctr >> 8));  m.push_back((unsigned char)ctr);
        unsigned char ks[32]; HmacSha256(key.data(), key.size(), m.data(), m.size(), ks);
        for (size_t i = 0; i < 32 && off + i < ct.size(); ++i) u8[off + i] = (char)(ct[off + i] ^ ks[i]);
    }
    out = A2W(u8);
    return true;
}

// 旧格式（build27.5 及以前）：key = SHA256("daju::"+pw)，SHA256(key||i) 取 1 字节异或。
// 只保留给「老 vault.dat 迁移」用，新写入一律走 CryptSeal。
static std::wstring CryptText(const std::wstring& plain, const std::wstring& keyHex, bool decrypt) {
    if (keyHex.empty()) return L"";
    unsigned char key[32];
    for (int i = 0; i < 32; ++i) key[i] = (unsigned char)wcstoul(keyHex.substr(i * 2, 2).c_str(), nullptr, 16);
    if (decrypt) {
        std::wstring out;
        size_t n = plain.size();
        for (size_t i = 0; i < n; i += 3) {
            std::wstring h = plain.substr(i, 3);
            unsigned char iv[33]; memcpy(iv, key, 32); iv[32] = (unsigned char)(i / 3);
            unsigned char k[32]; Sha256(iv, 33, k);
            wchar_t ch = (wchar_t)(wcstoul(h.c_str(), nullptr, 16) ^ k[0]);
            if (ch == 0) break;
            out += ch;
        }
        return out;
    }
    std::wstring out;
    for (size_t i = 0; i < plain.size(); ++i) {
        unsigned char iv[33]; memcpy(iv, key, 32); iv[32] = (unsigned char)i;
        unsigned char k[32]; Sha256(iv, 33, k);
        wchar_t b[8]; swprintf(b, 8, L"%03x", (unsigned int)(plain[i] ^ k[0]));
        out += b;
    }
    return out;
}

struct VaultEnt { std::wstring site, user, enc; };
static std::vector<VaultEnt> g_vault;
static std::wstring g_vaultMasterHex;   // V3 存 verifier；旧格式存主密码哈希（都只用于校验）
static std::wstring g_vaultQ, g_vaultQaHex;
static std::wstring g_vaultKey;         // 解锁后派生出的 32 字节密钥（仅内存）
static bool g_vaultUnlocked = false;
static std::wstring g_vaultSalt;        // V3：随机盐（hex），每个保险箱一份
static int  g_vaultIters = 12000;       // V3：PBKDF2 迭代次数
static bool g_vaultV3 = false;          // 当前 vault.dat 是否已是 V3 格式
static std::wstring g_vaultNewSalt;     // 迁移/改密码时暂存的新盐

// key = PBKDF2-HMAC-SHA256(密码, 盐, 迭代)
static bool VaultDerive(const std::wstring& pw, const std::wstring& saltHex, int iters, std::wstring& keyHex) {
    keyHex.clear();
    std::vector<unsigned char> salt;
    if (!HexToBytes(saltHex, salt) || salt.empty()) return false;
    std::string pwU8 = W2AAll(pw);
    unsigned char k[32];
    Pbkdf2Sha256((const unsigned char*)pwU8.data(), pwU8.size(), salt.data(), salt.size(), iters, k);
    keyHex = HexOf(k, 32);
    return true;
}
// 校验值：对密钥做一次带标签的 HMAC，文件里不出现密钥本身的任何派生明文
static std::wstring VaultVerifierOf(const std::wstring& keyHex) {
    std::vector<unsigned char> key;
    if (!HexToBytes(keyHex, key) || key.size() != 32) return L"";
    unsigned char v[32];
    HmacSha256(key.data(), key.size(), (const unsigned char*)"daju-verify-v1", 14, v);
    return HexOf(v, 32);
}
// 密保答案同样走 PBKDF2（旧格式是固定盐 SHA-256，等于明文等价）
static std::wstring VaultQaHash(const std::wstring& ans) {
    if (g_vaultSalt.empty()) return L"";
    std::wstring k;
    if (!VaultDerive(L"qa::" + ans, g_vaultSalt, g_vaultIters, k)) return L"";
    std::vector<unsigned char> kb;
    if (!HexToBytes(k, kb) || kb.size() != 32) return L"";
    unsigned char v[32];
    HmacSha256(kb.data(), kb.size(), (const unsigned char*)"daju-qa-v1", 10, v);
    return HexOf(v, 32);
}
static bool VaultMakeSalt(std::wstring& hex) {
    unsigned char s[16] = {};
    if (!HostRand(s, 16)) {                       // 极端情况兜底：时间 + 进程号 + 计数
        static unsigned int c = 0;
        unsigned long long t = (unsigned long long)GetTickCount64() ^ ((unsigned long long)GetCurrentProcessId() << 32) ^ (++c);
        for (int i = 0; i < 16; ++i) s[i] = (unsigned char)((t >> ((i % 8) * 8)) & 0xFF) ^ (unsigned char)(i * 37);
    }
    hex = HexOf(s, 16);
    return true;
}
static std::wstring VaultEncrypt(const std::wstring& plain, const std::wstring& site, const std::wstring& user) {
    return CryptSeal(plain, g_vaultKey, site + L"|" + user);
}
static std::wstring VaultDecrypt(const std::wstring& enc, const std::wstring& site, const std::wstring& user) {
    if (!g_vaultV3) return CryptText(enc, g_vaultKey, true);   // 旧条目：只用于迁移读一次
    std::wstring out;
    if (CryptUnseal(enc, g_vaultKey, site + L"|" + user, out)) return out;
    return L"";
}

static std::wstring VaultDir() {
    wchar_t* la = _wgetenv(L"LOCALAPPDATA");
    std::wstring d = std::wstring(la ? la : L"C:\\") + L"\\DajuPet";
    CreateDirectoryW(d.c_str(), nullptr);
    return d;
}
static std::wstring VaultPath() { return VaultDir() + L"\\vault.dat"; }

// 关于“密码框被微软拼音灌中文”这件事：不要再用 ImmAssociateContext 这条路。
// WebView2 内部是 Chromium，输入走 TSF 管线，IMM32 的 HIMC 对它没有约束力；宿主窗口线程的
// GetFocus() 也只能拿到 Chrome_WidgetWin_1，不是网页里的 input。实测 ImmGetContext 恒为 0，
// 那种“摘掉输入法成功了”的判断是假证据。真正有效的拦截写在网页层（kPwJs / 保险箱页脚本）。

static void VaultSave() {
    // 先写临时文件再原子替换：退出/断电被打断时，旧文件仍在，不会写坏
    std::wstring tmp = VaultPath() + L".tmp";
    FILE* f = _wfopen(tmp.c_str(), L"wb");
    if (!f) return;
    std::string head = "V3|" + std::string(W2A(g_vaultSalt)) + "|" + std::to_string(g_vaultIters) + "|" +
                       std::string(W2A(g_vaultMasterHex)) + "|" + std::string(W2A(g_vaultQ)) + "|" +
                       std::string(W2A(g_vaultQaHex)) + "\n";
    fwrite(head.data(), 1, head.size(), f);
    for (auto& e : g_vault) {
        std::string line = "E|" + std::string(W2A(e.site)) + "|" + std::string(W2A(e.user)) + "|" + std::string(W2A(e.enc)) + "\n";
        fwrite(line.data(), 1, line.size(), f);
    }
    fflush(f);
    fclose(f);
    MoveFileExW(tmp.c_str(), VaultPath().c_str(), MOVEFILE_REPLACE_EXISTING);
}
static void VaultLoad() {
    g_vault.clear(); g_vaultMasterHex.clear(); g_vaultQ.clear(); g_vaultQaHex.clear();
    g_vaultSalt.clear(); g_vaultIters = 12000; g_vaultV3 = false;
    FILE* f = _wfopen(VaultPath().c_str(), L"rb");
    if (!f) return;
    std::string raw; char buf[4096]; size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) raw.append(buf, n);
    fclose(f);
    std::wstring w; w.resize(raw.size() * 2 + 2);
    int wn = MultiByteToWideChar(CP_UTF8, 0, raw.c_str(), (int)raw.size(), w.data(), (int)w.size());
    if (wn <= 0) return;
    w.resize(wn);
    std::vector<std::wstring> lines = SplitW(w, L'\n');
    for (auto& line : lines) {
        auto p = SplitW(line, L'|');
        if (p.size() < 2) continue;
        if (p[0] == L"V3" && p.size() >= 4) {
            g_vaultV3 = true;
            g_vaultSalt = p[1];
            g_vaultIters = _wtoi(p[2].c_str()); if (g_vaultIters < 1) g_vaultIters = 12000;
            g_vaultMasterHex = p[3];
            if (p.size() >= 5) g_vaultQ = p[4];
            if (p.size() >= 6) g_vaultQaHex = p[5];
        } else if (p[0] == L"M" && p.size() >= 2) {
            g_vaultMasterHex = p[1];
            if (p.size() >= 3) g_vaultQ = p[2];
            if (p.size() >= 4) g_vaultQaHex = p[3];
        } else if (p[0] == L"E" && p.size() >= 4) {
            g_vault.push_back({ p[1], p[2], p[3] });
        }
    }
}

bool BrowserVaultHasMaster() { if (g_vault.empty() && g_vaultMasterHex.empty()) VaultLoad(); return !g_vaultMasterHex.empty(); }
bool BrowserVaultUnlocked() { return g_vaultUnlocked; }

void BrowserVaultSetup(const std::wstring& pw, const std::wstring& q, const std::wstring& a) {
    VaultMakeSalt(g_vaultSalt);
    g_vaultIters = 12000;
    if (!VaultDerive(pw, g_vaultSalt, g_vaultIters, g_vaultKey)) return;
    g_vaultMasterHex = VaultVerifierOf(g_vaultKey);   // 文件里只留 verifier，不留密钥派生明文
    g_vaultV3 = true;
    g_vaultQ = q;
    g_vaultQaHex = a.empty() ? L"" : VaultQaHash(a);
    g_vaultUnlocked = true;
    VaultSave();
    Blog("vault created v3 iters=%d", g_vaultIters);
}
bool BrowserVaultUnlock(const std::wstring& pw) {
    if (g_vaultMasterHex.empty()) VaultLoad();
    if (g_vaultMasterHex.empty()) return false;
    if (!g_vaultV3) {
        // 旧 vault.dat（固定盐 SHA-256）：验过就地把整箱搬到 V3 —— 新随机盐 + PBKDF2，
        // 每条密码用旧算法解出来、用新算法重新加密，原有条目一条不丢。
        std::wstring oldKey = Sha256Hex(L"daju::" + pw);
        if (oldKey != g_vaultMasterHex) { Blog("vault unlock fail (legacy)"); return false; }
        std::vector<std::wstring> plains;
        g_vaultKey = oldKey;
        for (auto& e : g_vault) plains.push_back(CryptText(e.enc, oldKey, true));
        g_vaultNewSalt.clear();
        VaultMakeSalt(g_vaultNewSalt);
        std::wstring newKey;
        if (!VaultDerive(pw, g_vaultNewSalt, g_vaultIters, newKey)) return false;
        g_vaultSalt = g_vaultNewSalt;
        g_vaultKey = newKey;
        g_vaultV3 = true;
        g_vaultMasterHex = VaultVerifierOf(newKey);
        for (size_t i = 0; i < g_vault.size(); ++i)
            g_vault[i].enc = VaultEncrypt(plains[i], g_vault[i].site, g_vault[i].user);
        g_vaultUnlocked = true;
        VaultSave();
        Blog("vault migrated to v3 entries=%d", (int)g_vault.size());
        return true;
    }
    std::wstring k;
    if (!VaultDerive(pw, g_vaultSalt, g_vaultIters, k)) return false;
    g_vaultUnlocked = (VaultVerifierOf(k) == g_vaultMasterHex);
    if (g_vaultUnlocked) g_vaultKey = k;
    else Blog("vault unlock fail");
    return g_vaultUnlocked;
}
void BrowserVaultLock() { g_vaultUnlocked = false; g_vaultKey.clear(); }
// 忘记密码这条路：密保答案对得上才放行重设；重设会换密钥，旧条目只能清掉
static bool BrowserVaultQaMatch(const std::wstring& a) {
    if (g_vaultMasterHex.empty()) VaultLoad();
    if (g_vaultQaHex.empty() || a.empty()) return false;
    if (g_vaultV3) {
        std::wstring h = VaultQaHash(a);
        if (!h.empty() && h == g_vaultQaHex) return true;
    }
    // 迁移前写下的旧密保哈希（固定盐）：保留兼容，避免升级后老用户被自己的密保卡住
    return Sha256Hex(L"dajuqa::" + a) == g_vaultQaHex;
}
static bool BrowserVaultResetMaster(const std::wstring& newpw) {
    if (newpw.size() < 6) return false;
    if (g_vaultMasterHex.empty()) VaultLoad();
    VaultMakeSalt(g_vaultSalt);
    g_vaultIters = 12000;
    if (!VaultDerive(newpw, g_vaultSalt, g_vaultIters, g_vaultKey)) return false;
    g_vaultMasterHex = VaultVerifierOf(g_vaultKey);
    g_vaultV3 = true;
    g_vault.clear();          // 密钥变了，旧条目解不回来，按提示清空
    g_vaultUnlocked = true;
    VaultSave();
    Blog("vault reset by qa entries=0");
    return true;
}
void BrowserVaultAdd(const std::wstring& site, const std::wstring& user, const std::wstring& pass) {
    if (!g_vaultUnlocked) return;
    g_vault.push_back({ site, user, VaultEncrypt(pass, site, user) });
    VaultSave();
    PageToast(L"已保存一条密码");
}
void BrowserVaultDel(int idx) {
    if (idx >= 0 && idx < (int)g_vault.size()) { g_vault.erase(g_vault.begin() + idx); VaultSave(); }
}
int BrowserVaultCount() { return (int)g_vault.size(); }
std::wstring BrowserVaultSite(int i) { return i >= 0 && i < (int)g_vault.size() ? g_vault[i].site : L""; }
std::wstring BrowserVaultUser(int i) { return i >= 0 && i < (int)g_vault.size() ? g_vault[i].user : L""; }
std::wstring BrowserVaultPass(int i) {
    if (i < 0 || i >= (int)g_vault.size() || !g_vaultUnlocked) return L"";
    return VaultDecrypt(g_vault[i].enc, g_vault[i].site, g_vault[i].user);
}

// 从 "https://192.168.1.1:8765/path" 或 "192.168.1.1" 提取纯 hostname（去协议/路径/端口，小写）
static std::wstring SiteHost(const std::wstring& s) {
    std::wstring t = s;
    size_t p = t.find(L"://");
    if (p != std::wstring::npos) t = t.substr(p + 3);
    p = t.find(L'/');
    if (p != std::wstring::npos) t = t.substr(0, p);
    p = t.find(L':');
    if (p != std::wstring::npos) t = t.substr(0, p);
    for (auto& c : t) if (c >= L'A' && c <= L'Z') c += 32;
    return t;
}
static int FindVaultByHost(const std::wstring& host) {
    if (host.empty()) return -1;
    std::wstring h = host;
    for (auto& c : h) if (c >= L'A' && c <= L'Z') c += 32;
    for (int i = 0; i < (int)g_vault.size(); ++i)
        if (SiteHost(g_vault[i].site) == h) return i;
    return -1;
}
static void BrowserVaultEdit(int idx, const std::wstring& site, const std::wstring& user, const std::wstring& pass) {
    if (idx < 0 || idx >= (int)g_vault.size() || !g_vaultUnlocked) return;
    g_vault[idx].site = site;
    g_vault[idx].user = user;
    g_vault[idx].enc = VaultEncrypt(pass, site, user);
    VaultSave();
}

// ---------------------------------------------------------------------------
//  build26：改主密码 / 改密保问题
//  两者都要"再验一遍旧主密码"，验不过一律拒改——否则谁拿到这台机子就能
//  直接改掉主密码，保险箱等于没有锁。
//  改主密码不动条目：用旧密钥解密、用新密钥重加密，一条都不丢；
//  （旧实现只能走"密保回答 → 重设并清空条目"，那是最后手段，不是日常改密码。）
// ---------------------------------------------------------------------------
static bool VaultVerifyOld(const std::wstring& oldpw) {
    if (g_vaultMasterHex.empty()) VaultLoad();
    if (g_vaultMasterHex.empty() || oldpw.empty()) return false;
    if (!g_vaultV3) return Sha256Hex(L"daju::" + oldpw) == g_vaultMasterHex;
    std::wstring k;
    if (!VaultDerive(oldpw, g_vaultSalt, g_vaultIters, k)) return false;
    return VaultVerifierOf(k) == g_vaultMasterHex;
}

// 返回码：0 成功 / 1 旧密码不对 / 2 新密码太短 / 3 新旧相同 / 4 未解锁
static int BrowserVaultChangeMaster(const std::wstring& oldpw, const std::wstring& newpw) {
    if (g_vaultMasterHex.empty()) VaultLoad();
    if (!VaultVerifyOld(oldpw)) return 1;
    if (newpw.size() < 6) return 2;
    if (newpw == oldpw) return 3;
    // 换密码同时换盐：旧盐 + 旧密文即使被拖走，也无法用新密码的任何哈希去对
    std::vector<std::wstring> plainList;
    std::wstring oldKey;
    if (g_vaultV3) {
        if (!VaultDerive(oldpw, g_vaultSalt, g_vaultIters, oldKey)) return 1;
    } else oldKey = Sha256Hex(L"daju::" + oldpw);
    g_vaultKey = oldKey;
    for (auto& e : g_vault) plainList.push_back(VaultDecrypt(e.enc, e.site, e.user));
    std::wstring newSalt;
    VaultMakeSalt(newSalt);
    std::wstring newKey;
    if (!VaultDerive(newpw, newSalt, g_vaultIters, newKey)) return 2;
    g_vaultSalt = newSalt;
    g_vaultKey = newKey;
    g_vaultV3 = true;
    for (size_t i = 0; i < g_vault.size() && i < plainList.size(); ++i)
        g_vault[i].enc = VaultEncrypt(plainList[i], g_vault[i].site, g_vault[i].user);
    g_vaultMasterHex = VaultVerifierOf(newKey);
    g_vaultUnlocked = true;
    VaultSave();
    Blog("vault master changed, entries=%d", (int)g_vault.size());
    return 0;
}

// 改密保：同样先用旧主密码复核；问题与答案必须成对给出
static bool BrowserVaultChangeQa(const std::wstring& oldpw, const std::wstring& q, const std::wstring& a) {
    if (g_vaultMasterHex.empty()) VaultLoad();
    if (!VaultVerifyOld(oldpw)) return false;
    if (q.empty() || a.empty()) return false;
    g_vaultQ = q;
    g_vaultQaHex = VaultQaHash(a);
    VaultSave();
    Blog("vault qa changed");
    return true;
}

// 退出前固化：正常关掉大橘时把保险箱和浏览器配置都落一次盘（原子替换，不写坏旧文件）
void BrowserFlushAll() {
    // 只把内存里的真实状态写回：保险箱在锁态/没加载过时不碰磁盘（避免空状态把已有 vault.dat 覆盖掉）
    if (!g_vaultMasterHex.empty() || !g_vault.empty()) {
        VaultSave();
        Blog("flush on exit vault=%d master=1", (int)g_vault.size());
    } else {
        Blog("flush on exit skip vault (locked/empty)");
    }
    // 只有真正从磁盘读过配置，内存才代表真实状态；否则退出不写，避免默认空值覆盖收藏/历史。
    if (g_cfgLoaded) SaveConfig();
    else Blog("flush on exit skip cfg (never loaded)");
}

// 打开密码页：未设主密码 → 设密码表单；未解锁 → 解锁表单；已解锁 → 列表 + 新增
void BrowserShowPasswords() {
    DWORD t0 = GetTickCount();
    if (g_vaultMasterHex.empty()) VaultLoad();
    std::wstring html;
    std::wstring css = L"<style>body{font:14px 'Microsoft YaHei UI','Microsoft YaHei',sans-serif;background:#fffaf4;color:#2d2318;margin:0;padding:28px}"
        L".card{max-width:760px;margin:0 auto;background:#fff;border:1px solid #f0dfcb;border-radius:16px;padding:20px}"
        L"h2{font-size:18px;margin:0 0 14px}input,textarea{font:14px inherit;border:1px solid #e6d5c1;border-radius:9px;padding:9px 11px;width:100%;box-sizing:border-box;margin:6px 0;outline:none}"
        L"button{font:14px inherit;border:0;border-radius:9px;background:#eb783c;color:#fff;padding:9px 16px;cursor:pointer}"
        L".ghost{background:#f6eee4;color:#8a6a4f}.row{display:flex;align-items:center;gap:10px;padding:10px 0;border-bottom:1px dashed #f0e2d2}"
        L".row .t{flex:1;min-width:0;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}.row .u{color:#8a7a6a;font-size:12px}"
        L".hint{color:#a08a75;font-size:12px;margin:6px 0}</style>";
    html = L"<!doctype html><meta charset='utf-8'>" + css + L"<div class='card'>";
    if (g_vaultMasterHex.empty()) {
        html += L"<h2>设置密码保险箱</h2><div class='hint'>主密码用 PBKDF2（12000 轮 + 每次随机的盐）派生密钥，文件里只存校验值、不存密钥派生明文；每条密码用派生密钥加密并带完整性校验，不是明文。</div>"
                L"<input id='p' type='password' placeholder='主密码（至少 6 位）'>"
                L"<input id='q' placeholder='密保问题（可不填）'>"
                L"<input id='a' placeholder='密保答案（可不填）'>"
                L"<button onclick='setup()'>创建保险箱</button>"
                L"<script>function setup(){var p=document.getElementById('p').value,q=document.getElementById('q').value,a=document.getElementById('a').value;"
                L"if(p.length<6){alert('主密码至少 6 位');return;}chrome.webview.postMessage('pw:setup:'+p+'|'+q+'|'+a);}</script>";
    } else if (!g_vaultUnlocked && g_qaOk) {
        html += L"<h2>重设主密码</h2><div class='hint'>密保问题验证通过。新主密码会换掉旧的加密密钥，<b>旧条目会被清空</b>（清空后按新密码重新录）。</div>"
                L"<input id='np' type='password' placeholder='新主密码（至少 6 位）'>"
                L"<button onclick='doReset()'>重设并解锁</button>"
                L"<script>function doReset(){var p=document.getElementById('np').value;"
                L"if(p.length<6){alert('主密码至少 6 位');return;}chrome.webview.postMessage('pw:reset:'+p);}</script>";
    } else if (!g_vaultUnlocked) {
        html += L"<h2>解锁密码保险箱</h2>";
        if (!g_vaultQ.empty()) html += L"<div class='hint'>密保问题：" + g_vaultQ + L"</div>";
        html += L"<input id='p' type='password' placeholder='输入主密码'>"
                L"<button onclick='unlock()'>解锁</button>";
        if (!g_vaultQaHex.empty())
            html += L" <button class='ghost' onclick='showForgot()'>忘记密码</button>"
                    L"<div id='fgt' style='display:none;margin-top:14px'>"
                    L"<div class='hint'>答对密保问题就能重设主密码（重设会清空旧条目）</div>"
                    L"<input id='fa' placeholder='密保答案'>"
                    L"<button onclick='fgtNext()'>验证答案</button></div>";
        else
            html += L"<div class='hint'>建保险箱时没填密保问题，所以没有「忘记密码」这条路。</div>";
        html += L"<script>function unlock(){var p=document.getElementById('p').value;chrome.webview.postMessage('pw:unlock:'+p);}"
                L"document.getElementById('p').addEventListener('keydown',function(e){if(e.key==='Enter'){e.preventDefault();unlock();}});"
                L"function showForgot(){var f=document.getElementById('fgt');f.style.display='block';document.getElementById('fa').focus();}"
                L"function fgtNext(){var a=document.getElementById('fa').value;chrome.webview.postMessage('pw:qa:'+a);}</script>";
    } else {
        html += L"<h2>密码保险箱（已解锁）</h2>";
        for (int i = 0; i < (int)g_vault.size(); ++i) {
            html += L"<div class='row' id='vr" + std::to_wstring(i) + L"'><div class='t'>" + g_vault[i].site + L"<div class='u'>" + g_vault[i].user + L"</div></div>"
                    L"<button class='ghost' onclick=\"chrome.webview.postMessage('pw:open:" + std::to_wstring(i) + L"')\">打开并填充</button>"
                    L"<button class='ghost' onclick=\"editVault(" + std::to_wstring(i) + L")\">修改</button>"
                    L"<button class='ghost' onclick=\"chrome.webview.postMessage('pw:del:" + std::to_wstring(i) + L"')\">删除</button></div>";
        }
        if (g_vault.empty()) html += L"<div class='hint'>还没有条目，往下加一条。</div>";
        html += L"<div style='margin-top:18px;padding-top:14px;border-top:1px dashed #f0e2d2'>"
                L"<div class='hint' style='margin-bottom:6px'>账户安全（改之前都要再输一遍旧主密码）</div>"
                L"<button class='ghost' onclick='chpwShow()'>改主密码</button> "
                L"<button class='ghost' onclick='chqaShow()'>改密保问题</button>"
                L"<div id='chpw' style='display:none;margin-top:10px'>"
                L"<input id='op' type='password' placeholder='旧主密码'>"
                L"<input id='npw' type='password' placeholder='新主密码（至少 6 位）'>"
                L"<button onclick='chpwGo()'>确认修改</button></div>"
                L"<div id='chqa' style='display:none;margin-top:10px'>"
                L"<input id='oq' type='password' placeholder='旧主密码（复核）'>"
                L"<input id='nq' placeholder='新密保问题'>"
                L"<input id='na' placeholder='新密保答案'>"
                L"<button onclick='chqaGo()'>确认修改</button></div>"
                L"<div class='hint'>改主密码不会清空已保存的密码条目（旧密钥解密后立刻用新密钥重新加密）。</div></div>"
                L"<script>"
                L"function chpwShow(){document.getElementById('chpw').style.display='block';document.getElementById('op').focus();}"
                L"function chqaShow(){document.getElementById('chqa').style.display='block';document.getElementById('oq').focus();}"
                L"function chpwGo(){var o=document.getElementById('op').value,n=document.getElementById('npw').value;"
                L"if(!o){alert('先填旧主密码');return;}if(n.length<6){alert('新主密码至少 6 位');return;}"
                L"chrome.webview.postMessage('pw:chpw:'+o+'|'+n);}"
                L"function chqaGo(){var o=document.getElementById('oq').value,q=document.getElementById('nq').value,a=document.getElementById('na').value;"
                L"if(!o){alert('先填旧主密码');return;}if(!q||!a){alert('问题和答案都要填');return;}"
                L"chrome.webview.postMessage('pw:chqa:'+o+'|'+q+'|'+a);}</script>";
        html += L"<div style='margin-top:14px'><input id='s' placeholder='网址（如 https://example.com）'>"
                L"<input id='u' placeholder='用户名'>"
                L"<input id='w' type='password' placeholder='密码'>"
                L"<button onclick='add()'>保存</button> "
                L"<button class='ghost' onclick=\"chrome.webview.postMessage('pw:lock')\">锁定</button></div>"
                L"<div class='hint'>保存后会记进保险箱；下次打开同一站点可从这里点“打开并填充”。</div>"
                L"<script>function add(){var s=document.getElementById('s').value.trim(),u=document.getElementById('u').value,w=document.getElementById('w').value;"
                L"if(!s||!w){alert('网址和密码必填');return;}chrome.webview.postMessage('pw:add:'+s+'|'+u+'|'+w);}</script>"
                L"<script>window.__vault=[";
        std::wstring vaultArr;
        for (int i = 0; i < (int)g_vault.size(); ++i) {
            if (i) vaultArr += L",";
            vaultArr += L"[" + JsQuote(g_vault[i].site) + L"," + JsQuote(g_vault[i].user) + L"," + JsQuote(BrowserVaultPass(i)) + L"]";
        }
        html += vaultArr;
        html += L"];</script><script>" + std::wstring(kVaultEditJs) + L"</script>";
    }
    html += L"</div>";
    // 保险箱页：只有 type=password（主密码 / 新条目密码）强制英文，其余框不动。
    // 宿主侧 IMM 对 Chromium 无效（见 kPwJs 注释），所以这里同样在网页层拦组字。
    html += L"<script>(function(){"
            L"function fw(s){var o='';for(var i=0;i<s.length;i++){var c=s.charCodeAt(i);"
            L"if(c>=0xFF01&&c<=0xFF5E)o+=String.fromCharCode(c-0xFEE0);else if(c===0x3000)o+=' ';"
            L"else if(c>=0x20&&c<=0x7E)o+=s.charAt(i);}return o;}"
            L"function tip(msg){if(!document.body)return;var t=document.getElementById('__djTipBox');"
            L"if(!t){t=document.createElement('div');t.id='__djTipBox';t.style.cssText='position:fixed;right:18px;bottom:18px;z-index:2147483647;background:#f08a2e;color:#fff;font-size:14px;line-height:1.6;padding:8px 14px;border-radius:12px;box-shadow:0 6px 18px rgba(0,0,0,.25);opacity:0;transition:opacity .25s;pointer-events:none;max-width:340px';document.body.appendChild(t);}"
            L"t.textContent=msg;t.style.opacity='1';clearTimeout(window.__djTipT);window.__djTipT=setTimeout(function(){t.style.opacity='0';},2600);}"
            L"function ins(el,s){try{el.setRangeText(s,el.selectionStart,el.selectionEnd,'end');el.dispatchEvent(new Event('input',{bubbles:true}));}catch(e){}}"
            L"function clean(el){if(!/[^\\x20-\\x7E]/.test(el.value))return;var p=el.selectionStart;"
            L"el.value=el.value.replace(/[^\\x20-\\x7E]/g,'');try{el.setSelectionRange(p,p);}catch(e){}}"
            L"function guard(el){if(!el||el.__djA)return;el.__djA=1;"
            L"try{el.setAttribute('inputmode','latin');el.setAttribute('autocapitalize','off');el.setAttribute('spellcheck','false');}catch(e){}"
            L"el.addEventListener('keydown',function(e){"
            L"if(e.ctrlKey||e.metaKey||e.altKey)return;"
            L"if(e.key==='Process'||e.isComposing){e.preventDefault();tip('密码框只认英文字母、数字和符号喵（把输入法切到英文再打）');return;}"
            L"if(e.key&&e.key.length===1&&!/[\\x20-\\x7E]/.test(e.key)){e.preventDefault();var fw1=fw(e.key);if(fw1)ins(el,fw1);else tip('密码框只认英文字母、数字和符号喵（把输入法切到英文再打）');return;}},true);"
            L"el.addEventListener('beforeinput',function(e){"
            L"if(e.isComposing||e.inputType==='insertCompositionText'){e.preventDefault();return;}"
            L"if(e.data&&/[^\\x20-\\x7E]/.test(e.data))e.preventDefault();},true);"
            L"el.addEventListener('compositionend',function(){clean(el);},true);"
            L"el.addEventListener('input',function(){clean(el);},true);"
            L"el.addEventListener('paste',function(e){var dt=e.clipboardData||window.clipboardData;"
            L"var t=dt?(dt.getData('text')||''):'';if(!/[^\\x20-\\x7E]/.test(t))return;e.preventDefault();"
            L"var s=fw(t),p=el.selectionStart,q=el.selectionEnd;"
            L"el.value=el.value.slice(0,p)+s+el.value.slice(q);"
            L"try{el.setSelectionRange(p+s.length,p+s.length);}catch(x){}"
            L"el.dispatchEvent(new Event('input',{bubbles:true}));},true);}"
            L"function scan(){document.querySelectorAll('input[type=password]').forEach(guard);}"
            L"scan();try{new MutationObserver(scan).observe(document.documentElement,{childList:true,subtree:true});}catch(e){}"
            L"})();</script>";
    NavBuiltin(html);   // 走统一入口：标记内置页身份，消息门禁才认得 pw:* / ai:* 是自家页面发的
    Blog("pw page gen %lu ms entries=%d unlocked=%d", (unsigned long)(GetTickCount() - t0),
         (int)g_vault.size(), (int)g_vaultUnlocked);
}

static void AutoFillIfPending() {
    if (g_fillPass.empty() || !g_sh.wv) return;
    // 注入填充引擎（幂等定义），再带着账号密码调一次。真正的定位/重试都在页面里做，
    // 因为登录框常见于「点击登录后才渲染」「同源 iframe 内嵌」「框架受控组件」这几种情况。
    g_sh.wv->ExecuteScript(kAutoFillJs, nullptr);
    std::wstring js = L"window.__djAutoFill && window.__djAutoFill(" +
        JsQuote(g_fillUser) + L"," + JsQuote(g_fillPass) + L");";
    g_sh.wv->ExecuteScript(js.c_str(), nullptr);
    g_fillUser.clear(); g_fillPass.clear();
    g_justAutofilled = true;   // 紧接着的 djhost 上报是本次填充自身，跳过询问
    PageToast(L"正在找页面上的登录框，找到就填上");
}

// 供大橘菜单的 AI 面板调用：把选中的那份接口盖上去，实现「同一套配置」
bool BrowserAiProfileFill(AiConfig& cfg) {
    AiCfgLoad();
    if (g_aiActive < 0 || g_aiActive >= (int)g_aiProf.size()) return false;
    const AiProf& pr = g_aiProf[g_aiActive];
    cfg.engine = 0;                       // 一律按 OpenAI 兼容的云端接口发
    if (!pr.url.empty()) cfg.baseUrl = pr.url;
    if (!pr.key.empty()) cfg.apiKey = pr.key;
    if (!pr.model.empty()) cfg.model = pr.model;
    return !pr.key.empty();
}

// build26.6：本体 AI 面板要显示「现在用的是哪一份接口」
static std::wstring g_aiLabelBuf;
const wchar_t* BrowserAiActiveLabel() {
    AiCfgLoad();
    if (g_aiActive >= 0 && g_aiActive < (int)g_aiProf.size()) {
        const AiProf& pr = g_aiProf[g_aiActive];
        bool local = (pr.url.find(L"127.0.0.1") != std::wstring::npos ||
                      pr.url.find(L"localhost") != std::wstring::npos);
        g_aiLabelBuf = std::wstring(local ? L"本地" : L"云端") + L" · " + pr.name;
        if (!pr.model.empty()) g_aiLabelBuf += L" / " + pr.model;
        return g_aiLabelBuf.c_str();
    }
    return L"未配置接口";
}
bool BrowserAiIsCloud() {
    AiCfgLoad();
    if (g_aiActive < 0 || g_aiActive >= (int)g_aiProf.size()) return true;   // 没配 → 按云端处理（不跑本地探测）
    const AiProf& pr = g_aiProf[g_aiActive];
    return !(pr.url.find(L"127.0.0.1") != std::wstring::npos ||
             pr.url.find(L"localhost") != std::wstring::npos);
}

// 自检专用：把密码监听脚本挂上，并直接调一次「要保存密码吗」卡片（用户不可见，只有 WM_APP+123 能触发）
void BrowserPwPromptTest() {
    if (!g_sh.wv) return;
    g_sh.wv->ExecuteScript(kPwJs, nullptr);
    g_sh.wv->ExecuteScript(L"window.__djPwAsk && window.__djPwAsk('demo.example','tester')", nullptr);
    Blog("pw prompt selftest fired");
}

// ================= 浏览器 AI 的多份 API 配置（OpenAI 兼容，如 DeepSeek）=================
static std::wstring AiCfgPath() { return VaultDir() + L"\\ai2.ini"; }

static void AiCfgLoad() {
    if (!g_aiProf.empty()) return;
    FILE* f = _wfopen(AiCfgPath().c_str(), L"rb");
    if (f) {
        std::string raw; char buf[4096]; size_t n;
        while ((n = fread(buf, 1, sizeof(buf), f)) > 0) raw.append(buf, n);
        fclose(f);
        std::wstring w; w.resize(raw.size() * 2 + 2);
        int wn = MultiByteToWideChar(CP_UTF8, 0, raw.c_str(), (int)raw.size(), w.data(), (int)w.size());
        if (wn > 0) {
            w.resize(wn);
            for (auto& line : SplitW(w, L'\n')) {
                auto p = SplitW(line, L'|');
                if (p.size() < 2) continue;
                if (p[0] == L"A" && p.size() >= 2) g_aiActive = _wtoi(p[1].c_str());
                else if (p[0] == L"P" && p.size() >= 6) {
                    std::wstring key = p[4];
                    if (IsDpapiBlob(key)) key = DpapiUnseal(key);        // 只有本机本账号能解
                    else if (!key.empty()) g_aiLegacyPlain = true;       // 旧明文 Key：读完立刻迁移
                    g_aiProf.push_back({ p[2], p[3], key, p[5] });
                }
            }
        }
    }
    if (g_aiProf.empty()) {           // 首次：把本体已有的 DeepSeek 配置搬过来
        AiConfig base = AiLoadConfig();
        g_aiProf.push_back({ L"DeepSeek", base.baseUrl.empty() ? L"https://api.deepseek.com" : base.baseUrl,
                             base.apiKey, base.model.empty() ? L"deepseek-chat" : base.model });
        g_aiActive = 0;
    }
    if (g_aiActive < 0 || g_aiActive >= (int)g_aiProf.size()) g_aiActive = 0;
    if (g_aiLegacyPlain) {          // 读到过旧明文 Key → 立刻重写一遍，改成 DPAPI 密文
        Blog("ai key migrated to dpapi");
        AiCfgSave();
    }
}
static void AiCfgSave() {
    FILE* f = _wfopen(AiCfgPath().c_str(), L"wb");
    if (!f) return;
    std::string s = "A|" + std::to_string(g_aiActive) + "\n";
    for (size_t i = 0; i < g_aiProf.size(); ++i) {
        // Key 一律过 DPAPI 再落盘：换机器/换账号拷走 ai2.ini 也拿不到真 Key
        std::wstring keyField = g_aiProf[i].key.empty() ? L"" : DpapiSeal(g_aiProf[i].key);
        s += "P|" + std::to_string(i) + "|" + std::string(W2A(g_aiProf[i].name)) + "|" +
             std::string(W2A(g_aiProf[i].url)) + "|" + std::string(W2A(keyField)) + "|" +
             std::string(W2A(g_aiProf[i].model)) + "\n";
    }
    fwrite(s.data(), 1, s.size(), f);
    fclose(f);
    g_aiLegacyPlain = false;
}

void BrowserAiSettings() {
    AiCfgLoad();
    std::wstring css = L"<style>body{font:14px 'Microsoft YaHei UI','Microsoft YaHei',sans-serif;background:#fffaf4;color:#2d2318;margin:0;padding:26px}"
        L".card{max-width:820px;margin:0 auto;background:#fff;border:1px solid #f0dfcb;border-radius:16px;padding:20px}"
        L"h2{font-size:18px;margin:0 0 6px}p.h{color:#a08a75;font-size:12px;margin:0 0 16px}"
        L".blk{border:1px solid #f0e2d2;border-radius:12px;padding:12px 14px;margin-bottom:12px}"
        L".blk.on{border-color:#f0a878;background:#fff8f2}input{font:14px inherit;border:1px solid #e6d5c1;border-radius:9px;padding:9px 11px;width:100%;box-sizing:border-box;margin:5px 0;outline:none}"
        L"button{font:14px inherit;border:0;border-radius:9px;background:#eb783c;color:#fff;padding:8px 14px;cursor:pointer}"
        L".g{background:#f6eee4;color:#8a6a4f}</style>";
    std::wstring html = L"<!doctype html><meta charset='utf-8'>" + css + L"<div class='card'>"
        L"<h2>大橘 AI 的接口设置</h2><p class='h'>可以配无数份接口，全部走 <b>OpenAI 兼容</b>格式（DeepSeek / OpenAI / Moonshot / 硅基流动 / 中转站 / 本地 Ollama 都算）。点「用它」立刻切换，本体 AI 面板和浏览器 AI 同时生效。<br>还没有 API Key？点卡片上的「申请 Key」直接跳到对应平台创建，复制回来粘进 Key 框即可。</p>";
    html += L"<div class='blk'><div style='font-weight:600;margin-bottom:6px'>快速添加</div>"
        L"<button class='g' onclick=\"chrome.webview.postMessage('ai:addp:DeepSeek|https://api.deepseek.com|deepseek-chat')\">DeepSeek</button> "
        L"<button class='g' onclick=\"chrome.webview.postMessage('ai:addp:OpenAI|https://api.openai.com/v1|gpt-4o-mini')\">OpenAI</button> "
        L"<button class='g' onclick=\"chrome.webview.postMessage('ai:addp:Moonshot|https://api.moonshot.cn/v1|moonshot-v1-8k')\">Moonshot</button> "
        L"<button class='g' onclick=\"chrome.webview.postMessage('ai:addp:硅基流动|https://api.siliconflow.cn/v1|deepseek-ai/DeepSeek-V3')\">硅基流动</button> "
        L"<button class='g' onclick=\"chrome.webview.postMessage('ai:addp:自定义本地|http://127.0.0.1:11434|qwen2.5:7b')\">自定义 / 本地</button>"
        L"<div style='margin-top:8px'><button class='g' onclick=\"chrome.webview.postMessage('ai:openurl:https://platform.deepseek.com/api_keys')\">去 DeepSeek 平台申请 Key</button></div>"
        L"<div style='margin-top:6px;color:#a08a75;font-size:12px'>添加后自动切到新那份，填上 API Key 再点「保存这一份」即可。</div></div>";
    // build26.7：按接口地址判断该去哪个平台申请 Key（本地/中转站没有申请页就返回空）
    auto keyPageOf = [](const std::wstring& u) -> std::wstring {
        if (u.find(L"deepseek") != std::wstring::npos)    return L"https://platform.deepseek.com/api_keys";
        if (u.find(L"openai.com") != std::wstring::npos)  return L"https://platform.openai.com/api-keys";
        if (u.find(L"moonshot") != std::wstring::npos)    return L"https://platform.moonshot.cn/console/api-keys";
        if (u.find(L"siliconflow") != std::wstring::npos) return L"https://cloud.siliconflow.cn/account/ak";
        return L"";
    };
    for (int i = 0; i < (int)g_aiProf.size(); ++i) {
        std::wstring it = std::to_wstring(i);
        bool on = (i == g_aiActive);
        html += L"<div class='blk" + std::wstring(on ? L" on" : L"") + L"'>";
        html += L"<div style='font-weight:600;margin-bottom:6px'>接口 " + it +
                (on ? L"　<span style='color:#eb783c;font-size:12px'>使用中</span>" : L"") + L"</div>";
        html += L"<input id='n" + it + L"' placeholder='名称（如 DeepSeek）' value='" + g_aiProf[i].name + L"'>";
        html += L"<input id='u" + it + L"' placeholder='接口地址（如 https://api.deepseek.com）' value='" + g_aiProf[i].url + L"'>";
        html += L"<input id='k" + it + L"' placeholder='API Key（没有就点下面「申请 Key」去创建）' value='" + g_aiProf[i].key + L"'>";
        html += L"<input id='m" + it + L"' placeholder='模型名（如 deepseek-chat / deepseek-reasoner）' value='" + g_aiProf[i].model + L"'>";
        html += L"<button onclick=\"save(" + it + L")\">保存这一份</button> "
                L"<button class='g' onclick=\"chrome.webview.postMessage('ai:active:" + it + L"')\">用它</button>";
        std::wstring kp = keyPageOf(g_aiProf[i].url);
        if (!kp.empty())
            html += L" <button class='g' onclick=\"chrome.webview.postMessage('ai:openurl:" + kp + L"')\">申请 Key</button>";
        if (g_aiProf.size() > 1)
            html += L" <button class='g' onclick=\"chrome.webview.postMessage('ai:del:" + it + L"')\">删掉</button>";
        html += L"</div>";
    }
    html += L"<button onclick=\"chrome.webview.postMessage('ai:add')\">＋ 新增一份接口</button>";
    html += L"<div style='margin-top:6px;color:#a08a75;font-size:12px'>浏览器里的「AI 助手」用的就是这里选中的那份，和大橘菜单的 AI 是同一套接口配置。</div></div>";
    html += L"<script>function save(i){var v=function(id){var e=document.getElementById(id);return e?e.value:'';};"
            L"chrome.webview.postMessage('ai:cfg:'+i+':'+v('n'+i)+'|'+v('u'+i)+'|'+v('k'+i)+'|'+v('m'+i));}</script>";
    NavBuiltin(html);   // 同上：AI 接口配置页也是内置页，ai:cfg / ai:add / ai:del 必须能进宿主
}

bool BrowserIncognitoOn() { return g_cfg.incognito; }



void BrowserClearData() {
    g_cfg.favs.clear();
    g_cfg.dls.clear();
    g_cfg.hist.clear();
    SaveConfig();
    PageToast(L"已清空收藏、下载记录与历史");
    Blog("clear data");
}

void BrowserSetIncognito(bool on) {
    g_cfg.incognito = on;
    SaveConfig();
    PageToast(on ? L"已开启无痕模式：不再记录历史与下载" : L"已关闭无痕模式");
}

void BrowserSetTabHost(BrTabRowsFn rows, BrTabActFn act, void* ctx) {
    g_tabRowsFn = rows; g_tabActFn = act; g_tabCtx = ctx;
}

// 每标签无痕（外壳切标签时调用）。无痕标签：起始页不带“最近访问”，本标签浏览不写历史。
void BrowserSetTabIncognito(bool on) {
    if (g_tabIncognito == on) return;
    g_tabIncognito = on;
    Blog("tab incognito=%d", (int)on);
}

void BrowserSetNewTabHook(BrNewTabFn fn, void* ctx) {
    g_newTabFn = fn; g_newTabCtx = ctx;
}

void BrowserSetMeowHook(BrMeowFn fn, void* ctx) {
    g_meowFn = fn; g_meowCtx = ctx;
}

int  BrowserFavCount() { return (int)g_cfg.favs.size(); }
const wchar_t* BrowserFavName(int i) {
    if (i < 0 || i >= (int)g_cfg.favs.size()) return L"";
    return g_cfg.favs[i].name.c_str();
}
const wchar_t* BrowserFavUrl(int i) {
    if (i < 0 || i >= (int)g_cfg.favs.size()) return L"";
    return g_cfg.favs[i].url.c_str();
}
bool BrowserFavBarVisible() { return g_cfg.favbar; }
void BrowserSetFavBar(bool on) { g_cfg.favbar = on; SaveConfig(); }

// 历史 / 收藏按“从新到旧”对外开一个只读窗口，外壳据此做地址栏下拉补全
int BrowserHistCount() { return (int)g_cfg.hist.size(); }
const wchar_t* BrowserHistUrl(int i) {
    int k = (int)g_cfg.hist.size() - 1 - i;           // i=0 是最近一条
    if (k < 0 || k >= (int)g_cfg.hist.size()) return L"";
    auto parts = SplitW(g_cfg.hist[k], L'|');
    return parts.empty() ? L"" : parts[0].c_str();
}
static std::wstring g_histTitleTmp;
const wchar_t* BrowserHistTitle(int i) {
    int k = (int)g_cfg.hist.size() - 1 - i;
    if (k < 0 || k >= (int)g_cfg.hist.size()) return L"";
    auto parts = SplitW(g_cfg.hist[k], L'|');
    g_histTitleTmp = (parts.size() >= 2) ? parts[1] : L"";
    return g_histTitleTmp.c_str();
}

bool BrowserSessionOn() { return g_cfg.sessionOn; }
void BrowserSetSessionOn(bool on) { g_cfg.sessionOn = on; SaveConfig(); }
void BrowserSaveSession(const wchar_t* lines) {
    g_cfg.sess.clear();
    if (lines && lines[0]) {
        std::wstring all = lines;
        size_t p = 0;
        while (p <= all.size()) {
            size_t e = all.find(L'\n', p);
            std::wstring row = all.substr(p, (e == std::wstring::npos ? all.size() : e) - p);
            if (!row.empty() && row.back() == L'\r') row.pop_back();
            if (!row.empty()) g_cfg.sess.push_back(row);
            if (e == std::wstring::npos) break;
            p = e + 1;
        }
    }
    SaveConfig();
}
int BrowserSessionCount() { return (int)g_cfg.sess.size(); }
const wchar_t* BrowserSessionAt(int i) {
    if (i < 0 || i >= (int)g_cfg.sess.size()) return L"";
    return g_cfg.sess[i].c_str();
}

static void ApplyZoom(double z) {
    if (z < 0.25) z = 0.25;
    if (z > 3.0)  z = 3.0;
    g_zoom = z;
    g_cfg.zoom = z;
    SaveConfig();                       // 缩放比例记进配置：下次打开还是这个比例
    if (g_sh.ctl && SUCCEEDED(g_sh.ctl->put_ZoomFactor(z))) {
        PageToast(L"缩放 " + std::to_wstring((int)(z * 100)) + L"%");
    }
}

void BrowserZoomIn()  { ApplyZoom(g_zoom + 0.1); }
void BrowserZoomOut() { ApplyZoom(g_zoom - 0.1); }
void BrowserZoomReset() { ApplyZoom(1.0); }

void BrowserStopLoading() {
    if (g_sh.wv) { g_sh.wv->Stop(); }
}

// 打印当前页（Ctrl+P）：走内核自带打印预览，可打印也可“另存为 PDF”
bool BrowserShowPrint() {
    if (!g_sh.wv) return false;
    ICoreWebView2_16* v16 = nullptr;
    if (SUCCEEDED(g_sh.wv->QueryInterface(IID_ICoreWebView2_16, (void**)&v16)) && v16) {
        HRESULT hr = v16->ShowPrintUI(COREWEBVIEW2_PRINT_DIALOG_KIND_BROWSER);
        v16->Release();
        return SUCCEEDED(hr);
    }
    return false;
}

const wchar_t* BrowserSheetTitle() {
    return g_sh.title.empty() ? L"大橘浏览器" : g_sh.title.c_str();
}
const wchar_t* BrowserSheetUrl() {
    return g_sh.url.c_str();
}
const wchar_t* BrowserVersion() { return L"browser v1.0"; }

// ============================================================================
//  build26 · 安全层
// ---------------------------------------------------------------------------
//  1) http 明文页先拦一道：域名走 http 时给提示页，用户点"继续"才真的去；
//     本机 / 127.0.0.1 / ::1 / localhost（大橘常用内网）不拦。
//  2) 证书检查：用 WinINet 真连一次目标站，取系统校验过的证书主体 / 颁发者 /
//     有效期 / 协议与密钥位数，把结果画成内置页。这条路不依赖 WebView2 版本
//     （ServerCertificateErrorDetected 要高版本内核，本机不一定有）。
// ============================================================================
static std::wstring LowerW(std::wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; }

static std::wstring UrlHostOf(const std::wstring& u) {
    std::wstring s = LowerW(u);
    size_t p = s.find(L"://");
    std::wstring h = (p == std::wstring::npos) ? s : s.substr(p + 3);
    size_t sl = h.find_first_of(L"/?#");
    if (sl != std::wstring::npos) h = h.substr(0, sl);
    size_t at = h.rfind(L'@');
    if (at != std::wstring::npos) h = h.substr(at + 1);
    size_t co = h.find(L':');
    if (co != std::wstring::npos && h.find(L']') == std::wstring::npos) h = h.substr(0, co);
    return h;
}

static std::wstring SecPageCss() {
    return L"<style>body{font:14px 'Microsoft YaHei UI','Microsoft YaHei',sans-serif;background:#fffaf4;color:#2d2318;margin:0;padding:28px}"
           L".card{max-width:720px;margin:0 auto;background:#fff;border:1px solid #f0dfcb;border-radius:16px;padding:22px}"
           L"h2{font-size:18px;margin:0 0 10px}.warn{color:#b3541e;font-weight:600;margin:8px 0}.ok{color:#2f7a4f;font-weight:600;margin:8px 0}"
           L"button{font:14px inherit;border:0;border-radius:9px;background:#eb783c;color:#fff;padding:9px 16px;cursor:pointer;margin-right:8px}"
           L".ghost{background:#f6eee4;color:#8a6a4f}.kv{color:#6a5a48;font-size:13px;line-height:1.9}"
           L".kv b{color:#2d2318}.u{word-break:break-all;color:#8a7a6a;font-size:12px}</style>";
}

static void SecWarnPage(const std::wstring& u) {
    if (!g_sh.wv) return;
    std::wstring h = L"<!doctype html><meta charset='utf-8'>" + SecPageCss() +
        L"<div class='card'><h2>这个网站不是 HTTPS</h2>"
        L"<div class='warn'>明文 http 传输：网页内容和你在这个网站上输入的内容，中途都能被同一网络里的人看到或改掉。</div>"
        L"<div class='kv'>站点：<b>" + u + L"</b></div>"
        L"<div class='kv'>内网自建站（192.168.x.x / 10.x / 127.0.0.1 / localhost）本来就没有证书，这类地址大橘不拦；"
        L"拦的是公网域名走 http。</div><br>"
        L"<button onclick=\"chrome.webview.postMessage('sec:go')\">继续访问（不安全）</button>"
        L"<button class='ghost' onclick=\"chrome.webview.postMessage('sec:home')\">回首页</button></div>";
    g_curKind = L"sec";
    g_sh.title = L"安全提示";
    NavBuiltin(h);
}

// 本机 / 回环 / 常见内网段：这些地址本来就没有公网证书，允许明文豁免与自动降级
static bool HostIsLocalOrLan(const std::wstring& u) {
    std::wstring h = UrlHostOf(u);
    if (h.empty()) return false;
    if (h.compare(0, 9, L"localhost") == 0) return true;
    if (h.compare(0, 7, L"127.0.0") == 0) return true;
    if (h.compare(0, 6, L"[::1]") == 0 || h.compare(0, 4, L"::1") == 0) return true;
    if (h.compare(0, 7, L"192.168") == 0) return true;
    if (h.compare(0, 3, L"10.") == 0) return true;
    if (h.compare(0, 4, L"172.") == 0) {
        int n = _wtoi(h.substr(4, 2).c_str());
        if (n >= 16 && n <= 31) return true;
    }
    return false;
}

static bool SecAllowNav(const std::wstring& u) {
    std::wstring s = LowerW(u);
    if (s.compare(0, 7, L"http://") != 0) return true;      // https / file / about 等不拦
    if (u == g_secOkUrl) return true;                        // 用户已点过"继续"
    // build28：内网段一并豁免（警告页文案一直这么写，但旧代码只认 localhost/127.0.0/::1，
    // 192.168 / 10.x / 172.16-31 实际会被拦下，文案与行为不一致，这里补齐）
    if (HostIsLocalOrLan(u)) return true;
    g_secPending = u;
    Blog("sec warn http %s", W2A(u).c_str());
    SecWarnPage(u);
    return false;
}

// ---- 通用 GET（AI 联网搜索用）：只收文本，上限 512KB ----
static std::wstring BytesToW(const std::string& b) {
    if (b.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, b.c_str(), (int)b.size(), nullptr, 0);
    std::wstring w(n > 0 ? n : 0, L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, b.c_str(), (int)b.size(), &w[0], n);
    return w;
}

static bool HttpGetBody(const std::wstring& url, std::wstring& body) {
    // 走 WinHTTP（不用 WinINet：这台的 wininet.h 与 winhttp.h 的 HTTP_VERSION_INFO 冲突）
    body.clear();
    std::wstring low = url;
    for (auto& c : low) c = (wchar_t)towlower(c);
    bool secure = (low.compare(0, 8, L"https://") == 0);
    size_t p = low.find(L"://");
    if (p == std::wstring::npos) return false;
    std::wstring rest = url.substr(p + 3);
    size_t sl = rest.find_first_of(L"/?#");
    std::wstring hostpart = (sl == std::wstring::npos) ? rest : rest.substr(0, sl);
    std::wstring path = (sl == std::wstring::npos) ? L"/" : rest.substr(sl);
    if (path.empty() || path[0] != L'/') path = L"/" + path;
    size_t co = hostpart.find(L':');
    std::wstring host = (co == std::wstring::npos) ? hostpart : hostpart.substr(0, co);
    INTERNET_PORT port = (co == std::wstring::npos) ? (secure ? 443 : 80) : (INTERNET_PORT)_wtoi(hostpart.substr(co + 1).c_str());
    if (host.empty()) return false;

    HINTERNET ses = WinHttpOpen(L"DajuWebFetch/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) return false;
    HINTERNET con = WinHttpConnect(ses, host.c_str(), port, 0);
    if (!con) { WinHttpCloseHandle(ses); return false; }
    HINTERNET req = WinHttpOpenRequest(con, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0);
    if (!req) { WinHttpCloseHandle(con); WinHttpCloseHandle(ses); return false; }
    std::string all;
    if (WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(req, nullptr)) {
        DWORD rd = 0;
        char buf[8192];
        while (WinHttpReadData(req, buf, sizeof(buf), &rd) && rd > 0) {
            all.append(buf, rd);
            if (all.size() > 512 * 1024) break;
        }
    }
    WinHttpCloseHandle(req);
    WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    body = BytesToW(all);
    return !body.empty();
}

static std::wstring StripHtml(const std::wstring& s) {
    std::wstring o; bool in = false; int sp = 0;
    for (wchar_t c : s) {
        if (c == L'<') { in = true; continue; }
        if (c == L'>') { in = false; o += L' '; continue; }
        if (in) continue;
        if (c == L'&') { o += L' '; continue; }              // 实体统一降成空格，够 AI 读
        o += c;
    }
    // 压空白
    std::wstring r; bool lastSp = true;
    for (wchar_t c : o) {
        bool sp2 = (c == L' ' || c == L'\t' || c == L'\r' || c == L'\n');
        if (sp2) { if (!lastSp) r += L' '; lastSp = true; }
        else { r += c; lastSp = false; }
    }
    return Trim(r);
}

// ---- 证书检查（build26 修正：改用 WinHTTP 探测，内网设备也能查）----
//  上一版走 WinINet + INTERNET_FLAG_NO_UI：自签证书在内网设备上根本握不了手，
//  结果只能是"没证书可查"，等于内网站点永远查不到。这一版：
//    1) 用 WinHTTP 直连，先带 IGNORE_UNKNOWN_CA 之类的标志拿到证书本体（仅探测用），
//    2) 再本地跑 CertGetCertificateChain + SSL 策略做真实校验，把"可信/自签/过期/
//       域名不符"分开报；
//    3) 当前页是 http 的内网地址时，自动去探它的 443（以及同端口 https）——
//       很多 NAS / 路由器 / 打印机 http 页面也能用 https 打开。
struct CertProbe {
    bool reached = false;       // 握手成功、拿到了证书
    bool trusted = false;       // 系统证书链校验通过
    bool selfSigned = false;
    bool hostOk = false;
    std::wstring err;
    std::wstring subject, issuer, valid, bits, host, url;
    std::wstring fp;            // 证书 SHA-256 指纹（DER 整体）：放行要绑到这一本证书上
    INTERNET_PORT port = 0;
};

static std::wstring CertNameOf(PCCERT_CONTEXT c, DWORD type) {
    if (!c) return L"";
    wchar_t buf[512] = {};
    if (CertGetNameStringW(c, type, 0, nullptr, buf, 512) > 1) return buf;
    return L"";
}

static std::wstring TimeOf(const FILETIME& ft) {
    SYSTEMTIME st; wchar_t b[64] = {};
    if (FileTimeToSystemTime(&ft, &st)) swprintf(b, 64, L"%04d-%02d-%02d", st.wYear, st.wMonth, st.wDay);
    return b;
}

static bool ParseUrlParts(const std::wstring& u, std::wstring& scheme, std::wstring& host,
                          INTERNET_PORT& port, bool& hasPort) {
    std::wstring s2 = LowerW(u);
    size_t p = s2.find(L"://");
    if (p == std::wstring::npos) return false;
    scheme = s2.substr(0, p);
    std::wstring rest = u.substr(p + 3);
    size_t sl = rest.find_first_of(L"/?#");
    std::wstring hostpart = (sl == std::wstring::npos) ? rest : rest.substr(0, sl);
    size_t at = hostpart.rfind(L'@');
    if (at != std::wstring::npos) hostpart = hostpart.substr(at + 1);
    hasPort = false; port = 0;
    if (!hostpart.empty() && hostpart[0] == L'[') {
        size_t rb = hostpart.find(L']');
        if (rb == std::wstring::npos) return false;
        host = hostpart.substr(1, rb - 1);
        if (rb + 1 < hostpart.size() && hostpart[rb + 1] == L':') {
            port = (INTERNET_PORT)_wtoi(hostpart.substr(rb + 2).c_str()); hasPort = true;
        }
    } else {
        size_t co = hostpart.find(L':');
        if (co != std::wstring::npos) { host = hostpart.substr(0, co); port = (INTERNET_PORT)_wtoi(hostpart.substr(co + 1).c_str()); hasPort = true; }
        else host = hostpart;
    }
    return !host.empty();
}

// 只要拿到证书就算 reached；trusted 另算。flags0 = 探测时放宽的位
static void ProbeCertOnce(const std::wstring& host, INTERNET_PORT port, CertProbe& cp) {
    cp.host = host; cp.port = port; cp.reached = false; cp.trusted = false;
    HINTERNET ses = WinHttpOpen(L"DajuCertCheck/1.0",
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) { cp.err = L"打不开网络会话"; return; }
    // 内网直连：先不带系统代理再试一次；公网站点才用默认代理
    HINTERNET con = WinHttpConnect(ses, host.c_str(), port, 0);
    if (!con) {
        WinHttpCloseHandle(ses);
        ses = WinHttpOpen(L"DajuCertCheck/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY,
                          WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        con = ses ? WinHttpConnect(ses, host.c_str(), port, 0) : nullptr;
    }
    if (!con) {
        DWORD e = GetLastError();
        wchar_t b[160] = {};
        swprintf(b, 160, L"连不上这个主机（错误码 %lu），端口可能没开或设备不在线", (unsigned long)e);
        cp.err = b;
        if (ses) WinHttpCloseHandle(ses);
        return;
    }
    HINTERNET req = WinHttpOpenRequest(con, L"GET", L"/", nullptr, WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!req) { cp.err = L"建不了请求"; WinHttpCloseHandle(con); WinHttpCloseHandle(ses); return; }
    // 只探测：放宽这三类错误，先把证书拿下来再本地判
    DWORD relax = SECURITY_FLAG_IGNORE_UNKNOWN_CA | SECURITY_FLAG_IGNORE_CERT_CN_INVALID |
                  SECURITY_FLAG_IGNORE_CERT_DATE_INVALID | SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE;
    WinHttpSetOption(req, WINHTTP_OPTION_SECURITY_FLAGS, &relax, sizeof(relax));
    WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
    WinHttpReceiveResponse(req, nullptr);

    PCCERT_CONTEXT cert = nullptr;
    DWORD csz = sizeof(cert);
    if (WinHttpQueryOption(req, WINHTTP_OPTION_SERVER_CERT_CONTEXT, &cert, &csz) && cert) {
        cp.reached = true;
        // 证书指纹：整本 DER 的 SHA-256。放行只认「这台机器 + 这个主机 + 这一本证书」，
        // 老实现只记 host:port，等于点了同意就等于永久同意任何来路证书（换一本照样放行）。
        if (cert->pbCertEncoded && cert->cbCertEncoded) {
            unsigned char fh[32];
            Sha256((const unsigned char*)cert->pbCertEncoded, cert->cbCertEncoded, fh);
            cp.fp = HexOf(fh, 32);
        }
        cp.subject = CertNameOf(cert, CERT_NAME_SIMPLE_DISPLAY_TYPE);
        // 颁发者不能用 SIMPLE|ISSUER_FLAG 组合（实测返回的还是主体名），改用整串 X500
        {
            wchar_t ib[512] = {};
            if (cert->pCertInfo && CertNameToStrW(X509_ASN_ENCODING | PKCS_7_ASN_ENCODING,
                                                  &cert->pCertInfo->Issuer, CERT_X500_NAME_STR, ib, 512) > 1)
                cp.issuer = ib;
        }
        // 自签 = 主体与颁发者的编码字节完全相同（靠名字字符串比会误判公网站）
        if (cert->pCertInfo && cert->pCertInfo->Subject.cbData == cert->pCertInfo->Issuer.cbData &&
            cert->pCertInfo->Subject.cbData > 0 &&
            memcmp(cert->pCertInfo->Subject.pbData, cert->pCertInfo->Issuer.pbData,
                   cert->pCertInfo->Subject.cbData) == 0)
            cp.selfSigned = true;
        if (cert->pCertInfo) {
            cp.valid = TimeOf(cert->pCertInfo->NotBefore) + L" ~ " + TimeOf(cert->pCertInfo->NotAfter);
            DWORD bits = cert->pCertInfo->SubjectPublicKeyInfo.PublicKey.cbData * 8;
            wchar_t bb[32] = {};
            if (bits) swprintf(bb, 32, L"约 %lu bit", (unsigned long)bits);
            cp.bits = bb;
        }
        // 真实校验：系统证书链 + SSL 策略（含域名匹配）
        CERT_CHAIN_PARA ccp; ZeroMemory(&ccp, sizeof(ccp)); ccp.cbSize = sizeof(ccp);
        PCCERT_CHAIN_CONTEXT chain = nullptr;
        if (CertGetCertificateChain(nullptr, cert, nullptr, nullptr, &ccp, 0, nullptr, &chain) && chain) {
            SSL_EXTRA_CERT_CHAIN_POLICY_PARA extra; ZeroMemory(&extra, sizeof(extra));
            extra.cbSize = sizeof(extra);
            extra.dwAuthType = AUTHTYPE_SERVER;
            extra.pwszServerName = (LPWSTR)host.c_str();
            CERT_CHAIN_POLICY_PARA pp; ZeroMemory(&pp, sizeof(pp));
            pp.cbSize = sizeof(pp); pp.dwFlags = 0; pp.pvExtraPolicyPara = &extra;
            CERT_CHAIN_POLICY_STATUS st; ZeroMemory(&st, sizeof(st));
            st.cbSize = sizeof(st);
            CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_SSL, chain, &pp, &st);
            cp.trusted = (st.dwError == 0);
            cp.hostOk = (st.dwError != (DWORD)CERT_E_CN_NO_MATCH);
            if (st.dwError == (DWORD)CRYPT_E_EXISTS || st.dwError == (DWORD)CERT_E_UNTRUSTEDROOT)
                cp.err = L"证书链到不了受信任的根（自签 / 私有 CA）";
            else if (st.dwError == (DWORD)CERT_E_CN_NO_MATCH)
                cp.err = L"证书里的域名和这个地址不匹配";
            else if (st.dwError == (DWORD)CERT_E_EXPIRED)
                cp.err = L"证书已过期";
            else if (st.dwError != 0) {
                wchar_t b[128] = {};
                swprintf(b, 128, L"证书链校验没过（0x%08lX）", (unsigned long)st.dwError);
                cp.err = b;
            }
            CertFreeCertificateChain(chain);
        }
        CertFreeCertificateContext(cert);
    } else {
        DWORD e = GetLastError();
        wchar_t b[160] = {};
        swprintf(b, 160, L"没有拿到证书（错误码 %lu）——这台设备可能没开 HTTPS", (unsigned long)e);
        cp.err = b;
    }
    WinHttpCloseHandle(req);
    WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
}

static std::map<std::wstring, CertProbe> g_certCache;

// 自签 / 不可信证书的全屏警告页：必须点「确定访问」才放行
static void CertWarnPage(const CertProbe& cp, const std::wstring& u) {
    if (!g_sh.wv) return;
    std::wstring why = cp.selfSigned
        ? L"这个站点用的是自签证书（证书主体和颁发者是同一个），Windows 不认它。"
        : (cp.err.empty() ? L"证书链校验没有通过。" : cp.err);
    std::wstring h = L"<!doctype html><meta charset='utf-8'>" + SecPageCss() +
        L"<div class='card'><div class='warn' style='font-size:18px'><b>证书不安全</b></div>"
        L"<div class='kv' style='font-size:15px'>" + why + L"</div>"
        L"<div class='kv'>站点：<b class='u'>" + u + L"</b></div>";
    if (!cp.subject.empty()) h += L"<div class='kv'>主体：<b>" + cp.subject + L"</b></div>";
    if (!cp.issuer.empty())  h += L"<div class='kv'>颁发者：<b>" + cp.issuer + L"</b></div>";
    if (!cp.valid.empty())   h += L"<div class='kv'>有效期：<b>" + cp.valid + L"</b></div>";
    if (!cp.fp.empty())      h += L"<div class='kv'>证书指纹（SHA-256）：<b>" + cp.fp.substr(0, 32) + L"…</b></div>";
    h += L"<div class='kv' style='margin-top:12px'>如果你很清楚自己在访问什么（例如自家的 NAS / 路由器 / 打印机），"
         L"可以点「确定访问」继续；不确定就点「回首页」。</div>"
         L"<div class='kv' style='color:#8E8E8E'>点过「确定访问」后，这本证书会被记住（重启浏览器仍生效），"
         L"可在 设置 → 安全 · 证书放行 里清除；对方换了证书，这张警告页会重新出现。</div><br>"
         L"<button onclick=\"chrome.webview.postMessage('cert:go')\">确定访问</button>"
         L"<button class='ghost' onclick=\"chrome.webview.postMessage('cert:home')\">回首页</button></div>";
    g_curKind = L"certwarn";
    g_sh.title = L"证书警告";
    NavBuiltin(h);
}

// https 导航闸门：先探一次证书，可信放行；自签 / 不可信 → 全屏警告
// 放行键 = host:port#证书指纹：同一台机器换了证书（中间人、设备重装、证书过期重签）
// 指纹就不再匹配，会重新弹警告——老实现只记 host:port，等于一次同意永久同意。
static std::wstring CertKeyOf(const std::wstring& host, INTERNET_PORT port, const CertProbe& cp) {
    return host + L":" + std::to_wstring((int)port) + L"#" +
           (cp.fp.empty() ? std::wstring(L"nofp") : cp.fp);
}

// ---- 放行名单持久化 ----
// 老实现只放内存里（进程一退就清空），重启后同一个自签站点又要重新点一次同意。
// 现在落 HKCU\Software\DajuPet\CertAllow：值名 = 放行键（host:port#证书SHA256），值 = 放行时间。
// 只认「这一本证书」：换证（中间人、设备重签、证书过期）指纹就变，会重新弹警告页。
// 用户可在 设置 → 安全 · 证书放行 里一键清空。
static const wchar_t* kCertAllowKey = L"Software\\DajuPet\\CertAllow";

static void CertAllowLoad() {
    if (g_certLoaded) return;
    g_certLoaded = true;
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kCertAllowKey, 0, KEY_READ, &k) != ERROR_SUCCESS) return;
    wchar_t name[520]; BYTE data[80];
    for (DWORD i = 0; ; ++i) {
        DWORD nlen = (DWORD)(sizeof(name) / sizeof(name[0]));
        DWORD dlen = sizeof(data); DWORD type = 0;
        LONG r = RegEnumValueW(k, i, name, &nlen, nullptr, &type, data, &dlen);
        if (r != ERROR_SUCCESS) break;
        if (nlen > 0) g_certAllow.insert(std::wstring(name, nlen));
    }
    RegCloseKey(k);
    if (!g_certAllow.empty()) Blog("cert allow loaded n=%d", (int)g_certAllow.size());
}

static void CertAllowSave(const std::wstring& key) {
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kCertAllowKey, 0, nullptr, 0,
                        KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t ts[40];
    swprintf(ts, 40, L"%04d-%02d-%02d %02d:%02d:%02d",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    RegSetValueExW(k, key.c_str(), 0, REG_SZ, (const BYTE*)ts,
                   (DWORD)((wcslen(ts) + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
}

static void CertAllowClearAll() {
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kCertAllowKey, 0, KEY_READ | KEY_WRITE, &k) == ERROR_SUCCESS) {
        wchar_t name[520];
        for (;;) {
            DWORD nlen = (DWORD)(sizeof(name) / sizeof(name[0]));
            if (RegEnumValueW(k, 0, name, &nlen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            RegDeleteValueW(k, name);
        }
        RegCloseKey(k);
    }
    g_certAllow.clear();
    g_certLoaded = true;
    Blog("cert allow cleared");
}

static int CertAllowCount() { return (int)g_certAllow.size(); }

static std::wstring CertAllowSummary() {
    if (g_certAllow.empty()) return L"无";
    std::wstring s; int n = 0;
    for (const auto& k : g_certAllow) {
        if (n >= 3) break;
        std::wstring host = k.substr(0, k.find(L'#'));
        if (!s.empty()) s += L"、";
        s += host;
        ++n;
    }
    if (CertAllowCount() > 3) s += L" 等 " + std::to_wstring(CertAllowCount()) + L" 个站点";
    return s;
}

static bool CertGate(const std::wstring& u) {
    CertAllowLoad();
    std::wstring scheme, host, path; INTERNET_PORT port = 0; bool hasPort = false;
    if (!ParseUrlParts(u, scheme, host, port, hasPort)) return true;
    if (scheme != L"https") return true;
    if (!hasPort) port = 443;
    std::wstring ck = host + L":" + std::to_wstring((int)port);
    CertProbe cp;
    auto it = g_certCache.find(ck);
    if (it != g_certCache.end()) cp = it->second;
    else { ProbeCertOnce(host, port, cp); g_certCache[ck] = cp; }
    std::wstring key = CertKeyOf(host, port, cp);
    if (g_certAllow.count(key)) return true;         // 这本证书点过「确定访问」
    if (!cp.reached) return true;                    // 连不上 / 没证书：交给内核报错
    if (cp.trusted) return true;                     // 可信：放行
    g_certPending = u; g_certPendingKey = key;
    Blog("cert warn %s fp=%.16s selfsigned=%d", W2A(u).c_str(),
         cp.fp.empty() ? "nofp" : W2A(cp.fp).c_str(), (int)cp.selfSigned);
    CertWarnPage(cp, u);
    return false;
}

// ---- 内核证书错误自管：决策 / 换页 / 兜底 ----
static int CertKernelDecide(const std::wstring& uri) {
    CertAllowLoad();
    std::wstring scheme, host, path; INTERNET_PORT port = 0; bool hasPort = false;
    if (!ParseUrlParts(uri, scheme, host, port, hasPort)) return 0;
    if (scheme != L"https") return 0;
    if (!hasPort) port = 443;
    std::wstring ck = host + L":" + std::to_wstring((int)port);
    CertProbe cp;
    auto it = g_certCache.find(ck);
    if (it != g_certCache.end()) cp = it->second;
    else { ProbeCertOnce(host, port, cp); g_certCache[ck] = cp; }
    std::wstring key = CertKeyOf(host, port, cp);
    if (g_certAllow.count(key)) return 1;        // 这本证书点过「确定访问」→ 放行
    if (!cp.reached) return 0;                   // 连不上：交给内核报网络错误，别冒充证书问题
    if (cp.trusted) return 0;                    // 系统信任：内核链路本来就正常
    if (g_certPending.empty() || g_certPendingKey != key) { g_certPending = uri; g_certPendingKey = key; }
    Blog("cert err cancel %s fp=%.16s selfsigned=%d", W2A(uri).c_str(),
         cp.fp.empty() ? "nofp" : W2A(cp.fp).c_str(), (int)cp.selfSigned);
    return 2;
}

static void CertShowPendingWarn() {
    if (g_certPending.empty()) return;
    CertProbe cp;
    auto it = g_certCache.find(g_certPendingKey);
    if (it != g_certCache.end()) cp = it->second;
    Blog("cert warn page %s selfsigned=%d", W2A(g_certPending).c_str(), (int)cp.selfSigned);
    CertWarnPage(cp, g_certPending);
}

// 导航完成时兜底：内核已经报证书错误（这时可能闪出过微软原生页），立刻换成大橘警告页
static bool CertErrFallback(const std::wstring& url) {
    CertAllowLoad();
    std::wstring scheme, host, path; INTERNET_PORT port = 0; bool hasPort = false;
    if (!ParseUrlParts(url, scheme, host, port, hasPort)) return false;
    if (scheme != L"https") return false;
    if (!hasPort) port = 443;
    std::wstring ck = host + L":" + std::to_wstring((int)port);
    CertProbe cp;
    auto it = g_certCache.find(ck);
    if (it != g_certCache.end()) cp = it->second;
    else { ProbeCertOnce(host, port, cp); g_certCache[ck] = cp; }
    std::wstring key = CertKeyOf(host, port, cp);
    if (g_certAllow.count(key)) return false;    // 这本证书已放行：真出问题就走普通错误页
    if (!cp.reached || cp.trusted) return false;
    g_certPending = url; g_certPendingKey = key;
    CertWarnPage(cp, url);
    Blog("cert warn %s selfsigned=%d (nav done)", W2A(url).c_str(), (int)cp.selfSigned);
    return true;
}

static std::wstring CertBlockHtml(const CertProbe& cp) {
    std::wstring h;
    if (!cp.reached) {
        h += L"<div class='kv'>探测 https://" + cp.host + L":" + std::to_wstring((int)cp.port) + L" → <b>没有 HTTPS</b></div>"
             L"<div class='kv' style='color:#8a7a6a'>" + (cp.err.empty() ? std::wstring(L"（无回应）") : cp.err) + L"</div>";
        return h;
    }
    if (cp.trusted)
        h += L"<div class='ok'>证书可信：系统证书链校验通过（" + cp.host + L":" + std::to_wstring((int)cp.port) + L"）</div>";
    else if (cp.selfSigned)
        h += L"<div class='warn'>自签证书（内网设备常见，正常现象）：主体与颁发者是同一个</div>";
    else
        h += L"<div class='warn'>证书不可信：" + (cp.err.empty() ? std::wstring(L"系统证书链不认") : cp.err) + L"</div>";
    h += L"<div class='kv'>主体：<b>" + cp.subject + L"</b></div>";
    h += L"<div class='kv'>颁发者：<b>" + cp.issuer + L"</b></div>";
    if (!cp.valid.empty()) h += L"<div class='kv'>有效期：<b>" + cp.valid + L"</b></div>";
    if (!cp.bits.empty())  h += L"<div class='kv'>公钥：<b>" + cp.bits + L"</b>　域名匹配：<b>" +
        (cp.hostOk ? std::wstring(L"是") : std::wstring(L"否")) + L"</b></div>";
    return ApplySceneCss(h);
}

// 自检用：直接导航（不查 Agent 权限位，只给自检通道用）
void BrowserNavSelfTest(const wchar_t* url) {
    // 2026-11-21：面板刚建好、ctl 还没 ready 时（实测约 5~6 秒空窗）外面的自检消息会打进来，
    // 以前这里直接 return 什么都不记，自动化侧只能看到“消息发出去了但日志里没有动静”，
    // 分不清是没收到、还是内核没就绪。改成显式记一条 skipped。
    if (!url || !*url) { Blog("selftest nav skipped: empty url"); return; }
    if (!g_sh.wv) { Blog("selftest nav skipped: webview not ready url=%s", W2A(url).c_str()); return; }
    Blog("selftest nav %s", W2A(url).c_str());
    NavToUrl(url);
}

// 自检用：执行 %LOCALAPPDATA%\DajuPet\selftest_js.txt 里的 JS（等价于用户在页面里输入+点击）
// 只给进程内自检通道 WM_APP+133 用，用来端到端验证内置页的消息通道是否放行。
void BrowserExecSelftestJs() {
    if (!g_sh.wv) return;
    wchar_t* la = _wgetenv(L"LOCALAPPDATA");
    std::wstring p = std::wstring(la ? la : L"C:\\") + L"\\DajuPet\\selftest_js.txt";
    HANDLE f = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) { Blog("selftest js: file missing"); return; }
    std::string raw; { char buf[4096]; DWORD rd = 0; while (ReadFile(f, buf, sizeof(buf) - 1, &rd, nullptr) && rd) raw.append(buf, rd); }
    CloseHandle(f);
    std::wstring js; js.resize(raw.size() + 2);
    int n = MultiByteToWideChar(CP_UTF8, 0, raw.c_str(), (int)raw.size(), js.data(), (int)js.size());
    if (n <= 0) { Blog("selftest js: decode fail"); return; }
    js.resize(n);
    g_sh.wv->ExecuteScript(js.c_str(), nullptr);
    Blog("selftest js executed len=%d", (int)js.size());
}

void BrowserCheckCertCurrent() {
    if (!g_sh.wv) { PageToast(L"浏览器还没起来喵"); return; }
    std::wstring u = g_sh.url;
    std::wstring h = L"<!doctype html><meta charset='utf-8'>" + SecPageCss() + L"<div class='card'><h2>证书检查</h2>";
    if (u.empty()) {
        h += L"<div class='warn'>当前是首页 / 内置页，没有站点可查。先进一个网站，再点「…」→ 证书检查。</div>";
    } else {
        std::wstring scheme, host, path; INTERNET_PORT port = 0; bool hasPort = false;
        if (!ParseUrlParts(u, scheme, host, port, hasPort)) {
            h += L"<div class='warn'>地址解析不出来：<b class='u'>" + u + L"</b></div>";
        } else {
            CertProbe best; bool got = false;
            if (scheme == L"https") {
                ProbeCertOnce(host, hasPort ? port : 443, best);
                got = best.reached;
            } else {
                // http 内网页：探 443，再探同端口的 https
                std::vector<INTERNET_PORT> ports;
                ports.push_back(443);
                if (hasPort && port != 443) ports.push_back(port);
                for (size_t i = 0; i < ports.size(); ++i) {
                    CertProbe cp;
                    ProbeCertOnce(host, ports[i], cp);
                    if (cp.reached) { best = cp; got = true; break; }
                    if (i == 0) best = cp;      // 留住第一条失败原因
                }
            }
            h += L"<div class='kv'>当前地址：<b class='u'>" + u + L"</b></div>";
            if (scheme != L"https")
                h += L"<div class='kv' style='color:#b3541e'>这页走的是明文 http；下面查的是同一台设备能不能上 https。</div>";
            h += CertBlockHtml(best);
            if (!got && scheme != L"https")
                h += L"<div class='kv' style='margin-top:8px'>这台设备没有可用 HTTPS：网页内容和输入的东西在局域网里可被看到。"
                     L"能用网线/内网单独信任的话，给它装个自签证书或改用厂商 App。</div>";
            else if (got && scheme != L"https")
                h += L"<div class='kv' style='margin-top:8px'>建议在地址栏把 http 改成 https 再进（自签证书首次会提示，大橘会记一行日志）。</div>";
        }
    }
    h += L"<br><button class='ghost' onclick=\"chrome.webview.postMessage('sec:home')\">回首页</button></div>";
    g_curKind = L"cert";
    g_sh.title = L"证书检查";
    NavBuiltin(h);
    Blog("cert check %s", W2A(u).c_str());
}

// 自检 / 外部入口：请求打开浏览器后直接落到 Agent 权限设置页
void BrowserOpenAgentPerm() {
    g_pendingBuiltin = L"agentperm";
    if (g_sh.ready) { g_pendingBuiltin.clear(); BrowserAgentPermPage(); }
}

// ---- build26.5：AI 面板两个副菜单（本地 AI 模型 / DeepSeek API）----
static void AiLocalPage() {
    AiCfgLoad();
    const AiProf* pr = (g_aiActive >= 0 && g_aiActive < (int)g_aiProf.size()) ? &g_aiProf[g_aiActive] : nullptr;
    std::wstring cur = pr ? (pr->name + L" · " + pr->url + L" · " + pr->model) : L"（还没配）";
    std::wstring h = L"<!doctype html><meta charset='utf-8'>" + SecPageCss() +
        L"<div class='card'><h2>本地 AI 模型</h2>"
        L"<div class='kv'>大橘优先用本机模型，离线也能用。支持两种后端：<br>"
        L"1) Ollama：默认 http://127.0.0.1:11434，模型名如 qwen2.5:7b<br>"
        L"2) llama.cpp server：默认 http://127.0.0.1:8080<br>"
        L"启动其中一个，再回大橘 AI 面板点「检测本地 AI 服务」。</div>"
        L"<div class='kv' style='margin-top:12px'><b>当前生效接口：</b>" + cur + L"</div><br>"
        L"<button onclick='useLocal()'>用本地接口（127.0.0.1:11434）</button>"
        L"<button class='ghost' onclick=\"chrome.webview.postMessage('ai:settings')\">多接口配置</button>"
        L"<script>function useLocal(){chrome.webview.postMessage('ai:uselocal');}</script></div>";
    g_curKind = L"ai";
    g_sh.title = L"本地 AI 模型";
    NavBuiltin(h);
    Blog("ai local page");
}

void BrowserOpenAiLocal() {
    g_pendingBuiltin = L"ailocal";
    if (g_sh.ready) { g_pendingBuiltin.clear(); AiLocalPage(); }
}

void BrowserOpenAiDeepSeek() {
    g_pendingBuiltin = L"aids";
    if (g_sh.ready) { g_pendingBuiltin.clear(); BrowserAiSettings(); }
}

// ============================================================================
//  build26 · 给大橘 AI 的联网搜索接口
// ---------------------------------------------------------------------------
//  本地 AI / 浏览器 AI 都能调：拿一段关键词，返回"标题 + 摘要 + 链接"的纯文本，
//  直接塞进提示词当外部资料。走 Bing 的搜索结果页（https），只取正文文字。
// ============================================================================
bool BrowserWebSearch(const wchar_t* query, std::wstring& out) {
    out.clear();
    if (!query || !*query) return false;
    std::wstring u = L"https://www.bing.com/search?q=" + UrlEncode(std::wstring(query)) + L"&setlang=zh-Hans&count=10";
    std::wstring body;
    if (!HttpGetBody(u, body)) { Blog("websearch fail %s", W2A(std::wstring(query)).c_str()); return false; }

    // 结果块：<li class="b_algo">…<h2><a …>标题</a></h2>…<p …>摘要</p>
    int n = 0;
    size_t pos = 0;
    std::wstring res;
    while (n < 8) {
        size_t blk = body.find(L"b_algo", pos);
        if (blk == std::wstring::npos) break;
        size_t endp = body.find(L"</li>", blk);
        std::wstring blk2 = body.substr(blk, (endp == std::wstring::npos ? 3000 : endp - blk));
        pos = (endp == std::wstring::npos ? blk + 1 : endp + 5);

        std::wstring title, snip, link;
        size_t h2 = blk2.find(L"<h2");
        if (h2 != std::wstring::npos) {
            size_t ae = blk2.find(L">", h2);
            size_t te = blk2.find(L"</h2>", ae);
            if (ae != std::wstring::npos && te != std::wstring::npos) {
                std::wstring t2 = blk2.substr(ae + 1, te - ae - 1);
                title = StripHtml(t2);
                size_t hp = t2.find(L"href=\"");
                if (hp != std::wstring::npos) {
                    size_t q = t2.find(L"\"", hp + 6);
                    if (q != std::wstring::npos) link = t2.substr(hp + 6, q - hp - 6);
                }
            }
        }
        size_t p1 = blk2.find(L"<p");
        if (p1 != std::wstring::npos) {
            size_t ae = blk2.find(L">", p1);
            size_t pe = blk2.find(L"</p>", ae);
            if (ae != std::wstring::npos && pe != std::wstring::npos)
                snip = StripHtml(blk2.substr(ae + 1, pe - ae - 1));
        }
        if (title.empty() && snip.empty()) continue;
        n++;
        res += std::to_wstring(n) + L". " + title + L"\n   " + snip + L"\n";
        if (!link.empty() && LowerW(link).compare(0, 4, L"http") == 0 && link.find(L"bing.com") == std::wstring::npos)
            res += L"   " + link + L"\n";
    }
    if (res.empty()) { Blog("websearch empty %s", W2A(std::wstring(query)).c_str()); return false; }
    out = L"【联网搜索：" + std::wstring(query) + L"】\n" + res;
    Blog("websearch ok n=%d chars=%d", n, (int)out.size());
    return true;
}

// ============================================================================
//  build26.5 · Agent 权限：三档模式 + 危险动作确认 + 记忆
// ---------------------------------------------------------------------------
//  模式 0 始终询问：任何动作都先弹大橘确认框，点「允许一次」才执行
//       1 始终同意：常规动作直接放行；改系统 / 需要管理员权限的一律拦下（不提权）
//       2 自动询问：只有危险动作（写本地文件 / 跑 PowerShell·cmd·代码 / 改系统）才问，
//                   选「同意」或「绝对不允许」会被记住，下次不再问
//  细项位（仅约束浏览器页内动作）：1 读页面 / 2 点击 / 4 填表 / 8 打开地址 / 16 截图
// ============================================================================
#define AGP_READ  1u
#define AGP_CLICK 2u
#define AGP_TYPE  4u
#define AGP_OPEN  8u
#define AGP_SHOT  16u

enum AgentAct {
    AA_NAV = 0, AA_READ = 1, AA_CLICK = 2, AA_TYPE = 3, AA_SHOT = 4,
    AA_FS_WRITE = 5, AA_SHELL = 6, AA_SYS = 7,
    AA_FS_READ = 8      // build26.6：读本地文件（常规级，不弹危险确认）
};

static const wchar_t* AgentActName(int a) {
    switch (a) {
        case AA_NAV:      return L"访问网站";
        case AA_READ:     return L"读取页面/文件内容";
        case AA_CLICK:    return L"点击页面元素";
        case AA_TYPE:     return L"填写表单";
        case AA_SHOT:     return L"截取当前页面";
        case AA_FS_WRITE: return L"写本地文件";
        case AA_SHELL:    return L"执行命令（PowerShell / cmd / 代码）";
        case AA_SYS:      return L"修改系统设置";
        case AA_FS_READ:  return L"读本地文件";
    }
    return L"操作";
}
// 危险级只认写文件/跑命令/改系统；读文件与页内动作用同一条常规规则
static bool AgentActDangerous(int a) {
    return a == AA_FS_WRITE || a == AA_SHELL || a == AA_SYS;
}

static DWORD AgentLoadPerm() {
    DWORD v = 31;   // 默认细项全开（三档模式才是总闸）
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        DWORD sz = sizeof(v), ty = 0;
        if (RegQueryValueExW(k, L"AgentPerm", nullptr, &ty, (LPBYTE)&v, &sz) != ERROR_SUCCESS) v = 31;
        RegCloseKey(k);
    }
    return v;
}

static void AgentSavePerm(DWORD mask) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) == ERROR_SUCCESS) {
        RegSetValueExW(k, L"AgentPerm", 0, REG_DWORD, (LPBYTE)&mask, sizeof(mask));
        RegCloseKey(k);
    }
}

static bool AgentPerm(DWORD bit) { return (AgentLoadPerm() & bit) != 0; }

static DWORD AgentLoadMode() {
    DWORD v = AGM_AUTO;
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        DWORD sz = sizeof(v), ty = 0;
        if (RegQueryValueExW(k, L"AgentMode", nullptr, &ty, (LPBYTE)&v, &sz) != ERROR_SUCCESS) v = AGM_AUTO;
        if (v > AGM_AUTO) v = AGM_AUTO;
        RegCloseKey(k);
    }
    return v;
}

static void AgentSaveMode(DWORD m) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\DajuPet", 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) == ERROR_SUCCESS) {
        RegSetValueExW(k, L"AgentMode", 0, REG_DWORD, (LPBYTE)&m, sizeof(m));
        RegCloseKey(k);
    }
}

// 记忆文件：data\agentmem.ini，宽字符按行存 "act|detail|1"，1=同意 0=绝对不允许
// 记忆文件：%LOCALAPPDATA%\DajuPet\agentmem.ini，宽字符按行存 "act|detail|1"，1=同意 0=绝对不允许
static std::wstring AgentMemPath() {
    std::wstring d = DataDir();                        // ...\DajuPet\BrowserData
    size_t p = d.rfind(L'\\');
    if (p != std::wstring::npos) d = d.substr(0, p);   // 提到 ...\DajuPet
    return d + L"\\agentmem.ini";
}

static std::vector<std::wstring> AgentMemLines() {
    std::vector<std::wstring> out;
    FILE* f = _wfopen(AgentMemPath().c_str(), L"rb");
    if (!f) return out;
    std::wstring all;
    wchar_t buf[512];
    size_t n = 0;
    while ((n = fread(buf, sizeof(wchar_t), 512, f)) > 0) all.append(buf, n);
    fclose(f);
    size_t pos = 0;
    while (pos <= all.size()) {
        size_t e = all.find(L'\n', pos);
        std::wstring line = (e == std::wstring::npos) ? all.substr(pos) : all.substr(pos, e - pos);
        while (!line.empty() && line.back() == L'\r') line.pop_back();
        if (!line.empty()) out.push_back(line);
        if (e == std::wstring::npos) break;
        pos = e + 1;
    }
    return out;
}

static void AgentMemSaveLines(const std::vector<std::wstring>& lines) {
    FILE* f = _wfopen(AgentMemPath().c_str(), L"wb");
    if (!f) return;
    for (size_t i = 0; i < lines.size(); ++i) {
        fwrite(lines[i].c_str(), sizeof(wchar_t), lines[i].size(), f);
        fwrite(L"\r\n", sizeof(wchar_t), 2, f);
    }
    fclose(f);
}

static std::wstring AgentMemKey(int a, const std::wstring& d) {
    std::wstring det = d;
    ReplaceAll(det, L"|", L"/");
    ReplaceAll(det, L"\r", L" ");
    ReplaceAll(det, L"\n", L" ");
    return std::to_wstring(a) + L"|" + det;
}

static int AgentMemGet(int a, const std::wstring& d) {
    std::wstring key = AgentMemKey(a, d);
    std::vector<std::wstring> ls = AgentMemLines();
    for (size_t i = 0; i < ls.size(); ++i) {
        std::vector<std::wstring> p = SplitW(ls[i], L'|');
        if (p.size() >= 3) {
            std::wstring k2 = p[0] + L"|";
            std::wstring det = ls[i].substr(0, ls[i].rfind(L'|'));
            if (det == key) return _wtoi(p[p.size() - 1].c_str()) ? 1 : 0;
        }
    }
    return -1;
}

static void AgentMemSet(int a, const std::wstring& d, int val) {
    if (a < 0) return;
    std::wstring key = AgentMemKey(a, d);
    std::vector<std::wstring> ls = AgentMemLines();
    std::wstring newLine = key + L"|" + (val ? L"1" : L"0");
    bool done = false;
    for (size_t i = 0; i < ls.size(); ++i) {
        size_t lastSep = ls[i].rfind(L'|');
        if (lastSep == std::wstring::npos) continue;
        if (ls[i].substr(0, lastSep) == key) { ls[i] = newLine; done = true; break; }
    }
    if (!done) ls.push_back(newLine);
    AgentMemSaveLines(ls);
}

// 决策：1=放行 0=拒绝 -1=需要用户确认
static int AgentDecide(int a, const std::wstring& d) {
    if (a == AA_SYS) return 0;                    // 改系统一律拦，不提权（任何模式）
    DWORD mode = AgentLoadMode();
    if (mode == AGM_ALLOW) return 1;              // 始终同意：常规+命令都放，系统类已在上面拦掉
    // 需要询问的档（自动询问 / 始终询问）都先认记忆：
    // 只有这样才能让授权框里「绝对不允许并记住」在「始终询问」档下也真的生效
    int mem = AgentMemGet(a, d);
    if (mem >= 0) return mem;
    if (mode == AGM_ASK) return -1;               // 始终询问：没记过的一律问
    if (!AgentActDangerous(a)) return 1;          // 自动询问：常规级直接放
    return -1;
}

// 外壳授权确认回调（由 main.cpp 弹大橘确认面板）
typedef void (*BrAgentAskFn)(int act, const wchar_t* name, const wchar_t* detail, void* ctx);
static BrAgentAskFn g_agentAskFn = nullptr;
static void* g_agentAskCtx = nullptr;
static std::function<void()> g_agentPendingDo;
static int g_agentPendingAct = -1;
static std::wstring g_agentPendingDetail;

void BrowserSetAgentAskHook(BrAgentAskFn fn, void* ctx) {
    g_agentAskFn = fn;
    g_agentAskCtx = ctx;
}

bool AgentGuard(int a, const std::wstring& d, const std::function<void()>& doIt) {
    int r = AgentDecide(a, d);
    if (r == 1) {
        if (doIt) doIt();
        Blog("agent allow %d %s", a, W2A(d).c_str());
        return true;
    }
    if (r == 0) {
        PageToast(std::wstring(L"大橘不允许这次「") + AgentActName(a) + L"」");
        Blog("agent deny %d %s", a, W2A(d).c_str());
        return false;
    }
    g_agentPendingDo = doIt;
    g_agentPendingAct = a;
    g_agentPendingDetail = d;
    Blog("agent ask %d %s", a, W2A(d).c_str());
    if (g_agentAskFn) g_agentAskFn(a, AgentActName(a), d.c_str(), g_agentAskCtx);
    else PageToast(L"等待授权：请到大橘菜单里确认");
    return false;
}

// 外壳点了「允许一次 / 一直允许 / 绝对不允许」后回调
void BrowserAgentAnswer(int allow, int remember) {
    int a = g_agentPendingAct;
    std::wstring d = g_agentPendingDetail;
    std::function<void()> doIt = g_agentPendingDo;
    g_agentPendingDo = nullptr;
    g_agentPendingAct = -1;
    g_agentPendingDetail.clear();
    if (allow) {
        if (remember) AgentMemSet(a, d, 1);
        Blog("agent granted %d %s remember=%d", a, W2A(d).c_str(), remember);
        if (doIt) doIt();
    } else {
        if (remember) AgentMemSet(a, d, 0);
        Blog("agent refused %d %s remember=%d", a, W2A(d).c_str(), remember);
        PageToast(L"已拒绝这次操作");
    }
}

void BrowserAgentPermPage() {
    DWORD m = AgentLoadPerm();
    DWORD mode = AgentLoadMode();
    auto rdo = [&](DWORD v, const wchar_t* id, const wchar_t* title, const wchar_t* desc) {
        return std::wstring(L"<label style='display:block;padding:12px 0;border-bottom:1px dashed #f0e2d2'>"
            L"<input type='radio' name='m' id='") + id + L"' style='width:auto;margin-right:8px'>"
            L"<b>" + title + L"</b><div class='kv' style='margin-left:26px'>" + desc + L"</div></label>";
    };
    auto cb = [&](DWORD bit, const wchar_t* id, const wchar_t* title, const wchar_t* desc) {
        return std::wstring(L"<label style='display:block;padding:8px 0'>"
            L"<input type='checkbox' id='") + id + L"' style='width:auto;margin-right:8px'>"
            L"<b>" + title + L"</b><div class='kv' style='margin-left:26px'>" + desc + L"</div></label>";
    };
    std::wstring h = L"<!doctype html><meta charset='utf-8'>" + SecPageCss() +
        L"<div class='card'><h2>大橘 Agent · 权限设置</h2>"
        L"<div class='kv'>选一个总档位，决定大橘 AI 动手前要不要先问你。</div><br>";
    h += rdo(AGM_ASK,   L"m0", L"始终询问",   L"任何动作都先弹确认框：访问网站、读页面、点击、填表、读写本地文件、跑命令。点「允许一次」才执行；选过「同意/绝对不允许并记住」的同类操作，以后按记忆走、不再弹框。");
    h += rdo(AGM_ALLOW, L"m1", L"始终同意",   L"常规动作直接放行：访问互联网、改本地文件、跑 PowerShell / cmd / 代码。改系统设置、需要管理员权限的一律拦下（大橘不会去申请提权）。");
    h += rdo(AGM_AUTO,  L"m2", L"自动询问",   L"只有危险动作才问：写本地文件、跑命令、改系统。选「同意」或「绝对不允许」会被记住，下次同类操作不再打扰。");
    h += L"<div class='kv' style='margin-top:14px'><b>页内动作细项</b>（只约束大橘浏览器自己的页面）</div>";
    h += cb(AGP_READ,  L"p1", L"读页面正文",   L"允许 AI 取当前页文字当资料（页面里的私密内容会进模型上下文）");
    h += cb(AGP_CLICK, L"p2", L"点击页面元素", L"允许按可见文字找按钮/链接并点击（不点系统弹窗）");
    h += cb(AGP_TYPE,  L"p3", L"填表单",       L"允许按输入框提示文字填值；密码框只在保险箱填充流程里动");
    h += cb(AGP_OPEN,  L"p4", L"打开新地址",   L"允许 AI 直接在面板里导航到某个网址（仍走证书/明文检查）");
    h += cb(AGP_SHOT,  L"p5", L"截图",         L"允许 AI 截当前页面存进 browser 目录");
    h += L"<div class='kv' style='margin-top:10px;color:#8a7a6a'>已记住的允许/拒绝：" + std::to_wstring((int)AgentMemLines().size()) +
         L" 条　<button class='ghost' onclick=\"chrome.webview.postMessage('agent:memclear')\">清空记忆</button></div>";
    h += L"<br><button onclick='save()'>保存权限</button>"
         L"<button class='ghost' onclick=\"chrome.webview.postMessage('home')\">返回首页</button>"
         L"<script>function save(){var m=0;"
         L"if(document.getElementById('p1').checked)m|=1;if(document.getElementById('p2').checked)m|=2;"
         L"if(document.getElementById('p3').checked)m|=4;if(document.getElementById('p4').checked)m|=8;"
         L"if(document.getElementById('p5').checked)m|=16;"
         L"var mode=document.getElementById('m0').checked?0:(document.getElementById('m1').checked?1:2);"
         L"chrome.webview.postMessage('agent:save:'+mode+':'+m);}"
         // 状态回填用 JS 赋值（HTML 里写 checked 属性在部分内核版本下不生效）
         L"document.getElementById('p1').checked=!!(" + std::to_wstring(m) + L"&1);"
         L"document.getElementById('p2').checked=!!(" + std::to_wstring(m) + L"&2);"
         L"document.getElementById('p3').checked=!!(" + std::to_wstring(m) + L"&4);"
         L"document.getElementById('p4').checked=!!(" + std::to_wstring(m) + L"&8);"
         L"document.getElementById('p5').checked=!!(" + std::to_wstring(m) + L"&16);"
         L"document.getElementById('m" + std::to_wstring(mode) + L"').checked=true;"
         L"</script></div>";
    g_curKind = L"agent";
    g_sh.title = L"Agent 权限";
    NavBuiltin(h);
    Blog("agent perm page mode=%lu mask=%lu", (unsigned long)mode, (unsigned long)m);
}

static bool AgentScript(const std::wstring& js) {
    if (!g_sh.wv) { PageToast(L"浏览器还没起来喵"); return false; }
    g_sh.wv->ExecuteScript(js.c_str(), nullptr);
    return true;
}

bool BrowserAgentClickText(const wchar_t* text) {
    if (!g_sh.wv) return false;
    if (!AgentPerm(AGP_CLICK)) { PageToast(L"Agent 的「点击」权限没开"); Blog("agent click denied"); return false; }
    std::wstring t = text ? text : L"";
    return AgentGuard(AA_CLICK, L"点击「" + t + L"」", [t]() {
        std::wstring js = L"(function(){var t=" + JsQuote(t) + L";if(!t)return;"
            L"var all=document.querySelectorAll('a,button,[role=button],input[type=submit],input[type=button],li,div,span');"
            L"var best=null,bes=1e9;"
            L"for(var i=0;i<all.length;i++){var e=all[i];var s=(e.innerText||e.value||'').trim();"
            L"if(!s||s.length>60)continue;if(s.indexOf(t)<0)continue;"
            L"var sz=(e.offsetWidth||0)*(e.offsetHeight||0);if(sz>0&&sz<bes){bes=sz;best=e;}}"
            L"if(best){best.scrollIntoView({block:'center'});var r=best.getBoundingClientRect();"
            L"var x=r.left+r.width/2,y=r.top+r.height/2;var o={bubbles:true,cancelable:true,clientX:x,clientY:y,view:window};"
            L"try{best.dispatchEvent(new MouseEvent('mousedown',o));best.dispatchEvent(new MouseEvent('mouseup',o));"
            L"best.dispatchEvent(new MouseEvent('click',o));}catch(e){try{best.click();}catch(x){}}"
            L"chrome.webview.postMessage('agent:act:click|'+(best.innerText||'').trim().slice(0,30));}"
            L"else{chrome.webview.postMessage('agent:act:click|NOTFOUND');}})();";
        AgentScript(js);
    });
}

bool BrowserAgentTypeText(const wchar_t* label, const wchar_t* text) {
    if (!g_sh.wv) return false;
    if (!AgentPerm(AGP_TYPE)) { PageToast(L"Agent 的「填表」权限没开"); Blog("agent type denied"); return false; }
    std::wstring lb = label ? label : L"", tv = text ? text : L"";
    return AgentGuard(AA_TYPE, L"在「" + lb + L"」里填 " + tv, [lb, tv]() {
        std::wstring js = L"(function(){var L=" + JsQuote(lb) + L",V=" + JsQuote(tv) + L";"
            L"var ins=document.querySelectorAll('input,textarea,select');var hit=null;"
            L"for(var i=0;i<ins.length;i++){var e=ins[i];if(e.type==='password')continue;"
            L"var tag=((e.placeholder||'')+' '+(e.name||'')+' '+(e.id||'')+' '+(e.getAttribute('aria-label')||'')).toLowerCase();"
            L"if(L&&tag.indexOf(L.toLowerCase())<0)continue;hit=e;break;}"
            L"if(hit){hit.focus();hit.value=V;hit.dispatchEvent(new Event('input',{bubbles:true}));"
            L"hit.dispatchEvent(new Event('change',{bubbles:true}));"
            L"chrome.webview.postMessage('agent:act:type|ok');}else{chrome.webview.postMessage('agent:act:type|NOTFOUND');}})();";
        AgentScript(js);
    });
}

bool BrowserAgentOpenUrl(const wchar_t* url) {
    if (!AgentPerm(AGP_OPEN)) { PageToast(L"Agent 的「打开新地址」权限没开"); Blog("agent open denied"); return false; }
    if (!url || !*url) return false;
    std::wstring u = url;
    return AgentGuard(AA_NAV, L"访问 " + u, [u]() { NavToUrl(u); });
}

bool BrowserAgentReadPage() {
    if (!g_sh.wv) return false;
    if (!AgentPerm(AGP_READ)) { PageToast(L"Agent 的「读页面」权限没开"); Blog("agent read denied"); return false; }
    std::wstring cur = g_sh.url;
    return AgentGuard(AA_READ, std::wstring(L"读取当前页内容（") + (cur.empty() ? L"内置页" : cur) + L"）", []() {
        AgentScript(L"(function(){var t='';(function(){try{t=(document.body&&document.body.innerText)||'';}catch(e){}})();"
                    L"chrome.webview.postMessage('agent:page:'+t.slice(0,20000));})();");
    });
}

std::wstring BrowserAgentPageText() { return g_agentPageText; }

// ============================================================================
//  build26.6：Agent 真实执行入口
//  ---------------------------------------------------------------------------
//  三个动作：跑命令（AA_SHELL）、写文件（AA_FS_WRITE）、读文件（AA_FS_READ）。
//  全部先过 AgentCmdIsSys / AgentPathIsSys 的系统级判定：命中即 AA_SYS，
//  AgentDecide 在任何档位都直接返回 0 —— 不弹框、不提权、不模拟 UAC。
//  真正执行时捕获命令输出（管道 + 30 秒超时强杀），结果经外壳回调回显。
// ============================================================================

typedef void (*BrAgentExecFn)(const wchar_t* result, void* ctx);
static BrAgentExecFn g_agentExecFn = nullptr;
static void*          g_agentExecCtx = nullptr;

void BrowserSetAgentExecHook(BrAgentExecFn fn, void* ctx) {
    g_agentExecFn = fn;
    g_agentExecCtx = ctx;
}

// 执行结果统一出口：有外壳回调就交给外壳（显示到 AI 对话），否则只弹提示
static void AgentExecReport(const std::wstring& r) {
    Blog("agent exec: %s", W2A(r.substr(0, 300)).c_str());
    if (g_agentExecFn) { g_agentExecFn(r.c_str(), g_agentExecCtx); return; }
    PageToast(r.size() > 260 ? r.substr(0, 260) + L"…" : r);
}

// ---- 系统级命令识别：命中即 AA_SYS，任何档位直接拒（不改系统、不提权）----
static bool AgentCmdIsSys(const std::wstring& cmd) {
    std::wstring s;
    s.reserve(cmd.size());
    for (size_t i = 0; i < cmd.size(); ++i) s += (wchar_t)towlower(cmd[i]);
    static const wchar_t* keys[] = {
        L"reg add", L"reg delete", L"reg import", L"reg restore",   // 注册表写入
        L"sc create", L"sc delete", L"sc config", L"sc stop",       // 服务
        L"schtasks",                                                 // 计划任务
        L"net user", L"net localgroup", L"net accounts",             // 账户 / 共享
        L"shutdown", L"bcdedit", L"diskpart", L"format ", L"cipher /w",
        L"takeown", L"icacls", L"cacls", L"attrib +s",
        L"runas",                                                    // 任何提权请求
        L" -verb runas", L"start-process -verb",
        L"c:\\windows", L"%systemroot%", L"%windir%", L"hkml", L"hklm\\", L"\\system32\\",
        L"vssadmin", L"wbadmin", L"fsutil", L"mountvol",
    };
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i)
        if (s.find(keys[i]) != std::wstring::npos) return true;
    return false;
}

// ---- 系统目录写保护：这三个地方写文件一律当改系统处理 ----
static bool AgentPathIsSys(const std::wstring& path) {
    std::wstring s;
    s.reserve(path.size());
    for (size_t i = 0; i < path.size(); ++i) s += (wchar_t)towlower(path[i]);
    static const wchar_t* keys[] = {
        L"\\windows\\", L"\\program files", L"\\programdata\\microsoft",
        L"\\system32", L"\\syswow64", L"\\driverstore", L"\\windows"
    };
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i)
        if (s.find(keys[i]) != std::wstring::npos) return true;
    return false;
}

// 把宽字符绝对值化（相对路径按当前目录展开）
static std::wstring AgentAbsPath(const std::wstring& p) {
    if (p.empty()) return p;
    wchar_t buf[MAX_PATH * 2] = { 0 };
    DWORD n = GetFullPathNameW(p.c_str(), MAX_PATH * 2, buf, nullptr);
    if (n > 0 && n < MAX_PATH * 2) return std::wstring(buf);
    return p;
}

static std::wstring AgentBytesToW(const std::string& b, UINT cp) {
    if (b.empty()) return std::wstring();
    int n = MultiByteToWideChar(cp, 0, b.c_str(), (int)b.size(), nullptr, 0);
    if (n <= 0) return std::wstring();
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(cp, 0, b.c_str(), (int)b.size(), &w[0], n);
    return w;
}

// ---- 跑命令：cmd /c + CREATE_NO_WINDOW，管道捕获输出，30 秒超时强杀 ----
static bool AgentShellRaw(const std::wstring& cmd, std::wstring& out, DWORD timeoutMs = 30000) {
    SECURITY_ATTRIBUTES sa;
    sa.nLength = sizeof(sa); sa.lpSecurityDescriptor = nullptr; sa.bInheritHandle = TRUE;
    HANDLE rp = nullptr, wp = nullptr;
    if (!CreatePipe(&rp, &wp, &sa, 0)) { out = L"（创建管道失败）"; return false; }
    SetHandleInformation(rp, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = wp; si.hStdError = wp; si.hStdInput = nullptr;

    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));
    std::wstring line = L"cmd.exe /c " + cmd;
    BOOL ok = CreateProcessW(nullptr, (LPWSTR)line.data(), nullptr, nullptr, TRUE,
                             CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(wp);
    if (!ok) {
        CloseHandle(rp);
        out = L"（启动命令失败，错误码 " + std::to_wstring(GetLastError()) + L"）";
        return false;
    }

    std::string buf;
    const size_t kMaxBytes = 256 * 1024;      // 输出上限，防模型刷屏 / 内存爆
    DWORD t0 = GetTickCount();
    bool timedOut = false;
    char tmp[4096];
    while (true) {
        DWORD avail = 0;
        if (PeekNamedPipe(rp, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
            DWORD want = avail > 4096 ? 4096 : avail;
            DWORD got = 0;
            if (ReadFile(rp, tmp, want, &got, nullptr) && got) {
                if (buf.size() < kMaxBytes) buf.append(tmp, got);
            }
            continue;
        }
        if (WaitForSingleObject(pi.hProcess, 40) == WAIT_OBJECT_0) {
            DWORD got = 0;
            while (ReadFile(rp, tmp, 4096, &got, nullptr) && got) {
                if (buf.size() < kMaxBytes) buf.append(tmp, got); else break;
            }
            break;
        }
        if (GetTickCount() - t0 > timeoutMs) {
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 200);
            timedOut = true;
            break;
        }
    }
    CloseHandle(rp);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    out = AgentBytesToW(buf, 936);                       // cmd 输出默认 GBK
    if (out.empty() && !buf.empty()) out = AgentBytesToW(buf, CP_UTF8);
    if (buf.size() >= kMaxBytes) out += L"\n…（输出过长已截断）";
    if (timedOut) out += L"\n（超过 30 秒未结束，大橘已强制结束）";
    if (out.empty()) out = L"（命令没有任何输出）";
    return true;
}

bool BrowserAgentRunCmd(const wchar_t* cmd) {
    if (!cmd || !*cmd) return false;
    std::wstring c = cmd;
    int act = AgentCmdIsSys(c) ? AA_SYS : AA_SHELL;
    std::wstring detail = c.size() > 120 ? c.substr(0, 120) + L"…" : c;
    return AgentGuard(act, detail, [c, detail]() {
        std::wstring out;
        bool ok = AgentShellRaw(c, out);
        std::wstring r = L"[大橘执行命令] " + detail + L"\n" + out;
        if (!ok) r = L"[大橘执行命令失败] " + detail + L"\n" + out;
        AgentExecReport(r);
    });
}

bool BrowserAgentWriteFile(const wchar_t* path, const wchar_t* content) {
    if (!path || !*path) return false;
    std::wstring p = AgentAbsPath(path);
    std::wstring c = content ? content : L"";
    int act = AgentPathIsSys(p) ? AA_SYS : AA_FS_WRITE;
    return AgentGuard(act, p, [p, c]() {
        // 已存在就先留一份带时间戳的备份，改坏了还能回退
        std::wstring bak;
        if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) {
            SYSTEMTIME st; GetLocalTime(&st);
            wchar_t suf[64];
            swprintf(suf, 64, L".bak_%04d%02d%02d_%02d%02d%02d",
                     (int)st.wYear, (int)st.wMonth, (int)st.wDay,
                     (int)st.wHour, (int)st.wMinute, (int)st.wSecond);
            bak = p + suf;
            if (!CopyFileW(p.c_str(), bak.c_str(), FALSE)) bak.clear();
        }
        std::string u8 = W2A(c);                        // 统一 UTF-8，不带 BOM
        HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            AgentExecReport(L"[大橘写文件失败] " + p + L"\n打不开文件，错误码 " +
                            std::to_wstring(GetLastError()));
            return;
        }
        DWORD wrote = 0;
        BOOL bok = WriteFile(h, u8.data(), (DWORD)u8.size(), &wrote, nullptr);
        CloseHandle(h);
        std::wstring r = bok
            ? (L"[大橘写文件] " + p + L"\n已写入 " + std::to_wstring((unsigned long long)wrote) + L" 字节" +
               (bak.empty() ? std::wstring() : (L"，原文件已备份为 " + bak + L"。")))
            : (L"[大橘写文件失败] " + p + L"\n写入失败，错误码 " + std::to_wstring(GetLastError()));
        AgentExecReport(r);
    });
}

bool BrowserAgentReadFile(const wchar_t* path) {
    if (!path || !*path) return false;
    std::wstring p = AgentAbsPath(path);
    return AgentGuard(AA_FS_READ, p, [p]() {
        HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            AgentExecReport(L"[大橘读文件失败] " + p + L"\n打不开文件，错误码 " +
                            std::to_wstring(GetLastError()));
            return;
        }
        std::string buf;
        const size_t kMaxBytes = 1024 * 1024;
        char tmp[4096]; DWORD got = 0;
        while (ReadFile(h, tmp, 4096, &got, nullptr) && got) {
            if (buf.size() < kMaxBytes) buf.append(tmp, got); else break;
        }
        CloseHandle(h);
        std::wstring w = AgentBytesToW(buf, CP_UTF8);
        if (w.empty() && !buf.empty()) w = AgentBytesToW(buf, 936);   // 老 GBK 文本兜底
        if (w.empty()) w = L"（空文件或无法按文本解读）";
        AgentExecReport(L"[大橘读文件] " + p + L"\n" + w);
    });
}


