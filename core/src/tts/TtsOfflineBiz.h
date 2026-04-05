//
//  TtsOfflineBiz.h
//  LUMI
//
//  离线语音合成业务层（MNN + espeak-ng 实现）
//
//  候选离线 TTS 引擎：
//    - piper   : ONNX 格式，多语言，C++ 可直接集成，速度快
//    - kokoro  : 高质量英文 TTS
//    - MeloTTS : 多语言，支持中文
//
//  通过 TtsSession 抽象对外暴露，调用方无需感知底层实现细节。
//

#ifndef __LUMI_TTS_OFFLINE_BIZ_H__
#define __LUMI_TTS_OFFLINE_BIZ_H__

#include "TtsSession.h"
#include <atomic>
#include <string>
#include <vector>

namespace LUMI {

class TtsOfflineBiz : public TtsSession
{
public:
    TtsOfflineBiz(const OfflineTtsConfig& config,
                  const TtsCallbacks&     callbacks,
                  void*                   cbContext);
    virtual ~TtsOfflineBiz() = default;

    // ── TtsSession 接口 ───────────────────────────────────────────
    int start()  override;
    int stop()   override;
    int cancel() override;

    int writeText(DataStatus ds, const std::string& text) override;

    int setVoice(const std::string& voiceName) override;
    int setProsody(int speed, int pitch, int volume) override;

    TtsSessionState getState()     const override;
    TtsMode         getMode()      const override { return TtsMode::Offline; }
    std::string     getSessionId() const override;

private:
    int synthesizeText(const std::string& text);
    int emitError(int code, const std::string& msg);

    OfflineTtsConfig             mConfig;
    TtsCallbacks                 mCallbacks;
    void*                        mCallbackCtx;
    std::string                  mCsid;
    std::string                  mBufferedText;
    std::atomic<TtsSessionState> mState{TtsSessionState::Idle};
};

} // namespace LUMI

#endif // __LUMI_TTS_OFFLINE_BIZ_H__
