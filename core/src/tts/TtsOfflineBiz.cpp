#include "TtsOfflineBiz.h"

#include <MNN/MNNForwardType.h>
#include <MNN/expr/Executor.hpp>
#include <MNN/expr/ExecutorScope.hpp>
#include <MNN/expr/Expr.hpp>
#include <MNN/expr/Module.hpp>
#include <MNN/expr/NeuralNetWorkOp.hpp>

#include <espeak-ng/speak_lib.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace LUMI {
namespace {
using namespace MNN::Express;

constexpr int kDefaultChunkMs = 40;
const std::vector<std::string> kInputNames = {"style", "input_ids", "speed"};
const std::vector<std::string> kOutputNames = {"waveform"};

std::atomic<unsigned long long> gSessionIdSeq{1};

std::vector<int> NormalizeShape(const Variable::Info* info, const std::vector<int>& fallback) {
    if (info == nullptr || info->dim.empty()) {
        return fallback;
    }
    std::vector<int> result = info->dim;
    for (int i = 0; i < static_cast<int>(result.size()); ++i) {
        if (result[i] <= 0) {
            result[i] = (i < static_cast<int>(fallback.size())) ? fallback[i] : 1;
        }
    }
    return result;
}

VARP CreateInputVar(const Variable::Info* info, const std::vector<int>& fallbackShape) {
    const auto shape = NormalizeShape(info, fallbackShape);
    const auto format = info ? info->order : NHWC;
    const auto type = info ? info->type : halide_type_of<float>();
    return _Input(shape, format, type);
}

template <typename T>
void FillVarWithValue(const VARP& var, T value) {
    auto* data = var->writeMap<T>();
    if (data == nullptr) {
        return;
    }
    const auto* info = var->getInfo();
    if (info == nullptr) {
        return;
    }
    for (int i = 0; i < static_cast<int>(info->size); ++i) {
        data[i] = value;
    }
}

std::string Trim(const std::string& s) {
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

std::string Utf8FromCodepoint(unsigned int cp) {
    std::string out;
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
    return out;
}

int HexToInt(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

std::string DecodeJsonString(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\') {
            out.push_back(s[i]);
            continue;
        }
        if (i + 1 >= s.size()) {
            break;
        }
        const char esc = s[++i];
        switch (esc) {
            case '"':
                out.push_back('"');
                break;
            case '\\':
                out.push_back('\\');
                break;
            case '/':
                out.push_back('/');
                break;
            case 'b':
                out.push_back('\b');
                break;
            case 'f':
                out.push_back('\f');
                break;
            case 'n':
                out.push_back('\n');
                break;
            case 'r':
                out.push_back('\r');
                break;
            case 't':
                out.push_back('\t');
                break;
            case 'u': {
                if (i + 4 >= s.size()) {
                    break;
                }
                const int h0 = HexToInt(s[i + 1]);
                const int h1 = HexToInt(s[i + 2]);
                const int h2 = HexToInt(s[i + 3]);
                const int h3 = HexToInt(s[i + 4]);
                if (h0 < 0 || h1 < 0 || h2 < 0 || h3 < 0) {
                    break;
                }
                i += 4;
                const unsigned int cp = static_cast<unsigned int>((h0 << 12) | (h1 << 8) | (h2 << 4) | h3);
                out += Utf8FromCodepoint(cp);
                break;
            }
            default:
                out.push_back(esc);
                break;
        }
    }
    return out;
}

std::vector<std::string> SplitUtf8(const std::string& s) {
    std::vector<std::string> parts;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        size_t len = 1;
        if ((c & 0x80) == 0) {
            len = 1;
        } else if ((c & 0xE0) == 0xC0) {
            len = 2;
        } else if ((c & 0xF0) == 0xE0) {
            len = 3;
        } else if ((c & 0xF8) == 0xF0) {
            len = 4;
        }
        if (i + len > s.size()) {
            len = 1;
        }
        parts.emplace_back(s.substr(i, len));
        i += len;
    }
    return parts;
}

