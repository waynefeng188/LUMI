//
//  IatSession.h
//  LUMI
//
//  语音识别统一对外接口（纯虚接口 + 工厂函数模式）
//
//  设计原则：
//   1. 调用方只需包含本文件，完全感知不到 IatOnlineBiz / IatOfflineBiz 的存在
//   2. 通过工厂函数重载区分在线/离线/自动三种模式，Config 不合并，各自强类型
//   3. 保留运行时动态配置（热词、场景、提示词），支持会话中途更新
//   4. checkNetworkAvailable() 作为 protected 静态方法，Auto 工厂自动调用，
//      子类也可按需覆盖（如自定义检测端点）
//

#pragma once

#include "IatSessionConfig.h"
#include "IatConfig.h"         // IatCallbacks
#include "LUMIDefines.h"           // DataStatus / ResultStatus / Event

#include <memory>
#include <string>
#include <vector>

namespace LUMI {

// ─────────────────────────────────────────────────────────────
// IatSession — 语音识别会话纯虚接口
//
// 正常生命周期：
//   create() → start() → writeAudio()×N → stop() → [Idle] → 可复用 start()
//
// 主动打断生命周期：
//   create() → start() → writeAudio()×N → cancel() → [Idle] → 可复用 start()
//
// 错误恢复生命周期：
//   ... → [Error 状态] → cancel() → [Idle] → start() 重试
//
// stop() vs cancel() 的语义区别：
//   stop()   : 优雅关闭，等待最后一帧识别结果通过回调返回（用户说完话后主动结束）
//   cancel() : 强制关闭，立即丢弃所有待处理音频，不触发 onFinalResult（用户打断场景）
//
// 线程安全：
//   writeAudio() / writeAudioF32() 可在独立音频线程调用；
//   start() / stop() / cancel() / setXxx() 应在同一控制线程中调用
// ─────────────────────────────────────────────────────────────
class IatSession
{
public:
    virtual ~IatSession() = default;

    IatSession(const IatSession&)            = delete;
    IatSession& operator=(const IatSession&) = delete;

    // ── 会话生命周期 ───────────────────────────────────────────

    /**
     * @brief 启动识别会话
     *   在线：建立 WebSocket 连接并完成鉴权
     *   离线：加载模型（首次 start 或 modelPath 改变时）
     * @return LUMI_SUCCESS 或错误码
     */
    virtual int start() = 0;

    /**
     * @brief 优雅结束识别会话，等待最后结果回调后再返回
     *   在线：向服务端发送 EOS 帧，等待最终结果并关闭连接
     *   离线：若仍有未处理音频，立即触发一次推理后再关闭
     *   状态转移：Running → Closing → Idle
     * @return LUMI_SUCCESS 或错误码
     */
    virtual int stop() = 0;

    /**
     * @brief 立即取消识别，丢弃所有待处理音频和未完成结果
     *
     *   与 stop() 的核心区别：
     *     stop()   = 等待最后一帧结果 → 触发 onFinalResult → 关闭
     *     cancel() = 立即中止          → 不触发 onFinalResult → 关闭
     *                触发 onClosed（code=LUMI_CANCELLED）
     *
     *   典型使用场景：
     *     - 用户按键打断语音助手
     *     - 超时强制结束（看门狗线程调用）
     *     - Error 状态下的资源清理
     *
     *   cancel() 在任意状态下均可安全调用（Idle 状态下为空操作）
     *   完成后状态置为 Idle，可立即调用 start() 开启新会话
     *
     * @return LUMI_SUCCESS 或错误码
     */
    virtual int cancel() = 0;

    // ── 音频输入 ───────────────────────────────────────────────

    /**
     * @brief 写入 int16 PCM 数据（通用接口，在线/离线均支持）
     * @param ds       数据状态：DS_BEGIN / DS_CONTINUE / DS_END / DS_ONESHOT
     * @param data     PCM 数据指针（int16, mono, 采样率由 Config 指定）
     * @param len      数据字节数
     * @return LUMI_SUCCESS 或错误码
     */
    virtual int writeAudio(DataStatus ds, const void* data, size_t len) = 0;

    /**
     * @brief 写入 float32 PCM 数据（离线推荐接口，省去 int16→float32 转换）
     *   在线模式：内部转回 int16 再发送（精度损失可忽略），或返回 LUMI_ERROR_UNSUPPORTED
     * @param ds      数据状态
     * @param samples float32 样本指针（范围 [-1.0, 1.0]，16kHz mono）
     * @param n       样本数（非字节数）
     * @return LUMI_SUCCESS 或错误码
     */
    virtual int writeAudioF32(DataStatus ds, const float* samples, size_t n) = 0;

    // ── 运行时动态配置（建议在 Running 状态下调用，Idle 状态下也可提前设置）──

    /**
     * @brief 更新热词列表
     *   在线：对下一个 VAD 句子段生效（WebSocket 逐帧携带）
     *   离线：追加到 initial_prompt 末尾，对下次 writeAudio(DS_END) 触发的推理生效
     * @param words 热词列表，空列表表示清除
     * @return LUMI_SUCCESS 或错误码
     */
    virtual int setHotWords(const std::vector<std::string>& words) = 0;

