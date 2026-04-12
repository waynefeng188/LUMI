#include "IatOfflineImpl.h"

#include "BizDefine.h"
#include "LUMIErrorCode.h"
#include "LUMIThread.h"

#include <algorithm>

namespace LUMI {

namespace {
int OfflineWorkerEntry(void* ctx) {
    auto* impl = static_cast<IatOfflineImpl*>(ctx);
    if (impl == nullptr || impl->getWorkThread() == nullptr) {
        return -1;
    }

    int waitIds[] = {
        IAT_OFFLINE_MSG_SSB,
        IAT_OFFLINE_MSG_AUDIO_WRITE,
        IAT_OFFLINE_MSG_SSE,
        IAT_OFFLINE_MSG_EXIT,
    };

    bool running = true;
    while (running) {
        ThreadQueMsg* msg = impl->getWorkThread()->waitMsg(waitIds, sizeof(waitIds) / sizeof(waitIds[0]), 1);
        if (msg == nullptr) {
            continue;
        }

        switch (msg->mMsgID) {
        case IAT_OFFLINE_MSG_SSB: {
            auto* ssb = static_cast<SessionBeginMsg*>(msg->mMsgData);
            if (ssb != nullptr) {
                ssb->retcode = impl->sessionBegin(ssb->bizParam);
            }
            break;
        }
        case IAT_OFFLINE_MSG_AUDIO_WRITE: {
            auto* aw = static_cast<AudioWriteMsg*>(msg->mMsgData);
            if (aw != nullptr) {
                impl->audioWrite(aw->dataStatus, aw->audioData);
            }
            break;
        }
        case IAT_OFFLINE_MSG_SSE:
            impl->sessionEnd();
            break;
        case IAT_OFFLINE_MSG_EXIT:
            running = false;
            break;
        default:
            break;
        }

        msg->MsgDoneAndFree();
    }

    return 0;
}
} // namespace

IatOfflineImpl* IatOfflineImpl::create() {
    auto* impl = new (std::nothrow) IatOfflineImpl();
    if (impl == nullptr) {
        return nullptr;
    }

    Thread* thread = Thread::create("iat_offline");
    if (thread == nullptr) {
        delete impl;
        return nullptr;
    }

    impl->setWorkThread(thread);
    if (thread->run(OfflineWorkerEntry, impl) != 0) {
        Thread::release(thread);
        impl->setWorkThread(nullptr);
        delete impl;
        return nullptr;
    }

    return impl;
}

IatOfflineImpl::IatOfflineImpl(LUMI::Thread* thread)
    : mpWhisperCtx(nullptr)
    , mNumThreads(0)
    , mDecodingStrategy(IAT_DECODING_GREEDY)
    , mbTokenTimestamps(false)
    , mbTranslate(false)
    , mbEnablePunctuation(true)
    , mbEnablePartialResult(true)
    , mbEnableConfidence(false)
    , mSampleRate(16000)
    , mbVadEnable(false)
    , mErrorCode(LUMI_SUCCESS)
    , mBizStatus(IAT_OFFLINE_BS_ORIGIN)
    , mpWorkThread(thread)
    , mpCallback(nullptr)
    , mpCallbackContext(nullptr) {
}

IatOfflineImpl::~IatOfflineImpl() {
    if (mpWorkThread != nullptr && mpWorkThread->getState() == Thread::THREAD_STATE_RUN) {
        auto* exitMsg = new (std::nothrow) ThreadQueMsg(IAT_OFFLINE_MSG_EXIT, nullptr, nullptr, nullptr, nullptr);
        if (exitMsg != nullptr) {
            mpWorkThread->postMsg(exitMsg);
        }
        mpWorkThread->stop();
    }
    if (mpWorkThread != nullptr && mpWorkThread->getState() == Thread::THREAD_STATE_IDLE) {
        Thread::release(mpWorkThread);
    }
    mpWorkThread = nullptr;
}

int IatOfflineImpl::sessionBegin(const std::string& /*params*/) {
    mErrorCode = LUMI_SUCCESS;
    mErrorDesc.clear();
    setBizStatus(IAT_OFFLINE_BS_SESSION_BEGIN);
    return LUMI_SUCCESS;
}

int IatOfflineImpl::sessionEnd() {
    setBizStatus(IAT_OFFLINE_BS_SESSION_END);
    return LUMI_SUCCESS;
}

int IatOfflineImpl::audioWrite(DataStatus ds, rbuffer* data) {
    if (data == nullptr) {
        return appendAndTrigger(ds, nullptr, 0);
    }

    const size_t bytes = static_cast<size_t>(rbuffer_datasize(data));
    if (bytes == 0) {
        return appendAndTrigger(ds, nullptr, 0);
    }

    const size_t nSamples = bytes / sizeof(int16_t);
    if (nSamples == 0) {
        return appendAndTrigger(ds, nullptr, 0);
    }

    std::vector<int16_t> pcm(nSamples, 0);
    rbuffer_read(data, pcm.data(), bytes);

    std::vector<float> f32(nSamples, 0.0f);
    for (size_t i = 0; i < nSamples; ++i) {
        f32[i] = static_cast<float>(pcm[i]) / 32768.0f;
    }

    return appendAndTrigger(ds, f32.data(), f32.size());
}

int IatOfflineImpl::audioWriteF32(DataStatus ds, const float* samples, size_t nSamples) {
    return appendAndTrigger(ds, samples, nSamples);
}

void IatOfflineImpl::registerCallback(LUMICallback fn, void* ctx) {
    mpCallback = std::move(fn);
    mpCallbackContext = ctx;
}

void IatOfflineImpl::processResult(const std::string& result, ResultStatus status) {
    if (mpCallback) {
        mpCallback(mpCallbackContext, Event::makeResult(result, status));
    }
}

void IatOfflineImpl::processSegmentResult(struct whisper_context* /*ctx*/, int /*segIdx*/, ResultStatus status) {
    processResult("", status);
}

void IatOfflineImpl::processError(int code, const std::string& desc) {
    mErrorCode = code;
    mErrorDesc = desc;
    if (mpCallback) {
        mpCallback(mpCallbackContext, Event::makeError(code, desc));
    }
}

int IatOfflineImpl::loadModel(const std::string& modelPath) {
    mModelPath = modelPath;
    return LUMI_SUCCESS;
}

int IatOfflineImpl::runInference() {
    if (mbEnablePartialResult) {
        processResult("", RS_INCOMPLETE);
    }
    processResult("", RS_COMPLETE);
    return LUMI_SUCCESS;
}

int IatOfflineImpl::appendAndTrigger(DataStatus ds, const float* samples, size_t nSamples) {
    if (samples != nullptr && nSamples > 0) {
        mAudioBuffer.insert(mAudioBuffer.end(), samples, samples + nSamples);
        setBizStatus(IAT_OFFLINE_BS_AUDIO_WRITE);
    }

    if (ds == DS_END || ds == DS_ONESHOT) {
        int ret = runInference();
        mAudioBuffer.clear();
        return ret;
    }
    return LUMI_SUCCESS;
}

} // namespace LUMI
