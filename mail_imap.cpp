// mail_imap.cpp —— 大橘自带的 IMAP 客户端（Win32 SChannel TLS + 手写 IMAP）
// build29.9+ 第八轮：网易（163/126）在 SELECT 前强制要求 IMAP ID 命令，
// 而 curl 无法发送 ID（CURLE_LOGIN_DENIED / 退出码 67）。这里自己握手、自己发 ID，
// 因此 163 / 126 / QQ / Gmail / Outlook 等标准 IMAP 服务器都能直接收信。
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#define SECURITY_WIN32
#include <security.h>
#include <schannel.h>

#include <string>
#include <vector>
#include <algorithm>
#include <cstring>
#include <cstdlib>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "secur32.lib")

static std::string W2U(const std::wstring& w) {
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL);
    if (n <= 0) return std::string();
    std::string s((size_t)n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, NULL, NULL);
    return s;
}
static std::wstring U2W(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0);
    if (n <= 0) return std::wstring();
    std::wstring w((size_t)n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

// ---------- 一个 TLS 连接（SChannel） ----------
struct Tls {
    SOCKET s = INVALID_SOCKET;
    CredHandle cred = {};
    CtxtHandle ctx = {};
    bool haveCred = false, haveCtx = false;
    SecPkgContext_StreamSizes sizes = {};
    std::string plain;        // 已解密、还没被消费的字节
    std::wstring err;
    bool preGreeted = false;  // 143 走 STARTTLS 时，服务器问候语在升级前就读掉了
    ULONGLONG deadline = 0;   // 整次会话的硬上限：单次超时之外再兜一层，避免一封信一封信慢慢磨


    void closeTls() {
        if (haveCtx) { DeleteSecurityContext(&ctx); haveCtx = false; }
        if (haveCred) { FreeCredentialsHandle(&cred); haveCred = false; }
        if (s != INVALID_SOCKET) { closesocket(s); s = INVALID_SOCKET; }
    }
    ~Tls() { closeTls(); }

    bool connect(const std::wstring& host, int port) {
        WSADATA wd;
        static bool started = false;
        if (!started) { WSAStartup(MAKEWORD(2, 2), &wd); started = true; }
        addrinfo hints = {};
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_protocol = IPPROTO_TCP;
        addrinfo* res = NULL;
        std::string hostA = W2U(host);
        std::string portA = std::to_string(port);
        if (getaddrinfo(hostA.c_str(), portA.c_str(), &hints, &res) != 0 || !res) {
            err = L"连不上服务器（域名解析失败）";
            return false;
        }
        for (addrinfo* p = res; p; p = p->ai_next) {
            SOCKET t = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
            if (t == INVALID_SOCKET) continue;
            DWORD to = 12000;   // 单次收发上限：邮件服务器正常 1 秒内就回，12 秒没动就是卡住了
            setsockopt(t, SOL_SOCKET, SO_RCVTIMEO, (const char*)&to, sizeof(to));
            setsockopt(t, SOL_SOCKET, SO_SNDTIMEO, (const char*)&to, sizeof(to));
            if (::connect(t, p->ai_addr, (int)p->ai_addrlen) == 0) { s = t; break; }
            closesocket(t);
        }
        freeaddrinfo(res);
        if (s == INVALID_SOCKET) { err = L"连不上服务器（网络不通或被拦）"; return false; }
        deadline = GetTickCount64() + 45000;   // 整次会话 45 秒封顶，慢就早点回话，别让界面等成“没反应”
        if (port == 993) return handshake(host);       // 993 = 连上即 TLS
        // 143 / 其它端口：明文问候 → STARTTLS → 就地升级为 TLS
        std::string greet, resp;
        if (!rawReadLine(greet)) { err = L"服务器没有回应（明文连接）"; return false; }
        if (!sendRaw("a0 STARTTLS\r\n", 13)) { err = L"发 STARTTLS 失败"; return false; }
        if (!rawReadLine(resp)) { err = L"STARTTLS 没有回应"; return false; }
        if (resp.find("OK") == std::string::npos) { err = L"服务器不支持 STARTTLS：" + U2W(resp); return false; }
        plain.clear();                                 // 开始 TLS 时缓冲里不能留明文
        preGreeted = true;
        return handshake(host);
    }

    // 明文阶段读一行（升级 TLS 之前用）
    bool rawReadLine(std::string& line) {
        size_t pos;
        while ((pos = plain.find('\n')) == std::string::npos) {
            char raw[4096];
            int r = ::recv(s, raw, sizeof(raw), 0);
            if (r <= 0) return false;
            plain.append(raw, (size_t)r);
        }
        line.assign(plain.data(), pos);
        plain.erase(0, pos + 1);
        while (!line.empty() && line.back() == '\r') line.pop_back();
        return true;
    }

    bool sendRaw(const void* p, int n) {
        const char* c = (const char*)p;
        while (n > 0) {
            int w = ::send(s, c, n, 0);
            if (w <= 0) return false;
            c += w; n -= w;
        }
        return true;
    }

    bool handshake(const std::wstring& host) {
        SCHANNEL_CRED sc = {};
        sc.dwVersion = SCHANNEL_CRED_VERSION;
        sc.grbitEnabledProtocols = SP_PROT_TLS1_2_CLIENT;   // TLS1.3 在部分 SChannel 版本上握手异常，固定 1.2
        sc.dwFlags = SCH_CRED_NO_DEFAULT_CREDS | SCH_CRED_MANUAL_CRED_VALIDATION | SCH_CRED_NO_SERVERNAME_CHECK
                   | SCH_USE_STRONG_CRYPTO;
        SECURITY_STATUS cs = AcquireCredentialsHandleW(NULL, UNISP_NAME_W, SECPKG_CRED_OUTBOUND,
                                                       NULL, &sc, NULL, NULL, &cred, NULL);

        if (cs != SEC_E_OK) {              // 老式结构在新系统上可能被拒，退回默认凭据
            cs = AcquireCredentialsHandleW(NULL, UNISP_NAME_W, SECPKG_CRED_OUTBOUND,
                                           NULL, &sc, NULL, NULL, &cred, NULL);

        }
        if (cs != SEC_E_OK) {
            err = L"TLS 凭据初始化失败（" + std::to_wstring((int)cs) + L"）";
            return false;
        }
        haveCred = true;
        DWORD reqFlags = ISC_REQ_SEQUENCE_DETECT | ISC_REQ_REPLAY_DETECT | ISC_REQ_CONFIDENTIALITY
                       | ISC_REQ_EXTENDED_ERROR | ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_STREAM;
        std::vector<char> inBuf(65536);
        std::string pend;                 // 还没被 SChannel 消费掉的握手字节
        SECURITY_STATUS ss = SEC_I_CONTINUE_NEEDED;
        bool first = true;
        for (int step = 0; step < 24; ++step) {
            SecBuffer out = { 0, SECBUFFER_TOKEN, NULL };
            SecBufferDesc outDesc = { SECBUFFER_VERSION, 1, &out };
            DWORD outFlags = 0;
            SecBuffer inArr[2];
            inArr[0].BufferType = pend.empty() ? SECBUFFER_EMPTY : SECBUFFER_TOKEN;
            inArr[0].pvBuffer = pend.empty() ? NULL : (void*)pend.data();
            inArr[0].cbBuffer = (ULONG)pend.size();
            inArr[1].BufferType = SECBUFFER_EMPTY;
            inArr[1].pvBuffer = NULL;
            inArr[1].cbBuffer = 0;
            SecBufferDesc inDesc = { SECBUFFER_VERSION, 2, inArr };
            ss = InitializeSecurityContextW(&cred, first ? NULL : &ctx, const_cast<wchar_t*>(host.c_str()), reqFlags, 0,
                                            SECURITY_NATIVE_DREP, pend.empty() ? NULL : &inDesc, 0,
                                            first ? &ctx : NULL, &outDesc, &outFlags, NULL);
            haveCtx = true;
            first = false;
            // SChannel 会把没吃完的尾巴放在 EXTRA 里，必须留到下一轮
            if (inArr[1].BufferType == SECBUFFER_EXTRA && inArr[1].cbBuffer > 0)
                pend = pend.substr(pend.size() - inArr[1].cbBuffer);
            else
                pend.clear();

            if (out.cbBuffer && out.pvBuffer) {
                sendRaw(out.pvBuffer, (int)out.cbBuffer);
                FreeContextBuffer(out.pvBuffer);
            }
            if (ss == SEC_E_OK) break;
            if (ss == SEC_I_CONTINUE_NEEDED || ss == SEC_E_INCOMPLETE_MESSAGE || ss == SEC_I_INCOMPLETE_CREDENTIALS) {
                int r = ::recv(s, inBuf.data(), (int)inBuf.size(), 0);
                if (r <= 0) { err = L"TLS 握手时服务器断开"; return false; }
                pend.append(inBuf.data(), (size_t)r);
                continue;
            }
            err = L"TLS 握手失败（错误码 " + std::to_wstring((int)ss) + L"）";
            return false;
        }
        if (ss != SEC_E_OK) { err = L"TLS 握手没完成"; return false; }
        QueryContextAttributesW(&ctx, SECPKG_ATTR_STREAM_SIZES, &sizes);

        if (!pend.empty()) {                 // 握手包里夹带的后续加密数据，别丢
            std::string carry = pend;
            pend.clear();
            decryptAppend(carry);
        }
        return true;
    }
    bool appendRaw(const std::string& data) { return decryptAppend(data); }

    // 加密发送一段明文
    bool sendPlain(const std::string& text) {
        size_t off = 0;
        while (off < text.size()) {
            size_t n = text.size() - off;
            if (n > sizes.cbMaximumMessage) n = sizes.cbMaximumMessage;
            std::vector<char> buf(sizes.cbHeader + n + sizes.cbTrailer);
            memcpy(buf.data() + sizes.cbHeader, text.data() + off, n);
            // 拆成「记录头 / 数据 / 记录尾」三段，和 curl 的 schannel 实现一致，最稳
            SecBuffer b[3];
            b[0].BufferType = SECBUFFER_STREAM_HEADER;  b[0].pvBuffer = buf.data(); b[0].cbBuffer = sizes.cbHeader;
            b[1].BufferType = SECBUFFER_DATA;           b[1].pvBuffer = buf.data() + sizes.cbHeader; b[1].cbBuffer = (ULONG)n;
            b[2].BufferType = SECBUFFER_STREAM_TRAILER; b[2].pvBuffer = buf.data() + sizes.cbHeader + n; b[2].cbBuffer = sizes.cbTrailer;
            SecBufferDesc d = { SECBUFFER_VERSION, 3, b };
            SECURITY_STATUS es = EncryptMessage(&ctx, 0, &d, 0);
            if (es != SEC_E_OK) {
                err = L"TLS 加密失败(" + std::to_wstring((int)es) + L")";
                return false;
            }
            if (!sendRaw(buf.data(), sizes.cbHeader + (int)n + sizes.cbTrailer)) { err = L"发送失败（连接断了）"; return false; }
            off += n;
        }
        return true;
    }

    // 把 socket 上的一批数据解密后追加进 plain
    bool pump() {
        if (deadline && GetTickCount64() > deadline) { err = L"邮件服务器响应太慢，先不收了"; return false; }
        char raw[65536];
        int r = ::recv(s, raw, sizeof(raw), 0);
        if (r <= 0) return false;
        std::string data(raw, (size_t)r);
        return decryptAppend(data);
    }
    bool decryptAppend(std::string data) {
        while (!data.empty()) {
            SecBuffer b[4];
            memset(b, 0, sizeof(b));
            b[0].BufferType = SECBUFFER_DATA; b[0].pvBuffer = &data[0]; b[0].cbBuffer = (ULONG)data.size();
            b[1].BufferType = SECBUFFER_EMPTY;
            b[2].BufferType = SECBUFFER_EMPTY;
            b[3].BufferType = SECBUFFER_EMPTY;
            SecBufferDesc d = { SECBUFFER_VERSION, 4, b };
            SECURITY_STATUS ss = DecryptMessage(&ctx, &d, 0, NULL);
            if (ss == SEC_E_INCOMPLETE_MESSAGE) {
                char more[65536];
                int r = ::recv(s, more, sizeof(more), 0);
                if (r <= 0) return false;
                data.append(more, (size_t)r);
                continue;
            }
            if (ss == SEC_I_CONTEXT_EXPIRED) return false;
            if (ss != SEC_E_OK && ss != SEC_I_RENEGOTIATE) return false;
            std::string leftover;
            for (int i = 0; i < 4; ++i) {
                if (b[i].BufferType == SECBUFFER_DATA && b[i].cbBuffer > 0)
                    plain.append((const char*)b[i].pvBuffer, b[i].cbBuffer);
                if (b[i].BufferType == SECBUFFER_EXTRA && b[i].cbBuffer > 0)
                    leftover.append((const char*)b[i].pvBuffer, b[i].cbBuffer);
            }
            if (leftover.empty()) return true;
            data.swap(leftover);
        }
        return true;
    }

    // 读一行（到 CRLF，不含 CRLF）
    bool readLine(std::string& line) {
        size_t pos;
        while ((pos = plain.find('\n')) == std::string::npos) {
            if (!pump()) return false;
        }
        line = plain.substr(0, pos);
        while (!line.empty() && line.back() == '\r') line.pop_back();
        plain.erase(0, pos + 1);
        return true;
    }
    // 读精确 n 字节（literal）
    bool readBytes(size_t n, std::string& out) {
        while (plain.size() < n) {
            if (!pump()) return false;
        }
        out.assign(plain.data(), n);
        plain.erase(0, n);
        return true;
    }
};

static std::string Quote(const std::string& s) {
    std::string o = "\"";
    for (char c : s) { if (c == '"' || c == '\\') o += '\\'; o += c; }
    o += "\"";
    return o;
}

// 简化：一次连接取「最近 maxMsgs 封」整封（raws 与 uids 一一对应，按 UID 从新到旧）
bool ImapFetchRecent(const std::wstring& host, int port, const std::wstring& user, const std::wstring& pass,
                     bool unseen, int maxMsgs, std::vector<std::wstring>* uids,
                     std::vector<std::string>* raws, std::wstring* errOut) {
    Tls tls;
    auto fail = [&](const std::wstring& e) { if (errOut) *errOut = e; return false; };
    if (!tls.connect(host, port)) return fail(tls.err.empty() ? L"连接失败" : tls.err);
    std::string line;
    if (!tls.preGreeted && !tls.readLine(line)) return fail(L"服务器没有回应（TLS 已连上）");

    std::string cmd;
    std::wstring tr;                       // 调试用：协议往来摘要
    auto doCmd = [&](const std::string& tag, const std::string& body, std::vector<std::string>& outLines) -> bool {
        if (!tls.sendPlain(tag + " " + body + "\r\n")) return false;
        while (true) {
            std::string l;
            if (!tls.readLine(l)) return false;
            tr += U2W(l) + L" | ";
            if (l.rfind(tag + " ", 0) == 0) {   // 本标签的结束行
                outLines.push_back(l);
                return true;
            }
            outLines.push_back(l);
        }
    };
    std::vector<std::string> outL;

    if (!doCmd("a1", "CAPABILITY", outL)) return fail(L"读服务器问候失败（服务器没回话）");
    outL.clear();
    doCmd("a2", "LOGIN " + Quote(W2U(user)) + " " + Quote(W2U(pass)), outL);
    for (const auto& l : outL) {
        if (l.rfind("a2 ", 0) == 0) {
            if (l.find(" OK") == std::string::npos && l.find("ok") == std::string::npos)
                return fail(L"登录被拒：" + U2W(l));
        }
    }
    outL.clear();
    // 网易（163/126）必须这条；其它服务器回 BAD 也无所谓
    doCmd("a3", "ID (\"name\" \"Daju\" \"version\" \"9.0\" \"vendor\" \"DajuPet\" \"contact\" \"daju\")", outL);
    outL.clear();
    doCmd("a4", "SELECT \"INBOX\"", outL);
    for (const auto& l : outL) {
        if (l.rfind("a4 ", 0) == 0 && l.find("OK") == std::string::npos)
            return fail(L"选信箱失败：" + U2W(l));
    }

    outL.clear();
    doCmd("a5", unseen ? "UID SEARCH UNSEEN" : "UID SEARCH ALL", outL);
    std::vector<std::wstring> found;
    for (const auto& l : outL) {
        size_t sp = l.find("* SEARCH");
        if (sp == std::string::npos) continue;
        std::vector<long long> nums;
        size_t i = sp + 8;
        while (i < l.size()) {
            if (l[i] >= '0' && l[i] <= '9') {
                long long v = 0;
                while (i < l.size() && l[i] >= '0' && l[i] <= '9') { v = v * 10 + (l[i] - '0'); ++i; }
                nums.push_back(v);
            } else ++i;
        }
        found.clear();
        for (long long n : nums) found.push_back(std::to_wstring(n));
        break;
    }

    int want = maxMsgs;
    int seq = 0;
    for (int k = (int)found.size() - 1; k >= 0 && want > 0; --k, --want) {
        std::string tag = "f" + std::to_string(++seq);
        std::string u = W2U(found[(size_t)k]);
        if (!tls.sendPlain(tag + " UID FETCH " + u + " (BODY.PEEK[])\r\n")) return fail(L"发取信命令失败");
        std::string body;
        bool got = false;
        while (true) {
            std::string l;
            if (!tls.readLine(l)) return fail(L"取信时连接断了（UID " + U2W(u) + L"）");
            if (l.rfind(tag + " ", 0) == 0) break;      // 该封结束
            size_t lb = l.find('{');
            if (lb != std::string::npos && l.find("BODY[]") != std::string::npos) {
                size_t rb = l.find('}', lb);
                if (rb != std::string::npos) {
                    std::string num = l.substr(lb + 1, rb - lb - 1);
                    long long n = 0;
                    for (char c : num) if (c >= '0' && c <= '9') n = n * 10 + (c - '0');
                    std::string lit;
                    if (!tls.readBytes((size_t)n, lit)) return fail(L"读正文时连接断了");
                    body = lit;
                    got = true;
                    // 字面量后面通常还有 ")" 和一行标签结束行，继续读
                }
            }
        }
        if (got && !body.empty()) {
            if (uids) uids->push_back(found[(size_t)k]);
            if (raws) raws->push_back(body);
        }
    }
    tls.sendPlain("z1 LOGOUT\r\n");
    if (errOut) *errOut = found.empty() ? (L"[无结果] " + tr) : L"";
    return true;
}