    /**
     * @brief 设置应用场景/领域
     *   在线：通知服务端切换语言模型权重
     *   离线：自动在 initial_prompt 前追加领域关键词（见 IatScene 注释）
     * @param scene      预定义场景枚举
     * @param custom     scene == IatScene::Custom 时，传递厂商定义的领域标识或自定义 prompt 前缀
     * @return LUMI_SUCCESS 或错误码
     */
    virtual int setScene(IatScene scene, const std::string& custom = "") = 0;

    /**
     * @brief 更新初始提示词（主要用于离线 Moonshine）
     *   可在两次 DS_END 之间更换，对下次推理生效
     *   在线模式：部分厂商支持通过 hotword/context 字段实现近似效果，不支持则忽略
     * @param prompt 提示词文本，如 "以下是医学会议记录："
     * @return LUMI_SUCCESS 或错误码
     */
    virtual int setInitialPrompt(const std::string& prompt) = 0;

    /**
     * @brief 运行时更新说话人分离配置
     *   在线：下一次 start() 生效（部分厂商支持会话中更新）
     *   离线：当前 Moonshine/MNN 路径不支持，预留供后续分离方案集成
     *
     *   调用时机约束：
     *     Idle / Running 状态下均可调用；Closing 状态下调用将被忽略
     *
     * @param config 说话人分离参数；config.enabled = false 表示关闭分离
     * @return LUMI_SUCCESS 或 LUMI_ERROR_UNSUPPORTED（离线模式）
     */
    virtual int setSpeakerDiarization(const SpeakerDiarizationConfig& config) = 0;

    // ── 状态查询 ───────────────────────────────────────────────

    /**
     * @brief 返回当前会话状态
     *   精确状态用于判断能否调用 writeAudio / stop / cancel 等方法
     *   状态转移规则见类头部注释和 IatSessionState 定义
     */
    virtual IatSessionState getState()     const = 0;

    /**
     * @brief 返回当前实际使用的识别模式
     *   Auto 模式下，create() 阶段由 checkNetworkAvailable() 决定实际使用 Online 还是 Offline
     */
    virtual IatMode         getMode()      const = 0;

    /**
     * @brief 返回底层会话 ID（对应 LUMI 内部的 csid，可用于日志追踪和客服排查）
     */
    virtual std::string     getSessionId() const = 0;

    // ── SDK 运行时初始化 ────────────────────────────────────────

    /**
     * @brief 初始化 SDK 底层运行时（线程池等），在首次 create() 之前调用一次
     * @param params 扩展参数，预留，通常传 "{}" 即可
     * @return LUMI_SUCCESS 或错误码
     */
    static int  init(const std::string& params = "{}");

    /**
     * @brief 释放 SDK 底层运行时资源，所有 session 销毁后调用
     */
    static void cleanup();

    // ── 工厂函数 ───────────────────────────────────────────────

    /**
     * @brief 创建强制在线识别会话
     *   内部构造 IatOnlineBiz，调用方不感知具体实现类
     *
     * @param config    在线识别参数（鉴权、语言、场景、热词等）
     * @param callbacks 事件回调（onStarted / onPartialResult / onFinalResult / onError / onClosed）
     * @param cbContext 透传给各回调的用户指针
     * @return 会话对象；若参数校验失败返回 nullptr
     */
    static std::unique_ptr<IatSession> create(
        const OnlineIatConfig& config,
        const IatCallbacks&    callbacks,
        void*                  cbContext = nullptr);

    /**
     * @brief 创建强制离线识别会话（Moonshine + MNN）
     *   内部构造 IatOfflineBiz，调用方不感知具体实现类
     *
     * @param config    离线识别参数（模型路径、解码策略、时间戳等）
     * @param callbacks 事件回调
     * @param cbContext 透传给各回调的用户指针
     * @return 会话对象；若 modelPath 为空返回 nullptr
     */
    static std::unique_ptr<IatSession> create(
        const OfflineIatConfig& config,
        const IatCallbacks&     callbacks,
        void*                   cbContext = nullptr);

    /**
     * @brief 创建自动模式识别会话
     *   调用 checkNetworkAvailable() 检测网络：
     *     可达 → 使用在线配置（IatOnlineBiz）
     *     不可达 → 使用离线配置（IatOfflineBiz），如 offlineConfig.modelPath 为空则返回错误
     *   适用于"有网优先，断网降级"的边缘计算场景
     *
     * @param onlineConfig  在线识别参数
     * @param offlineConfig 离线降级参数（modelPath 必须有效）
     * @param callbacks     事件回调（在线/离线的回调语义一致）
     * @param cbContext     透传给各回调的用户指针
     * @return 会话对象；两套配置均无效时返回 nullptr
     */
    static std::unique_ptr<IatSession> create(
        const OnlineIatConfig&  onlineConfig,
        const OfflineIatConfig& offlineConfig,
        const IatCallbacks&     callbacks,
        void*                   cbContext = nullptr);

protected:
    IatSession() = default;


    static bool checkNetworkAvailable(
        const std::string& host      = "8.8.8.8",
        uint16_t           port      = 53,
        int                timeoutMs = 1000);
};

} // namespace LUMI
