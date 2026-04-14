//
//  IatOfflineImpl.h
//  LUMI
//
//  离线语音识别实现层（基于 Moonshine + MNN）
//

#ifndef IatOfflineImpl_h
#define IatOfflineImpl_h

#include <list>
#include <string>
#include <vector>
#include <memory>
#include <map>
#include <utility>
#include "rbuffer.h"
#include "LUMIAPI.h"


// 离线识别消息类型
#define IAT_OFFLINE_MSG_SSB             1
#define IAT_OFFLINE_MSG_AUDIO_WRITE     2
#define IAT_OFFLINE_MSG_SSE             3
#define IAT_OFFLINE_MSG_RESULT          4
#define IAT_OFFLINE_MSG_EXIT            5

namespace MNN {
class Interpreter;
class Session;
class Tensor;
}

namespace LUMI {

enum IatOfflineBizStatus
{
    IAT_OFFLINE_BS_ORIGIN,
    IAT_OFFLINE_BS_SESSION_BEGIN,
    IAT_OFFLINE_BS_AUDIO_WRITE,
    IAT_OFFLINE_BS_SESSION_END,
};

// 解码策略（Moonshine 解码）
enum IatDecodingStrategy
{
    IAT_DECODING_GREEDY      = 0,  // 贪心（速度快）
    IAT_DECODING_BEAM_SEARCH = 1,  // beam search（精度略高，速度略慢）
};

class Thread;

class IatOfflineImpl
{
public:
    static IatOfflineImpl* create();
    IatOfflineImpl(LUMI::Thread* thread = nullptr);
    ~IatOfflineImpl();

    // 会话管理
    int sessionBegin(const std::string& params);
    int sessionEnd();

    // 写入 int16 PCM（原始接口，内部转 float32）
    int audioWrite(DataStatus ds, rbuffer* data);

    // 写入 float32 PCM（直接追加，省去转换开销）
    int audioWriteF32(DataStatus ds, const float* samples, size_t nSamples);

    // 回调管理
    void registerCallback(LUMICallback fn, void* ctx);

    // 结果处理
    void processResult(const std::string& result, ResultStatus status);
    void processSegmentResult(const std::string& result, int segIdx, ResultStatus status);
    void processError(int code, const std::string& desc);

    // 线程管理
    LUMI::Thread* getWorkThread() { return mpWorkThread; }
    void setWorkThread(LUMI::Thread* t) { mpWorkThread = t; }

    // 状态查询
    IatOfflineBizStatus getBizStatus() { return mBizStatus; }
    int getErrorCode() { return mErrorCode; }
    const std::string& getErrorDesc() { return mErrorDesc; }

    // 运行时参数更新（在下次 DS_END 触发推理前生效）
    void setInitialPrompt(const std::string& prompt) { mInitialPrompt = prompt; }

private:
    void setBizStatus(IatOfflineBizStatus bs) { mBizStatus = bs; }
    int  loadModel(const std::string& modelPath);
    int  runInference();
    int  parseParams(const std::string& params);
    int  ensureModelLoaded();
    int  inferSegment(const std::vector<float>& audio,
                      int segmentIndex,
                      int startSample,
                      int endSample);

    // 将 float32 样本追加到缓冲区，并在 DS_END/DS_ONESHOT 时触发推理
    int  appendAndTrigger(DataStatus ds, const float* samples, size_t nSamples);
    std::vector<std::pair<int, int>> detectSpeechSegments(const std::vector<float>& audio) const;
    std::string decodeTokensToText(const std::vector<int>& tokenIds) const;
    std::string buildResultJson(const std::string& text,
                                const std::vector<int>& tokenIds,
                                const std::vector<float>& tokenConfs,
                                int segmentIndex,
                                int startSample,
                                int endSample,
                                bool isFinal) const;
    bool loadTokenizer(const std::string& tokenizerPath);
    bool loadGenerationConfig(const std::string& modelDir);
    std::string stripPunctuation(const std::string& text) const;
    std::string trim(const std::string& s) const;


private:
    // MNN 推理引擎
    std::shared_ptr<MNN::Interpreter> mpEncoderInterpreter;
    std::shared_ptr<MNN::Interpreter> mpDecoderInterpreter;
    MNN::Session*                     mpEncoderSession;
    MNN::Session*                     mpDecoderSession;
    bool                              mbModelLoaded;

    std::vector<float>      mAudioBuffer;       // 累积的 float32 PCM 数据
    int                     mNumThreads;        // 推理线程数

    // 解码参数
    IatDecodingStrategy     mDecodingStrategy;      // 解码策略
    bool                    mbTokenTimestamps;       // 词级时间戳（启发式估计）
    bool                    mbTranslate;             // 翻译为英文
    std::string             mInitialPrompt;          // 初始提示词

    // 结果控制（与在线侧对齐的三个字段）
    bool                    mbEnablePunctuation;     // 是否保留标点（false 时后处理去除）
    bool                    mbEnablePartialResult;   // 是否通过 segment 回调下发中间结果
    bool                    mbEnableConfidence;      // 是否在结果 JSON 中附带置信度

    // 会话参数
    std::string             mModelPath;
    std::string             mLanguage;
    std::string             mAccent;
    int                     mSampleRate;
    std::string             mAppID;
    std::string             mEncoderModelPath;
    std::string             mDecoderModelPath;
    std::string             mTokenizerPath;

    // VAD 相关（能量门限分段）
    bool                    mbVadEnable;
    std::string             mVadModelPath;
    int                     mVadFrameMs;
    int                     mVadMinSilenceMs;
    int                     mVadMinSpeechMs;
    float                   mVadEnergyThreshold;

    // tokenizer / generation config
    std::map<int, std::string> mIdToToken;
    int                     mBosTokenId;
    int                     mEosTokenId;
    int                     mPadTokenId;
    int                     mMaxDecodeLen;

    // 状态管理
    int                     mErrorCode;
    std::string             mErrorDesc;
    IatOfflineBizStatus     mBizStatus;

    // 线程和回调
    LUMI::Thread*          mpWorkThread;
    LUMICallback           mpCallback;
    void*                   mpCallbackContext;
};

}

#endif /* IatOfflineImpl_h */
