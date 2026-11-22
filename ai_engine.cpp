// ============================================================
// 大橘 AI 接口抽象层实现（build17）
// 云端：OpenAI 兼容 /chat/completions（DeepSeek 等）
// 本地：本地推理服务 /v1/chat/completions（Ollama / llama.cpp server）
// 统一走 WinINet 直连 + POST JSON，后台线程调用。
// ============================================================

#include "ai_engine.h"
#include <windows.h>
#include <wincrypt.h>
#include <wininet.h>
#include <cwctype>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

// ---------- 注册表配置（HKCU\Software\DajuPet\AI） ----------
static const wchar_t* AI_REG_KEY = L"Software\\DajuPet\\AI";

static std::wstring RegReadStr(const wchar_t* name, const std::wstring& def) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, AI_REG_KEY, 0, KEY_READ, &k) == ERROR_SUCCESS) {
        wchar_t buf[1024] = {0}; DWORD sz = sizeof(buf), type = 0;
        LONG r = RegQueryValueExW(k, name, NULL, &type, (BYTE*)buf, &sz);
        RegCloseKey(k);
        if (r == ERROR_SUCCESS && type == REG_SZ) return buf;
    }
    return def;
}

static void RegWriteStr(const wchar_t* name, const std::wstring& v) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, AI_REG_KEY, 0, NULL, REG_OPTION_NON_VOLATILE,
                        KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)v.c_str(),
                       (DWORD)((v.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(k);
    }
}

// ---------- API Key 存储：DPAPI 加密 ----------
// 旧版把 Key 明文写在 HKCU\Software\DajuPet\AI\ApiKey（REG_SZ），任何能读 HKCU 的进程都能拿走。
// 现在写 REG_BINARY + CryptProtectData（绑定当前用户与本机）；读到旧的 REG_SZ 明文会自动
// 重写成密文，用户不需要重新填 Key。
static bool DpapiProtect(const std::wstring& plain, std::vector<BYTE>& out) {
    out.clear();
    if (plain.empty()) return true;
    DATA_BLOB in = { (DWORD)(plain.size() * sizeof(wchar_t)), (BYTE*)plain.data() };
    DATA_BLOB enc = { 0, nullptr };
    if (!CryptProtectData(&in, L"DajuPet AI Key", nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &enc)) return false;
    out.assign(enc.pbData, enc.pbData + enc.cbData);
    LocalFree(enc.pbData);
    return true;
}

static std::wstring DpapiUnprotect(const BYTE* p, DWORD n) {
    if (!p || n == 0) return L"";
    DATA_BLOB in = { n, (BYTE*)p };
    DATA_BLOB dec = { 0, nullptr };
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr,
                            CRYPTPROTECT_UI_FORBIDDEN, &dec)) return L"";
    std::wstring s((wchar_t*)dec.pbData, dec.cbData / sizeof(wchar_t));
    LocalFree(dec.pbData);
    return s;
}

static void RegWriteApiKey(const std::wstring& v) {
    std::vector<BYTE> blob;
    if (!DpapiProtect(v, blob)) { RegWriteStr(L"ApiKey", v); return; }   // 加密失败别把 Key 弄丢
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, AI_REG_KEY, 0, NULL, REG_OPTION_NON_VOLATILE,
                        KEY_SET_VALUE, NULL, &k, NULL) != ERROR_SUCCESS) return;
    if (blob.empty()) RegDeleteValueW(k, L"ApiKey");
    else RegSetValueExW(k, L"ApiKey", 0, REG_BINARY, blob.data(), (DWORD)blob.size());
    RegCloseKey(k);
}

static std::wstring RegReadApiKey() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, AI_REG_KEY, 0, KEY_READ, &k) != ERROR_SUCCESS) return L"";
    BYTE buf[4096]; DWORD sz = sizeof(buf); DWORD type = 0;
    LONG r = RegQueryValueExW(k, L"ApiKey", NULL, &type, buf, &sz);
    RegCloseKey(k);
    if (r != ERROR_SUCCESS) return L"";
    if (type == REG_BINARY) return DpapiUnprotect(buf, sz);
    if (type == REG_SZ) {
        std::wstring legacy((const wchar_t*)buf);        // 旧明文
        if (!legacy.empty()) RegWriteApiKey(legacy);     // 一次性迁移成密文
        return legacy;
    }
    return L"";
}

