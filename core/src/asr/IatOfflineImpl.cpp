#include "IatOfflineImpl.h"

#include "BizDefine.h"
#include "LUMIErrorCode.h"
#include "LUMIThread.h"

#include <MNN/Interpreter.hpp>
#include <MNN/MNNForwardType.h>
#include <MNN/Tensor.hpp>

#include "json/json.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <memory>
#include <sstream>
#include <unordered_set>

namespace LUMI {

namespace {

constexpr int kDefaultSampleRate = 16000;
constexpr int kDefaultMaxDecodeLen = 194;
constexpr int kMinDecodeLen = 4;

static std::string GetParentDir(const std::string& path) {
    const size_t pos = path.find_last_of('/');
    if (pos == std::string::npos) {
        return ".";
    }
    if (pos == 0) {
        return "/";
    }
    return path.substr(0, pos);
}

static bool EndsWith(const std::string& src, const std::string& suffix) {
    if (src.size() < suffix.size()) {
        return false;
    }
    return src.compare(src.size() - suffix.size(), suffix.size(), suffix) == 0;
}

static bool ContainsCaseInsensitive(const std::string& src, const std::string& key) {
    std::string a = src;
    std::string b = key;
    std::transform(a.begin(), a.end(), a.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::transform(b.begin(), b.end(), b.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return a.find(b) != std::string::npos;
}

static void NormalizeDims(std::vector<int>* dims) {
    if (dims == nullptr) {
        return;
    }
    for (int& d : *dims) {
        if (d <= 0) {
            d = 1;
        }
    }
}

static float SoftmaxConfidenceFromTop2(float best, float secondBest) {
    const float margin = std::max(-20.0f, std::min(20.0f, best - secondBest));
    return 1.0f / (1.0f + std::exp(-margin));
}

static bool IsLikelySpecialToken(const std::string& token) {
    if (token.empty()) {
        return true;
    }
    if (token.front() == '<' && token.back() == '>') {
        return true;
    }
    if (token.rfind("<<", 0) == 0 && token.size() >= 4 && token.substr(token.size() - 2) == ">>") {
        return true;
    }
    return false;
}

} // namespace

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
    : mpEncoderSession(nullptr)
    , mpDecoderSession(nullptr)
    , mbModelLoaded(false)
    , mNumThreads(0)
    , mDecodingStrategy(IAT_DECODING_GREEDY)
    , mbTokenTimestamps(false)
    , mbTranslate(false)
    , mbEnablePunctuation(true)
    , mbEnablePartialResult(true)
    , mbEnableConfidence(false)
    , mSampleRate(kDefaultSampleRate)
    , mbVadEnable(true)
    , mVadFrameMs(20)
    , mVadMinSilenceMs(350)
    , mVadMinSpeechMs(120)
    , mVadEnergyThreshold(0.01f)
    , mBosTokenId(1)
    , mEosTokenId(2)
    , mPadTokenId(2)
    , mMaxDecodeLen(kDefaultMaxDecodeLen)
    , mErrorCode(LUMI_SUCCESS)
    , mBizStatus(IAT_OFFLINE_BS_ORIGIN)
    , mpWorkThread(thread)
    , mpCallback(nullptr)
    , mpCallbackContext(nullptr) {
}

IatOfflineImpl::~IatOfflineImpl() {
    if (mpEncoderInterpreter && mpEncoderSession != nullptr) {
        mpEncoderInterpreter->releaseSession(mpEncoderSession);
        mpEncoderSession = nullptr;
    }
    if (mpDecoderInterpreter && mpDecoderSession != nullptr) {
        mpDecoderInterpreter->releaseSession(mpDecoderSession);
        mpDecoderSession = nullptr;
    }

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

int IatOfflineImpl::sessionBegin(const std::string& params) {
    mErrorCode = LUMI_SUCCESS;
    mErrorDesc.clear();
    mAudioBuffer.clear();
    setBizStatus(IAT_OFFLINE_BS_SESSION_BEGIN);

    int ret = parseParams(params);
    if (ret != LUMI_SUCCESS) {
        return ret;
    }
    return ensureModelLoaded();
}

int IatOfflineImpl::sessionEnd() {
    setBizStatus(IAT_OFFLINE_BS_SESSION_END);
    mAudioBuffer.clear();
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

void IatOfflineImpl::processSegmentResult(const std::string& result, int /*segIdx*/, ResultStatus status) {
    processResult(result, status);
}

void IatOfflineImpl::processError(int code, const std::string& desc) {
    mErrorCode = code;
    mErrorDesc = desc;
    if (mpCallback) {
        mpCallback(mpCallbackContext, Event::makeError(code, desc));
    }
}

int IatOfflineImpl::parseParams(const std::string& params) {
    Json::CharReaderBuilder builder;
    std::unique_ptr<Json::CharReader> reader(builder.newCharReader());
    Json::Value root;
    std::string errs;
    if (!reader->parse(params.data(), params.data() + params.size(), &root, &errs)) {
        processError(LUMI_ERROR_INVALID_PARA, "offline params json parse failed: " + errs);
        return LUMI_ERROR_INVALID_PARA;
    }

    const std::string modelPath = root.get("model_path", "").asString();
    if (modelPath.empty()) {
        processError(LUMI_ERROR_INVALID_PARA, "offline model_path is empty");
        return LUMI_ERROR_INVALID_PARA;
    }

    mLanguage = root.get("language", "zh_cn").asString();
    mSampleRate = root.get("sample_rate", kDefaultSampleRate).asInt();
    if (mSampleRate <= 0) {
        mSampleRate = kDefaultSampleRate;
    }
    mInitialPrompt = root.get("initial_prompt", "").asString();
    mbEnablePunctuation = root.get("enable_punctuation", true).asBool();
    mbEnablePartialResult = root.get("enable_partial_result", true).asBool();
    mbTokenTimestamps = root.get("token_timestamps", false).asBool();
    mbEnableConfidence = root.get("enable_confidence", false).asBool();
    mbTranslate = root.get("translate", false).asBool();
    mbVadEnable = root.get("vad_enable", true).asBool();
    mVadModelPath = root.get("vad_model_path", "").asString();
    mNumThreads = root.get("num_threads", 0).asInt();

    const std::string strategy = root.get("decoding_strategy", "greedy").asString();
    mDecodingStrategy = (strategy == "beam_search") ? IAT_DECODING_BEAM_SEARCH : IAT_DECODING_GREEDY;

    const std::string modelDir = EndsWith(modelPath, ".mnn") ? GetParentDir(modelPath) : modelPath;
    mModelPath = modelPath;
    mEncoderModelPath = modelDir + "/encoder_model.mnn";
    mDecoderModelPath = modelDir + "/decoder_model.mnn";
    mTokenizerPath = modelDir + "/tokenizer.json";

    if (root.isMember("encoder_model_path") && !root["encoder_model_path"].asString().empty()) {
        mEncoderModelPath = root["encoder_model_path"].asString();
    }
    if (root.isMember("decoder_model_path") && !root["decoder_model_path"].asString().empty()) {
        mDecoderModelPath = root["decoder_model_path"].asString();
    }
    if (root.isMember("tokenizer_path") && !root["tokenizer_path"].asString().empty()) {
        mTokenizerPath = root["tokenizer_path"].asString();
    }

    if (mpEncoderInterpreter && mpEncoderSession != nullptr) {
        mpEncoderInterpreter->releaseSession(mpEncoderSession);
        mpEncoderSession = nullptr;
    }
    if (mpDecoderInterpreter && mpDecoderSession != nullptr) {
        mpDecoderInterpreter->releaseSession(mpDecoderSession);
        mpDecoderSession = nullptr;
    }
    mpEncoderInterpreter.reset();
    mpDecoderInterpreter.reset();
    mbModelLoaded = false;

    // 用户可显式覆盖 VAD 细节参数，未配置时使用默认值。
    if (root.isMember("vad_frame_ms")) {
        mVadFrameMs = std::max(10, root["vad_frame_ms"].asInt());
    }
    if (root.isMember("vad_min_silence_ms")) {
        mVadMinSilenceMs = std::max(80, root["vad_min_silence_ms"].asInt());
    }
    if (root.isMember("vad_min_speech_ms")) {
        mVadMinSpeechMs = std::max(40, root["vad_min_speech_ms"].asInt());
    }
    if (root.isMember("vad_energy_threshold")) {
        mVadEnergyThreshold = std::max(0.0001f, root["vad_energy_threshold"].asFloat());
    }

    return LUMI_SUCCESS;
}

bool IatOfflineImpl::loadTokenizer(const std::string& tokenizerPath) {
    std::ifstream in(tokenizerPath);
    if (!in.is_open()) {
        return false;
    }

    Json::CharReaderBuilder builder;
    Json::Value root;
    std::string errs;
    if (!Json::parseFromStream(builder, in, &root, &errs)) {
        return false;
    }

    const Json::Value vocab = root["model"]["vocab"];
    if (!vocab.isObject()) {
        return false;
    }

    mIdToToken.clear();
    const auto members = vocab.getMemberNames();
    for (const auto& token : members) {
        const int id = vocab[token].asInt();
        mIdToToken[id] = token;
    }

    if (root.isMember("added_tokens") && root["added_tokens"].isArray()) {
        for (const auto& t : root["added_tokens"]) {
            if (t.isObject() && t.isMember("id") && t.isMember("content")) {
                mIdToToken[t["id"].asInt()] = t["content"].asString();
            }
        }
    }
    return !mIdToToken.empty();
}

bool IatOfflineImpl::loadGenerationConfig(const std::string& modelDir) {
    mBosTokenId = 1;
    mEosTokenId = 2;
    mPadTokenId = 2;
    mMaxDecodeLen = kDefaultMaxDecodeLen;

    std::ifstream in(modelDir + "/generation_config.json");
    if (!in.is_open()) {
        return true;
    }

    Json::CharReaderBuilder builder;
    Json::Value root;
    std::string errs;
    if (!Json::parseFromStream(builder, in, &root, &errs)) {
        return false;
    }

    if (root.isMember("bos_token_id")) {
        mBosTokenId = root["bos_token_id"].asInt();
    }
    if (root.isMember("eos_token_id")) {
        mEosTokenId = root["eos_token_id"].asInt();
    }
    if (root.isMember("pad_token_id")) {
        mPadTokenId = root["pad_token_id"].asInt();
    }
    if (root.isMember("max_length")) {
        mMaxDecodeLen = std::max(kMinDecodeLen, root["max_length"].asInt());
    }
    return true;
}

int IatOfflineImpl::loadModel(const std::string& modelPath) {
    const std::string modelDir = EndsWith(modelPath, ".mnn") ? GetParentDir(modelPath) : modelPath;

    if (!loadTokenizer(mTokenizerPath)) {
        processError(LUMI_ERROR_FILE_NOT_FOUND, "failed to load tokenizer: " + mTokenizerPath);
        return LUMI_ERROR_FILE_NOT_FOUND;
    }
    if (!loadGenerationConfig(modelDir)) {
        processError(LUMI_ERROR_INVALID_PARA, "failed to parse generation_config.json");
        return LUMI_ERROR_INVALID_PARA;
    }

    mpEncoderInterpreter.reset(MNN::Interpreter::createFromFile(mEncoderModelPath.c_str()));
    if (!mpEncoderInterpreter) {
        processError(LUMI_ERROR_FILE_NOT_FOUND, "failed to load encoder model: " + mEncoderModelPath);
        return LUMI_ERROR_FILE_NOT_FOUND;
    }

    mpDecoderInterpreter.reset(MNN::Interpreter::createFromFile(mDecoderModelPath.c_str()));
    if (!mpDecoderInterpreter) {
        processError(LUMI_ERROR_FILE_NOT_FOUND, "failed to load decoder model: " + mDecoderModelPath);
        return LUMI_ERROR_FILE_NOT_FOUND;
    }

    MNN::ScheduleConfig cfg;
    cfg.type = MNN_FORWARD_CPU;
    cfg.numThread = std::max(1, mNumThreads);

    mpEncoderSession = mpEncoderInterpreter->createSession(cfg);
    if (mpEncoderSession == nullptr) {
        processError(LUMI_ERROR_CREATE_HANDLE, "failed to create encoder session");
        return LUMI_ERROR_CREATE_HANDLE;
    }

    mpDecoderSession = mpDecoderInterpreter->createSession(cfg);
    if (mpDecoderSession == nullptr) {
        processError(LUMI_ERROR_CREATE_HANDLE, "failed to create decoder session");
        return LUMI_ERROR_CREATE_HANDLE;
    }

    mbModelLoaded = true;
    mModelPath = modelPath;
    return LUMI_SUCCESS;
}

int IatOfflineImpl::ensureModelLoaded() {
    if (mbModelLoaded) {
        return LUMI_SUCCESS;
    }
    return loadModel(mModelPath);
}

std::string IatOfflineImpl::trim(const std::string& s) const {
    size_t begin = 0;
    while (begin < s.size() && std::isspace(static_cast<unsigned char>(s[begin])) != 0) {
        ++begin;
    }
    size_t end = s.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(s[end - 1])) != 0) {
        --end;
    }
    return s.substr(begin, end - begin);
}

std::string IatOfflineImpl::stripPunctuation(const std::string& text) const {
    std::string out;
    out.reserve(text.size());
    static const std::unordered_set<unsigned char> kPunc = {
        ',', '.', ';', ':', '!', '?', '"', '\'', '(', ')', '[', ']', '{', '}', '-', '_', '/', '\\'
    };
    for (unsigned char c : text) {
        if (kPunc.count(c) == 0) {
            out.push_back(static_cast<char>(c));
        }
    }
    return trim(out);
}

std::string IatOfflineImpl::decodeTokensToText(const std::vector<int>& tokenIds) const {
    std::string text;
    text.reserve(tokenIds.size() * 4);

    for (const int id : tokenIds) {
        if (id == mBosTokenId || id == mEosTokenId || id == mPadTokenId) {
            continue;
        }
        const auto it = mIdToToken.find(id);
        if (it == mIdToToken.end()) {
            continue;
        }

        const std::string& piece = it->second;
        if (IsLikelySpecialToken(piece)) {
            continue;
        }

        if (piece.size() == 6 && piece.rfind("<0x", 0) == 0 && piece.back() == '>') {
            const std::string hex = piece.substr(3, 2);
            const int byteVal = std::strtol(hex.c_str(), nullptr, 16);
            if (byteVal >= 0 && byteVal <= 255) {
                text.push_back(static_cast<char>(byteVal));
            }
            continue;
        }

        std::string decoded = piece;
        size_t pos = 0;
        while ((pos = decoded.find("▁", pos)) != std::string::npos) {
            decoded.replace(pos, std::string("▁").size(), " ");
            pos += 1;
        }
        text += decoded;
    }

    text = trim(text);
    if (!mbEnablePunctuation) {
        text = stripPunctuation(text);
    }
    return text;
}

std::vector<std::pair<int, int>> IatOfflineImpl::detectSpeechSegments(const std::vector<float>& audio) const {
    std::vector<std::pair<int, int>> segments;
    if (audio.empty()) {
        return segments;
    }

    if (!mbVadEnable) {
        segments.emplace_back(0, static_cast<int>(audio.size()));
        return segments;
    }

    const int frameSamples = std::max(1, mSampleRate * std::max(10, mVadFrameMs) / 1000);
    const int minSilenceFrames = std::max(1, mVadMinSilenceMs / std::max(10, mVadFrameMs));
    const int minSpeechSamples = std::max(1, mSampleRate * mVadMinSpeechMs / 1000);

    bool inSpeech = false;
    int speechStart = 0;
    int silenceFrames = 0;

    for (int i = 0; i < static_cast<int>(audio.size()); i += frameSamples) {
        const int end = std::min(static_cast<int>(audio.size()), i + frameSamples);
        float sumAbs = 0.0f;
        for (int j = i; j < end; ++j) {
            sumAbs += std::fabs(audio[j]);
        }
        const float energy = sumAbs / static_cast<float>(std::max(1, end - i));
        const bool isSpeech = energy >= mVadEnergyThreshold;

        if (!inSpeech) {
            if (isSpeech) {
                inSpeech = true;
                speechStart = i;
                silenceFrames = 0;
            }
            continue;
        }

        if (isSpeech) {
            silenceFrames = 0;
        } else {
            ++silenceFrames;
            if (silenceFrames >= minSilenceFrames) {
                const int speechEnd = std::max(i, speechStart + 1);
                if (speechEnd - speechStart >= minSpeechSamples) {
                    segments.emplace_back(speechStart, speechEnd);
                }
                inSpeech = false;
                silenceFrames = 0;
            }
        }
    }

    if (inSpeech) {
        const int speechEnd = static_cast<int>(audio.size());
        if (speechEnd - speechStart >= minSpeechSamples) {
            segments.emplace_back(speechStart, speechEnd);
        }
    }

    if (segments.empty()) {
        segments.emplace_back(0, static_cast<int>(audio.size()));
    }
    return segments;
}

std::string IatOfflineImpl::buildResultJson(const std::string& text,
                                            const std::vector<int>& tokenIds,
                                            const std::vector<float>& tokenConfs,
                                            int segmentIndex,
                                            int startSample,
                                            int endSample,
                                            bool isFinal) const {
    Json::Value root;
    root["text"] = text;
    root["language"] = mLanguage;
    root["segment_index"] = segmentIndex;
    root["is_final"] = isFinal;
    root["start_ms"] = static_cast<int64_t>(1000LL * startSample / std::max(1, mSampleRate));
    root["end_ms"] = static_cast<int64_t>(1000LL * endSample / std::max(1, mSampleRate));

    Json::Value tokens(Json::arrayValue);
    const int tokenCount = static_cast<int>(tokenIds.size());
    float confSum = 0.0f;
    const double segmentMs = static_cast<double>(std::max(1, endSample - startSample)) * 1000.0 / std::max(1, mSampleRate);

    for (int i = 0; i < tokenCount; ++i) {
        Json::Value t;
        t["id"] = tokenIds[i];
        auto it = mIdToToken.find(tokenIds[i]);
        t["token"] = (it == mIdToToken.end()) ? "" : it->second;

        const float conf = (i < static_cast<int>(tokenConfs.size())) ? tokenConfs[i] : 0.0f;
        if (mbEnableConfidence) {
            t["confidence"] = conf;
        }
        confSum += conf;

        if (mbTokenTimestamps && tokenCount > 0) {
            const double beginMs = (static_cast<double>(i) / tokenCount) * segmentMs;
            const double endMs = (static_cast<double>(i + 1) / tokenCount) * segmentMs;
            t["start_ms"] = static_cast<int64_t>(root["start_ms"].asInt64() + static_cast<int64_t>(beginMs));
            t["end_ms"] = static_cast<int64_t>(root["start_ms"].asInt64() + static_cast<int64_t>(endMs));
        }

        tokens.append(t);
    }

    root["tokens"] = tokens;
    if (mbEnableConfidence && tokenCount > 0) {
        root["confidence"] = confSum / tokenCount;
    }

    Json::StreamWriterBuilder writer;
    writer["indentation"] = "";
    return Json::writeString(writer, root);
}

int IatOfflineImpl::inferSegment(const std::vector<float>& audio,
                                 int segmentIndex,
                                 int startSample,
                                 int endSample) {
    if (endSample <= startSample || startSample < 0 || endSample > static_cast<int>(audio.size())) {
        return LUMI_ERROR_INVALID_PARA;
    }

    const int segmentSamples = endSample - startSample;
    std::vector<float> segment(audio.begin() + startSample, audio.begin() + endSample);

    MNN::Tensor* encIn = mpEncoderInterpreter->getSessionInput(mpEncoderSession, nullptr);
    if (encIn == nullptr) {
        processError(LUMI_ERROR_INVALID_HANDLE, "encoder input tensor is null");
        return LUMI_ERROR_INVALID_HANDLE;
    }

    auto encDims = encIn->shape();
    if (encDims.empty()) {
        encDims = {1, segmentSamples};
    }
    NormalizeDims(&encDims);
    encDims[0] = 1;
    encDims.back() = segmentSamples;

    mpEncoderInterpreter->resizeTensor(encIn, encDims);
    mpEncoderInterpreter->resizeSession(mpEncoderSession);

    std::unique_ptr<MNN::Tensor> encHost(MNN::Tensor::create<float>(encDims, nullptr, MNN::Tensor::TENSORFLOW));
    if (!encHost) {
        processError(LUMI_ERROR_OUT_OF_MEMORY, "failed to create host tensor for encoder input");
        return LUMI_ERROR_OUT_OF_MEMORY;
    }

    float* encData = encHost->host<float>();
    if (encData == nullptr) {
        processError(LUMI_ERROR_INVALID_DATA, "failed to map encoder host tensor");
        return LUMI_ERROR_INVALID_DATA;
    }

    const int total = encHost->elementSize();
    std::fill(encData, encData + total, 0.0f);
    const int copyCount = std::min(total, segmentSamples);
    std::copy(segment.begin(), segment.begin() + copyCount, encData);
    if (!encIn->copyFromHostTensor(encHost.get())) {
        processError(LUMI_ERROR_INVALID_OPERATION, "failed to copy audio to encoder input");
        return LUMI_ERROR_INVALID_OPERATION;
    }

    const auto encInputs = mpEncoderInterpreter->getSessionInputAll(mpEncoderSession);
    for (const auto& kv : encInputs) {
        if (!ContainsCaseInsensitive(kv.first, "mask")) {
            continue;
        }
        MNN::Tensor* mask = kv.second;
        if (mask == nullptr) {
            continue;
        }
        auto dims = mask->shape();
        if (dims.empty()) {
            dims = {1, segmentSamples};
        }
        NormalizeDims(&dims);
        dims[0] = 1;
        dims.back() = segmentSamples;
        mpEncoderInterpreter->resizeTensor(mask, dims);
        mpEncoderInterpreter->resizeSession(mpEncoderSession);

        std::unique_ptr<MNN::Tensor> host(MNN::Tensor::create<int>(dims, nullptr, MNN::Tensor::TENSORFLOW));
        if (!host) {
            continue;
        }
        int* p = host->host<int>();
        if (!p) {
            continue;
        }
        std::fill(p, p + host->elementSize(), 1);
        mask->copyFromHostTensor(host.get());
    }

    if (mpEncoderInterpreter->runSession(mpEncoderSession) != MNN::NO_ERROR) {
        processError(LUMI_ERROR_INVALID_OPERATION, "encoder runSession failed");
        return LUMI_ERROR_INVALID_OPERATION;
    }

    const auto encOutputs = mpEncoderInterpreter->getSessionOutputAll(mpEncoderSession);
    MNN::Tensor* encState = nullptr;
    for (const auto& kv : encOutputs) {
        if (ContainsCaseInsensitive(kv.first, "last_hidden") ||
            ContainsCaseInsensitive(kv.first, "encoder") ||
            ContainsCaseInsensitive(kv.first, "hidden")) {
            encState = kv.second;
            break;
        }
    }
    if (encState == nullptr && !encOutputs.empty()) {
        encState = encOutputs.begin()->second;
    }
    if (encState == nullptr) {
        processError(LUMI_ERROR_INVALID_DATA, "encoder output tensor not found");
        return LUMI_ERROR_INVALID_DATA;
    }

    std::unique_ptr<MNN::Tensor> encStateHost(MNN::Tensor::createHostTensorFromDevice(encState));
    if (!encStateHost) {
        processError(LUMI_ERROR_OUT_OF_MEMORY, "failed to create host tensor for encoder output");
        return LUMI_ERROR_OUT_OF_MEMORY;
    }

    const auto encStateDims = encState->shape();

    std::vector<int> tokenIds;
    std::vector<float> tokenConfs;
    tokenIds.reserve(mMaxDecodeLen);
    tokenConfs.reserve(mMaxDecodeLen);
    tokenIds.push_back(mBosTokenId);

    const auto decInputs = mpDecoderInterpreter->getSessionInputAll(mpDecoderSession);

    for (int step = 0; step < mMaxDecodeLen; ++step) {
        const int curLen = static_cast<int>(tokenIds.size());

        for (const auto& kv : decInputs) {
            MNN::Tensor* input = kv.second;
            if (input == nullptr) {
                continue;
            }

            auto dims = input->shape();
            if (dims.empty()) {
                dims = {1, 1};
            }
            NormalizeDims(&dims);
            dims[0] = 1;

            const bool isTokenInput = ContainsCaseInsensitive(kv.first, "input_ids") ||
                                      ContainsCaseInsensitive(kv.first, "decoder_input");
            const bool isEncoderInput = ContainsCaseInsensitive(kv.first, "encoder") ||
                                        ContainsCaseInsensitive(kv.first, "hidden_state");
            const bool isMaskInput = ContainsCaseInsensitive(kv.first, "mask");

            if (isTokenInput) {
                dims.back() = curLen;
                mpDecoderInterpreter->resizeTensor(input, dims);
                continue;
            }
            if (isEncoderInput && !encStateDims.empty()) {
                dims = encStateDims;
                mpDecoderInterpreter->resizeTensor(input, dims);
                continue;
            }
            if (isMaskInput) {
                if (ContainsCaseInsensitive(kv.first, "encoder")) {
                    if (!encStateDims.empty() && encStateDims.size() >= 2) {
                        dims = {1, encStateDims[1]};
                    } else {
                        dims = {1, segmentSamples};
                    }
                } else {
                    dims.back() = curLen;
                }
                mpDecoderInterpreter->resizeTensor(input, dims);
                continue;
            }
        }

        mpDecoderInterpreter->resizeSession(mpDecoderSession);

        for (const auto& kv : decInputs) {
            MNN::Tensor* input = kv.second;
            if (input == nullptr) {
                continue;
            }
            const auto dims = input->shape();
            const int elem = input->elementSize();
            const bool isTokenInput = ContainsCaseInsensitive(kv.first, "input_ids") ||
                                      ContainsCaseInsensitive(kv.first, "decoder_input");
            const bool isEncoderInput = ContainsCaseInsensitive(kv.first, "encoder") ||
                                        ContainsCaseInsensitive(kv.first, "hidden_state");
            const bool isMaskInput = ContainsCaseInsensitive(kv.first, "mask");

            if (isTokenInput) {
                std::unique_ptr<MNN::Tensor> host(MNN::Tensor::create<int>(dims, nullptr, MNN::Tensor::TENSORFLOW));
                if (!host) {
                    continue;
                }
                int* p = host->host<int>();
                if (!p) {
                    continue;
                }
                std::fill(p, p + host->elementSize(), mPadTokenId);
                for (int i = 0; i < curLen && i < host->elementSize(); ++i) {
                    p[i] = tokenIds[i];
                }
                input->copyFromHostTensor(host.get());
                continue;
            }

            if (isEncoderInput) {
                input->copyFromHostTensor(encStateHost.get());
                continue;
            }

            if (isMaskInput) {
                std::unique_ptr<MNN::Tensor> host(MNN::Tensor::create<int>(dims, nullptr, MNN::Tensor::TENSORFLOW));
                if (!host) {
                    continue;
                }
                int* p = host->host<int>();
                if (!p) {
                    continue;
                }
                std::fill(p, p + host->elementSize(), 1);
                input->copyFromHostTensor(host.get());
                continue;
            }

            if (elem <= 0) {
                continue;
            }

            if (input->getType().code == halide_type_int) {
                std::unique_ptr<MNN::Tensor> host(MNN::Tensor::create<int>(dims, nullptr, MNN::Tensor::TENSORFLOW));
                if (!host) {
                    continue;
                }
                int* p = host->host<int>();
                if (!p) {
                    continue;
                }
                std::fill(p, p + host->elementSize(), 0);
                input->copyFromHostTensor(host.get());
            } else {
                std::unique_ptr<MNN::Tensor> host(MNN::Tensor::create<float>(dims, nullptr, MNN::Tensor::TENSORFLOW));
                if (!host) {
                    continue;
                }
                float* p = host->host<float>();
                if (!p) {
                    continue;
                }
                std::fill(p, p + host->elementSize(), 0.0f);
                input->copyFromHostTensor(host.get());
            }
        }

        if (mpDecoderInterpreter->runSession(mpDecoderSession) != MNN::NO_ERROR) {
            processError(LUMI_ERROR_INVALID_OPERATION, "decoder runSession failed");
            return LUMI_ERROR_INVALID_OPERATION;
        }

        const auto decOutputs = mpDecoderInterpreter->getSessionOutputAll(mpDecoderSession);
        MNN::Tensor* logits = nullptr;
        for (const auto& kv : decOutputs) {
            if (ContainsCaseInsensitive(kv.first, "logits")) {
                logits = kv.second;
                break;
            }
        }
        if (logits == nullptr && !decOutputs.empty()) {
            logits = decOutputs.begin()->second;
        }
        if (logits == nullptr) {
            processError(LUMI_ERROR_INVALID_DATA, "decoder output logits not found");
            return LUMI_ERROR_INVALID_DATA;
        }

        std::unique_ptr<MNN::Tensor> host(MNN::Tensor::createHostTensorFromDevice(logits));
        if (!host || host->elementSize() <= 0) {
            processError(LUMI_ERROR_INVALID_DATA, "invalid logits tensor");
            return LUMI_ERROR_INVALID_DATA;
        }

        const float* data = host->host<float>();
        if (data == nullptr) {
            processError(LUMI_ERROR_INVALID_DATA, "failed to read logits data");
            return LUMI_ERROR_INVALID_DATA;
        }

        auto logitDims = logits->shape();
        if (logitDims.size() < 2) {
            processError(LUMI_ERROR_INVALID_DATA, "unexpected logits dims");
            return LUMI_ERROR_INVALID_DATA;
        }
        NormalizeDims(&logitDims);

        const int vocabSize = logitDims.back();
        int timeSize = 1;
        for (size_t i = 1; i + 1 < logitDims.size(); ++i) {
            timeSize *= logitDims[i];
        }
        if (vocabSize <= 1 || timeSize <= 0) {
            processError(LUMI_ERROR_INVALID_DATA, "invalid logits shape for decode");
            return LUMI_ERROR_INVALID_DATA;
        }

        const int offset = (timeSize - 1) * vocabSize;
        int bestId = 0;
        int secondId = 0;
        float bestScore = -std::numeric_limits<float>::infinity();
        float secondScore = -std::numeric_limits<float>::infinity();
        for (int v = 0; v < vocabSize; ++v) {
            const float s = data[offset + v];
            if (s > bestScore) {
                secondScore = bestScore;
                secondId = bestId;
                bestScore = s;
                bestId = v;
            } else if (s > secondScore) {
                secondScore = s;
                secondId = v;
            }
        }
        (void)secondId;

        const float confidence = mbEnableConfidence ? SoftmaxConfidenceFromTop2(bestScore, secondScore) : 0.0f;

        tokenIds.push_back(bestId);
        tokenConfs.push_back(confidence);

        if (bestId == mEosTokenId) {
            break;
        }
    }

    std::vector<int> emittedTokenIds;
    emittedTokenIds.reserve(tokenIds.size());
    for (int id : tokenIds) {
        if (id == mBosTokenId || id == mPadTokenId) {
            continue;
        }
        emittedTokenIds.push_back(id);
        if (id == mEosTokenId) {
            break;
        }
    }

    if (emittedTokenIds.empty()) {
        return LUMI_SUCCESS;
    }

    std::string text = decodeTokensToText(emittedTokenIds);

    if (mbEnablePartialResult) {
        const std::string partial = buildResultJson(text, emittedTokenIds, tokenConfs, segmentIndex, startSample, endSample, false);
        processSegmentResult(partial, segmentIndex, RS_INCOMPLETE);
    }

    const std::string finalResult = buildResultJson(text, emittedTokenIds, tokenConfs, segmentIndex, startSample, endSample, true);
    processSegmentResult(finalResult, segmentIndex, RS_COMPLETE);

    return LUMI_SUCCESS;
}

int IatOfflineImpl::runInference() {
    const int ret = ensureModelLoaded();
    if (ret != LUMI_SUCCESS) {
        return ret;
    }

    if (mAudioBuffer.empty()) {
        return LUMI_SUCCESS;
    }

    const auto segments = detectSpeechSegments(mAudioBuffer);
    int segmentIdx = 0;
    for (const auto& seg : segments) {
        const int r = inferSegment(mAudioBuffer, segmentIdx, seg.first, seg.second);
        if (r != LUMI_SUCCESS) {
            return r;
        }
        ++segmentIdx;
    }

    return LUMI_SUCCESS;
}

int IatOfflineImpl::appendAndTrigger(DataStatus ds, const float* samples, size_t nSamples) {
    if (samples != nullptr && nSamples > 0) {
        mAudioBuffer.insert(mAudioBuffer.end(), samples, samples + nSamples);
        setBizStatus(IAT_OFFLINE_BS_AUDIO_WRITE);
    }

    if (ds == DS_END || ds == DS_ONESHOT) {
        const int ret = runInference();
        mAudioBuffer.clear();
        return ret;
    }
    return LUMI_SUCCESS;
}

} // namespace LUMI