std::string JoinUtf8(const std::vector<std::string>& parts) {
    std::string out;
    for (const auto& p : parts) {
        out += p;
    }
    return out;
}

std::string NormalizeInputText(const std::string& text, const std::string& languageProfile) {
    if (languageProfile != "zh") {
        return text;
    }
    std::vector<std::string> tokens = SplitUtf8(text);
    for (auto& t : tokens) {
        if (t == "，" || t == "、" || t == "；") {
            t = ",";
        } else if (t == "。" || t == "．") {
            t = ".";
        } else if (t == "！") {
            t = "!";
        } else if (t == "？") {
            t = "?";
        } else if (t == "：" || t == "（" || t == "）" || t == "【" || t == "】" || t == "《" || t == "》") {
            t = " ";
        } else if (t == "\xC2\xA0") {
            t = " ";
        }
    }
    return JoinUtf8(tokens);
}

std::vector<std::string> SplitTextSegments(const std::string& text, const std::string& languageProfile) {
    std::vector<std::string> segments;
    const std::vector<std::string> chars = SplitUtf8(text);
    std::string current;
    auto flush = [&]() {
        const std::string t = Trim(current);
        if (!t.empty()) {
            segments.push_back(t);
        }
        current.clear();
    };
    for (const auto& ch : chars) {
        current += ch;
        bool split = (ch == "." || ch == "!" || ch == "?" || ch == "\n");
        if (languageProfile == "zh") {
            split = split || ch == "。" || ch == "！" || ch == "？" || ch == "；" || ch == "，" || ch == "、";
        }
        if (split) {
            flush();
        }
    }
    flush();
    if (segments.empty()) {
        segments.push_back(text);
    }
    return segments;
}

bool LoadTokenizerVocab(const std::string& tokenizerPath, std::map<std::string, int>* vocab) {
    std::ifstream in(tokenizerPath);
    if (!in.is_open()) {
        return false;
    }

    bool inVocab = false;
    int braceDepth = 0;
    std::string line;
    while (std::getline(in, line)) {
        if (!inVocab) {
            const size_t vocabPos = line.find("\"vocab\"");
            if (vocabPos == std::string::npos) {
                continue;
            }
            const size_t bracePos = line.find('{', vocabPos);
            if (bracePos != std::string::npos) {
                inVocab = true;
                braceDepth = 1;
            }
            continue;
        }

        for (char ch : line) {
            if (ch == '{') {
                ++braceDepth;
            } else if (ch == '}') {
                --braceDepth;
            }
        }
        if (braceDepth <= 0) {
            break;
        }

        const size_t q0 = line.find('"');
        if (q0 == std::string::npos) {
            continue;
        }
        size_t q1 = q0 + 1;
        bool escaped = false;
        for (; q1 < line.size(); ++q1) {
            const char ch = line[q1];
            if (escaped) {
                escaped = false;
                continue;
            }
            if (ch == '\\') {
                escaped = true;
                continue;
            }
            if (ch == '"') {
                break;
            }
        }
        if (q1 >= line.size()) {
            continue;
        }
        const size_t colon = line.find(':', q1 + 1);
        if (colon == std::string::npos) {
            continue;
        }

        std::string numPart = Trim(line.substr(colon + 1));
        if (!numPart.empty() && numPart.back() == ',') {
            numPart.pop_back();
        }
        numPart = Trim(numPart);
        if (numPart.empty()) {
            continue;
        }

        std::istringstream iss(numPart);
        int id = -1;
        iss >> id;
        if (!iss || id < 0) {
            continue;
        }
        const std::string keyEscaped = line.substr(q0 + 1, q1 - q0 - 1);
        (*vocab)[DecodeJsonString(keyEscaped)] = id;
    }
    return !vocab->empty();
}

