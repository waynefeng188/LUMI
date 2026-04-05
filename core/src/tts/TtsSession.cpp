#include "TtsSession.h"

#include "TtsOfflineBiz.h"

#include <atomic>
#include <utility>

namespace LUMI {
namespace {
std::atomic<int> gInitRefCount{0};
}

int TtsSession::init(const std::string& /*params*/) {
    gInitRefCount.fetch_add(1, std::memory_order_relaxed);
    return LUMI_SUCCESS;
}

void TtsSession::cleanup() {
    int cur = gInitRefCount.load(std::memory_order_relaxed);
    while (cur > 0 && !gInitRefCount.compare_exchange_weak(cur, cur - 1, std::memory_order_relaxed)) {
    }
}

std::unique_ptr<TtsSession> TtsSession::create(
    const OnlineTtsConfig& /*config*/,
    const TtsCallbacks& /*callbacks*/,
    void* /*cbContext*/) {
    return nullptr;
}

std::unique_ptr<TtsSession> TtsSession::create(
    const OfflineTtsConfig& config,
    const TtsCallbacks& callbacks,
    void* cbContext) {
    if (config.modelPath.empty()) {
        return nullptr;
    }
    return std::make_unique<TtsOfflineBiz>(config, callbacks, cbContext);
}

} // namespace LUMI
