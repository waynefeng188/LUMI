//
//  TtsSession.h
//  LUMI
//
//  语音合成统一对外接口（纯虚接口 + 工厂函数模式）
//
//  设计原则：
//   1. 调用方只需包含本文件，完全感知不到 TtsOnlineBiz / TtsOfflineBiz 的存在
//   2. 通过工厂函数重载区分在线/离线两种模式，Config 不合并，各自强类型
//   3. 文本输入支持流式追加（DS_BEGIN/DS_CONTINUE/DS_END）和一次性输入（DS_ONESHOT）
//      典型场景：LLM 边生成边合成（逐句追加）
//   4. 音频数据通过 TtsCallbacks::onAudioData 流式回调，调用方可直接推流/写文件
//

#pragma once

#include "TtsSessionConfig.h"
#include <memory>
#include <string>

namespace LUMI {

// ─────────────────────────────────────────────────────────────
// TtsSession — 语音合成会话纯虚接口
//
// 正常生命周期：
//   create() → start() → writeText(DS_BEGIN)
//            → writeText(DS_CONTINUE)×N
//            → writeText(DS_END)
//            → [onCompleted 回调] → stop() → [Idle]
//
// 一次性合成：
//   create() → start() → writeText(DS_ONESHOT, text) → stop()
//
// 主动打断生命周期：
//   create() → start() → writeText()×N → cancel() → [Idle]
//
// stop() vs cancel() 的语义区别：
//   stop()   : 等待所有音频帧回调完成后再关闭（合成完整）
//   cancel() : 立即中止，丢弃所有未发送文本和未回调的音频帧
//
// 线程安全：
//   writeText() 可在独立文本生产线程调用；
//   start() / stop() / cancel() 应在同一控制线程中调用
// ─────────────────────────────────────────────────────────────
class TtsSession
{
public:
    virtual ~TtsSession() = default;

    TtsSession(const TtsSession&)            = delete;
    TtsSession& operator=(const TtsSession&) = delete;

    // ── 会话生命周期 ───────────────────────────────────────────

    /**
     * @brief 启动合成会话
     *   在线：建立 WebSocket 连接并完成鉴权
     *   离线：加载 TTS 模型（首次 start 或 modelPath 改变时）
     * @return LUMI_SUCCESS 或错误码
     */
    virtual int start() = 0;

    /**
     * @brief 优雅结束合成会话，等待所有音频帧通过回调下发后再返回
     *   在线：等服务端关闭 WebSocket 后触发 onClosed
     *   离线：等推理线程完成当前队列后触发 onClosed
     *   状态转移：Running → Closing → Idle
     * @return LUMI_SUCCESS 或错误码
     */
    virtual int stop() = 0;

    /**
     * @brief 立即取消合成，丢弃所有待处理文本和未完成音频帧
     *   cancel() 在任意状态下均可安全调用（Idle 状态下为空操作）
     *   完成后状态置为 Idle，可立即调用 start() 开启新会话
     * @return LUMI_SUCCESS 或错误码
     */
    virtual int cancel() = 0;

    // ── 文本输入 ───────────────────────────────────────────────

    /**
     * @brief 写入待合成文本（支持流式追加）
     *
     *   ds 取值语义：
     *     DS_BEGIN    → 第一段文本（新合成请求的开始）
     *     DS_CONTINUE → 中间段文本（流式追加，如 LLM 逐 token 生成）
     *     DS_END      → 最后一段文本（通知服务端/引擎结束，等待最终音频）
     *     DS_ONESHOT  → 一次性完整文本（等价于 DS_BEGIN + DS_END）
     *
     *   典型流式场景（LLM → TTS）：
     *     writeText(DS_BEGIN, "今天天气")
     *     writeText(DS_CONTINUE, "不错，")
     *     writeText(DS_END, "适合出行。")
     *
     * @param ds    数据状态
     * @param text  文本内容（UTF-8 或 SSML，由 TtsConfig::ssmlEnabled 决定）
     * @return LUMI_SUCCESS 或错误码
     */
    virtual int writeText(DataStatus ds, const std::string& text) = 0;

    // ── 运行时动态配置（下一次 start() 或下一个 DS_BEGIN 生效）──

    /**
     * @brief 切换发音人
     * @param voiceName 发音人名称（vcn），参见厂商文档
     * @return LUMI_SUCCESS 或错误码
     */
    virtual int setVoice(const std::string& voiceName) = 0;

    /**
     * @brief 调整韵律参数（语速/音调/音量）
     * @param speed  语速 [0,100]，50 为正常速
     * @param pitch  音调 [0,100]
     * @param volume 音量 [0,100]
     * @return LUMI_SUCCESS 或错误码
     */
    virtual int setProsody(int speed, int pitch, int volume) = 0;

    // ── 状态查询 ───────────────────────────────────────────────

    /** @brief 当前会话状态 */
    virtual TtsSessionState getState()     const = 0;

    /** @brief 当前实际使用的合成模式（Online / Offline）*/
    virtual TtsMode         getMode()      const = 0;

    /** @brief 底层会话 ID，可用于日志追踪和客服排查 */
    virtual std::string     getSessionId() const = 0;

    // ── SDK 运行时初始化 ────────────────────────────────────────

    /**
     * @brief 初始化 SDK 底层运行时（线程池等）
     *   与 IatSession::init() 共享同一底层 Instance，引用计数管理。
     *   在首次 create() 之前调用一次即可，多次调用幂等。
     * @param params 扩展参数，预留，通常传 "{}" 即可
     * @return LUMI_SUCCESS 或错误码
     */
    static int  init(const std::string& params = "{}");

    /**
     * @brief 释放 SDK 底层运行时资源，所有 TtsSession 销毁后调用
     *   与 IatSession::cleanup() 共用引用计数，两侧均 cleanup 后才真正销毁。
     */
    static void cleanup();

    // ── 工厂函数 ───────────────────────────────────────────────

    /**
     * @brief 创建在线合成会话
     * @param config    在线合成参数（鉴权、发音人、韵律、音频格式等）
     * @param callbacks 事件回调（onAudioData/onCompleted/onError/onClosed）
     * @param cbContext 透传给各回调的用户指针
     * @return 会话对象；鉴权参数为空时返回 nullptr
     */
    static std::unique_ptr<TtsSession> create(
        const OnlineTtsConfig& config,
        const TtsCallbacks&    callbacks,
        void*                  cbContext = nullptr);

    /**
     * @brief 创建离线合成会话（当前由 MNN 离线引擎实现）
     * @param config    离线合成参数（模型路径、发音人等）
     * @param callbacks 事件回调
     * @param cbContext 透传给各回调的用户指针
     * @return 会话对象；modelPath 为空时返回 nullptr
     */
    static std::unique_ptr<TtsSession> create(
        const OfflineTtsConfig& config,
        const TtsCallbacks&     callbacks,
        void*                   cbContext = nullptr);

protected:
    TtsSession() = default;
};

} // namespace LUMI
