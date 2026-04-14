#include "TtsSession.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace {

constexpr int kDefaultSampleRate = 24000;
constexpr int kDefaultWavBits = 16;
const std::string kDefaultEnModelPath = "./assets/models/tts/kokoro/en/model.mnn";
const std::string kDefaultZhModelPath = "./assets/models/tts/kokoro/zh_cn/model.mnn";
const std::string kDefaultEnTokenizerPath = "./assets/voices/en/tokenizer.json";
const std::string kDefaultZhTokenizerPath = "./assets/voices/zh_cn/tokenizer.json";
const std::string kDefaultEnVoicePath = "./assets/voices/en/af.bin";
const std::string kDefaultZhVoicePath = "./assets/voices/zh_cn/af_maple.bin";
const std::string kDefaultEspeakDataPath = "./assets/linguistic";
const std::string kDefaultEnText = "Hello, welcome to this MNN Kokoro demo.";
const std::string kDefaultZhText = "你好，欢迎使用MNN中文语音合成演示。";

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
    int sampleRate = kDefaultSampleRate;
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

    std::string defaultVoice = zhPreset ? kDefaultZhVoicePath : kDefaultEnVoicePath;
    if (!usePreset) {
        const std::string lowerModelPath = ToLower(modelPath);
        if (Contains(lowerModelPath, "/zh_cn/") || Contains(lowerModelPath, "zh_cn")) {
            defaultVoice = kDefaultZhVoicePath;
        }
    }

    RunConfig config;
    config.modelPath = modelPath;
    config.tokenizerPath = tokenizerPath;
    config.inputText = argc > 2 ? argv[2] : (profile == "zh" ? kDefaultZhText : kDefaultEnText);
    config.wavPath = argc > 3 ? argv[3] : "./output.wav";
    config.sampleRate = kDefaultSampleRate;
    if (argc > 4 && !ParsePositiveInt(argv[4], &config.sampleRate)) {
        std::cerr << "Invalid sample rate: " << argv[4]
                  << ". It must be a positive integer (example: 24000)." << std::endl;
        config.sampleRate = kDefaultSampleRate;
    }
    config.voicePath = argc > 5 ? argv[5] : defaultVoice;
    config.espeakDataPath = argc > 6 ? argv[6] : kDefaultEspeakDataPath;
    config.profile = profile;
    return config;
}

bool WriteWavMono16(const std::string& wavPath, const std::vector<char>& pcmBytes, int sampleRate) {
    if (pcmBytes.empty() || sampleRate <= 0) {
        return false;
    }
    const std::filesystem::path outPath(wavPath);
    if (outPath.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(outPath.parent_path(), ec);
        if (ec) {
            return false;
        }
    }
    std::ofstream out(wavPath, std::ios::binary);
    if (!out.is_open()) {
        return false;
    }

    const uint16_t numChannels = 1;
    const uint16_t bitsPerSample = kDefaultWavBits;
    const uint16_t blockAlign = static_cast<uint16_t>(numChannels * bitsPerSample / 8);
    const uint32_t byteRate = static_cast<uint32_t>(sampleRate) * blockAlign;
    const uint32_t dataChunkSize = static_cast<uint32_t>(pcmBytes.size());
    const uint32_t riffChunkSize = 36 + dataChunkSize;

    out.write("RIFF", 4);
    out.write(reinterpret_cast<const char*>(&riffChunkSize), sizeof(riffChunkSize));
    out.write("WAVE", 4);
    out.write("fmt ", 4);

    const uint32_t fmtChunkSize = 16;
    const uint16_t audioFormat = 1;
    out.write(reinterpret_cast<const char*>(&fmtChunkSize), sizeof(fmtChunkSize));
    out.write(reinterpret_cast<const char*>(&audioFormat), sizeof(audioFormat));
    out.write(reinterpret_cast<const char*>(&numChannels), sizeof(numChannels));
    out.write(reinterpret_cast<const char*>(&sampleRate), sizeof(sampleRate));
    out.write(reinterpret_cast<const char*>(&byteRate), sizeof(byteRate));
    out.write(reinterpret_cast<const char*>(&blockAlign), sizeof(blockAlign));
    out.write(reinterpret_cast<const char*>(&bitsPerSample), sizeof(bitsPerSample));
    out.write("data", 4);
    out.write(reinterpret_cast<const char*>(&dataChunkSize), sizeof(dataChunkSize));
    out.write(pcmBytes.data(), static_cast<std::streamsize>(pcmBytes.size()));
    return out.good();
}

struct TtsCallbackCtx {
    std::vector<char> pcmBytes;
    bool completed = false;
    bool closed = false;
    int errorCode = LUMI::LUMI_SUCCESS;
    std::string errorMessage;
};

} // namespace