std::vector<int> EncodeTextWithVocab(const std::string& text, const std::map<std::string, int>& vocab) {
    std::vector<int> ids;
    const auto chars = SplitUtf8(text);
    ids.reserve(chars.size());
    const auto spaceIt = vocab.find(" ");
    const bool hasSpaceToken = (spaceIt != vocab.end());
    bool prevWasUnknown = false;
    for (const auto& token : chars) {
        const auto it = vocab.find(token);
        if (it != vocab.end()) {
            ids.push_back(it->second);
            prevWasUnknown = false;
        } else if (!token.empty() && !std::isspace(static_cast<unsigned char>(token[0])) && hasSpaceToken) {
            if (!prevWasUnknown) {
                ids.push_back(spaceIt->second);
            }
            prevWasUnknown = true;
        }
    }
    return ids;
}

std::string NormalizeEspeakPhonemes(const std::string& phonemes, const std::string& languageProfile) {
    std::string out;
    out.reserve(phonemes.size());
    for (const auto& ch : SplitUtf8(phonemes)) {
        if (ch == "'" || ch == "_" || ch == "|" || ch == "\n" || ch == "\r" || ch == "\t") {
            continue;
        }
        if (ch == "-") {
            continue;
        }
        if (ch == "@") {
            out += "\xC9\x99";
            continue;
        }
        if (languageProfile == "zh" && ch == ".") {
            continue;
        }
        out += ch;
    }
    return out;
}

bool TextToPhonemes(const std::string& text, const std::string& languageProfile, const std::string& espeakDataPath, std::string* out) {
    const int sampleRate = espeak_Initialize(AUDIO_OUTPUT_SYNCHRONOUS, 0, espeakDataPath.c_str(), espeakINITIALIZE_DONT_EXIT);
    if (sampleRate <= 0) {
        return false;
    }

    std::vector<const char*> voiceCandidates;
    if (languageProfile == "zh") {
        voiceCandidates = {"cmn", "zh", "zhy"};
    } else {
        voiceCandidates = {"en-us", "en"};
    }

    bool voiceSet = false;
    for (const auto* voiceName : voiceCandidates) {
        if (espeak_SetVoiceByName(voiceName) == EE_OK) {
            voiceSet = true;
            break;
        }
    }
    if (!voiceSet) {
        espeak_Terminate();
        return false;
    }

    const void* textPtr = static_cast<const void*>(text.c_str());
    out->clear();
    const int phonemeMode = espeakPHONEMES_IPA;
    while (textPtr != nullptr) {
        const char* clause = espeak_TextToPhonemes(&textPtr, espeakCHARS_UTF8, phonemeMode);
        if (clause == nullptr) {
            break;
        }
        if (!out->empty()) {
            out->push_back(' ');
        }
        out->append(clause);
    }
    *out = NormalizeEspeakPhonemes(*out, languageProfile);
    espeak_Terminate();
    return !out->empty();
}

std::vector<int> BuildInputIdsFromText(
    const std::string& text,
    const std::string& languageProfile,
    const std::string& tokenizerPath,
    const std::string& espeakDataPath) {
    std::map<std::string, int> vocab;
    if (!LoadTokenizerVocab(tokenizerPath, &vocab)) {
        return {};
    }

    const std::string normalizedText = NormalizeInputText(text, languageProfile);
    std::string phonemes;
    if (!TextToPhonemes(normalizedText, languageProfile, espeakDataPath, &phonemes)) {
        return {};
    }

    std::vector<int> ids = EncodeTextWithVocab(phonemes, vocab);
    if (ids.empty()) {
        ids = EncodeTextWithVocab(text, vocab);
    }
    if (ids.empty()) {
        return {};
    }

    std::vector<int> padded;
    padded.reserve(ids.size() + 2);
    padded.emplace_back(0);
    padded.insert(padded.end(), ids.begin(), ids.end());
    padded.emplace_back(0);
    return padded;
}