// 明文 http 只允许本机 / 内网：这些地址本来就在同一台机器或同一网段。
// 把 Key 发往公网 http:// 等于在链路上广播，同网段抓包就能拿走。
static bool IsLoopbackOrLan(const std::wstring& host) {
    std::wstring h;
    h.reserve(host.size());
    for (wchar_t c : host) h.push_back((wchar_t)towlower(c));
    if (h == L"localhost" || h == L"127.0.0.1" || h == L"0.0.0.0" ||
        h == L"::1" || h == L"[::1]") return true;
    unsigned a = 0, b = 0, c2 = 0, d = 0;
    if (swscanf(h.c_str(), L"%u.%u.%u.%u", &a, &b, &c2, &d) == 4) {
        if (a == 10) return true;
        if (a == 192 && b == 168) return true;
        if (a == 172 && b >= 16 && b <= 31) return true;
        if (a == 169 && b == 254) return true;
    }
    return false;
}

AiConfig AiLoadConfig() {
    AiConfig c;
    c.engine   = _wtoi(RegReadStr(L"Engine", L"0").c_str());
    c.baseUrl  = RegReadStr(L"BaseUrl", L"https://api.deepseek.com");
    c.apiKey   = RegReadApiKey();
    c.model    = RegReadStr(L"Model",   L"deepseek-chat");
    return c;
}

void AiSaveConfig(const AiConfig& cfg) {
    wchar_t e[8]; swprintf(e, 8, L"%d", cfg.engine);
    RegWriteStr(L"Engine",  e);
    RegWriteStr(L"BaseUrl", cfg.baseUrl);
    RegWriteApiKey(cfg.apiKey);
    RegWriteStr(L"Model",   cfg.model);
}

// ---------- JSON 工具 ----------
static std::wstring JsonEscape(const std::wstring& s) {
    std::wstring o;
    o.reserve(s.size() + 16);
    for (wchar_t c : s) {
        switch (c) {
            case L'"':  o += L"\\\""; break;
            case L'\\': o += L"\\\\"; break;
            case L'\n': o += L"\\n";  break;
            case L'\r': o += L"\\r";  break;
            case L'\t': o += L"\\t";  break;
            default:
                if (c < 0x20) { wchar_t b[8]; swprintf(b, 8, L"\\u%04x", c); o += b; }
                else o += c;
        }
    }
    return o;
}

// 提取 JSON 中 "key":"value" 的 value（键需在搜索起点之前出现；处理 \" \\ \n 转义）
static std::wstring JsonFindStr(const std::wstring& json, const char* key, size_t from) {
    std::wstring k;
    for (const char* p = key; *p; ++p) k += (wchar_t)(unsigned char)*p;
    size_t pos = json.find(L"\"" + k + L"\"", from);
    if (pos == std::wstring::npos) return L"";
    pos += k.size() + 2;
    while (pos < json.size() && (json[pos] == L' ' || json[pos] == L':')) ++pos;
    if (pos >= json.size() || json[pos] != L'"') return L"";
    ++pos;
    std::wstring v;
    while (pos < json.size()) {
        wchar_t c = json[pos++];
        if (c == L'"') break;
        if (c == L'\\' && pos < json.size()) {
            wchar_t n = json[pos++];
            if (n == L'n') v += L'\n';
            else if (n == L't') v += L'\t';
            else if (n == L'r') v += L'\r';
            else if (n == L'u') {   // 简单 \uXXXX（仅 BMP）
                if (pos + 4 <= json.size()) {
                    unsigned cp = 0;
                    for (int i = 0; i < 4; ++i) {
                        wchar_t h = json[pos + i];
                        cp <<= 4;
                        if (h >= L'0' && h <= L'9') cp |= (unsigned)(h - L'0');
                        else if (h >= L'a' && h <= L'f') cp |= (unsigned)(h - L'a' + 10);
                        else if (h >= L'A' && h <= L'F') cp |= (unsigned)(h - L'A' + 10);
                    }
                    pos += 4;
                    v += (wchar_t)cp;
                }
            } else v += n;
        } else v += c;
    }
    return v;
}

// ---------- URL 解析（scheme://host[:port]/path） ----------
struct AiUrl {
    bool secure = false;
    std::wstring host;
    int port = 80;
    std::wstring path;
};

