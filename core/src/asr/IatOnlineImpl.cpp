#include "IatOnlineImpl.h"

#include "BizDefine.h"
#include "LUMIErrorCode.h"
#include "LUMIThread.h"

namespace LUMI {

namespace {
int OnlineWorkerEntry(void* ctx) {
    auto* impl = static_cast<IatOnlineImpl*>(ctx);
    if (impl == nullptr || impl->getWorkThread() == nullptr) {
        return -1;
    }

    int waitIds[] = {
        IAT_ONLINE_MSG_SSB,
        IAT_ONLINE_MSG_AUDIO_WRITE,
        IAT_ONLINE_MSG_SSE,
        IAT_ONLINE_MSG_EXIT,
    };

    bool running = true;
    while (running) {
        ThreadQueMsg* msg = impl->getWorkThread()->waitMsg(waitIds, sizeof(waitIds) / sizeof(waitIds[0]), 1);
        if (msg == nullptr) {
            continue;
        }

        switch (msg->mMsgID) {
        case IAT_ONLINE_MSG_SSB: {
            auto* ssb = static_cast<SessionBeginMsg*>(msg->mMsgData);
            if (ssb != nullptr) {
                ssb->retcode = impl->sessionBegin(ssb->bizParam);
            }
            break;
        }
        case IAT_ONLINE_MSG_AUDIO_WRITE: {
            auto* aw = static_cast<AudioWriteMsg*>(msg->mMsgData);
            if (aw != nullptr) {
                impl->audioWrite(aw->dataStatus, aw->audioData);
            }
            break;
        }
        case IAT_ONLINE_MSG_SSE:
            impl->sessionEnd();
            break;
        case IAT_ONLINE_MSG_EXIT:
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

IatOnlineImpl* IatOnlineImpl::create() {
    auto* impl = new (std::nothrow) IatOnlineImpl();
    if (impl == nullptr) {
        return nullptr;
    }

    Thread* thread = Thread::create("iat_online");
    if (thread == nullptr) {
        delete impl;
        return nullptr;
    }

    impl->setWorkThread(thread);
    if (thread->run(OnlineWorkerEntry, impl) != 0) {
        Thread::release(thread);
        impl->setWorkThread(nullptr);
        delete impl;
        return nullptr;
    }

    return impl;
}

IatOnlineImpl::IatOnlineImpl(LUMI::Thread* thread)
    : mpWsClient(nullptr)
    , mResultStatus(RS_INCOMPLETE)
    , mPtt(1)
    , mNunum(1)
    , mSpeexSize(0)
    , mSampleRate(16000)
    , mbVadEnable(false)
    , mVadBos(5000)
    , mVadEos(1800)
    , mVadState(0)
    , mbNeedEncode(false)
    , mAudioCodecQuality(0)
    , mpAudioEncoder(nullptr)
    , mCodecOneFrameLen(0)
    , mbIsFirstAudio(true)
    , mbIsLastAudio(false)
    , mbUseLLM(false)
    , mAudioSeq(0)
    , mErrorCode(LUMI_SUCCESS)
    , mBizStatus(IAT_ONLINE_BS_ORIGIN)
    , mpWorkThread(thread)
    , mpCallback(nullptr)
    , mpCallbackContext(nullptr) {
}

int IatOnlineImpl::sessionBegin(const std::string& /*params*/) {
    mErrorCode = LUMI_SUCCESS;
    mErrorDesc.clear();
    setBizStatus(IAT_ONLINE_BS_SESSION_BEGIN);
    mbIsFirstAudio = true;
    mbIsLastAudio = false;
    return LUMI_SUCCESS;
}

int IatOnlineImpl::audioWrite(DataStatus ds, rbuffer* /*data*/) {
    setBizStatus(IAT_ONLINE_BS_AUDIO_WRITE);
    if (ds == DS_END || ds == DS_ONESHOT) {
        if (mpCallback) {
            mpCallback(mpCallbackContext, Event::makeResult("", RS_COMPLETE));
        }
    } else if (mpCallback) {
        mpCallback(mpCallbackContext, Event::makeResult("", RS_INCOMPLETE));
    }
    return LUMI_SUCCESS;
}

int IatOnlineImpl::sessionEnd() {
    setBizStatus(IAT_ONLINE_BS_SESSION_END);
    return LUMI_SUCCESS;
}

int IatOnlineImpl::getResult() {
    return LUMI_SUCCESS;
}

void IatOnlineImpl::registerCallback(LUMICallback fn, void* ctx) {
    mpCallback = std::move(fn);
    mpCallbackContext = ctx;
}

void IatOnlineImpl::processResult(rbuffer* /*data*/) {
}

void IatOnlineImpl::processError(int code, std::string desc) {
    mErrorCode = code;
    mErrorDesc = std::move(desc);
    if (mpCallback) {
        mpCallback(mpCallbackContext, Event::makeError(mErrorCode, mErrorDesc));
    }
}

int IatOnlineImpl::checkIatParam(std::string& /*params*/) {
    return LUMI_SUCCESS;
}

void IatOnlineImpl::vadStateProc(int /*epsStat*/) {
}

void IatOnlineImpl::processEncodedAudio(int /*stat*/, int /*size*/) {
}

void IatOnlineImpl::sendAudio(DataStatus /*ds*/, rbuffer* /*data*/) {
}

std::string IatOnlineImpl::assembleAudioMessage(DataStatus /*ds*/, const std::string& /*base64data*/, bool /*useLLM*/) {
    return std::string();
}

} // namespace LUMI