bool FillInputIds(const VARP& inputIds, const std::vector<int>& ids) {
    const auto* info = inputIds->getInfo();
    if (info == nullptr || static_cast<int>(info->size) != static_cast<int>(ids.size())) {
        return false;
    }
    if (info->type.code == halide_type_int && info->type.bits == 32) {
        auto* data = inputIds->writeMap<int>();
        if (!data) {
            return false;
        }
        for (int i = 0; i < static_cast<int>(ids.size()); ++i) {
            data[i] = ids[i];
        }
        return true;
    }
    if (info->type.code == halide_type_int && info->type.bits == 64) {
        auto* data = inputIds->writeMap<long long>();
        if (!data) {
            return false;
        }
        for (int i = 0; i < static_cast<int>(ids.size()); ++i) {
            data[i] = static_cast<long long>(ids[i]);
        }
        return true;
    }
    auto* data = inputIds->writeMap<float>();
    if (!data) {
        return false;
    }
    for (int i = 0; i < static_cast<int>(ids.size()); ++i) {
        data[i] = static_cast<float>(ids[i]);
    }
    return true;
}

bool LoadVoiceFrame(const std::string& voicePath, int tokenCount, std::vector<float>* frame) {
    std::ifstream in(voicePath, std::ios::binary);
    if (!in.is_open()) {
        return false;
    }
    in.seekg(0, std::ios::end);
    const auto fileSize = in.tellg();
    in.seekg(0, std::ios::beg);
    if (fileSize <= 0 || (fileSize % static_cast<std::streamoff>(sizeof(float))) != 0) {
        return false;
    }

    std::vector<float> all(static_cast<size_t>(fileSize / static_cast<std::streamoff>(sizeof(float))));
    in.read(reinterpret_cast<char*>(all.data()), fileSize);
    if (!in.good() && !in.eof()) {
        return false;
    }
    if (all.size() % 256 != 0) {
        return false;
    }
    const int frameCount = static_cast<int>(all.size() / 256);
    const int frameIndex = std::max(0, std::min(tokenCount, frameCount - 1));
    frame->assign(all.begin() + frameIndex * 256, all.begin() + (frameIndex + 1) * 256);
    return true;
}

bool FillStyle(const VARP& style, const std::vector<float>& styleVec) {
    const auto* info = style->getInfo();
    if (info == nullptr || static_cast<int>(info->size) != static_cast<int>(styleVec.size())) {
        return false;
    }
    if (info->type.code == halide_type_float) {
        auto* data = style->writeMap<float>();
        if (!data) {
            return false;
        }
        for (int i = 0; i < static_cast<int>(styleVec.size()); ++i) {
            data[i] = styleVec[i];
        }
        return true;
    }
    if (info->type.code == halide_type_int && info->type.bits == 32) {
        auto* data = style->writeMap<int>();
        if (!data) {
            return false;
        }
        for (int i = 0; i < static_cast<int>(styleVec.size()); ++i) {
            data[i] = static_cast<int>(std::lround(styleVec[i]));
        }
        return true;
    }
    return false;
}

bool FillSpeed(const VARP& speed, int speedPercent) {
    const auto* info = speed->getInfo();
    if (info == nullptr || info->size <= 0) {
        return false;
    }
    const float factor = std::max(0.5f, std::min(2.0f, static_cast<float>(speedPercent) / 50.0f));
    if (info->type.code == halide_type_float) {
        FillVarWithValue<float>(speed, factor);
        return true;
    }
    if (info->type.code == halide_type_int && info->type.bits == 32) {
        FillVarWithValue<int>(speed, static_cast<int>(std::lround(factor)));
        return true;
    }
    FillVarWithValue<long long>(speed, static_cast<long long>(std::lround(factor)));
    return true;
}

int FindLikelyInputIdsIndex(const std::vector<Variable::Info>& infos) {
    for (int i = 0; i < static_cast<int>(infos.size()); ++i) {
        if (infos[i].type.code == halide_type_int && infos[i].dim.size() >= 2) {
            return i;
        }
    }
    return infos.empty() ? -1 : 0;
}