static bool AiParseUrl(const std::wstring& url, AiUrl& u) {
    size_t p = url.find(L"://");
    if (p == std::wstring::npos) return false;
    std::wstring scheme = url.substr(0, p);
    u.secure = (scheme == L"https");
    size_t rest = p + 3;
    size_t slash = url.find(L'/', rest);
    std::wstring auth = (slash == std::wstring::npos) ? url.substr(rest) : url.substr(rest, slash - rest);
    if (auth.empty()) return false;
    size_t colon = auth.rfind(L':');
    if (colon != std::wstring::npos) {
        u.host = auth.substr(0, colon);
        u.port = _wtoi(auth.substr(colon + 1).c_str());
    } else {
        u.host = auth;
        u.port = u.secure ? 443 : 80;
    }
    if (u.host.empty()) return false;
    u.path = (slash == std::wstring::npos) ? L"/" : url.substr(slash);
    return true;
}

// ---------- HTTP GET 工具（本地探测用，短超时） ----------
static bool AiHttpGet(const std::wstring& url, std::string& outBody, std::wstring& err, DWORD timeoutMs) {
    AiUrl u;
    if (!AiParseUrl(url, u)) { err = L"地址格式错误"; return false; }
    HINTERNET hNet = InternetOpenW(L"大橘桌宠/1.0 (AI)", INTERNET_OPEN_TYPE_DIRECT, NULL, NULL, 0);
    if (!hNet) { err = L"网络初始化失败"; return false; }
    InternetSetOptionW(hNet, INTERNET_OPTION_CONNECT_TIMEOUT, &timeoutMs, sizeof(timeoutMs));
    InternetSetOptionW(hNet, INTERNET_OPTION_RECEIVE_TIMEOUT, &timeoutMs, sizeof(timeoutMs));
    InternetSetOptionW(hNet, INTERNET_OPTION_SEND_TIMEOUT, &timeoutMs, sizeof(timeoutMs));
    HINTERNET hConn = InternetConnectW(hNet, u.host.c_str(), (INTERNET_PORT)u.port,
                                       NULL, NULL, INTERNET_SERVICE_HTTP, 0, 0);
    if (!hConn) { InternetCloseHandle(hNet); return false; }
    DWORD flags = INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_KEEP_CONNECTION;
    if (u.secure) flags |= INTERNET_FLAG_SECURE;
    HINTERNET hReq = HttpOpenRequestW(hConn, L"GET", u.path.c_str(), NULL, NULL, NULL, flags, 0);
    if (!hReq) { InternetCloseHandle(hConn); InternetCloseHandle(hNet); return false; }
    BOOL ok = HttpSendRequestW(hReq, NULL, 0, NULL, 0);
    DWORD status = 0, slen = sizeof(status);
    if (!ok) { InternetCloseHandle(hReq); InternetCloseHandle(hConn); InternetCloseHandle(hNet); return false; }
    if (!HttpQueryInfoW(hReq, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &status, &slen, NULL)) status = 0;
    outBody.clear();
    char rb[2048]; DWORD rd = 0;
    while (InternetReadFile(hReq, rb, sizeof(rb), &rd) && rd > 0) {
        outBody.append(rb, rd);
        if (outBody.size() > 2 * 1024 * 1024) break;
    }
    InternetCloseHandle(hReq); InternetCloseHandle(hConn); InternetCloseHandle(hNet);
    return ok && status < 400 && !outBody.empty();
}

// ---------- 本地 AI 自动探测 ----------
bool AiDetectLocal(std::wstring& outAddr, std::wstring& outModel, std::wstring& err) {
    err.clear();
    std::string body; std::wstring e;

    // 1) Ollama：GET /api/tags → {"models":[{"name":"qwen2.5:3b",...}]}
    if (AiHttpGet(L"http://127.0.0.1:11434/api/tags", body, e, 4000)) {
        int wn = MultiByteToWideChar(CP_UTF8, 0, body.c_str(), (int)body.size(), NULL, 0);
        std::wstring wb;
        if (wn > 0) { wb.resize(wn); MultiByteToWideChar(CP_UTF8, 0, body.c_str(), (int)body.size(), &wb[0], wn); }
        std::wstring name = JsonFindStr(wb, "name", 0);
        if (!name.empty()) { outAddr = L"http://127.0.0.1:11434"; outModel = name; return true; }
    }
    // 2) llama.cpp server：GET /v1/models → {"data":[{"id":"...",...}]}
    if (AiHttpGet(L"http://127.0.0.1:8080/v1/models", body, e, 4000)) {
        int wn = MultiByteToWideChar(CP_UTF8, 0, body.c_str(), (int)body.size(), NULL, 0);
        std::wstring wb;
        if (wn > 0) { wb.resize(wn); MultiByteToWideChar(CP_UTF8, 0, body.c_str(), (int)body.size(), &wb[0], wn); }
        std::wstring id = JsonFindStr(wb, "id", 0);
        if (!id.empty()) { outAddr = L"http://127.0.0.1:8080"; outModel = id; return true; }
    }
    err = L"未检测到本地 AI 服务（已探测 Ollama 11434 与 llama.cpp 8080）";
    return false;
}

