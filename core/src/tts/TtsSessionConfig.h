//
//  TtsSessionConfig.h
//  LUMI
//
//  语音合成统一接口的配置类型定义
//  供 TtsSession 工厂函数和调用方使用
//

#pragma once

#include <cstddef>
#include <string>
#include <functional>

namespace LUMI {

// ─────────────────────────────────────────────────────────────
// 返回码
// ─────────────────────────────────────────────────────────────
constexpr int LUMI_SUCCESS               = 0;
constexpr int LUMI_ERROR_INVALID_PARAM   = -1;
constexpr int LUMI_ERROR_INVALID_STATE   = -2;
constexpr int LUMI_ERROR_NOT_IMPLEMENTED = -3;
constexpr int LUMI_ERROR_INTERNAL        = -4;
constexpr int LUMI_ERROR_IO              = -5;
constexpr int LUMI_ERROR_MODEL           = -6;

// ─────────────────────────────────────────────────────────────
// 合成模式
// ─────────────────────────────────────────────────────────────
enum class TtsMode
{
    Online,  // 在线合成（WebSocket 流式）
    Offline, // 离线合成（本地 TTS 引擎，如 piper/kokoro）
};

// ─────────────────────────────────────────────────────────────
// 文本输入状态
// ─────────────────────────────────────────────────────────────
enum class DataStatus
{
    DS_BEGIN,
    DS_CONTINUE,
    DS_END,
    DS_ONESHOT,
};

// ─────────────────────────────────────────────────────────────
// 会话状态机
//
// 合法状态转移：
//
//   Idle ──[start()]──► Connecting ──[就绪]──► Running
//                           │                     │
//                        [失败]             [writeText(DS_END)]
//                           │                     │
//                           ▼                     ▼
//                         Error              Closing ──[完成]──► Idle
//                           │                     │
//                        [cancel()]           [cancel()]
//                           │                     │
//                           └──────────┬──────────┘
//                                      ▼
//                                    Idle
//
//   Running ──[cancel()]──► Idle   （立即丢弃未完成文本和结果）
// ─────────────────────────────────────────────────────────────
enum class TtsSessionState
{
    Idle,        // 初始状态，或 stop() / cancel() 完成后，可重新 start()
    Connecting,  // start() 已调用；在线=等待 WebSocket 建联，离线=等待模型加载
    Running,     // 就绪，可写入文本并接收音频数据回调
    Closing,     // writeText(DS_END) 已发，等待最后音频帧回调
    Error,       // 不可恢复错误，需调用 cancel() 重置到 Idle
};

// ─────────────────────────────────────────────────────────────
// 词级时间戳（Speech Mark）
// 用于字幕对齐、口型同步、卡拉 OK 等场景
// ─────────────────────────────────────────────────────────────
struct TtsWordMark
{
    std::string word;       // 当前词文本
    int         beginMs;    // 词起始时间（相对音频起点，ms）
    int         endMs;      // 词结束时间（ms）
};

// ─────────────────────────────────────────────────────────────
// TTS 事件回调
// 各事件独立，替代单一 LUMICallback 的"万能"接口
// ─────────────────────────────────────────────────────────────
struct TtsCallbacks
{
    // 流式音频数据片段到达（核心回调，每收到一帧触发）
    //   isLast=true  → 最后一帧，之后会触发 onCompleted
    //   isLast=false → 中间帧，音频可立即播放/写入
    std::function<void(void* ctx, const char* data, size_t len, bool isLast)> onAudioData;

    // 合成完成（所有音频帧已通过 onAudioData 下发）
    std::function<void(void* ctx)> onCompleted;

    // 词级时间戳（OnlineTtsConfig::enableWordTimestamp=true 时触发）
    std::function<void(void* ctx, const TtsWordMark& mark)> onWordMark;

    // 合成错误（鉴权失败 / 网络断开 / 服务端报错等）
    std::function<void(void* ctx, int code, const std::string& msg)> onError;