int FindLikelyStyleIndex(const std::vector<Variable::Info>& infos, int inputIdsIndex) {
    for (int i = 0; i < static_cast<int>(infos.size()); ++i) {
        if (i == inputIdsIndex) {
            continue;
        }
        if ((!infos[i].dim.empty() && infos[i].dim.back() == 256) || infos[i].size == 256) {
            return i;
        }
    }
    for (int i = 0; i < static_cast<int>(infos.size()); ++i) {
        if (i != inputIdsIndex) {
            return i;
        }
    }
    return -1;
}

std::string DetectLanguageProfile(const std::string& language, const std::string& modelPath) {
    std::string lowerLang = language;
    std::transform(lowerLang.begin(), lowerLang.end(), lowerLang.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    if (lowerLang == "zh" || lowerLang == "zh_cn" || lowerLang == "cn") {
        return "zh";
    }
    std::string lowerModel = modelPath;
    std::transform(lowerModel.begin(), lowerModel.end(), lowerModel.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    if (lowerModel.find("zh_cn") != std::string::npos || lowerModel.find("/zh/") != std::string::npos) {
        return "zh";
    }
    return "en";
}

void AppendFloatWaveToPcm16(const float* data, int size, std::vector<char>* pcm) {
    if (data == nullptr || size <= 0 || pcm == nullptr) {
        return;
    }
    const size_t oldSize = pcm->size();
    pcm->resize(oldSize + static_cast<size_t>(size) * sizeof(short));
    auto* out = reinterpret_cast<short*>(pcm->data() + oldSize);
    for (int i = 0; i < size; ++i) {
        const float v = std::max(-1.0f, std::min(1.0f, data[i]));
        out[i] = static_cast<short>(std::lround(v * 32767.0f));
    }
}

void AppendSilencePcm16(std::vector<char>* pcm, int sampleRate, int ms) {
    if (pcm == nullptr || sampleRate <= 0 || ms <= 0) {
        return;
    }
    const int samples = sampleRate * ms / 1000;
    pcm->insert(pcm->end(), static_cast<size_t>(samples) * sizeof(short), 0);
}

} // namespace

TtsOfflineBiz::TtsOfflineBiz(const OfflineTtsConfig& config,
                             const TtsCallbacks& callbacks,
                             void* cbContext)
    : mConfig(config),
      mCallbacks(callbacks),
      mCallbackCtx(cbContext),
      mCsid("tts-offline-" + std::to_string(gSessionIdSeq.fetch_add(1, std::memory_order_relaxed))) {}

int TtsOfflineBiz::start() {
    TtsSessionState expected = TtsSessionState::Idle;
    if (!mState.compare_exchange_strong(expected, TtsSessionState::Connecting)) {
        return LUMI_ERROR_INVALID_STATE;
    }
    if (mConfig.modelPath.empty() || mConfig.tokenizerPath.empty() || mConfig.voicePath.empty()) {
        mState.store(TtsSessionState::Error);
        return emitError(LUMI_ERROR_INVALID_PARAM, "offline config missing model/tokenizer/voice path");
    }
    mBufferedText.clear();
    mState.store(TtsSessionState::Running);
    return LUMI_SUCCESS;
}

int TtsOfflineBiz::stop() {
    if (mState.load() == TtsSessionState::Idle) {
        return LUMI_SUCCESS;
    }
    mState.store(TtsSessionState::Idle);
    if (mCallbacks.onClosed) {
        mCallbacks.onClosed(mCallbackCtx);
    }
    return LUMI_SUCCESS;
}

int TtsOfflineBiz::cancel() {
    mBufferedText.clear();
    const TtsSessionState old = mState.exchange(TtsSessionState::Idle);
    if (old != TtsSessionState::Idle && mCallbacks.onClosed) {
        mCallbacks.onClosed(mCallbackCtx);
    }
    return LUMI_SUCCESS;
}

int TtsOfflineBiz::writeText(DataStatus ds, const std::string& text) {
    if (mState.load() != TtsSessionState::Running) {
        return LUMI_ERROR_INVALID_STATE;
    }
    switch (ds) {
        case DataStatus::DS_BEGIN:
            mBufferedText = text;
            return LUMI_SUCCESS;
        case DataStatus::DS_CONTINUE:
            mBufferedText += text;
            return LUMI_SUCCESS;
        case DataStatus::DS_END: {
            mBufferedText += text;
            mState.store(TtsSessionState::Closing);
            const int ret = synthesizeText(mBufferedText);
            mBufferedText.clear();
            mState.store(ret == LUMI_SUCCESS ? TtsSessionState::Running : TtsSessionState::Error);
            return ret;
        }
        case DataStatus::DS_ONESHOT: {
            mState.store(TtsSessionState::Closing);
            const int ret = synthesizeText(text);
            mBufferedText.clear();
            mState.store(ret == LUMI_SUCCESS ? TtsSessionState::Running : TtsSessionState::Error);
            return ret;
        }
        default:
            return LUMI_ERROR_INVALID_PARAM;
    }
}

int TtsOfflineBiz::setVoice(const std::string& voiceName) {
    if (voiceName.empty()) {
        return LUMI_ERROR_INVALID_PARAM;
    }
    mConfig.voiceName = voiceName;
    return LUMI_SUCCESS;
}

int TtsOfflineBiz::setProsody(int speed, int pitch, int volume) {
    auto clamp100 = [](int v) { return std::max(0, std::min(100, v)); };
    mConfig.speed = clamp100(speed);
    mConfig.pitch = clamp100(pitch);
    mConfig.volume = clamp100(volume);
    return LUMI_SUCCESS;
}

TtsSessionState TtsOfflineBiz::getState() const {
    return mState.load();
}

std::string TtsOfflineBiz::getSessionId() const {
    return mCsid;
}

int TtsOfflineBiz::emitError(int code, const std::string& msg) {
    if (mCallbacks.onError) {
        mCallbacks.onError(mCallbackCtx, code, msg);
    }
    return code;
}

int TtsOfflineBiz::synthesizeText(const std::string& text) {
    if (text.empty()) {
        return LUMI_SUCCESS;
    }

    MNN::BackendConfig backendConfig;
    auto executor = Executor::newExecutor(MNN_FORWARD_CPU, backendConfig, std::max(1, mConfig.numThreads));
    if (!executor) {
        return emitError(LUMI_ERROR_INTERNAL, "failed to create MNN executor");
    }
    ExecutorScope scope(executor);

    MNN::ScheduleConfig scheduleConfig;
    scheduleConfig.type = MNN_FORWARD_CPU;
    scheduleConfig.numThread = std::max(1, mConfig.numThreads);
    std::shared_ptr<Executor::RuntimeManager> runtimeManager(
        Executor::RuntimeManager::createRuntimeManager(scheduleConfig),
        Executor::RuntimeManager::destroy);
    if (!runtimeManager) {
        return emitError(LUMI_ERROR_INTERNAL, "failed to create runtime manager");
    }

    std::shared_ptr<Module> module(Module::load(kInputNames, kOutputNames, mConfig.modelPath.c_str(), runtimeManager));
    if (!module) {
        return emitError(LUMI_ERROR_MODEL, "failed to load model from path: " + mConfig.modelPath);
    }

    const auto* modelInfo = module->getInfo();
    if (!modelInfo || modelInfo->inputs.size() < 3) {
        return emitError(LUMI_ERROR_MODEL, "invalid model input metadata");
    }

    const int inputIdsIndex = FindLikelyInputIdsIndex(modelInfo->inputs);
    const int styleIndex = FindLikelyStyleIndex(modelInfo->inputs, inputIdsIndex);
    int speedIndex = -1;
    for (int i = 0; i < static_cast<int>(modelInfo->inputs.size()); ++i) {
        if (i != inputIdsIndex && i != styleIndex) {
            speedIndex = i;
            break;
        }
    }
    if (inputIdsIndex < 0 || styleIndex < 0 || speedIndex < 0) {
        return emitError(LUMI_ERROR_MODEL, "failed to infer model input order");
    }

    const std::string profile = DetectLanguageProfile(mConfig.language, mConfig.modelPath);
    const std::string espeakPath = mConfig.espeakDataPath.empty() ? "./assets/linguistic" : mConfig.espeakDataPath;
    const auto segments = SplitTextSegments(text, profile);

    std::vector<char> pcmBytes;
    for (int segIdx = 0; segIdx < static_cast<int>(segments.size()); ++segIdx) {
        const auto tokenIds = BuildInputIdsFromText(segments[segIdx], profile, mConfig.tokenizerPath, espeakPath);
        if (tokenIds.empty()) {
            return emitError(LUMI_ERROR_INTERNAL, "failed to tokenize text segment");
        }
        if (tokenIds.size() > 512) {
            return emitError(LUMI_ERROR_INVALID_PARAM, "input token size exceeds model context");
        }

        std::vector<float> styleVector;
        if (!LoadVoiceFrame(mConfig.voicePath, static_cast<int>(tokenIds.size()) - 2, &styleVector)) {
            return emitError(LUMI_ERROR_IO, "failed to load voice frame: " + mConfig.voicePath);
        }

        std::vector<VARP> modelInputs(modelInfo->inputs.size());
        modelInputs[styleIndex] = CreateInputVar(&modelInfo->inputs[styleIndex], {1, 256});
        modelInputs[inputIdsIndex] = CreateInputVar(&modelInfo->inputs[inputIdsIndex], {1, static_cast<int>(tokenIds.size())});
        modelInputs[speedIndex] = CreateInputVar(&modelInfo->inputs[speedIndex], {1});

        if (!FillStyle(modelInputs[styleIndex], styleVector)) {
            return emitError(LUMI_ERROR_INTERNAL, "failed to fill style input tensor");
        }
        if (!FillInputIds(modelInputs[inputIdsIndex], tokenIds)) {
            return emitError(LUMI_ERROR_INTERNAL, "failed to fill input_ids tensor");
        }
        if (!FillSpeed(modelInputs[speedIndex], mConfig.speed)) {
            return emitError(LUMI_ERROR_INTERNAL, "failed to fill speed tensor");
        }

        const auto outputs = module->onForward(modelInputs);
        if (outputs.empty() || outputs[0] == nullptr) {
            return emitError(LUMI_ERROR_INTERNAL, "model forward failed");
        }
        const auto* outputInfo = outputs[0]->getInfo();
        if (outputInfo == nullptr || outputInfo->size <= 0) {
            return emitError(LUMI_ERROR_INTERNAL, "invalid output tensor");
        }
        const float* waveform = outputs[0]->readMap<float>();
        if (waveform == nullptr) {
            return emitError(LUMI_ERROR_INTERNAL, "failed to read waveform output");
        }

        AppendFloatWaveToPcm16(waveform, static_cast<int>(outputInfo->size), &pcmBytes);
        if (segIdx + 1 < static_cast<int>(segments.size())) {
            AppendSilencePcm16(&pcmBytes, mConfig.sampleRate, 50);
        }
    }

    if (pcmBytes.empty()) {
        return emitError(LUMI_ERROR_INTERNAL, "synthesis output is empty");
    }

    if (mCallbacks.onAudioData) {
        const int sampleRate = std::max(1, mConfig.sampleRate);
        const size_t chunkBytes = static_cast<size_t>(sampleRate * kDefaultChunkMs / 1000) * sizeof(short);
        size_t offset = 0;
        while (offset < pcmBytes.size()) {
            const size_t remain = pcmBytes.size() - offset;
            const size_t current = std::min(remain, std::max<size_t>(chunkBytes, 1));
            const bool isLast = (offset + current) >= pcmBytes.size();
            mCallbacks.onAudioData(mCallbackCtx, pcmBytes.data() + offset, current, isLast);
            offset += current;
        }
    }

    if (mCallbacks.onCompleted) {
        mCallbacks.onCompleted(mCallbackCtx);
    }
    return LUMI_SUCCESS;
}

} // namespace LUMI