// ---------- 带 Bearer 鉴权的 GET（查云端账户余额） ----------
static bool AiHttpGetAuth(const std::wstring& url, const std::wstring& token,
                          std::string& outBody, DWORD timeoutMs) {
    AiUrl u;
    if (!AiParseUrl(url, u)) return false;
    if (!u.secure && !IsLoopbackOrLan(u.host)) return false;   // 公网明文不送 Bearer
    HINTERNET hNet = InternetOpenW(L"大橘桌宠/1.0 (AI)", INTERNET_OPEN_TYPE_DIRECT, NULL, NULL, 0);
    if (!hNet) return false;
    InternetSetOptionW(hNet, INTERNET_OPTION_CONNECT_TIMEOUT, &timeoutMs, sizeof(timeoutMs));
    InternetSetOptionW(hNet, INTERNET_OPTION_RECEIVE_TIMEOUT, &timeoutMs, sizeof(timeoutMs));
    InternetSetOptionW(hNet, INTERNET_OPTION_SEND_TIMEOUT, &timeoutMs, sizeof(timeoutMs));
    HINTERNET hConn = InternetConnectW(hNet, u.host.c_str(), (INTERNET_PORT)u.port,
                                       NULL, NULL, INTERNET_SERVICE_HTTP, 0, 0);
    if (!hConn) { InternetCloseHandle(hNet); return false; }
    DWORD flags = INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_KEEP_CONNECTION;
    if (u.secure) flags |= INTERNET_FLAG_SECURE;
    HINTERNET hReq = HttpOpenRequestW(hConn, L"GET", u.path.c_str(), NULL, NULL, NULL, flags, 0);
    if (!hReq) { InternetCloseHandle(hConn); InternetCloseHandle(hNet); return false; }
    std::wstring hdr = L"Authorization: Bearer " + token + L"\r\nAccept: application/json";
    BOOL ok = HttpSendRequestW(hReq, hdr.c_str(), (DWORD)hdr.size(), NULL, 0);
    bool gotOk = false;
    if (ok) {
        DWORD status = 0, slen = sizeof(status);
        if (!HttpQueryInfoW(hReq, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &status, &slen, NULL)) status = 0;
        outBody.clear();
        char rb[2048]; DWORD rd = 0;
        while (InternetReadFile(hReq, rb, sizeof(rb), &rd) && rd > 0) {
            outBody.append(rb, rd);
            if (outBody.size() > 256 * 1024) break;
        }
        gotOk = (status == 200 && !outBody.empty());
    }
    InternetCloseHandle(hReq); InternetCloseHandle(hConn); InternetCloseHandle(hNet);
    return gotOk;
}

// build26.7：进云端面板先查一次账户状态。用户一直以为「云端压根用不成」是程序坏了，
// 实际多半是余额为 0，DeepSeek 直接回 402。提前说清楚，比让他发消息失败后再猜有用。
bool AiCloudBalance(const AiConfig& cfg, bool& outAvailable, std::wstring& outText) {
    outAvailable = true;
    outText.clear();
    if (cfg.apiKey.empty()) return false;
    std::wstring base = cfg.baseUrl;
    while (!base.empty() && base.back() == L'/') base.pop_back();
    if (base.empty()) return false;
    if (base.size() > 3 && base.substr(base.size() - 3) == L"/v1") base = base.substr(0, base.size() - 3);
    std::string body;
    if (!AiHttpGetAuth(base + L"/user/balance", cfg.apiKey, body, 6000)) return false;
    int wn = MultiByteToWideChar(CP_UTF8, 0, body.c_str(), (int)body.size(), NULL, 0);
    if (wn <= 0) return false;
    std::wstring wb;
    wb.resize(wn);
    MultiByteToWideChar(CP_UTF8, 0, body.c_str(), (int)body.size(), &wb[0], wn);
    size_t pa = wb.find(L"\"is_available\"");
    if (pa == std::wstring::npos) return false;      // 不是 DeepSeek 这类接口 → 不提示
    size_t pt = wb.find(L"true", pa);
    size_t pf = wb.find(L"false", pa);
    bool avail = (pt != std::wstring::npos && (pf == std::wstring::npos || pt < pf));
    std::wstring bal = JsonFindStr(wb, "total_balance", pa);
    outAvailable = avail;
    if (avail)
        outText = bal.empty() ? L"账户可用" : (L"账户可用，余额 " + bal + L" CNY");
    else
        outText = bal.empty() ? L"账户余额不足 · 充值：platform.deepseek.com"
                              : (L"账户余额不足（" + bal + L" CNY）· 充值：platform.deepseek.com");
    return true;
}

