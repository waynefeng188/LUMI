//
//  IatSession.cpp
//  LUMI
//
//  IatSession 工厂函数 + 网络探测实现
//  本文件是唯一需要感知 IatOnlineBiz / IatOfflineBiz 具体类型的地方
//

#include "IatSession.h"
#include "IatOnlineBiz.h"
#include "IatOfflineBiz.h"
#include "LUMIErrorCode.h"

#include <atomic>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

namespace LUMI {

static std::atomic<int> s_initRefCount{0};

// ── SDK 运行时初始化 ──────────────────────────────────────────────────────────
int IatSession::init(const std::string& /*params*/)
{
    s_initRefCount.fetch_add(1, std::memory_order_relaxed);
    return LUMI_SUCCESS;
}

void IatSession::cleanup()
{
    int cur = s_initRefCount.load(std::memory_order_relaxed);
    while (cur > 0 && !s_initRefCount.compare_exchange_weak(
                          cur,
                          cur - 1,
                          std::memory_order_relaxed)) {
    }
}

// ── 工厂：强制在线 ────────────────────────────────────────────────────────────
std::unique_ptr<IatSession> IatSession::create(
    const OnlineIatConfig& config,
    const IatCallbacks&    callbacks,
    void*                  cbContext)
{
    if (config.appId.empty() || config.apiKey.empty() || config.apiSecret.empty())
        return nullptr;
    return std::make_unique<IatOnlineBiz>(config, callbacks, cbContext);
}

// ── 工厂：强制离线 ────────────────────────────────────────────────────────────
std::unique_ptr<IatSession> IatSession::create(
    const OfflineIatConfig& config,
    const IatCallbacks&     callbacks,
    void*                   cbContext)
{
    if (config.modelPath.empty())
        return nullptr;
    return std::make_unique<IatOfflineBiz>(config, callbacks, cbContext);
}

// ── 工厂：自动模式（网络可达选在线，否则降级离线）────────────────────────────
std::unique_ptr<IatSession> IatSession::create(
    const OnlineIatConfig&  onlineConfig,
    const OfflineIatConfig& offlineConfig,
    const IatCallbacks&     callbacks,
    void*                   cbContext)
{
    if (checkNetworkAvailable())
        return create(onlineConfig, callbacks, cbContext);
    return create(offlineConfig, callbacks, cbContext);
}

// ── 网络可达性探测（TCP 非阻塞 connect + poll）────────────────────────────────
bool IatSession::checkNetworkAvailable(
    const std::string& host,
    uint16_t           port,
    int                timeoutMs)
{
    int sock = ::socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0)
        return false;

    // 设为非阻塞
    int flags = ::fcntl(sock, F_GETFL, 0);
    ::fcntl(sock, F_SETFL, flags | O_NONBLOCK);

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port   = htons(port);
    ::inet_pton(AF_INET, host.c_str(), &addr.sin_addr);

    ::connect(sock, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr));

    struct pollfd pfd{sock, POLLOUT, 0};
    bool available = (::poll(&pfd, 1, timeoutMs) > 0) && (pfd.revents & POLLOUT);

    ::close(sock);
    return available;
}

} // namespace LUMI
