/*
 *  IatSessionC.cpp
 *  LUMI
 *
 *  IatSession C 接口实现层
 *  职责：把 C 类型（枚举、struct、函数指针）双向映射到 C++ IatSession 对象
 */

#include "IatSessionC.h"
#include "IatSession.h"

#include <memory>
#include <string>
#include <vector>
#include <cstring>

// ── 内部包装结构体 ─────────────────────────────────────────────────────────
// 持有 C++ 对象的生命周期，同时保存 C 回调的拷贝（防止调用方栈帧提前销毁）
struct IatSessionWrapper
{
    std::unique_ptr<LUMI::IatSession> session;
    IatCallbacksC                      cCallbacks;
    void*                              cbContext = nullptr;
};

// ── 类型映射辅助函数 ───────────────────────────────────────────────────────

static LUMI::IatScene mapScene(IatSceneC s)
{
    switch (s) {
    case IAT_SCENE_MEDICAL:          return LUMI::IatScene::Medical;
    case IAT_SCENE_FINANCE:          return LUMI::IatScene::Finance;
    case IAT_SCENE_LAW:              return LUMI::IatScene::Law;
    case IAT_SCENE_EDUCATION:        return LUMI::IatScene::Education;
    case IAT_SCENE_CUSTOMER_SERVICE: return LUMI::IatScene::CustomerService;
    case IAT_SCENE_MEETING:          return LUMI::IatScene::Meeting;
    case IAT_SCENE_BROADCAST:        return LUMI::IatScene::Broadcast;
    case IAT_SCENE_CUSTOM:           return LUMI::IatScene::Custom;
    default:                         return LUMI::IatScene::Default;
    }
}

static LUMI::DataStatus mapDataStatus(int ds)
{
    switch (ds) {
    case IAT_DS_BEGIN:    return LUMI::DS_BEGIN;
    case IAT_DS_CONTINUE: return LUMI::DS_CONTINUE;
    case IAT_DS_END:      return LUMI::DS_END;
    default:              return LUMI::DS_ONESHOT;
    }
}

static const char* safeStr(const char* s, const char* fallback = "")
{
    return s ? s : fallback;
}

// 把 C 字符串数组转为 std::vector<std::string>
static std::vector<std::string> toWordVec(const char** words, int count)
{
    std::vector<std::string> v;
    if (!words || count <= 0) return v;
    v.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i)
        if (words[i]) v.emplace_back(words[i]);
    return v;
}

// 把 C 回调包装为 IatCallbacks（捕获函数指针值，非指针本身）
static LUMI::IatCallbacks wrapCallbacks(const IatCallbacksC& cbs, void* ctx)
{
    LUMI::IatCallbacks r;

    if (cbs.onStarted)
    {
        const auto fn = cbs.onStarted;
        r.onStarted = [fn, ctx](void*) { fn(ctx); };
    }

    if (cbs.onPartialResult)
    {
        const auto fn = cbs.onPartialResult;
        r.onPartialResult = [fn, ctx](void*, const std::string& text) {
            fn(ctx, text.c_str(), static_cast<int>(text.size()));
        };
    }

    if (cbs.onFinalResult)
    {
        const auto fn = cbs.onFinalResult;
        r.onFinalResult = [fn, ctx](void*, const std::string& text) {
            fn(ctx, text.c_str(), static_cast<int>(text.size()));
        };
    }

    if (cbs.onError)
    {
        const auto fn = cbs.onError;
        r.onError = [fn, ctx](void*, int code, const std::string& msg) {
            fn(ctx, code, msg.c_str());
        };
    }

    if (cbs.onClosed)
    {
        const auto fn = cbs.onClosed;
        r.onClosed = [fn, ctx](void*) { fn(ctx); };
    }

    return r;
}

// ── 工厂辅助：C struct → C++ struct ──────────────────────────────────────

