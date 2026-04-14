#include "IatSession.h"
#include "LUMIErrorCode.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <mutex>
#include <string>
#include <vector>

namespace {

struct WavData {
    int sampleRate = 0;
    int channels = 0;
    int bitsPerSample = 0;
    std::vector<int16_t> monoPcm16;
};

static bool ParsePositiveInt(const char* text, int* out) {
    if (text == nullptr || out == nullptr || text[0] == '\0') {
        return false;
    }
    char* end = nullptr;
    const long v = std::strtol(text, &end, 10);
    if (end == text || *end != '\0' || v <= 0 || v > std::numeric_limits<int>::max()) {
        return false;
    }
    *out = static_cast<int>(v);
    return true;
}

static bool ReadWavPcm16(const std::string& path, WavData* out) {
    if (out == nullptr) {
        return false;
    }

    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        return false;
    }

    char riff[4] = {0};
    uint32_t riffSize = 0;
    char wave[4] = {0};
    in.read(riff, 4);
    in.read(reinterpret_cast<char*>(&riffSize), sizeof(riffSize));
    in.read(wave, 4);
    if (std::strncmp(riff, "RIFF", 4) != 0 || std::strncmp(wave, "WAVE", 4) != 0) {
        return false;
    }

    uint16_t audioFormat = 0;
    uint16_t numChannels = 0;
    uint32_t sampleRate = 0;
    uint16_t bitsPerSample = 0;
    std::vector<char> dataChunk;

    while (in.good() && !in.eof()) {
        char chunkId[4] = {0};
        uint32_t chunkSize = 0;
        in.read(chunkId, 4);
        if (in.gcount() != 4) {
            break;
        }
        in.read(reinterpret_cast<char*>(&chunkSize), sizeof(chunkSize));
        if (!in.good()) {
            break;
        }

        if (std::strncmp(chunkId, "fmt ", 4) == 0) {
            uint32_t byteRate = 0;
            uint16_t blockAlign = 0;
            in.read(reinterpret_cast<char*>(&audioFormat), sizeof(audioFormat));
            in.read(reinterpret_cast<char*>(&numChannels), sizeof(numChannels));
            in.read(reinterpret_cast<char*>(&sampleRate), sizeof(sampleRate));
            in.read(reinterpret_cast<char*>(&byteRate), sizeof(byteRate));
            in.read(reinterpret_cast<char*>(&blockAlign), sizeof(blockAlign));
            in.read(reinterpret_cast<char*>(&bitsPerSample), sizeof(bitsPerSample));
            const uint32_t consumed = 16;
            if (chunkSize > consumed) {
                in.ignore(static_cast<std::streamsize>(chunkSize - consumed));
            }
        } else if (std::strncmp(chunkId, "data", 4) == 0) {
            dataChunk.resize(chunkSize);
            if (chunkSize > 0) {
                in.read(dataChunk.data(), static_cast<std::streamsize>(chunkSize));
            }
        } else {
            in.ignore(static_cast<std::streamsize>(chunkSize));
        }

        if ((chunkSize & 1U) != 0U) {
            in.ignore(1);
        }
    }

    if (audioFormat != 1 || numChannels <= 0 || bitsPerSample != 16 || sampleRate == 0 || dataChunk.empty()) {
        return false;
    }

    const size_t totalSamples = dataChunk.size() / sizeof(int16_t);
    const int16_t* pcm = reinterpret_cast<const int16_t*>(dataChunk.data());
    std::vector<int16_t> mono;
    mono.reserve(totalSamples / static_cast<size_t>(numChannels));

    for (size_t i = 0; i + static_cast<size_t>(numChannels) <= totalSamples; i += static_cast<size_t>(numChannels)) {
        mono.push_back(pcm[i]);
    }

    out->sampleRate = static_cast<int>(sampleRate);
    out->channels = static_cast<int>(numChannels);
    out->bitsPerSample = static_cast<int>(bitsPerSample);
    out->monoPcm16 = std::move(mono);
    return true;
}