int main(int argc, char** argv) {
    auto config = ResolveRunConfig(argc, argv);
    const std::filesystem::path sourceRoot(LUMI_SOURCE_DIR);
    if (argc <= 1) {
        const std::filesystem::path modelFromSource = sourceRoot / "assets/models/tts/kokoro" /
            (config.profile == "zh" ? "zh_cn/model.mnn" : "en/model.mnn");
        if (!std::filesystem::exists(config.modelPath) && std::filesystem::exists(modelFromSource)) {
            config.modelPath = modelFromSource.string();
        }
    }
    if (argc <= 5) {
        const std::filesystem::path voiceFromSource = sourceRoot / "assets/voices" /
            (config.profile == "zh" ? "zh_cn/af_maple.bin" : "en/af.bin");
        if (!std::filesystem::exists(config.voicePath) && std::filesystem::exists(voiceFromSource)) {
            config.voicePath = voiceFromSource.string();
        }
    }
    if (argc <= 6) {
        const std::filesystem::path espeakFromSource = sourceRoot / "assets/linguistic";
        if (!std::filesystem::exists(config.espeakDataPath) && std::filesystem::exists(espeakFromSource)) {
            config.espeakDataPath = espeakFromSource.string();
        }
    }
    const std::filesystem::path tokenizerFromSource = sourceRoot / "assets/voices" /
        (config.profile == "zh" ? "zh_cn/tokenizer.json" : "en/tokenizer.json");
    if (!std::filesystem::exists(config.tokenizerPath) && std::filesystem::exists(tokenizerFromSource)) {
        config.tokenizerPath = tokenizerFromSource.string();
    }

    std::cout << "Language/profile: " << config.profile << std::endl;
    std::cout << "Using model: " << config.modelPath << std::endl;
    std::cout << "Using tokenizer: " << config.tokenizerPath << std::endl;
    std::cout << "Using voice: " << config.voicePath << std::endl;
    std::cout << "Input text: " << config.inputText << std::endl;

    if (!std::filesystem::exists(config.modelPath)) {
        std::cerr << "Model file not found: " << config.modelPath << std::endl;
        std::cerr << "Hint: pass an absolute model path as argv[1], or run from repo root." << std::endl;
        return 1;
    }
    if (!std::filesystem::exists(config.tokenizerPath)) {
        std::cerr << "Tokenizer file not found: " << config.tokenizerPath << std::endl;
        return 1;
    }
    if (!std::filesystem::exists(config.voicePath)) {
        std::cerr << "Voice file not found: " << config.voicePath << std::endl;
        return 1;
    }
    if (!std::filesystem::exists(config.espeakDataPath)) {
        std::cerr << "eSpeak data path not found: " << config.espeakDataPath << std::endl;
        return 1;
    }

    TtsCallbackCtx cbCtx;
    LUMI::TtsCallbacks callbacks;
    callbacks.onAudioData = [](void* ctx, const char* data, size_t len, bool /*isLast*/) {
        auto* cb = static_cast<TtsCallbackCtx*>(ctx);
        if (cb == nullptr || data == nullptr || len == 0) {
            return;
        }
        cb->pcmBytes.insert(cb->pcmBytes.end(), data, data + len);
    };
    callbacks.onCompleted = [](void* ctx) {
        auto* cb = static_cast<TtsCallbackCtx*>(ctx);
        if (cb) {
            cb->completed = true;
        }
    };
    callbacks.onError = [](void* ctx, int code, const std::string& msg) {
        auto* cb = static_cast<TtsCallbackCtx*>(ctx);
        if (cb) {
            cb->errorCode = code;
            cb->errorMessage = msg;
        }
    };
    callbacks.onClosed = [](void* ctx) {
        auto* cb = static_cast<TtsCallbackCtx*>(ctx);
        if (cb) {
            cb->closed = true;
        }
    };

    LUMI::OfflineTtsConfig ttsConfig;
    ttsConfig.modelPath = config.modelPath;
    ttsConfig.tokenizerPath = config.tokenizerPath;
    ttsConfig.voicePath = config.voicePath;
    ttsConfig.espeakDataPath = config.espeakDataPath;
    ttsConfig.sampleRate = config.sampleRate;
    ttsConfig.language = config.profile == "zh" ? "zh_cn" : "en_us";
    ttsConfig.numThreads = 4;

    const int initRet = LUMI::TtsSession::init();
    if (initRet != LUMI::LUMI_SUCCESS) {
        std::cerr << "TtsSession init failed: " << initRet << std::endl;
        return 1;
    }

    auto session = LUMI::TtsSession::create(ttsConfig, callbacks, &cbCtx);
    if (!session) {
        std::cerr << "Failed to create offline tts session." << std::endl;
        LUMI::TtsSession::cleanup();
        return 1;
    }

    const int startRet = session->start();
    if (startRet != LUMI::LUMI_SUCCESS) {
        std::cerr << "Session start failed: " << startRet << std::endl;
        LUMI::TtsSession::cleanup();
        return 1;
    }

    const int writeRet = session->writeText(LUMI::DataStatus::DS_ONESHOT, config.inputText);
    if (writeRet != LUMI::LUMI_SUCCESS) {
        std::cerr << "Session writeText failed: " << writeRet;
        if (!cbCtx.errorMessage.empty()) {
            std::cerr << ", reason: " << cbCtx.errorMessage;
        }
        std::cerr << std::endl;
        session->cancel();
        LUMI::TtsSession::cleanup();
        return 1;
    }

    const int stopRet = session->stop();
    if (stopRet != LUMI::LUMI_SUCCESS) {
        std::cerr << "Session stop failed: " << stopRet << std::endl;
        LUMI::TtsSession::cleanup();
        return 1;
    }

    if (!cbCtx.completed) {
        std::cerr << "TTS did not report completed callback." << std::endl;
        LUMI::TtsSession::cleanup();
        return 1;
    }
    if (cbCtx.pcmBytes.empty()) {
        std::cerr << "Synthesized PCM is empty." << std::endl;
        LUMI::TtsSession::cleanup();
        return 1;
    }

    if (!WriteWavMono16(config.wavPath, cbCtx.pcmBytes, config.sampleRate)) {
        std::cerr << "Failed to write wav file: " << config.wavPath << std::endl;
        LUMI::TtsSession::cleanup();
        return 1;
    }

    std::cout << "WAV saved: " << config.wavPath
              << " (bytes=" << cbCtx.pcmBytes.size()
              << ", sample_rate=" << config.sampleRate << ")" << std::endl;
    std::cout << "Session id: " << session->getSessionId() << std::endl;
    std::cout << "Demo finished successfully." << std::endl;

    LUMI::TtsSession::cleanup();
    return 0;
}
