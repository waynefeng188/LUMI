#pragma once

#include <functional>
#include <string>
#include <vector>

namespace LUMI {

// ─────────────────────────────────────────────────────────────
// IAT 识别参数配置
// 替代裸 JSON 字符串，提供强类型的参数传递
// ─────────────────────────────────────────────────────────────
struct IatConfig {
    // ── 鉴权（必填）────────────────────────────────────────
    std::string appId;
    std::string apiKey;
    std::string apiSecret;

    // ── 音频参数 ────────────────────────────────────────────
    // 采样率：8000 / 16000
    int         sampleRate    = 16000;
    // 编码格式：raw / speex / speex-wb / opus / opus-wb / auto
    std::string audioEncoding = "raw";

    // ── 识别参数 ────────────────────────────────────────────
    // 语言：zh_cn / en_us / ja_jp 等
    std::string language      = "zh_cn";
    // 方言：mandarin / cantonese / lmz（四川话）等
    std::string accent        = "mandarin";
    // 是否下发标点预测结果（1=开启）
    bool        enablePunctuation   = true;
    // 是否下发中间识别结果（partial result）
    bool        enablePartialResult = true;
    // 是否启用大模型后处理路径
    bool        useLLM              = false;

    // ── VAD 参数 ────────────────────────────────────────────
    // 是否开启 VAD 端点检测
    bool         enableVad = true;
    // 最长等待说话开始时间（ms），超时返回 bos timeout
    unsigned int vadBos    = 5000;
    // 说话停止后最长等待时间（ms），超时认为句子结束
    unsigned int vadEos    = 1800;

    // ── 热词 ────────────────────────────────────────────────
    // 热词列表，提升特定领域词汇的识别率
    // 示例：{"科大讯飞", "语音识别", "LUMI"}
    std::vector<std::string> hotWords;

    // ── 服务端地址（可选，默认使用标准接入点）──────────────
    std::string serverUrl = "wss://iat-api.xfyun.cn/v2/iat";
};

// ─────────────────────────────────────────────────────────────
// IAT 识别事件回调
// 各事件独立回调，替代单一 LUMICallback 的"万能"接口
// ─────────────────────────────────────────────────────────────
struct IatCallbacks {
    // WebSocket 建联成功、识别会话就绪后触发
    // ctx：调用 StartIatBiz 时传入的 cbContext
    std::function<void(void* ctx)> onStarted;

    // 流式中间结果：每收到一个识别片段触发，文本可能被后续结果覆盖
    std::function<void(void* ctx, const std::string& text)> onPartialResult;

    // 完整句子结果：VAD 检测到句尾、或收到最终帧后触发，文本不会再变化
    std::function<void(void* ctx, const std::string& text)> onFinalResult;

    // 识别过程中发生错误（网络断开、鉴权失败、服务端报错等）
    std::function<void(void* ctx, int code, const std::string& message)> onError;

    // 识别会话正常结束（sessionEnd 完成后触发）
    std::function<void(void* ctx)> onClosed;
};

} // namespace LUMI
