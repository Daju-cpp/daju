#ifndef DAJU_AI_ENGINE_H
#define DAJU_AI_ENGINE_H

// ============================================================
// 大橘 AI 接口抽象层（build17，可迁移）
// ------------------------------------------------------------
// 统一对话接口，两个引擎：
//   engine=0 云端：OpenAI 兼容 API（DeepSeek / OpenAI / 任何兼容服务）
//   engine=1 本地：本地推理服务的 OpenAI 兼容端点
//                 （Ollama  http://127.0.0.1:11434/v1/chat/completions
//                   llama.cpp server http://127.0.0.1:8080/v1/chat/completions）
// 迁移到新电脑：整个 C:\DesktopPet 拷走即可，配置存在注册表
// （HKCU\Software\DajuPet\AI），换机后重新填 key / 模型名即可。
// ============================================================

#include <string>

struct AiConfig {
    int engine = 0;          // 0=云端  1=本地
    std::wstring baseUrl;    // 云端默认 https://api.deepseek.com ；本地默认 http://127.0.0.1:11434
    std::wstring apiKey;     // 云端 API Key；本地可留空
    std::wstring model;      // 云端默认 deepseek-chat ；本地默认 qwen2.5:3b
};

// 统一对话接口（同步阻塞，调用方应放入后台线程）
// 返回模型回复文本；失败时返回空字符串并写出 err 原因。
std::wstring AiChat(const AiConfig& cfg,
                    const std::wstring& systemPrompt,
                    const std::wstring& userMsg,
                    std::wstring& err);

// 注册表持久化配置（HKCU\Software\DajuPet\AI）
AiConfig AiLoadConfig();
void     AiSaveConfig(const AiConfig& cfg);

// 自动探测本机本地 AI 服务：先试 Ollama(127.0.0.1:11434 /api/tags)，
// 再试 llama.cpp server(127.0.0.1:8080 /v1/models)。
// 成功返回 true 并填服务地址 outAddr 与第一个可用模型 outModel；失败返回 false 并写 err。
bool AiDetectLocal(std::wstring& outAddr, std::wstring& outModel, std::wstring& err);

// 查云端账户状态（DeepSeek 专有 /user/balance 端点）。
// 支持的接口返回 true：outAvailable = is_available，outText = 可直接显示的一句中文。
// 接口不支持该端点（OpenAI 等）或没 Key 时返回 false，调用方应保持原状、不提示。
bool AiCloudBalance(const AiConfig& cfg, bool& outAvailable, std::wstring& outText);

#endif // DAJU_AI_ENGINE_H
