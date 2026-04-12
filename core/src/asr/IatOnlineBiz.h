
#ifndef __LUMI_IAT_BIZ_H__
#define __LUMI_IAT_BIZ_H__

#include "IatSession.h"
#include <atomic>
#include <string>
#include <vector>

namespace LUMI {

class IatOnlineImpl;

class IatOnlineBiz : public IatSession
{
public:
	IatOnlineBiz(const OnlineIatConfig& config, const IatCallbacks& callbacks, void* cbContext);
	virtual ~IatOnlineBiz() = default;

	// ── IatSession 接口 ───────────────────────────────────────────
	int start()  override;
	int stop()   override;
	int cancel() override;

	int writeAudio(DataStatus ds, const void* data, size_t len) override;
	int writeAudioF32(DataStatus ds, const float* samples, size_t n) override;

	int setHotWords(const std::vector<std::string>& words) override;
	int setScene(IatScene scene, const std::string& custom = "") override;
	int setInitialPrompt(const std::string& prompt) override;
	int setSpeakerDiarization(const SpeakerDiarizationConfig& config) override;

	IatSessionState getState()     const override;
	IatMode         getMode()      const override { return IatMode::Online; }
	std::string     getSessionId() const override;

public:
	IatOnlineImpl* getImpl() { return mpIatImpl; }

private:
	IatOnlineImpl*               mpIatImpl;
	IatCallbacks                 mTypedCallbacks;
	void*                        mTypedCbContext;
	std::string                  mParams;
	std::string                  mCsid;

	std::atomic<IatSessionState> mState{IatSessionState::Idle};
	IatScene                     mScene;
	std::string                  mCustomScene;
	SpeakerDiarizationConfig     mDiarization;
};

}

#endif // __LUMI_IAT_BIZ_H__