    // 会话关闭（无论成功/失败，最后必然触发一次）
    std::function<void(void* ctx)> onClosed;
};

// ─────────────────────────────────────────────────────────────
// 在线 TTS 音频输出格式
// ─────────────────────────────────────────────────────────────
enum class TtsAudioFormat
{
    PCM16K16Bit,  // raw PCM 16kHz 16-bit，流式低延迟首选
    PCM8K16Bit,   // raw PCM 8kHz  16-bit，电话信道
    MP3,          // MP3，播放器友好
    Opus,         // Opus，带宽高效
};

// ─────────────────────────────────────────────────────────────
// 在线合成配置（适用于讯飞等 WebSocket TTS 服务）
//
// 分组顺序：[鉴权] → [发音人/语言] → [韵律] → [音频] → [文本] → [高级]
// ─────────────────────────────────────────────────────────────
struct OnlineTtsConfig
{
    // ── 鉴权（必填）────────────────────────────────────────────
    std::string appId;
    std::string apiKey;
    std::string apiSecret;
    std::string serverUrl = "wss://tts-api.xfyun.cn/v2/tts";

    // ── 发音人与语言 ─────────────────────────────────────────────
    std::string voiceName  = "xiaoyan";   // 发音人（vcn），参见厂商文档
    std::string language   = "zh_cn";     // zh_cn / en_us / ja_jp / ko_kr 等
    std::string voiceStyle;               // 情感/风格，如 "newscast"、"customerservice"（厂商扩展）

    // ── 韵律控制 ─────────────────────────────────────────────────
    int speed  = 50;   // 语速 [0,100]，50 为正常速
    int pitch  = 50;   // 音调 [0,100]
    int volume = 50;   // 音量 [0,100]

    // ── 音频输出格式 ─────────────────────────────────────────────
    TtsAudioFormat audioFormat   = TtsAudioFormat::PCM16K16Bit;
    std::string    audioEncoding = "raw";   // aue 字段：raw/lame/opus（与 audioFormat 对应）

    // ── 文本输入 ─────────────────────────────────────────────────
    std::string textEncoding = "UTF8";     // tte 字段
    bool        ssmlEnabled  = false;      // 输入文本是否为 SSML 格式

    // ── 高级 ─────────────────────────────────────────────────────
    bool enableWordTimestamp = false;      // 词级时间戳（部分厂商支持）
};

// ─────────────────────────────────────────────────────────────
// 离线合成配置（预留：当前无离线 TTS 引擎实现，接口先行定义）
//
// 候选引擎：piper（fast, ONNX），kokoro（高质量），MeloTTS（多语言）
// ─────────────────────────────────────────────────────────────
struct OfflineTtsConfig
{
    // ── 模型（必填）────────────────────────────────────────────
    std::string modelPath;                 // TTS 模型路径（如 piper .onnx 文件）
    std::string configPath;                // 模型对应的 JSON 配置文件（piper 需要）
    std::string tokenizerPath;             // tokenizer 路径（当前 MNN 示例需要）
    std::string voicePath;                 // 发音风格向量路径（当前 MNN 示例需要）
    std::string espeakDataPath;            // espeak-ng 数据路径

    // ── 发音人与语言 ─────────────────────────────────────────────
    std::string voiceName = "default";
    std::string language  = "zh_cn";

    // ── 韵律控制 ─────────────────────────────────────────────────
    int speed  = 50;
    int pitch  = 50;
    int volume = 50;

    // ── 音频输出 ─────────────────────────────────────────────────
    int         sampleRate  = 22050;       // piper 默认 22050Hz
    enum class AudioFormat { PCM } audioFormat = AudioFormat::PCM;

    // ── 性能 ─────────────────────────────────────────────────────
    int  numThreads = 1;                   // 推理线程数
    bool useGpu     = false;               // GPU 加速（需编译时开启）
};

} // namespace LUMI
