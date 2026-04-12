//
//  IatSessionConfig.h
//  LUMI
//
//  语音识别统一接口的配置类型定义
//  供 IatSession 工厂函数和调用方使用
//

#pragma once

#include <string>
#include <vector>

namespace LUMI {

// ─────────────────────────────────────────────────────────────
// 识别模式
// ─────────────────────────────────────────────────────────────
enum class IatMode
{
    Auto,    // 自动判断：网络可用时优先走在线，否则降级到离线（需同时提供两套配置）
    Online,  // 强制在线（如无网络则直接返回错误）
    Offline, // 强制离线（本地 whisper 推理，无需网络）
};

// ─────────────────────────────────────────────────────────────
// 会话状态机
//
// 合法状态转移：
//
//   Idle ──[start()]──► Connecting ──[就绪]──► Running
//                           │                     │
//                        [失败]               [stop()]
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
//  Running ──[cancel()]──► Idle   （立即丢弃未完成音频和结果）
// ─────────────────────────────────────────────────────────────
enum class IatSessionState
{
    Idle,        // 初始状态，或 stop() / cancel() 完成后，可重新调用 start()
    Connecting,  // start() 已调用；在线=等待 WebSocket 建联，离线=等待模型加载
    Running,     // 会话就绪，可写入音频并接收识别结果
    Closing,     // stop() 已调用，等待最后一帧结果回调（在线=等服务端关闭；离线=等推理完成）
    Error,       // 发生不可恢复错误（鉴权失败/模型加载失败/网络断开等）
                 // 需调用 cancel() 重置到 Idle，或直接销毁重建
};

// ─────────────────────────────────────────────────────────────
// 说话人分离配置（Speaker Diarization）
//
// 解决"谁在什么时间说了什么"的问题，适用于多人会议、庭审、电话双轨等场景。
//
// 在线模式：由云端服务完成分离（各厂商支持程度不同，不支持时忽略此配置）
// 离线模式：当前 whisper.cpp 不原生支持分离，字段预留供后续集成 pyannote 等方案
// ─────────────────────────────────────────────────────────────
struct SpeakerDiarizationConfig
{
    bool enabled         = false; // 是否开启说话人分离
    int  minSpeakers     = 0;     // 预期最少说话人数（0 = 自动推断）
    int  maxSpeakers     = 0;     // 预期最多说话人数（0 = 自动推断，通常上限为 10）
    bool enableSpeakerId = true;  // 结果中是否附带说话人 ID 标签（"speaker_0"/"speaker_1"…）
    bool enableTimestamp = true;  // 结果中是否附带每段说话的起止时间（ms）

    // 以下字段为在线模式厂商扩展预留，不通用
    std::string modelHint;        // 分离模型提示（部分厂商支持指定分离模型版本）
};

// ─────────────────────────────────────────────────────────────
// 应用场景/领域
//
// 在线模式：通知服务端切换对应的语言模型权重（各厂商实现细节不同）
// 离线模式：自动在 initial_prompt 前追加领域关键词，引导 whisper 识别方向
// ─────────────────────────────────────────────────────────────
enum class IatScene
{
    Default,    // 通用场景（不做额外引导）
    Medical,    // 医疗：病历、问诊、手术记录
    Finance,    // 金融：证券、基金、银行
    Law,        // 法律：庭审、合同、律所
    Education,  // 教育：课堂、讲座、考试
    CustomerService, // 客服：呼叫中心、工单
    Meeting,    // 会议：多人会议纪要
    Broadcast,  // 广播/新闻：播音主持风格
    Custom,     // 自定义（由 OnlineIatConfig::customScene 或
                //          OfflineIatConfig::initialPrompt 精细控制）
};

struct OnlineIatConfig
{
    // ── 鉴权（在线必填，离线无此项）────────────────────────────
    std::string appId;
    std::string apiKey;
    std::string apiSecret;
    std::string serverUrl = "wss://iat-api.xfyun.cn/v2/iat";

    // ── 语言 ─────────────────────────────────────────────────────
    std::string language = "zh_cn";             // zh_cn / en_us / ja_jp / ko_kr 等
    std::string accent   = "mandarin";          // mandarin / cantonese / lmz（四川话）

    // ── 音频 ─────────────────────────────────────────────────────
    int         sampleRate    = 16000;
    int         audioChannels = 1;              // 单声道 / 双声道（电话双轨）
    std::string audioEncoding = "raw";          // raw / speex / speex-wb / opus / opus-wb