static LUMI::OnlineIatConfig toOnlineConfig(const IatOnlineConfigC& c)
{
    LUMI::OnlineIatConfig cfg;
    cfg.appId              = safeStr(c.app_id);
    cfg.apiKey             = safeStr(c.api_key);
    cfg.apiSecret          = safeStr(c.api_secret);
    cfg.serverUrl          = c.server_url ? c.server_url : "wss://iat-api.xfyun.cn/v2/iat";
    cfg.language           = c.language   ? c.language   : "zh_cn";
    cfg.accent             = c.accent     ? c.accent     : "mandarin";
    cfg.sampleRate         = c.sample_rate > 0 ? c.sample_rate : 16000;
    cfg.audioEncoding      = c.audio_encoding ? c.audio_encoding : "raw";
    cfg.scene              = mapScene(c.scene);
    cfg.customScene        = safeStr(c.custom_scene);
    cfg.enablePunctuation  = c.enable_punctuation   != 0;
    cfg.enablePartialResult= c.enable_partial_result != 0;
    cfg.enableWordTimestamp= c.enable_word_timestamp != 0;
    cfg.enableConfidence   = c.enable_confidence    != 0;
    cfg.useLLM             = c.use_llm              != 0;
    cfg.enableVad          = c.enable_vad           != 0;
    cfg.vadBos             = c.vad_bos > 0 ? c.vad_bos : 5000;
    cfg.vadEos             = c.vad_eos > 0 ? c.vad_eos : 1800;
    cfg.hotWords           = toWordVec(c.hot_words, c.hot_word_count);
    return cfg;
}

static LUMI::OfflineIatConfig toOfflineConfig(const IatOfflineConfigC& c)
{
    LUMI::OfflineIatConfig cfg;
    cfg.modelPath           = safeStr(c.model_path);
    cfg.language            = c.language ? c.language : "zh_cn";
    cfg.detectLanguage      = c.detect_language != 0;
    cfg.sampleRate          = c.sample_rate > 0 ? c.sample_rate : 16000;
    cfg.initialPrompt       = safeStr(c.initial_prompt);
    cfg.enablePunctuation   = c.enable_punctuation    != 0;
    cfg.enablePartialResult = c.enable_partial_result != 0;
    cfg.enableWordTimestamp = c.enable_word_timestamp != 0;
    cfg.enableConfidence    = c.enable_confidence     != 0;
    cfg.translate           = c.translate             != 0;
    cfg.enableVad           = c.enable_vad            != 0;
    cfg.vadModelPath        = safeStr(c.vad_model_path);
    cfg.hotWords            = toWordVec(c.hot_words, c.hot_word_count);
    cfg.strategy            = (c.decoding_strategy == IAT_DECODING_BEAM_SEARCH)
                              ? LUMI::OfflineIatConfig::DecodingStrategy::BeamSearch
                              : LUMI::OfflineIatConfig::DecodingStrategy::Greedy;
    cfg.beamSize            = c.beam_size > 0 ? c.beam_size : 5;
    cfg.numThreads          = c.num_threads;
    cfg.useGpu              = c.use_gpu != 0;
    return cfg;
}

// ── 句柄拆包辅助 ──────────────────────────────────────────────────────────

static inline IatSessionWrapper* unwrap(IatSessionHandle handle)
{
    return static_cast<IatSessionWrapper*>(handle);
}

// ════════════════════════════════════════════════════════════════════════════
// extern "C" 导出实现
// ════════════════════════════════════════════════════════════════════════════

