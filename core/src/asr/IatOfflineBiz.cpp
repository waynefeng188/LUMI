//
//  IatOfflineBiz.cpp
//  LUMI
//

#include "IatOfflineBiz.h"
#include "IatOfflineImpl.h"
#include "BizDefine.h"
#include "LUMIUtils.h"
#include "LUMIErrorCode.h"
#include "LUMIThread.h"
#include "rbuffer.h"
#include "json/json.h"
#include <string>
#include <cstdio>

namespace LUMI {

// ── 将 OfflineIatConfig 序列化为 JSON 参数串 ─────────────────────────────────
static std::string buildOfflineParams(const OfflineIatConfig& cfg)
{
    Json::Value root;
    root["model_path"]            = cfg.modelPath;
    root["language"]              = cfg.language;
    root["detect_language"]       = cfg.detectLanguage;
    root["sample_rate"]           = cfg.sampleRate;
    root["enable_punctuation"]    = cfg.enablePunctuation;
    root["enable_partial_result"] = cfg.enablePartialResult;
    root["token_timestamps"]      = cfg.enableWordTimestamp;
    root["enable_confidence"]     = cfg.enableConfidence;
    root["translate"]             = cfg.translate;
    root["initial_prompt"]        = cfg.initialPrompt;
    root["vad_enable"]            = cfg.enableVad;
    root["vad_model_path"]        = cfg.vadModelPath;
    root["decoding_strategy"]     = (cfg.strategy == OfflineIatConfig::DecodingStrategy::BeamSearch)
                                    ? "beam_search" : "greedy";
    root["beam_size"]             = cfg.beamSize;
    root["num_threads"]           = cfg.numThreads;
    root["use_gpu"]               = cfg.useGpu;
    if (!cfg.hotWords.empty())
    {
        Json::Value hwArray(Json::arrayValue);
        for (const auto& w : cfg.hotWords)
            hwArray.append(w);
        root["hot_words"] = hwArray;
    }
    Json::StreamWriterBuilder writer;
    return Json::writeString(writer, root);
}

// ── 构造函数 ──────────────────────────────────────────────────────────────────
IatOfflineBiz::IatOfflineBiz(const OfflineIatConfig& cfg,
                              const IatCallbacks& callbacks,
                              void* cbContext)
: mpIatOfflineImpl(nullptr)
, mCallbacks(callbacks)
, mCallbackCtx(cbContext)
, mParams(buildOfflineParams(cfg))
, mState(IatSessionState::Idle)
{
}

IatOfflineBiz::~IatOfflineBiz()
{
    if (mpIatOfflineImpl != nullptr)
    {
        delete mpIatOfflineImpl;
        mpIatOfflineImpl = nullptr;
    }
}

// ── IatSession::start() ──────────────────────────────────────────────────────
int IatOfflineBiz::start()
{
    // 生成会话 ID
    char csid[65] = {0};
    std::sprintf(csid, "%p", static_cast<void*>(this));
    mCsid = "cofl1";
    mCsid.append(csid);

    mState = IatSessionState::Connecting;

    SessionBeginMsg* ssbMsg = nullptr;
    ThreadQueMsg* ssbThreadMsg = nullptr;
    int ret = LUMI_SUCCESS;

    do
    {
        mpIatOfflineImpl = IatOfflineImpl::create();
        if (mpIatOfflineImpl == nullptr)
        {
            ret = LUMI_ERROR_CREATE_HANDLE;
            break;
        }

        // 将 IatCallbacks 包装为单一 LUMICallback 注册到引擎
        LUMICallback wrappedCb = [this](void* ctx, const Event& event) {
            switch (event.getEvtType()) {
            case EVT_RESULT: {
                const EventData& d = event.getEventData();
                std::string text(d.getData() ? d.getData() : "", d.getDataLen());
                if (d.getResultStatus() == RS_INCOMPLETE) {
                    if (mCallbacks.onPartialResult) mCallbacks.onPartialResult(ctx, text);
                } else if (d.getResultStatus() == RS_COMPLETE) {
                    if (mCallbacks.onFinalResult) mCallbacks.onFinalResult(ctx, text);
                }
                break;
            }
            case EVT_ERROR:
                if (mCallbacks.onError)
                    mCallbacks.onError(ctx, event.getCode(), event.getDescription());
                break;
            default:
                break;
            }
        };
        mpIatOfflineImpl->registerCallback(wrappedCb, mCallbackCtx);

        ssbMsg = new (std::nothrow) SessionBeginMsg(mParams);
        if (ssbMsg == nullptr) { ret = LUMI_ERROR_OUT_OF_MEMORY; break; }

        ssbThreadMsg = new (std::nothrow) ThreadQueMsg(
            IAT_OFFLINE_MSG_SSB, (void*)ssbMsg, nullptr, SessionBeginMsgDone, (void*)ssbMsg);
        if (ssbThreadMsg == nullptr) { ret = LUMI_ERROR_OUT_OF_MEMORY; break; }

        if ((ret = mpIatOfflineImpl->getWorkThread()->postMsg(ssbThreadMsg)) != LUMI_SUCCESS)
            break;

        std::unique_lock<std::mutex> lk(ssbMsg->lock);
        auto waitRet = ssbMsg->cv.wait_for(lk, std::chrono::seconds(30));
        if (waitRet == std::cv_status::timeout) { ret = LUMI_ERROR_TIME_OUT; break; }
        ret = ssbMsg->retcode;

        SessionBeginMsgRelease(ssbMsg);

        mState = (ret == LUMI_SUCCESS) ? IatSessionState::Running : IatSessionState::Error;
        if (ret == LUMI_SUCCESS && mCallbacks.onStarted)
            mCallbacks.onStarted(mCallbackCtx);
        return ret;

    } while(0);

    mState = IatSessionState::Error;
    if (ssbThreadMsg != nullptr) { delete ssbMsg; delete ssbThreadMsg; }
    else if (ssbMsg != nullptr)  { delete ssbMsg; }
    if (mpIatOfflineImpl != nullptr)
    {
        delete mpIatOfflineImpl;
        mpIatOfflineImpl = nullptr;
    }
    return ret;
}

// ── IatSession::stop() ───────────────────────────────────────────────────────
int IatOfflineBiz::stop()
{
    if (mState == IatSessionState::Idle)
        return LUMI_SUCCESS;
    mState = IatSessionState::Closing;

    int ret = LUMI_SUCCESS;
    if (mpIatOfflineImpl != nullptr)
        ret = mpIatOfflineImpl->sessionEnd();
    else
        ret = LUMI_ERROR_INSTANCE_NOT_START;

    if (mCallbacks.onClosed)
        mCallbacks.onClosed(mCallbackCtx);

    mState = IatSessionState::Idle;
    return ret;
}

// ── IatSession::cancel() ─────────────────────────────────────────────────────
int IatOfflineBiz::cancel()
{
    if (mState == IatSessionState::Idle)
        return LUMI_SUCCESS;
    mState = IatSessionState::Idle;
    if (mpIatOfflineImpl != nullptr)
    {
        mpIatOfflineImpl->registerCallback([](void*, const Event&) {}, nullptr);
        mpIatOfflineImpl->sessionEnd();
    }
    return LUMI_SUCCESS;
}

// ── IatSession::writeAudio() ─────────────────────────────────────────────────
int IatOfflineBiz::writeAudio(DataStatus ds, const void* data, size_t len)
{
    if (mState != IatSessionState::Running)
        return LUMI_ERROR_INVALID_OPERATION;

    int ret = LUMI_SUCCESS;
    rbuffer* audioData = nullptr;
    AudioWriteMsg* auwMsg = nullptr;
    ThreadQueMsg* auwThreadMsg = nullptr;

    do
    {
        if (data == nullptr && len > 0) { ret = LUMI_ERROR_INVALID_PARA; break; }
        if (mpIatOfflineImpl == nullptr) { ret = LUMI_ERROR_INSTANCE_NOT_START; break; }
        if (mpIatOfflineImpl->getBizStatus() < IAT_OFFLINE_MSG_SSB)
        {
            ret = LUMI_ERROR_INVALID_OPERATION;
            break;
        }

        audioData = rbuffer_new((unsigned int)len);
        if (audioData == nullptr) { ret = LUMI_ERROR_NO_ENOUGH_BUFFER; break; }
        rbuffer_write(audioData, data, (unsigned int)len);

        auwMsg = new (std::nothrow) AudioWriteMsg(audioData, ds);
        if (auwMsg == nullptr) { ret = LUMI_ERROR_OUT_OF_MEMORY; break; }

        auwThreadMsg = new (std::nothrow) ThreadQueMsg(
            IAT_OFFLINE_MSG_AUDIO_WRITE, (void*)auwMsg, AudioDataRelease, nullptr, nullptr);
        if (auwThreadMsg == nullptr) { ret = LUMI_ERROR_OUT_OF_MEMORY; break; }

        if ((ret = mpIatOfflineImpl->getWorkThread()->postMsg(auwThreadMsg)) != LUMI_SUCCESS)
            break;

    } while(0);

    if (ret != LUMI_SUCCESS)
    {
        if (audioData != nullptr) rbuffer_release(audioData);
        if (auwThreadMsg != nullptr) { delete auwMsg; delete auwThreadMsg; }
        else if (auwMsg != nullptr)  { delete auwMsg; }
    }
    else
    {
        ret = mpIatOfflineImpl->getErrorCode();
    }
    return ret;
}

// ── IatSession::writeAudioF32() ──────────────────────────────────────────────
int IatOfflineBiz::writeAudioF32(DataStatus ds, const float* samples, size_t n)
{
    if (mpIatOfflineImpl == nullptr)
        return LUMI_ERROR_INSTANCE_NOT_START;
    if (mState != IatSessionState::Running)
        return LUMI_ERROR_INVALID_OPERATION;
    return mpIatOfflineImpl->audioWriteF32(ds, samples, n);
}

// ── IatSession::setHotWords() ────────────────────────────────────────────────
int IatOfflineBiz::setHotWords(const std::vector<std::string>& words)
{
    std::string prompt;
    for (size_t i = 0; i < words.size(); ++i)
    {
        if (i > 0) prompt += " ";
        prompt += words[i];
    }
    return setInitialPrompt(prompt);
}

// ── IatSession::setScene() ───────────────────────────────────────────────────
int IatOfflineBiz::setScene(IatScene scene, const std::string& custom)
{
    std::string prefix;
    switch (scene) {
    case IatScene::Medical:         prefix = "以下是医学会议记录：";   break;
    case IatScene::Finance:         prefix = "以下是金融领域对话：";   break;
    case IatScene::Law:             prefix = "以下是法律庭审记录：";   break;
    case IatScene::Education:       prefix = "以下是课堂教学内容：";   break;
    case IatScene::CustomerService: prefix = "以下是客服对话记录：";   break;
    case IatScene::Meeting:         prefix = "以下是会议纪要记录：";   break;
    case IatScene::Broadcast:       prefix = "以下是广播新闻内容：";   break;
    case IatScene::Custom:          prefix = custom;                   break;
    default:                                                           break;
    }
    return setInitialPrompt(prefix);
}

// ── IatSession::setInitialPrompt() ───────────────────────────────────────────
int IatOfflineBiz::setInitialPrompt(const std::string& prompt)
{
    if (mpIatOfflineImpl == nullptr)
        return LUMI_ERROR_INSTANCE_NOT_START;
    mpIatOfflineImpl->setInitialPrompt(prompt);
    return LUMI_SUCCESS;
}

// ── IatSession::setSpeakerDiarization() ──────────────────────────────────────
int IatOfflineBiz::setSpeakerDiarization(const SpeakerDiarizationConfig& /*config*/)
{
    return LUMI_ERROR_UNSUPPORTED;
}

// ── IatSession::getState() ───────────────────────────────────────────────────
IatSessionState IatOfflineBiz::getState() const
{
    return mState.load();
}

// ── IatSession::getSessionId() ───────────────────────────────────────────────
std::string IatOfflineBiz::getSessionId() const
{
    return mCsid;
}

}