// ---------- 统一对话实现 ----------
std::wstring AiChat(const AiConfig& cfg,
                    const std::wstring& systemPrompt,
                    const std::wstring& userMsg,
                    std::wstring& err) {
    err.clear();

    std::wstring base = cfg.baseUrl;
    while (!base.empty() && base.back() == L'/') base.pop_back();
    if (base.empty()) { err = L"未配置接口地址(BaseUrl)"; return L""; }

    // 云端：POST {base}/chat/completions ；本地：POST {base}/v1/chat/completions
    std::wstring path = (cfg.engine == 1) ? (base + L"/v1/chat/completions")
                                          : (base + L"/chat/completions");

    AiUrl u;
    if (!AiParseUrl(path, u)) { err = L"接口地址格式错误：" + base; return L""; }
    // 公网明文 http：Key 会以明文过链路，直接不发。本机 / 内网（Ollama、局域网服务）照旧允许。
    if (!u.secure && !IsLoopbackOrLan(u.host)) {
        err = L"接口地址是明文 HTTP（" + base + L"），API Key 会以明文走链路。请改成 https:// 开头，"
              L"或改用本机 127.0.0.1 / 局域网服务。";
        return L"";
    }

    std::wstring model = cfg.model;
    if (model.empty()) model = (cfg.engine == 1) ? L"qwen2.5:3b" : L"deepseek-chat";

    // 请求体
    std::wstring body;
    body += L"{\"model\":\"" + JsonEscape(model) + L"\",\"messages\":[";
    if (!systemPrompt.empty())
        body += L"{\"role\":\"system\",\"content\":\"" + JsonEscape(systemPrompt) + L"\"},";
    body += L"{\"role\":\"user\",\"content\":\"" + JsonEscape(userMsg) + L"\"}";
    body += L"],\"stream\":false}";

    // UTF-16 → UTF-8 请求体
    int need = WideCharToMultiByte(CP_UTF8, 0, body.c_str(), -1, NULL, 0, NULL, NULL);
    std::vector<char> buf(need > 0 ? need : 1);
    if (need > 0)
        WideCharToMultiByte(CP_UTF8, 0, body.c_str(), -1, buf.data(), need, NULL, NULL);

    HINTERNET hNet = InternetOpenW(L"大橘桌宠/1.0 (AI)", INTERNET_OPEN_TYPE_DIRECT, NULL, NULL, 0);
    if (!hNet) { err = L"网络初始化失败"; return L""; }

    // 超时：连接/发送短超时，接收 300 秒（本地推理模型如 deepseek-r1 思维链生成很慢）
    DWORD toConn = 10000;
    DWORD toSend = 15000;
    DWORD toRecv = 300000;
    InternetSetOptionW(hNet, INTERNET_OPTION_CONNECT_TIMEOUT, &toConn, sizeof(toConn));
    InternetSetOptionW(hNet, INTERNET_OPTION_SEND_TIMEOUT, &toSend, sizeof(toSend));
    InternetSetOptionW(hNet, INTERNET_OPTION_RECEIVE_TIMEOUT, &toRecv, sizeof(toRecv));

    HINTERNET hConn = InternetConnectW(hNet, u.host.c_str(), (INTERNET_PORT)u.port,
                                       NULL, NULL, INTERNET_SERVICE_HTTP, 0, 0);
    if (!hConn) { InternetCloseHandle(hNet); err = L"无法连接服务器：" + u.host; return L""; }

    DWORD flags = INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_KEEP_CONNECTION;
    if (u.secure) flags |= INTERNET_FLAG_SECURE;

    HINTERNET hReq = HttpOpenRequestW(hConn, L"POST", u.path.c_str(), NULL, NULL, NULL, flags, 0);
    if (!hReq) {
        InternetCloseHandle(hConn); InternetCloseHandle(hNet);
        err = L"创建请求失败"; return L"";
    }

    std::wstring headers = L"Content-Type: application/json";
    if (cfg.engine == 0 && !cfg.apiKey.empty()) headers += L"\r\nAuthorization: Bearer " + cfg.apiKey;

    BOOL ok = HttpSendRequestW(hReq, headers.c_str(), (DWORD)headers.size(),
                               buf.data(), (DWORD)(need > 0 ? need - 1 : 0));
    if (!ok) {
        DWORD ec = GetLastError();
        InternetCloseHandle(hReq); InternetCloseHandle(hConn); InternetCloseHandle(hNet);
        wchar_t eb[32]; swprintf(eb, 32, L"(%lu)", ec);
        err = L"请求失败 " + std::wstring(eb) + L"（检查地址/网络/Key）";
        return L"";
    }

    // HTTP 状态
    DWORD status = 0, slen = sizeof(status);
    if (!HttpQueryInfoW(hReq, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &status, &slen, NULL))
        status = 0;

    std::string raw;
    char rb[4096];
    DWORD rd = 0;
    while (InternetReadFile(hReq, rb, sizeof(rb), &rd) && rd > 0) {
        raw.append(rb, rd);
        if (raw.size() > 4 * 1024 * 1024) break;   // 防超长
    }

    InternetCloseHandle(hReq); InternetCloseHandle(hConn); InternetCloseHandle(hNet);

    // UTF-8 → UTF-16（提前转换：出错分支也要能把服务端原话一起显示）
    int wn = MultiByteToWideChar(CP_UTF8, 0, raw.c_str(), (int)raw.size(), NULL, 0);
    std::wstring wraw;
    if (wn > 0) {
        wraw.resize(wn);
        MultiByteToWideChar(CP_UTF8, 0, raw.c_str(), (int)raw.size(), &wraw[0], wn);
    }

    if (status >= 400) {
        wchar_t sb[16]; swprintf(sb, 16, L"%lu", status);
        std::wstring head = L"服务器返回错误 HTTP " + std::wstring(sb);
        // build26.7：按状态码说人话，别再让用户靠「Key 无效/欠费/模型名错误」自己猜
        std::wstring hint;
        switch (status) {
        case 400: hint = L"：请求被拒，多半是模型名或参数不对。"; break;
        case 401: hint = L"：API Key 无效或已被撤销 —— 去「换接口」重新粘一个。"; break;
        case 402: hint = L"：账户余额不足 —— 去 platform.deepseek.com 充值，充完直接重发。"; break;
        case 403: hint = L"：这个 Key 没有该模型的权限，或所在地区受限。"; break;
        case 404: hint = L"：接口地址或模型名不对 —— 核对地址要不要带 /v1、模型名是否存在。"; break;
        case 429: hint = L"：请求太频繁或当日额度用尽，过一会儿再发。"; break;
        case 500: case 502: case 503: hint = L"：服务端临时故障，稍等重试。"; break;
        default: hint = L"（Key 无效 / 欠费 / 模型名错误）。"; break;
        }
        std::wstring sv = JsonFindStr(wraw, "message", 0);
        if (!sv.empty()) {
            if (sv.size() > 120) sv = sv.substr(0, 120) + L"…";
            hint += L"\n服务端原话：" + sv;
        }
        err = head + hint;
        return L"";
    }
    if (raw.empty()) { err = L"服务器返回空内容"; return L""; }

    // 解析 choices[0].message.content
    size_t p = wraw.find(L"\"content\"");
    if (p == std::wstring::npos) {
        err = L"响应格式异常（未找到 content），请检查模型名/服务类型";
        return L"";
    }
    std::wstring reply = JsonFindStr(wraw, "content", p);
    // 去掉首尾空白
    while (!reply.empty() && (reply.front() == L' ' || reply.front() == L'\r' || reply.front() == L'\n')) reply.erase(reply.begin());
    while (!reply.empty() && (reply.back() == L' ' || reply.back() == L'\r' || reply.back() == L'\n')) reply.pop_back();
    if (reply.empty()) { err = L"模型回复为空"; return L""; }
    return reply;
}