    // ── 场景/上下文 ──────────────────────────────────────────────
    IatScene    scene      = IatScene::Default;
    std::string customScene;                    // scene == Custom 时填写厂商定义的领域标识

    // ── 结果控制 ─────────────────────────────────────────────────
    bool enablePunctuation   = true;            // 标点预测
    bool enablePartialResult = true;            // 流式中间结果（对齐离线 segment 回调）
    bool enableWordTimestamp = false;           // 词级时间戳（对齐离线 tokenTimestamps）
    bool enableConfidence    = false;           // 词置信度得分（对齐离线 token.p 字段）
    int  maxAlternatives     = 1;              // N-best 候选数（离线不支持，固定为 1）
    bool enableItn           = true;            // 反文本规整：数字/符号归一化（离线不支持）
    bool useLLM              = false;           // 大模型后处理（离线不支持）

    // ── VAD ──────────────────────────────────────────────────────
    bool         enableVad = true;              // 是否开启端点检测
    unsigned int vadBos    = 5000;              // 最长等待说话开始时间（ms）（离线无此项）
    unsigned int vadEos    = 1800;              // 说话停止后等待时间（ms）（离线无此项）

    // ── 热词 ─────────────────────────────────────────────────────
    std::vector<std::string> hotWords;          // 实时热词列表（离线追加到 initialPrompt）
    std::string              hotWordId;         // 服务端预置热词表 ID（离线无此项）
    float                    hotWordWeight = 0; // 热词权重，0=默认（离线无此项）

    // ── 说话人分离 ───────────────────────────────────────────────
    SpeakerDiarizationConfig diarization;
};

// ─────────────────────────────────────────────────────────────
// 离线识别配置（适用于 whisper.cpp 本地推理）
//
// 分组顺序与 OnlineIatConfig 保持一致：
//   [模型] → [语言] → [音频] → [场景] → [结果控制]
//   → [VAD] → [热词] → [说话人分离] → [离线专属]
// ─────────────────────────────────────────────────────────────
struct OfflineIatConfig
{
    // ── 模型（离线必填，在线无此项）────────────────────────────
    std::string modelPath;                      // ggml 模型文件路径（如 ./ggml-base.bin）

    // ── 语言 ─────────────────────────────────────────────────────
    std::string language       = "zh_cn";       // 与在线格式一致，内部自动映射到 ISO 639-1
    bool        detectLanguage = false;         // true 时忽略 language，由 whisper 自动检测

    // ── 音频 ─────────────────────────────────────────────────────
    int         sampleRate = 16000;             // whisper 固定要求 16kHz，其他采样率需上层重采样

    // ── 场景/上下文 ──────────────────────────────────────────────
    IatScene    scene = IatScene::Default;      // 自动生成对应领域的 initialPrompt 前缀
    std::string initialPrompt;                  // 手动设置时优先于 scene，引导领域/格式

    // ── 结果控制 ─────────────────────────────────────────────────
    bool enablePunctuation   = true;            // whisper 模型本身能输出标点，false 时后处理去除
    bool enablePartialResult = true;            // 是否通过 new_segment_callback 下发中间结果
    bool enableWordTimestamp = false;           // 词级时间戳（对齐在线 enableWordTimestamp）
    bool enableConfidence    = false;           // 词置信度（来自 whisper token.p 字段）
    bool translate           = false;           // 将识别结果翻译为英文（whisper 内置，在线无此项）

    // ── VAD ──────────────────────────────────────────────────────
    bool        enableVad    = false;           // 使用 whisper 内置 VAD（需对应版本支持）
    std::string vadModelPath;                   // whisper VAD 模型路径（在线无此项）

    // ── 热词 ─────────────────────────────────────────────────────
    std::vector<std::string> hotWords;          // 追加到 initialPrompt 末尾以提升识别偏向

    // ── 说话人分离 ───────────────────────────────────────────────
    SpeakerDiarizationConfig diarization;       // 预留：当前实现层忽略（whisper 不原生支持）

    // ── 离线专属：解码策略 ───────────────────────────────────────
    enum class DecodingStrategy { Greedy, BeamSearch };
    DecodingStrategy strategy = DecodingStrategy::Greedy;
    int              beamSize = 5;              // strategy == BeamSearch 时有效

    // ── 离线专属：性能 ───────────────────────────────────────────
    int  numThreads = 0;                        // 推理线程数，0 = 自动（hardware_concurrency / 2）
    bool useGpu     = false;                    // GPU 加速（需编译时开启 GGML_CUDA）
};

} // namespace LUMI