struct CallbackCtx {
    std::mutex mtx;
    std::condition_variable cv;
    int partialCount = 0;
    int finalCount = 0;
    bool hasError = false;
    int errorCode = 0;
    std::string errorMsg;
    std::chrono::steady_clock::time_point lastEvent = std::chrono::steady_clock::now();
};

} // namespace

int main(int argc, char** argv) {
    std::string wavPath = (argc > 1) ? argv[1] : "./assets/audio/asr_input.wav";
    std::string modelPath = (argc > 2) ? argv[2] : "./assets/models/asr";
    const std::string language = (argc > 3) ? argv[3] : "zh_cn";
    int chunkMs = 2000;
    if (argc > 4 && !ParsePositiveInt(argv[4], &chunkMs)) {
        std::cerr << "Invalid chunk_ms: " << argv[4] << ", fallback to 2000" << std::endl;
        chunkMs = 2000;
    }

    const std::filesystem::path sourceWav = std::filesystem::path(LUMI_SOURCE_DIR) / "assets/audio/asr_input.wav";
    const std::filesystem::path sourceModel = std::filesystem::path(LUMI_SOURCE_DIR) / "assets/models/asr";
    if (argc <= 1 && !std::filesystem::exists(wavPath) && std::filesystem::exists(sourceWav)) {
        wavPath = sourceWav.string();
    }
    if (argc <= 2 && !std::filesystem::exists(modelPath) && std::filesystem::exists(sourceModel)) {
        modelPath = sourceModel.string();
    }

    if (!std::filesystem::exists(wavPath)) {
        std::cerr << "WAV file not found: " << wavPath << std::endl;
        std::cerr << "Hint: pass an absolute wav path as argv[1], or run from repo root." << std::endl;
        return 1;
    }

    WavData wav;
    if (!ReadWavPcm16(wavPath, &wav)) {
        std::cerr << "Failed to parse wav (require PCM16 WAV): " << wavPath << std::endl;
        return 1;
    }
    if (wav.sampleRate != 16000) {
        std::cerr << "Warning: expected 16k WAV, got " << wav.sampleRate
                  << ". Current demo does not resample automatically." << std::endl;
    }

    std::cout << "WAV: " << wavPath << std::endl;
    std::cout << "Model dir: " << modelPath << std::endl;
    std::cout << "Language: " << language << std::endl;
    std::cout << "Chunk ms: " << chunkMs << " (<=0 means oneshot)" << std::endl;

    LUMI::OfflineIatConfig cfg;
    cfg.modelPath = modelPath;
    cfg.language = language;
    cfg.sampleRate = wav.sampleRate;
    cfg.enablePartialResult = true;
    cfg.enableWordTimestamp = true;
    cfg.enableConfidence = true;
    cfg.enableVad = true;
    cfg.numThreads = 4;

    CallbackCtx cb;
    LUMI::IatCallbacks callbacks;
    callbacks.onStarted = [](void*) {
        std::cout << "[ASR] started" << std::endl;
    };
    callbacks.onPartialResult = [](void* ctx, const std::string& text) {
        auto* c = static_cast<CallbackCtx*>(ctx);
        {
            std::lock_guard<std::mutex> lk(c->mtx);
            ++c->partialCount;
            c->lastEvent = std::chrono::steady_clock::now();
        }
        std::cout << "[PARTIAL] " << text << std::endl;
        c->cv.notify_all();
    };
    callbacks.onFinalResult = [](void* ctx, const std::string& text) {
        auto* c = static_cast<CallbackCtx*>(ctx);
        {
            std::lock_guard<std::mutex> lk(c->mtx);
            ++c->finalCount;
            c->lastEvent = std::chrono::steady_clock::now();
        }
        std::cout << "[FINAL] " << text << std::endl;
        c->cv.notify_all();
    };
    callbacks.onError = [](void* ctx, int code, const std::string& msg) {
        auto* c = static_cast<CallbackCtx*>(ctx);
        {
            std::lock_guard<std::mutex> lk(c->mtx);
            c->hasError = true;
            c->errorCode = code;
            c->errorMsg = msg;
            c->lastEvent = std::chrono::steady_clock::now();
        }
        std::cerr << "[ERROR] code=" << code << " msg=" << msg << std::endl;
        c->cv.notify_all();
    };
    callbacks.onClosed = [](void*) {
        std::cout << "[ASR] closed" << std::endl;
    };

    if (LUMI::IatSession::init() != LUMI_SUCCESS) {
        std::cerr << "IatSession::init failed" << std::endl;
        return 1;
    }

    auto session = LUMI::IatSession::create(cfg, callbacks, &cb);
    if (!session) {
        std::cerr << "Failed to create offline ASR session" << std::endl;
        LUMI::IatSession::cleanup();
        return 1;
    }

    int ret = session->start();
    if (ret != LUMI_SUCCESS) {
        std::cerr << "session->start failed: " << ret << std::endl;
        LUMI::IatSession::cleanup();
        return 1;
    }

    size_t sentChunks = 0;
    if (chunkMs <= 0) {
        ret = session->writeAudio(LUMI::DS_ONESHOT,
                                  wav.monoPcm16.data(),
                                  wav.monoPcm16.size() * sizeof(int16_t));
        if (ret != LUMI_SUCCESS) {
            std::cerr << "session->writeAudio failed: " << ret << std::endl;
            session->cancel();
            LUMI::IatSession::cleanup();
            return 1;
        }
        sentChunks = 1;
    } else {
        const size_t samplesPerChunk = static_cast<size_t>(
            std::max(1, wav.sampleRate * chunkMs / 1000));
        size_t chunkIdx = 0;
        for (size_t offset = 0; offset < wav.monoPcm16.size(); offset += samplesPerChunk, ++chunkIdx) {
            const size_t n = std::min(samplesPerChunk, wav.monoPcm16.size() - offset);
            int prevFinalCount = 0;
            {
                std::lock_guard<std::mutex> lk(cb.mtx);
                prevFinalCount = cb.finalCount;
            }
            const int16_t* chunkPtr = wav.monoPcm16.data() + offset;
            size_t chunkSamplesToSend = n;
            std::vector<int16_t> paddedChunk;
            if (n < samplesPerChunk) {
                paddedChunk.assign(samplesPerChunk, 0);
                std::copy(chunkPtr, chunkPtr + n, paddedChunk.begin());
                chunkPtr = paddedChunk.data();
                chunkSamplesToSend = samplesPerChunk;
            }

            ret = session->writeAudio(LUMI::DS_ONESHOT,
                                      chunkPtr,
                                      chunkSamplesToSend * sizeof(int16_t));
            if (ret != LUMI_SUCCESS) {
                std::cerr << "session->writeAudio failed at chunk " << chunkIdx
                          << ": " << ret << std::endl;
                session->cancel();
                LUMI::IatSession::cleanup();
                return 1;
            }
            ++sentChunks;

            {
                std::unique_lock<std::mutex> lk(cb.mtx);
                cb.cv.wait_for(lk, std::chrono::seconds(8), [&cb, prevFinalCount]() {
                    return cb.hasError || cb.finalCount > prevFinalCount;
                });
            }
        }
    }

    {
        std::unique_lock<std::mutex> lk(cb.mtx);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
        while (std::chrono::steady_clock::now() < deadline) {
            cb.cv.wait_for(lk, std::chrono::milliseconds(300));
            if (cb.hasError) {
                break;
            }
            if (cb.finalCount > 0) {
                const auto idleMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - cb.lastEvent).count();
                if (cb.finalCount >= static_cast<int>(sentChunks) || idleMs > 1200) {
                    break;
                }
            }
        }
    }

    ret = session->stop();
    if (ret != LUMI_SUCCESS) {
        std::cerr << "session->stop failed: " << ret << std::endl;
        LUMI::IatSession::cleanup();
        return 1;
    }

    if (cb.hasError) {
        std::cerr << "ASR failed: code=" << cb.errorCode << " msg=" << cb.errorMsg << std::endl;
        LUMI::IatSession::cleanup();
        return 1;
    }

    std::cout << "ASR done. partial=" << cb.partialCount << " final=" << cb.finalCount << std::endl;

    LUMI::IatSession::cleanup();
    return 0;
}