extern "C" {

IatSessionHandle IatSession_CreateOnline(const IatOnlineConfigC* config,
                                          const IatCallbacksC*    callbacks,
                                          void*                   cb_context)
{
    if (!config || !callbacks) return nullptr;

    LUMI::OnlineIatConfig cppCfg = toOnlineConfig(*config);
    LUMI::IatCallbacks    cppCbs = wrapCallbacks(*callbacks, cb_context);

    auto session = LUMI::IatSession::create(cppCfg, cppCbs, cb_context);
    if (!session) return nullptr;

    auto* wrapper       = new IatSessionWrapper;
    wrapper->session    = std::move(session);
    wrapper->cCallbacks = *callbacks;
    wrapper->cbContext  = cb_context;
    return wrapper;
}

IatSessionHandle IatSession_CreateOffline(const IatOfflineConfigC* config,
                                           const IatCallbacksC*     callbacks,
                                           void*                    cb_context)
{
    if (!config || !callbacks) return nullptr;

    LUMI::OfflineIatConfig cppCfg = toOfflineConfig(*config);
    LUMI::IatCallbacks     cppCbs = wrapCallbacks(*callbacks, cb_context);

    auto session = LUMI::IatSession::create(cppCfg, cppCbs, cb_context);
    if (!session) return nullptr;

    auto* wrapper       = new IatSessionWrapper;
    wrapper->session    = std::move(session);
    wrapper->cCallbacks = *callbacks;
    wrapper->cbContext  = cb_context;
    return wrapper;
}

IatSessionHandle IatSession_CreateAuto(const IatOnlineConfigC*  online_config,
                                        const IatOfflineConfigC* offline_config,
                                        const IatCallbacksC*     callbacks,
                                        void*                    cb_context)
{
    if (!online_config || !offline_config || !callbacks) return nullptr;

    LUMI::OnlineIatConfig  onCfg  = toOnlineConfig(*online_config);
    LUMI::OfflineIatConfig offCfg = toOfflineConfig(*offline_config);
    LUMI::IatCallbacks     cppCbs = wrapCallbacks(*callbacks, cb_context);

    auto session = LUMI::IatSession::create(onCfg, offCfg, cppCbs, cb_context);
    if (!session) return nullptr;

    auto* wrapper       = new IatSessionWrapper;
    wrapper->session    = std::move(session);
    wrapper->cCallbacks = *callbacks;
    wrapper->cbContext  = cb_context;
    return wrapper;
}

void IatSession_Destroy(IatSessionHandle handle)
{
    delete unwrap(handle);
}

int IatSession_Start(IatSessionHandle handle)
{
    IatSessionWrapper* w = unwrap(handle);
    if (!w || !w->session) return -1;
    return w->session->start();
}

int IatSession_Stop(IatSessionHandle handle)
{
    IatSessionWrapper* w = unwrap(handle);
    if (!w || !w->session) return -1;
    return w->session->stop();
}

int IatSession_Cancel(IatSessionHandle handle)
{
    IatSessionWrapper* w = unwrap(handle);
    if (!w || !w->session) return -1;
    return w->session->cancel();
}

int IatSession_WriteAudio(IatSessionHandle handle,
                           int              data_status,
                           const void*      data,
                           int              len)
{
    IatSessionWrapper* w = unwrap(handle);
    if (!w || !w->session) return -1;
    return w->session->writeAudio(mapDataStatus(data_status), data,
                                  static_cast<size_t>(len));
}

int IatSession_WriteAudioF32(IatSessionHandle handle,
                              int              data_status,
                              const float*     samples,
                              int              count)
{
    IatSessionWrapper* w = unwrap(handle);
    if (!w || !w->session) return -1;
    return w->session->writeAudioF32(mapDataStatus(data_status), samples,
                                     static_cast<size_t>(count));
}

int IatSession_SetHotWords(IatSessionHandle handle,
                            const char**     words,
                            int              count)
{
    IatSessionWrapper* w = unwrap(handle);
    if (!w || !w->session) return -1;
    return w->session->setHotWords(toWordVec(words, count));
}

int IatSession_SetScene(IatSessionHandle handle,
                         IatSceneC        scene,
                         const char*      custom)
{
    IatSessionWrapper* w = unwrap(handle);
    if (!w || !w->session) return -1;
    return w->session->setScene(mapScene(scene), safeStr(custom));
}

int IatSession_SetInitialPrompt(IatSessionHandle handle,
                                 const char*      prompt)
{
    IatSessionWrapper* w = unwrap(handle);
    if (!w || !w->session) return -1;
    return w->session->setInitialPrompt(safeStr(prompt));
}

int IatSession_GetState(IatSessionHandle handle)
{
    IatSessionWrapper* w = unwrap(handle);
    if (!w || !w->session) return IAT_STATE_ERROR;
    return static_cast<int>(w->session->getState());
}

int IatSession_GetMode(IatSessionHandle handle)
{
    IatSessionWrapper* w = unwrap(handle);
    if (!w || !w->session) return IAT_MODE_OFFLINE;
    return static_cast<int>(w->session->getMode());
}

void IatSession_GetSessionId(IatSessionHandle handle,
                              char*            buf,
                              int              buf_len)
{
    if (!buf || buf_len <= 0) return;
    buf[0] = '\0';

    IatSessionWrapper* w = unwrap(handle);
    if (!w || !w->session) return;

    const std::string& id = w->session->getSessionId();
    int copy_len = static_cast<int>(id.size());
    if (copy_len >= buf_len) copy_len = buf_len - 1;
    memcpy(buf, id.c_str(), static_cast<size_t>(copy_len));
    buf[copy_len] = '\0';
}

} /* extern "C" */
