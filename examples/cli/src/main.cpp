#include <MNN/MNNForwardType.h>
#include <MNN/expr/Executor.hpp>
#include <MNN/expr/ExecutorScope.hpp>
#include <MNN/expr/Expr.hpp>
#include <MNN/expr/Module.hpp>
#include <MNN/expr/NeuralNetWorkOp.hpp>
#include <espeak-ng/speak_lib.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

namespace {
using namespace MNN::Express;

constexpr int kDefaultThreadCount = 4;
constexpr int kPrintValueCount = 10;
constexpr int kDefaultSampleRate = 24000;
constexpr int kDefaultWavBits = 16;
const std::string kDefaultEnModelPath = "./assets/models/tts/mnn/kokoro/en/model.mnn";
const std::string kDefaultZhModelPath = "./assets/models/tts/mnn/kokoro/zh_cn/model.mnn";
const std::string kDefaultEnTokenizerPath = "./assets/models/tts/onnx/kokoro/en/tokenizer.json";
const std::string kDefaultZhTokenizerPath = "./assets/models/tts/onnx/kokoro/zh_cn/tokenizer.json";
const std::string kDefaultEnVoicePath = "./assets/models/tts/onnx/kokoro/en/voices/af.bin";
const std::string kDefaultZhVoicePath = "./assets/models/tts/onnx/kokoro/zh_cn/af_maple.bin";
const std::string kDefaultEspeakDataPath = "./assets/linguistic";
const std::string kDefaultEnText = "Hello, welcome to this MNN Kokoro demo.";
const std::string kDefaultZhText = "你好，欢迎使用MNN中文语音合成演示。";
const std::vector<std::string> kInputNames = {"style", "input_ids", "speed"};
const std::vector<std::string> kOutputNames = {"waveform"};

std::vector<int> NormalizeShape(const MNN::Express::Variable::Info* info, const std::vector<int>& fallback) {
    if (info == nullptr || info->dim.empty()) {
        return fallback;
    }
    std::vector<int> result = info->dim;
    for (int i = 0; i < static_cast<int>(result.size()); ++i) {
        if (result[i] <= 0) {
            result[i] = i < static_cast<int>(fallback.size()) ? fallback[i] : 1;
        }
    }
    return result;
}

VARP CreateInputVar(const MNN::Express::Variable::Info* info, const std::vector<int>& fallbackShape) {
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
    const int elementCount = static_cast<int>(info->size);
    for (int i = 0; i < elementCount; ++i) {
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

std::string Utf8FromCodepoint(uint32_t cp) {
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
                int h0 = HexToInt(s[i + 1]);
                int h1 = HexToInt(s[i + 2]);
                int h2 = HexToInt(s[i + 3]);
                int h3 = HexToInt(s[i + 4]);
                if (h0 < 0 || h1 < 0 || h2 < 0 || h3 < 0) {
                    break;
                }
                i += 4;
                const uint32_t cp = static_cast<uint32_t>((h0 << 12) | (h1 << 8) | (h2 << 4) | h3);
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
        unsigned char c = static_cast<unsigned char>(s[i]);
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
    std::vector<std::string> chars = SplitUtf8(text);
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
        const bool splitByCommon = (ch == "." || ch == "!" || ch == "?" || ch == "\n");
        bool split = splitByCommon;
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

bool LoadTokenizerVocab(const std::string& tokenizerPath, std::map<std::string, int32_t>* vocab) {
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
        int32_t id = -1;
        iss >> id;
        if (!iss || id < 0) {
            continue;
        }
        const std::string keyEscaped = line.substr(q0 + 1, q1 - q0 - 1);
        (*vocab)[DecodeJsonString(keyEscaped)] = id;
    }
    return !vocab->empty();
}

std::vector<int32_t> EncodeTextWithVocab(const std::string& text, const std::map<std::string, int32_t>& vocab) {
    std::vector<int32_t> ids;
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
            // Keep sequence continuity when a few symbols are out-of-vocab.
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
            out += "\xC9\x99";  // schwa: ə
            continue;
        }
        if (languageProfile == "zh" && ch == ".") {
            // Clause separators from espeak-ng are not part of Kokoro zh symbols.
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

std::vector<int32_t> BuildInputIdsFromText(
    const std::string& text,
    const std::string& languageProfile,
    const std::string& tokenizerPath,
    const std::string& espeakDataPath) {
    std::map<std::string, int32_t> vocab;
    if (!LoadTokenizerVocab(tokenizerPath, &vocab)) {
        return {};
    }

    const std::string normalizedText = NormalizeInputText(text, languageProfile);
    std::string phonemes;
    if (!TextToPhonemes(normalizedText, languageProfile, espeakDataPath, &phonemes)) {
        return {};
    }

    std::vector<int32_t> ids = EncodeTextWithVocab(phonemes, vocab);
    if (ids.empty()) {
        ids = EncodeTextWithVocab(text, vocab);
    }
    if (ids.empty()) {
        return {};
    }

    std::vector<int32_t> padded;
    padded.reserve(ids.size() + 2);
    padded.emplace_back(0);
    padded.insert(padded.end(), ids.begin(), ids.end());
    padded.emplace_back(0);
    return padded;
}

bool FillInputIds(const VARP& inputIds, const std::vector<int32_t>& ids) {
    const auto* info = inputIds->getInfo();
    if (info == nullptr) {
        return false;
    }
    const int elementCount = static_cast<int>(info->size);
    if (elementCount <= 0 || elementCount != static_cast<int>(ids.size())) {
        return false;
    }
    if (info->type.code == halide_type_int && info->type.bits == 32) {
        auto* data = inputIds->writeMap<int32_t>();
        if (!data) {
            return false;
        }
        for (int i = 0; i < elementCount; ++i) {
            data[i] = ids[i];
        }
        return true;
    }
    if (info->type.code == halide_type_int && info->type.bits == 64) {
        auto* data = inputIds->writeMap<int64_t>();
        if (!data) {
            return false;
        }
        for (int i = 0; i < elementCount; ++i) {
            data[i] = static_cast<int64_t>(ids[i]);
        }
        return true;
    }
    auto* data = inputIds->writeMap<float>();
    if (!data) {
        return false;
    }
    for (int i = 0; i < elementCount; ++i) {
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
    const std::streamoff fileSize = in.tellg();
    in.seekg(0, std::ios::beg);
    if (fileSize <= 0 || fileSize % static_cast<std::streamoff>(sizeof(float)) != 0) {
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
    if (info == nullptr || info->size <= 0 || static_cast<int>(styleVec.size()) != static_cast<int>(info->size)) {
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
        auto* data = style->writeMap<int32_t>();
        if (!data) {
            return false;
        }
        for (int i = 0; i < static_cast<int>(styleVec.size()); ++i) {
            data[i] = static_cast<int32_t>(std::lround(styleVec[i]));
        }
        return true;
    }
    return false;
}

bool FillSpeed(const VARP& speed) {
    const auto* info = speed->getInfo();
    if (info == nullptr || info->size <= 0) {
        return false;
    }
    if (info->type.code == halide_type_float) {
        FillVarWithValue<float>(speed, 1.0f);
        return true;
    }
    if (info->type.code == halide_type_int && info->type.bits == 32) {
        FillVarWithValue<int32_t>(speed, 1);
        return true;
    }
    FillVarWithValue<int64_t>(speed, 1);
    return true;
}

void PrintOutput(const VARP& output) {
    const auto* info = output->getInfo();
    if (info == nullptr) {
        std::cerr << "Failed to fetch output info." << std::endl;
        return;
    }
    const int elementCount = static_cast<int>(info->size);
    const int printCount = std::min(elementCount, kPrintValueCount);
    std::cout << "Output element count: " << elementCount << std::endl;
    std::cout << "First " << printCount << " values:" << std::endl;

    if (info->type.code == halide_type_float) {
        const float* values = output->readMap<float>();
        for (int i = 0; i < printCount; ++i) {
            std::cout << "  [" << i << "] = " << values[i] << std::endl;
        }
        return;
    }

    if (info->type.code == halide_type_int && info->type.bits == 32) {
        const int32_t* values = output->readMap<int32_t>();
        for (int i = 0; i < printCount; ++i) {
            std::cout << "  [" << i << "] = " << values[i] << std::endl;
        }
        return;
    }

    if (info->type.code == halide_type_int && info->type.bits == 64) {
        const int64_t* values = output->readMap<int64_t>();
        for (int i = 0; i < printCount; ++i) {
            std::cout << "  [" << i << "] = " << values[i] << std::endl;
        }
        return;
    }
    std::cout << "  Output type unsupported for direct print." << std::endl;
}

bool WriteWavMono16(const std::string& wavPath, const float* samples, int sampleCount, int sampleRate) {
    if (samples == nullptr || sampleCount <= 0 || sampleRate <= 0) {
        return false;
    }
    std::ofstream out(wavPath, std::ios::binary);
    if (!out.is_open()) {
        return false;
    }

    const uint16_t numChannels = 1;
    const uint16_t bitsPerSample = kDefaultWavBits;
    const uint32_t byteRate = static_cast<uint32_t>(sampleRate) * numChannels * bitsPerSample / 8;
    const uint16_t blockAlign = static_cast<uint16_t>(numChannels * bitsPerSample / 8);
    const uint32_t dataChunkSize = static_cast<uint32_t>(sampleCount) * blockAlign;
    const uint32_t riffChunkSize = 36 + dataChunkSize;

    out.write("RIFF", 4);
    out.write(reinterpret_cast<const char*>(&riffChunkSize), sizeof(riffChunkSize));
    out.write("WAVE", 4);
    out.write("fmt ", 4);

    const uint32_t fmtChunkSize = 16;
    const uint16_t audioFormat = 1;  // PCM
    out.write(reinterpret_cast<const char*>(&fmtChunkSize), sizeof(fmtChunkSize));
    out.write(reinterpret_cast<const char*>(&audioFormat), sizeof(audioFormat));
    out.write(reinterpret_cast<const char*>(&numChannels), sizeof(numChannels));
    out.write(reinterpret_cast<const char*>(&sampleRate), sizeof(sampleRate));
    out.write(reinterpret_cast<const char*>(&byteRate), sizeof(byteRate));
    out.write(reinterpret_cast<const char*>(&blockAlign), sizeof(blockAlign));
    out.write(reinterpret_cast<const char*>(&bitsPerSample), sizeof(bitsPerSample));
    out.write("data", 4);
    out.write(reinterpret_cast<const char*>(&dataChunkSize), sizeof(dataChunkSize));

    for (int i = 0; i < sampleCount; ++i) {
        float v = std::max(-1.0f, std::min(1.0f, samples[i]));
        const int16_t s = static_cast<int16_t>(std::lround(v * 32767.0f));
        out.write(reinterpret_cast<const char*>(&s), sizeof(s));
    }
    return out.good();
}

std::string ToLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool Contains(const std::string& src, const std::string& key) {
    return src.find(key) != std::string::npos;
}

bool ParsePositiveInt(const std::string& text, int* out) {
    if (text.empty()) {
        return false;
    }
    char* end = nullptr;
    const long value = std::strtol(text.c_str(), &end, 10);
    if (end == text.c_str() || *end != '\0') {
        return false;
    }
    if (value <= 0 || value > static_cast<long>(std::numeric_limits<int>::max())) {
        return false;
    }
    *out = static_cast<int>(value);
    return true;
}

struct RunConfig {
    std::string modelPath;
    std::string tokenizerPath;
    std::string inputText;
    std::string wavPath;
    int sampleRate;
    std::string voicePath;
    std::string espeakDataPath;
    std::string profile;
};

RunConfig ResolveRunConfig(int argc, char** argv) {
    const std::string firstArg = argc > 1 ? argv[1] : "en";
    const std::string firstArgLower = ToLower(firstArg);

    bool usePreset = false;
    bool zhPreset = false;
    if (firstArgLower == "en") {
        usePreset = true;
    } else if (firstArgLower == "zh" || firstArgLower == "zh_cn" || firstArgLower == "cn") {
        usePreset = true;
        zhPreset = true;
    }

    const std::string profile = zhPreset ? "zh" : "en";
    const std::string modelPath = usePreset ? (zhPreset ? kDefaultZhModelPath : kDefaultEnModelPath) : firstArg;
    std::string tokenizerPath = zhPreset ? kDefaultZhTokenizerPath : kDefaultEnTokenizerPath;
    if (!usePreset) {
        const std::string lowerModelPath = ToLower(modelPath);
        if (Contains(lowerModelPath, "/zh_cn/") || Contains(lowerModelPath, "zh_cn")) {
            tokenizerPath = kDefaultZhTokenizerPath;
        }
    }

    std::string defaultVoice = kDefaultEnVoicePath;
    if (zhPreset) {
        defaultVoice = kDefaultZhVoicePath;
    } else if (!usePreset) {
        const std::string lowerModelPath = ToLower(modelPath);
        if (Contains(lowerModelPath, "/zh_cn/") || Contains(lowerModelPath, "zh_cn")) {
            defaultVoice = kDefaultZhVoicePath;
        }
    }
    const std::string inputText = argc > 2 ? argv[2] : (profile == "zh" ? kDefaultZhText : kDefaultEnText);
    const std::string wavPath = argc > 3 ? argv[3] : "./dist/output.wav";
    int sampleRate = kDefaultSampleRate;
    if (argc > 4) {
        if (!ParsePositiveInt(argv[4], &sampleRate)) {
            std::cerr << "Invalid sample rate: " << argv[4]
                      << ". It must be a positive integer (example: 24000)." << std::endl;
            sampleRate = kDefaultSampleRate;
        }
    }
    const std::string voicePath = argc > 5 ? argv[5] : defaultVoice;
    const std::string espeakDataPath = argc > 6 ? argv[6] : kDefaultEspeakDataPath;
    return {modelPath, tokenizerPath, inputText, wavPath, sampleRate, voicePath, espeakDataPath, profile};
}

int FindLikelyInputIdsIndex(const std::vector<MNN::Express::Variable::Info>& infos) {
    for (int i = 0; i < static_cast<int>(infos.size()); ++i) {
        const auto& info = infos[i];
        const bool intType = info.type.code == halide_type_int;
        if (!intType) {
            continue;
        }
        if (info.dim.size() >= 2) {
            return i;
        }
    }
    return infos.empty() ? -1 : 0;
}

int FindLikelyStyleIndex(const std::vector<MNN::Express::Variable::Info>& infos, int inputIdsIndex) {
    for (int i = 0; i < static_cast<int>(infos.size()); ++i) {
        if (i == inputIdsIndex) {
            continue;
        }
        const auto& info = infos[i];
        if (!info.dim.empty() && info.dim.back() == 256) {
            return i;
        }
        if (info.size == 256) {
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
}  // namespace

int main(int argc, char** argv) {
    const auto config = ResolveRunConfig(argc, argv);
    std::cout << "Language/profile: " << config.profile << std::endl;
    std::cout << "Using model: " << config.modelPath << std::endl;
    std::cout << "Using tokenizer: " << config.tokenizerPath << std::endl;
    std::cout << "Using voice: " << config.voicePath << std::endl;
    std::cout << "Input text: " << config.inputText << std::endl;

    MNN::BackendConfig backendConfig;
    auto executor = Executor::newExecutor(MNN_FORWARD_CPU, backendConfig, kDefaultThreadCount);
    ExecutorScope scope(executor);

    MNN::ScheduleConfig scheduleConfig;
    scheduleConfig.type = MNN_FORWARD_CPU;
    scheduleConfig.numThread = kDefaultThreadCount;
    std::shared_ptr<Executor::RuntimeManager> runtimeManager(
        Executor::RuntimeManager::createRuntimeManager(scheduleConfig),
        Executor::RuntimeManager::destroy);
    if (!runtimeManager) {
        std::cerr << "Failed to create runtime manager." << std::endl;
        return 1;
    }

    std::shared_ptr<Module> module(Module::load(kInputNames, kOutputNames, config.modelPath.c_str(), runtimeManager));
    if (!module) {
        std::cerr << "Failed to load module from model: " << config.modelPath << std::endl;
        return 1;
    }

    const auto* modelInfo = module->getInfo();
    if (!modelInfo || modelInfo->inputs.size() < 3) {
        std::cerr << "Model input metadata is invalid." << std::endl;
        return 1;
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
        std::cerr << "Failed to infer input order from model metadata." << std::endl;
        return 1;
    }

    const std::vector<std::string> segments = SplitTextSegments(config.inputText, config.profile);
    std::vector<float> mergedWaveform;
    int totalTokenCount = 0;

    for (int segIdx = 0; segIdx < static_cast<int>(segments.size()); ++segIdx) {
        const auto tokenIds = BuildInputIdsFromText(
            segments[segIdx], config.profile, config.tokenizerPath, config.espeakDataPath);
        if (tokenIds.empty()) {
            std::cerr << "Failed to build input_ids for segment: " << segments[segIdx] << std::endl;
            return 1;
        }
        if (tokenIds.size() > 512) {
            std::cerr << "Input token count exceeds model context limit: " << tokenIds.size() << std::endl;
            return 1;
        }
        totalTokenCount += static_cast<int>(tokenIds.size());

        std::vector<float> styleVector;
        if (!LoadVoiceFrame(config.voicePath, static_cast<int>(tokenIds.size()) - 2, &styleVector)) {
            std::cerr << "Failed to load style vector from voice file: " << config.voicePath << std::endl;
            return 1;
        }

        std::vector<VARP> modelInputs(modelInfo->inputs.size());
        modelInputs[styleIndex] = CreateInputVar(&modelInfo->inputs[styleIndex], {1, 256});
        modelInputs[inputIdsIndex] = CreateInputVar(&modelInfo->inputs[inputIdsIndex], {1, static_cast<int>(tokenIds.size())});
        modelInputs[speedIndex] = CreateInputVar(&modelInfo->inputs[speedIndex], {1});

        if (!FillStyle(modelInputs[styleIndex], styleVector)) {
            std::cerr << "Failed to fill style input tensor." << std::endl;
            return 1;
        }
        if (!FillInputIds(modelInputs[inputIdsIndex], tokenIds)) {
            std::cerr << "Failed to fill input_ids tensor." << std::endl;
            return 1;
        }
        if (!FillSpeed(modelInputs[speedIndex])) {
            std::cerr << "Failed to fill speed input tensor." << std::endl;
            return 1;
        }

        std::vector<VARP> outputs = module->onForward(modelInputs);
        if (outputs.empty() || outputs[0] == nullptr) {
            std::cerr << "Failed to run module forward." << std::endl;
            return 1;
        }
        const auto* outputInfo = outputs[0]->getInfo();
        if (outputInfo == nullptr || outputInfo->size <= 0) {
            std::cerr << "Output info is invalid." << std::endl;
            return 1;
        }
        const float* waveform = outputs[0]->readMap<float>();
        if (waveform == nullptr) {
            std::cerr << "Failed to read waveform output." << std::endl;
            return 1;
        }
        if (segIdx == 0) {
            PrintOutput(outputs[0]);
        }
        mergedWaveform.insert(mergedWaveform.end(), waveform, waveform + outputInfo->size);
        if (segIdx + 1 < static_cast<int>(segments.size())) {
            const int pauseSamples = config.sampleRate / 20;  // 50ms pause
            mergedWaveform.insert(mergedWaveform.end(), pauseSamples, 0.0f);
        }
    }

    std::cout << "Segment count: " << segments.size() << ", total token count(with pad): " << totalTokenCount << std::endl;
    if (mergedWaveform.empty()) {
        std::cerr << "Merged waveform is empty." << std::endl;
        return 1;
    }
    const int sampleCount = static_cast<int>(mergedWaveform.size());
    if (!WriteWavMono16(config.wavPath, mergedWaveform.data(), sampleCount, config.sampleRate)) {
        std::cerr << "Failed to write wav file: " << config.wavPath << std::endl;
        return 1;
    }
    std::cout << "WAV saved: " << config.wavPath << " (samples=" << sampleCount
              << ", sample_rate=" << config.sampleRate << ")" << std::endl;

    std::cout << "Demo finished successfully." << std::endl;
    return 0;
}
