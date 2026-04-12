//
//  IatOfflineBiz.h
//  LUMI
//
//  离线语音识别业务层
//

#ifndef __LUMI_IAT_OFFLINE_BIZ_H__
#define __LUMI_IAT_OFFLINE_BIZ_H__

#include "IatSession.h"
#include <atomic>
#include <string>
#include <vector>

namespace LUMI {

class IatOfflineImpl;

class IatOfflineBiz : public IatSession
{
public:
    IatOfflineBiz(const OfflineIatConfig& config, const IatCallbacks& callbacks, void* cbContext);
    virtual ~IatOfflineBiz();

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
    IatMode         getMode()      const override { return IatMode::Offline; }
    std::string     getSessionId() const override;

public:
    IatOfflineImpl* getImpl() { return mpIatOfflineImpl; }

private:
    IatOfflineImpl*              mpIatOfflineImpl;
    IatCallbacks                 mCallbacks;
    void*                        mCallbackCtx;
    std::string                  mParams;
    std::string                  mCsid;
    std::atomic<IatSessionState> mState{IatSessionState::Idle};
};

}

#endif // __LUMI_IAT_OFFLINE_BIZ_H__
