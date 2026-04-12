//
//  IatBiz.cpp
//  LUMI
//

#include "IatOnlineBiz.h"
#include "IatOnlineImpl.h"
#include "BizDefine.h"
#include "LUMIUtils.h"
#include "LUMIErrorCode.h"
#include "LUMIThread.h"
#include "rbuffer.h"
#include "json/json.h"
#include <string>
#include <algorithm>
#include <vector>
#include <cstdio>

namespace LUMI {

// ── 将 IatConfig 序列化为 JSON 字符串（供 IatOnlineImpl::sessionBegin 解析）──
static std::string serializeIatConfig(const IatConfig& cfg)
{
	Json::Value root;
	root["app_id"]     = cfg.appId;
	root["APIKey"]     = cfg.apiKey;
	root["APISecret"]  = cfg.apiSecret;
	root["sample_rate"]= cfg.sampleRate;
	root["language"]   = cfg.language;
	root["accent"]     = cfg.accent;
	root["aue"]        = cfg.audioEncoding;
	root["ptt"]        = cfg.enablePunctuation ? 1 : 0;
	root["vad_enable"] = cfg.enableVad;
	root["vad_bos"]    = cfg.vadBos;
	root["vad_eos"]    = cfg.vadEos;
	root["use_llm"]    = cfg.useLLM;
	if (!cfg.serverUrl.empty())
		root["server_url"] = cfg.serverUrl;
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

// ── 将 IatCallbacks 包装为单一 LUMICallback ──────────────────────────────────
static LUMICallback wrapIatCallbacks(const IatCallbacks& cbs)
{
	return [cbs](void* ctx, const Event& event) {
		switch (event.getEvtType()) {
		case EVT_RESULT: {
			const EventData& d = event.getEventData();
			std::string text(d.getData() ? d.getData() : "", d.getDataLen());
			if (d.getResultStatus() == RS_INCOMPLETE) {
				if (cbs.onPartialResult) cbs.onPartialResult(ctx, text);
			} else if (d.getResultStatus() == RS_COMPLETE) {
				if (cbs.onFinalResult) cbs.onFinalResult(ctx, text);
			}
			break;
		}
		case EVT_ERROR:
			if (cbs.onError)
				cbs.onError(ctx, event.getCode(), event.getDescription());
			break;
		default:
			break;
		}
	};
}

// ── 将 OnlineIatConfig 转换为 IatConfig ──────────────────────────────────────
static IatConfig onlineConfigToIatConfig(const OnlineIatConfig& cfg)
{
	IatConfig c;
	c.appId               = cfg.appId;
	c.apiKey              = cfg.apiKey;
	c.apiSecret           = cfg.apiSecret;
	c.serverUrl           = cfg.serverUrl;
	c.sampleRate          = cfg.sampleRate;
	c.audioEncoding       = cfg.audioEncoding;
	c.language            = cfg.language;
	c.accent              = cfg.accent;
	c.enablePunctuation   = cfg.enablePunctuation;
	c.enablePartialResult = cfg.enablePartialResult;
	c.useLLM              = cfg.useLLM;
	c.enableVad           = cfg.enableVad;
	c.vadBos              = cfg.vadBos;
	c.vadEos              = cfg.vadEos;
	c.hotWords            = cfg.hotWords;
	return c;
}

// ── 构造函数 ──────────────────────────────────────────────────────────────────
IatOnlineBiz::IatOnlineBiz(const OnlineIatConfig& cfg,
                            const IatCallbacks& callbacks,
                            void* cbContext)
: mpIatImpl(nullptr)
, mTypedCallbacks(callbacks)
, mTypedCbContext(cbContext)
, mParams(serializeIatConfig(onlineConfigToIatConfig(cfg)))
, mState(IatSessionState::Idle)
, mScene(cfg.scene)
, mCustomScene(cfg.customScene)
, mDiarization(cfg.diarization)
{
}

// ── IatSession::start() ──────────────────────────────────────────────────────
int IatOnlineBiz::start()
{
	// 生成会话 ID
	char csid[65] = {0};
	std::sprintf(csid, "%p", static_cast<void*>(this));
	mCsid = "cisr1";
	mCsid.append(csid);

	mState = IatSessionState::Connecting;

	SessionBeginMsg* ssbMsg = nullptr;
	ThreadQueMsg* ssbThreadMsg = nullptr;
	int ret = LUMI_SUCCESS;
	do
	{
		mpIatImpl = IatOnlineImpl::create();
		if (mpIatImpl == nullptr)
		{
			ret = LUMI_ERROR_OUT_OF_MEMORY;
			break;
		}

		mpIatImpl->registerCallback(wrapIatCallbacks(mTypedCallbacks), mTypedCbContext);

		ssbMsg = new (std::nothrow) SessionBeginMsg(mParams);
		if (ssbMsg == nullptr)
		{
			ret = LUMI_ERROR_OUT_OF_MEMORY;
			break;
		}
		ssbThreadMsg = new (std::nothrow) ThreadQueMsg(IAT_ONLINE_MSG_SSB, (void*)ssbMsg, nullptr, SessionBeginMsgDone, (void*)ssbMsg);
		if (ssbThreadMsg == nullptr)
		{
			ret = LUMI_ERROR_OUT_OF_MEMORY;
			break;
		}

		if ((ret = mpIatImpl->getWorkThread()->postMsg(ssbThreadMsg)) != LUMI_SUCCESS)
			break;

		std::unique_lock<std::mutex> lk(ssbMsg->lock);
		ssbMsg->cv.wait_for(lk, std::chrono::seconds(0x7fffffff));
		ret = ssbMsg->retcode;

		SessionBeginMsgRelease(ssbMsg);

		mState = (ret == LUMI_SUCCESS) ? IatSessionState::Running : IatSessionState::Error;
		if (ret == LUMI_SUCCESS && mTypedCallbacks.onStarted)
			mTypedCallbacks.onStarted(mTypedCbContext);
		return ret;
	} while(0);

	mState = IatSessionState::Error;
	if (ssbThreadMsg != nullptr)
	{
		delete ssbMsg;
		delete ssbThreadMsg;
	}
	else if (ssbMsg != nullptr)
	{
		delete ssbMsg;
	}
	if (mpIatImpl != nullptr)
	{
		delete mpIatImpl;
		mpIatImpl = nullptr;
	}
	return ret;
}

// ── IatSession::stop() ───────────────────────────────────────────────────────
int IatOnlineBiz::stop()
{
	if (mState == IatSessionState::Idle)
		return LUMI_SUCCESS;
	mState = IatSessionState::Closing;

	int ret = 0;
	if (mpIatImpl != nullptr)
		ret = mpIatImpl->sessionEnd();

	if (mTypedCallbacks.onClosed)
		mTypedCallbacks.onClosed(mTypedCbContext);

	mState = IatSessionState::Idle;
	return ret;
}

// ── IatSession::cancel() ─────────────────────────────────────────────────────
int IatOnlineBiz::cancel()
{
	if (mState == IatSessionState::Idle)
		return LUMI_SUCCESS;
	mState = IatSessionState::Idle;
	if (mpIatImpl != nullptr)
	{
		mpIatImpl->registerCallback([](void*, const Event&) {}, nullptr);
		mpIatImpl->sessionEnd();
	}
	return LUMI_SUCCESS;
}

// ── IatSession::writeAudio() ─────────────────────────────────────────────────
int IatOnlineBiz::writeAudio(DataStatus ds, const void* data, size_t len)
{
	if (mState != IatSessionState::Running)
		return LUMI_ERROR_INVALID_OPERATION;

	int ret = 0;
	rbuffer* audioData = nullptr;
	AudioWriteMsg* auwMsg = nullptr;
	ThreadQueMsg* auwThreadMsg = nullptr;

	do
	{
		if (mpIatImpl->getBizStatus() < IAT_ONLINE_MSG_SSB)
		{
			ret = LUMI_ERROR_INVALID_OPERATION;
			break;
		}
		audioData = rbuffer_new((unsigned int)len);
		if (audioData == nullptr) { ret = LUMI_ERROR_OUT_OF_MEMORY; break; }
		rbuffer_write(audioData, data, (unsigned int)len);

		auwMsg = new (std::nothrow) AudioWriteMsg(audioData, ds);
		if (auwMsg == nullptr) { ret = LUMI_ERROR_OUT_OF_MEMORY; break; }

		auwThreadMsg = new (std::nothrow) ThreadQueMsg(IAT_ONLINE_MSG_AUDIO_WRITE, (void*)auwMsg, AudioDataRelease, nullptr, nullptr);
		if (auwThreadMsg == nullptr) { ret = LUMI_ERROR_OUT_OF_MEMORY; break; }

		if ((ret = mpIatImpl->getWorkThread()->postMsg(auwThreadMsg)) != LUMI_SUCCESS)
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
		ret = mpIatImpl->getErrorCode();
	}
	return ret;
}

// ── IatSession::writeAudioF32() ──────────────────────────────────────────────
int IatOnlineBiz::writeAudioF32(DataStatus ds, const float* samples, size_t n)
{
	if (samples == nullptr && n > 0)
		return LUMI_ERROR_INVALID_PARA;
	if (mState != IatSessionState::Running)
		return LUMI_ERROR_INVALID_OPERATION;

	std::vector<int16_t> pcm(n);
	for (size_t i = 0; i < n; ++i)
	{
		float v = std::max(-1.0f, std::min(1.0f, samples[i]));
		pcm[i]  = static_cast<int16_t>(v * 32767.0f);
	}
	return writeAudio(ds, pcm.data(), n * sizeof(int16_t));
}

// ── IatSession::setHotWords() ────────────────────────────────────────────────
int IatOnlineBiz::setHotWords(const std::vector<std::string>& words)
{
	Json::Value  root;
	Json::Reader reader;
	if (reader.parse(mParams, root))
	{
		Json::Value hwArray(Json::arrayValue);
		for (const auto& w : words)
			hwArray.append(w);
		root["hot_words"] = hwArray;
		Json::StreamWriterBuilder writer;
		mParams = Json::writeString(writer, root);
	}
	return LUMI_SUCCESS;
}

// ── IatSession::setScene() ───────────────────────────────────────────────────
int IatOnlineBiz::setScene(IatScene scene, const std::string& custom)
{
	mScene       = scene;
	mCustomScene = custom;
	return LUMI_SUCCESS;
}

// ── IatSession::setInitialPrompt() ───────────────────────────────────────────
int IatOnlineBiz::setInitialPrompt(const std::string& /*prompt*/)
{
	return LUMI_SUCCESS;
}

// ── IatSession::setSpeakerDiarization() ──────────────────────────────────────
int IatOnlineBiz::setSpeakerDiarization(const SpeakerDiarizationConfig& config)
{
	mDiarization = config;
	return LUMI_SUCCESS;
}

// ── IatSession::getState() ───────────────────────────────────────────────────
IatSessionState IatOnlineBiz::getState() const
{
	return mState.load();
}

// ── IatSession::getSessionId() ───────────────────────────────────────────────
std::string IatOnlineBiz::getSessionId() const
{
	return mCsid;
}

}
